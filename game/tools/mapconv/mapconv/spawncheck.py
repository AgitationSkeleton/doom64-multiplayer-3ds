"""Player start fit check and repair, matching the DOOM64-RE engine's collision code.

A player spawned at a start that does not fit cannot move until it is killed: every move
it tries starts from a box that already fails PM_CheckPosition.  check_start() repeats the
engine's test on the map data, in 16.16 fixed point, with the same rules:

  * player box: radius 19, height 64 (doominfo.c MT_PLAYER); max step 24 (p_move.c P_TryMove2)
  * spawn z = floor of the sector under the centre (R_PointInSubsector; ONFLOORZ)
  * lines crossed by the box (PM_BoxCrossLine: strict bbox overlap, then corner sides by slope
    type with P_PointOnLineSide) block when one-sided, ML_BLOCKING, or a closed door (either
    side has floor == ceiling); otherwise they narrow the opening (PIT_CheckLine)
  * fails when opening < 64, ceiling - z < 64, or opening floor - z > 24 (P_TryMove2)
  * solid, non-shootable things (props; shootable things are telefragged at spawn by
    MP_Telefrag) block by the engine's octagon test (PIT_CheckThing: max + min/2 < r1 + r2)

The centre must also lie inside its leaf polygon (a start in the void is reported).

fix_starts() nudges a start that does not fit to the nearest spot (up to 64 units) whose box
fits, on the same floor and reachable in a straight walk, keeping the angle.  If there is none,
a coop start (2-4) or a deathmatch start is dropped, as long as the map keeps at least
DM_MIN deathmatch starts (the engine places missing coop players beside player 1).
Player 1 is searched further (up to 256 units) and never dropped.
"""
import math

from . import n64map as N
from .geom import point_in_subsector, leaf_polygon

FRAC = 65536
RADIUS = 19
HEIGHT = 64
MAXSTEP = 24
START_TYPES = (1, 2, 3, 4, 11)
DM_MIN = 4

# doomednum -> radius of MF_SOLID things without MF_SHOOTABLE (DOOM64-RE doominfo.c)
SOLID_PROPS = {
    1005: 20, 1022: 8, 1023: 8, 1024: 8, 1028: 20, 1029: 20, 1031: 8, 1032: 8, 1036: 16,
    1037: 16, 1038: 16, 1045: 8, 1050: 12, 1051: 8,
}

ST_HORIZONTAL, ST_VERTICAL, ST_POSITIVE, ST_NEGATIVE = range(4)


class _Line:
    __slots__ = ("idx", "x1", "y1", "dx", "dy", "box", "slope", "front", "back", "blocking")


class SpawnChecker:
    def __init__(self, m):
        self.m = m
        self.lines = []
        G = 128 * FRAC
        self.G = G
        self.grid = {}
        for i, l in enumerate(m.lines):
            o = _Line()
            o.idx = i
            x1, y1, x2, y2 = m.vx[l.v1], m.vy[l.v1], m.vx[l.v2], m.vy[l.v2]
            o.x1, o.y1, o.dx, o.dy = x1, y1, x2 - x1, y2 - y1
            o.box = (min(x1, x2), max(x1, x2), min(y1, y2), max(y1, y2))   # left, right, bottom, top
            if o.dx == 0:
                o.slope = ST_VERTICAL
            elif o.dy == 0:
                o.slope = ST_HORIZONTAL
            else:
                o.slope = ST_POSITIVE if (o.dy > 0) == (o.dx > 0) else ST_NEGATIVE
            o.front = m.sides[l.side0].sector if l.side0 >= 0 else None
            o.back = m.sides[l.side1].sector if l.side1 >= 0 else None
            o.blocking = bool(l.flags & N.ML_BLOCKING)
            self.lines.append(o)
            for gx in range(o.box[0] // G, o.box[1] // G + 1):
                for gy in range(o.box[2] // G, o.box[3] // G + 1):
                    self.grid.setdefault((gx, gy), []).append(o)
        self.secof = []
        for (n, f) in m.ssectors:
            s = m.segs[f]
            l = m.lines[s.line]
            self.secof.append(m.sides[l.side0 if s.side == 0 else l.side1].sector)
        self._polys = {}
        self.props = [t for t in m.things if t.type in SOLID_PROPS and (t.options & 7)]

    # ---- engine primitives
    @staticmethod
    def _side(x, y, o):
        """P_PointOnLineSide (p_move.c)."""
        if o.dx == 0:
            if x <= o.x1:
                return 1 if o.dy > 0 else 0
            return 1 if o.dy < 0 else 0
        if o.dy == 0:
            if y <= o.y1:
                return 1 if o.dx < 0 else 0
            return 1 if o.dx > 0 else 0
        left = (o.dy >> 16) * ((x - o.x1) >> 16)
        right = ((y - o.y1) >> 16) * (o.dx >> 16)
        return 0 if right < left else 1

    def _crosses(self, bl, br, bb, bt, o):
        """PM_BoxCrossLine (p_move.c)."""
        l, r, b, t = o.box
        if br <= l or bl >= r or bt <= b or bb >= t:
            return False
        if o.slope == ST_HORIZONTAL:
            s1, s2 = t < bt, t < bb
        elif o.slope == ST_VERTICAL:
            s1, s2 = l < br, l < bl
        elif o.slope == ST_POSITIVE:
            s1, s2 = self._side(bl, bt, o), self._side(br, bb, o)
        else:
            s1, s2 = self._side(br, bt, o), self._side(bl, bb, o)
        return bool(s1) != bool(s2)

    def sector_at(self, x, y):
        """(sector, inside_leaf) for map-unit point x, y."""
        ss = point_in_subsector(self.m, x, y)
        if ss is None:
            return None, False
        poly = self._polys.get(ss)
        if poly is None:
            poly = self._polys[ss] = leaf_polygon(self.m, ss)
        inside = len(poly) >= 3
        n = len(poly)
        for i in range(n):
            x1, y1 = poly[i]
            x2, y2 = poly[(i + 1) % n]
            if (x2 - x1) * (y - y1) - (y2 - y1) * (x - x1) > 0.5:
                inside = False
                break
        return self.secof[ss], inside

    def check(self, x, y, radius=RADIUS):
        """None if a player box at map point (x, y) fits, else a reason string."""
        m = self.m
        sec, inside = self.sector_at(x, y)
        if sec is None or not inside:
            return "centre outside the map"
        s = m.sectors[sec]
        z = s.floorh
        fx, fy, R = int(round(x * FRAC)), int(round(y * FRAC)), radius * FRAC
        bl, br, bb, bt = fx - R, fx + R, fy - R, fy + R
        tmfloor, tmceil = s.floorh, s.ceilh
        why = None
        G = self.G
        seen = set()
        for gx in range(bl // G, br // G + 1):
            for gy in range(bb // G, bt // G + 1):
                for o in self.grid.get((gx, gy), ()):
                    if o.idx in seen:
                        continue
                    seen.add(o.idx)
                    if not self._crosses(bl, br, bb, bt, o):
                        continue
                    if o.back is None:
                        return "box crosses one-sided line %d" % o.idx
                    if o.blocking:
                        return "box crosses blocking line %d" % o.idx
                    a, b = m.sectors[o.front], m.sectors[o.back]
                    if a.ceilh == a.floorh or b.ceilh == b.floorh:
                        return "box crosses closed door line %d" % o.idx
                    top = min(a.ceilh, b.ceilh)
                    bot = max(a.floorh, b.floorh)
                    if top < tmceil:
                        tmceil = top
                        if tmceil - tmfloor < HEIGHT or tmceil - z < HEIGHT:
                            why = "box crosses line %d: ceiling %d over floor %d" % (o.idx, top, z)
                    if bot > tmfloor:
                        tmfloor = bot
                        if tmfloor - z > MAXSTEP:
                            why = "box crosses line %d to a floor %d units higher" % (o.idx, bot - z)
                        elif tmceil - tmfloor < HEIGHT:
                            why = "box crosses line %d: opening %d < %d" % (o.idx, tmceil - tmfloor, HEIGHT)
        if tmceil - tmfloor < HEIGHT:
            return why or "opening %d < %d" % (tmceil - tmfloor, HEIGHT)
        if tmceil - z < HEIGHT:
            return why or "ceiling %d units above the floor" % (tmceil - z)
        if tmfloor - z > MAXSTEP:
            return why or "floor step %d" % (tmfloor - z)
        for t in self.props:
            bd = (SOLID_PROPS[t.type] + radius) * FRAC
            ax, ay = abs(t.x * FRAC - fx), abs(t.y * FRAC - fy)
            if max(ax, ay) + (min(ax, ay) >> 1) < bd:
                return "overlaps solid thing type %d at (%d,%d)" % (t.type, t.x, t.y)
        return None

    def walk_ok(self, x0, y0, x1, y1, floor):
        """Straight walk from (x0,y0) to (x1,y1) crosses no wall, closed door or step > 24
        up or down relative to floor."""
        m = self.m
        X0, Y0, X1, Y1 = x0 * FRAC, y0 * FRAC, x1 * FRAC, y1 * FRAC
        G = self.G
        for gx in range(min(X0, X1) // G, max(X0, X1) // G + 1):
            for gy in range(min(Y0, Y1) // G, max(Y0, Y1) // G + 1):
                for o in self.grid.get((gx, gy), ()):
                    if not _seg_cross(X0, Y0, X1, Y1, o):
                        continue
                    if o.back is None or o.blocking:
                        return False
                    a, b = m.sectors[o.front], m.sectors[o.back]
                    if a.ceilh == a.floorh or b.ceilh == b.floorh:
                        return False
                    if abs(a.floorh - floor) > MAXSTEP or abs(b.floorh - floor) > MAXSTEP:
                        return False
                    if min(a.ceilh, b.ceilh) - max(a.floorh, b.floorh) < HEIGHT:
                        return False
        return True

    def nudge(self, x, y, maxd=64):
        """Nearest integer spot within maxd whose box fits with a 1-unit margin, on the
        start's floor (same sector, or same floor height) and walkable from it."""
        sec, _ = self.sector_at(x, y)
        floor = self.m.sectors[sec].floorh if sec is not None else None
        cands = []
        for dx in range(-maxd, maxd + 1):
            for dy in range(-maxd, maxd + 1):
                d2 = dx * dx + dy * dy
                if 0 < d2 <= maxd * maxd:
                    cands.append((d2, abs(dx) + abs(dy), dx, dy))
        cands.sort()
        for _d2, _m, dx, dy in cands:
            nx, ny = x + dx, y + dy
            if self.check(nx, ny, RADIUS + 1) is not None or self.check(nx, ny) is not None:
                continue
            nsec, _ = self.sector_at(nx, ny)
            if sec is not None:
                ns = self.m.sectors[nsec]
                if nsec != sec and ns.floorh != floor:
                    continue
                if ns.flags & (N.MS_DAMAGEX5 | N.MS_DAMAGEX10 | N.MS_DAMAGEX20) and not (
                        self.m.sectors[sec].flags & (N.MS_DAMAGEX5 | N.MS_DAMAGEX10 | N.MS_DAMAGEX20)):
                    continue
                if not self.walk_ok(x, y, nx, ny, floor):
                    continue
            return nx, ny
        return None


def _seg_cross(X0, Y0, X1, Y1, o):
    """Segment (X0,Y0)-(X1,Y1) properly crosses or touches line o (fixed point)."""
    ax, ay = o.x1, o.y1
    bx, by = o.x1 + o.dx, o.y1 + o.dy

    def orient(px, py, qx, qy, rx, ry):
        v = (qx - px) * (ry - py) - (qy - py) * (rx - px)
        return (v > 0) - (v < 0)
    o1 = orient(ax, ay, bx, by, X0, Y0)
    o2 = orient(ax, ay, bx, by, X1, Y1)
    o3 = orient(X0, Y0, X1, Y1, ax, ay)
    o4 = orient(X0, Y0, X1, Y1, bx, by)
    if o1 == 0 and o2 == 0:
        return False      # collinear: walking along a line does not cross it
    return o1 != o2 and o3 != o4


def bad_starts(m, checker=None):
    """[(thing_index, thing, reason)] for every player 1-4 / deathmatch start that does not fit."""
    c = checker or SpawnChecker(m)
    out = []
    for i, t in enumerate(m.things):
        if t.type in START_TYPES:
            why = c.check(t.x, t.y)
            if why:
                out.append((i, t, why))
    return out


def fix_starts(m, mapname=""):
    """Nudge or drop starts that do not fit (in place).  Returns a list of report dicts:
    {type, x, y, angle, reason, action: 'moved'|'dropped'|'unfixed', to: [x, y] or None}."""
    c = SpawnChecker(m)
    bad = bad_starts(m, c)
    if not bad:
        return []
    rep = []
    drop = set()
    ndm = sum(1 for t in m.things if t.type == 11)
    for i, t, why in bad:
        r = {"map": mapname, "type": t.type, "x": t.x, "y": t.y, "angle": t.angle, "reason": why, "to": None}
        spot = c.nudge(t.x, t.y, 64)
        if spot is None and t.type == 1:
            spot = c.nudge(t.x, t.y, 256)
        if spot is not None:
            t.x, t.y = spot
            r["action"] = "moved"
            r["to"] = list(spot)
        elif t.type in (2, 3, 4) or (t.type == 11 and ndm - 1 >= DM_MIN):
            drop.add(i)
            if t.type == 11:
                ndm -= 1
            r["action"] = "dropped"
        else:
            r["action"] = "unfixed"
        rep.append(r)
    if drop:
        m.things = [t for i, t in enumerate(m.things) if i not in drop]
    return rep


def describe(r):
    s = "type %d at (%d,%d): %s -> " % (r["type"], r["x"], r["y"], r["reason"])
    if r["action"] == "moved":
        return s + "moved to (%d,%d), %.0f units" % (r["to"][0], r["to"][1],
                                                     math.hypot(r["to"][0] - r["x"], r["to"][1] - r["y"]))
    return s + r["action"]
