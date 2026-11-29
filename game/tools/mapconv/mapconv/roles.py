"""Texture roles from map context.

For every sidedef part (upper / lower / middle) and every flat we work out what it *is*
in the map, so the texture choice can depend on it:

  step     lower part 1..24 units tall            (stair riser / kerb)
  pitedge  lower part whose low side is a liquid floor (edge of a nukage/water/lava pit)
  lower    taller lower part
  upper    upper part (ceiling step)
  door     upper part of a door sector (ceiling == floor, opened by a door special)
  track    one-sided wall bordering a door sector (door jamb)
  liftside lower part of a lift (plat) sector
  wall     one-sided middle (ordinary wall)
  mid2     two-sided middle (grate, fence, bars)
  switch   part carrying a switch texture on a special line
  floor / ceiling / liquid   flats

Works on both PCMap (names) and N64Map (indices); only PCMap is used for choices."""

DOOR_SPECIALS_VANILLA = {1, 26, 27, 28, 31, 32, 33, 34, 117, 118, 2, 3, 4, 16, 29, 50, 103, 42, 61, 63, 75, 76, 86,
                         90, 46, 105, 106, 107, 108, 109, 110, 111, 112, 113, 114, 115, 116, 99, 133, 134, 135, 136,
                         137}
DOOR_SPECIALS_HEXEN = {10, 11, 12, 13, 14}
LIFT_SPECIALS_VANILLA = {10, 88, 21, 62, 121, 120, 122, 123, 53, 87}
LIFT_SPECIALS_HEXEN = {60, 61, 62, 63, 64, 65, 206, 207}
LIQUID_PREFIX = ("NUKAGE", "FWATER", "LAVA", "BLOOD", "SLIME", "RROCK05", "RROCK06", "RROCK07", "RROCK08")


def is_liquid_flat(name, tm=None):
    n = name.upper()
    if tm is not None:
        try:
            d, info = tm.resolve(n, "flat")
            if info.get("liquid"):
                return True
        except Exception:
            pass
    return n.startswith(LIQUID_PREFIX) and not n.startswith(("SLIME13", "SLIME14", "SLIME15", "SLIME16"))


class MapRoles:
    def __init__(self, pc, tm=None):
        self.pc = pc
        secs = pc.sectors
        hexen = pc.format == "hexen"
        doorsp = DOOR_SPECIALS_HEXEN if hexen else DOOR_SPECIALS_VANILLA
        liftsp = LIFT_SPECIALS_HEXEN if hexen else LIFT_SPECIALS_VANILLA
        bytag = {}
        for i, s in enumerate(secs):
            bytag.setdefault(s.tag, []).append(i)
        self.door = set()
        self.lift = set()
        for l in pc.lines:
            sp = l.special
            tag = l.args[0] if hexen else l.tag
            if sp in doorsp:
                if tag == 0 and l.side1 >= 0:
                    self.door.add(pc.sides[l.side1].sector)
                elif tag:
                    self.door.update(bytag.get(tag, []))
            if sp in liftsp and tag:
                self.lift.update(bytag.get(tag, []))
        self.liquid = {i for i, s in enumerate(secs) if is_liquid_flat(s.floorpic, tm)}
        self.liqtype = {}
        for i in self.liquid:
            lt = None
            if tm is not None:
                lt = tm.resolve(secs[i].floorpic, "flat")[1].get("liquid")
            if lt is None:
                n = secs[i].floorpic.upper()
                lt = ("nukage" if n.startswith("NUKAGE") else "water" if n.startswith("FWATER") else
                      "blood" if n.startswith("BLOOD") else "sludge" if n.startswith("SLIME0") else "lava")
            self.liqtype[i] = "lava" if lt == "blood" else lt
        self.side_liquid = {}
        self.pit_liquids = {}     # texture name -> liquid types it borders as a pit edge
        self.side_roles = {}     # (sidenum, part) -> role
        self.usage = {}          # (name, kind) -> {role: count}
        self.heights = {}        # (name, 'wall') -> list of visible heights
        for li, l in enumerate(pc.lines):
            two = l.side0 >= 0 and l.side1 >= 0
            for sidenum, other in ((l.side0, l.side1), (l.side1, l.side0)):
                if sidenum is None or sidenum < 0:
                    continue
                sd = pc.sides[sidenum]
                me = secs[sd.sector]
                if not two:
                    role = "wall"
                    if any(self._borders(li, d) for d in self.door):
                        role = "track"
                    self._add(sidenum, "mid", sd.mid, role, me.ceilh - me.floorh)
                    continue
                ot = secs[pc.sides[other].sector]
                osec = pc.sides[other].sector
                if ot.floorh > me.floorh:
                    h = ot.floorh - me.floorh
                    if sd.sector in self.liquid and osec not in self.liquid:
                        role = "pitedge"
                    elif osec in self.lift:
                        role = "liftside"
                    elif h <= 24:
                        role = "step"
                    else:
                        role = "lower"
                    self._add(sidenum, "bottom", sd.bottom, role, h)
                    if role == "pitedge":
                        self.side_liquid[sidenum] = self.liqtype.get(sd.sector)
                        self.pit_liquids.setdefault(sd.bottom.upper(), set()).add(self.liqtype.get(sd.sector))
                if ot.ceilh < me.ceilh:
                    h = me.ceilh - ot.ceilh
                    role = "door" if osec in self.door else "upper"
                    self._add(sidenum, "top", sd.top, role, h)
                if sd.mid and sd.mid != "-":
                    self._add(sidenum, "mid", sd.mid, "mid2", min(me.ceilh, ot.ceilh) - max(me.floorh, ot.floorh))
        for i, s in enumerate(secs):
            self._addflat(s.floorpic, "liquid" if i in self.liquid else "floor")
            self._addflat(s.ceilpic, "ceiling")

    def _borders(self, li, sec):
        l = self.pc.lines[li]
        # one-sided line touching a door sector's vertices
        if not hasattr(self, "_doorverts"):
            self._doorverts = {}
        dv = self._doorverts.get(sec)
        if dv is None:
            dv = set()
            for l2 in self.pc.lines:
                for sn in (l2.side0, l2.side1):
                    if sn is not None and sn >= 0 and self.pc.sides[sn].sector == sec:
                        dv.add(l2.v1)
                        dv.add(l2.v2)
            self._doorverts[sec] = dv
        return l.v1 in dv or l.v2 in dv

    def _add(self, sidenum, part, name, role, h):
        if not name or name == "-":
            return
        self.side_roles[(sidenum, part)] = role
        u = self.usage.setdefault((name.upper(), "wall"), {})
        u[role] = u.get(role, 0) + 1
        self.heights.setdefault((name.upper(), "wall"), []).append(h)

    def _addflat(self, name, role):
        u = self.usage.setdefault((name.upper(), "flat"), {})
        u[role] = u.get(role, 0) + 1

    def role(self, sidenum, part):
        return self.side_roles.get((sidenum, part))

    def describe(self, name, kind):
        u = self.usage.get((name.upper(), kind), {})
        s = " ".join("%s%d" % (k, v) for k, v in sorted(u.items(), key=lambda kv: -kv[1]))
        hs = self.heights.get((name.upper(), kind))
        if hs:
            s += " H%d-%d" % (min(hs), max(hs))
        return s
