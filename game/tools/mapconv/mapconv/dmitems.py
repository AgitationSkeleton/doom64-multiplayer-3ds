"""Extra deathmatch-only weapons, ammo and powerups for the original Doom 64 maps.

The original maps are single-player levels: weapons are few and placed for a linear route.
add_dm_items() spreads extra things over the map's main arena (reach.py: the largest strongly
connected area of the Doom 64 player, preferring the part that does not depend on remotely
triggered doors), deterministically:

  * weapons: about one per 0.4 million square units of arena (3..8).  Shotgun, super shotgun
    and chaingun are common, rocket launcher and plasma rifle rarer; one BFG or Unmaker
    (laser) only on maps over 1.5 million square units, on the most central spot (smallest
    total distance to the deathmatch starts).  Each weapon is placed as far as possible from
    the starts, the map's own weapons and the other new things (farthest-point order);
  * ammo: a box of the matching ammo next to every heavy weapon, shells/bullets next to some
    of the light ones;
  * powerups: one (two on maps over 1 million square units): megasphere, soulsphere,
    invisibility or berserk, by map number.

Spots: inside the main arena, not damaging, secret, liquid, door or lift sectors, 24+ units
clear of walls and ledges, 64+ units from every other thing, 96+ from starts, 256+ from exit
lines, and the player box fits (spawncheck).

Flags.  Every added thing has the three skill bits plus one of two new mapthing option bits
(free in Doom 64: 0x2000 and 0x4000), which the engine checks in P_SpawnMapThing /
MP_SpawnThingFilter:
    MTF_DMWEAPON  0x2000  extra weapon or ammo: deathmatch only, and only with "DM Weapons"
    MTF_DMPOWERUP 0x4000  extra powerup: deathmatch only, and only with "DM Powerups"
so single player and co-op never see them.
"""
import math

from . import n64map as N
from .geom import dist_point_segment

MTF_DMWEAPON = 0x2000
MTF_DMPOWERUP = 0x4000

SHOTGUN, SSG, CHAINGUN, LAUNCHER, PLASMA, BFG, UNMAKER, CHAINSAW = 2001, 82, 2002, 2003, 2004, 2006, 84, 2005
WEAPONS = {SHOTGUN, SSG, CHAINGUN, LAUNCHER, PLASMA, BFG, UNMAKER, CHAINSAW}
# weapon -> ammo placed next to it
AMMO = {SHOTGUN: 2008, SSG: 2049, CHAINGUN: 2048, LAUNCHER: 2046, PLASMA: 17, BFG: 17, UNMAKER: 17}
HEAVY = {LAUNCHER, PLASMA, BFG, UNMAKER}
MIX = [SSG, CHAINGUN, SHOTGUN, LAUNCHER, SSG, PLASMA, CHAINGUN, SHOTGUN]
POWERUPS = [83, 2024, 2013, 2023]          # megasphere, invisibility, soulsphere, berserk
DAMAGE = N.MS_DAMAGEX5 | N.MS_DAMAGEX10 | N.MS_DAMAGEX20
NAMES = {SHOTGUN: "shotgun", SSG: "super shotgun", CHAINGUN: "chaingun", LAUNCHER: "rocket launcher",
         PLASMA: "plasma rifle", BFG: "BFG", UNMAKER: "Unmaker", CHAINSAW: "chainsaw", 2008: "shells",
         2049: "box of shells", 2048: "box of bullets", 2046: "box of rockets", 17: "cell pack",
         83: "megasphere", 2024: "invisibility", 2013: "soulsphere", 2023: "berserk"}


def add_dm_items(m, mapnum, reach=None, strict=None):
    """Add the things to N64Map m in place.  Returns a report dict."""
    from .reach import Reach, _line_actions
    from .spawncheck import SpawnChecker
    R = reach or Reach(m)
    RS = strict or Reach(m, strict=True)
    main = R.main_cells()
    smain = RS.main_cells() & main
    use_strict = len(smain) >= 0.4 * len(main)
    cells = smain if use_strict else main
    area = len(cells) * 64.0
    sc = SpawnChecker(m)
    xs = [v / 65536.0 for v in m.vx]
    ys = [v / 65536.0 for v in m.vy]
    exits = []
    for act, tag, li in _line_actions(m):
        if act in (52, 124):
            l = m.lines[li]
            exits.append((xs[l.v1], ys[l.v1], xs[l.v2], ys[l.v2]))
    walls = []
    for l in m.lines:
        if l.side1 >= 0 and not (l.flags & N.ML_BLOCKING):
            a, b = m.sectors[m.sides[l.side0].sector], m.sectors[m.sides[l.side1].sector]
            if abs(a.floorh - b.floorh) <= 24 and min(a.ceilh, b.ceilh) - max(a.floorh, b.floorh) >= 64:
                continue
        walls.append((xs[l.v1], ys[l.v1], xs[l.v2], ys[l.v2]))
    wgrid = {}
    for w in walls:
        for gx in range(int(math.floor(min(w[0], w[2]) / 128)), int(math.floor(max(w[0], w[2]) / 128)) + 1):
            for gy in range(int(math.floor(min(w[1], w[3]) / 128)), int(math.floor(max(w[1], w[3]) / 128)) + 1):
                wgrid.setdefault((gx, gy), []).append(w)

    def wall_clear(x, y, r=24):
        for gx in range(int(math.floor((x - r) / 128)), int(math.floor((x + r) / 128)) + 1):
            for gy in range(int(math.floor((y - r) / 128)), int(math.floor((y + r) / 128)) + 1):
                for w in wgrid.get((gx, gy), ()):
                    if dist_point_segment(x, y, *w) < r:
                        return False
        return True

    dyn = R.doors | R.movers
    # candidate spots: per 64x64 block, the main-arena cell nearest the block centre
    blocks = {}
    for (cx, cy) in cells:
        x, y = cx * 8 + 4, cy * 8 + 4
        b = (x // 64, y // 64)
        d = abs(x - (b[0] * 64 + 32)) + abs(y - (b[1] * 64 + 32))
        if b not in blocks or (d, x, y) < blocks[b][0]:
            blocks[b] = ((d, x, y), (x, y))
    starts = [(t.x, t.y) for t in m.things if t.type in (1, 2, 3, 4, 11)]
    dmstarts = [(t.x, t.y) for t in m.things if t.type == 11] or starts
    others = [(t.x, t.y) for t in m.things if t.type not in (1, 2, 3, 4, 11)]
    cands = []
    for _b, (_k, (x, y)) in sorted(blocks.items()):
        sec, inside = sc.sector_at(x, y)
        if sec is None or not inside or sec in dyn:
            continue
        s = m.sectors[sec]
        if s.flags & (DAMAGE | N.MS_SECRET | N.MS_LIQUIDFLOOR):
            continue
        if not wall_clear(x, y):
            continue
        if any(dist_point_segment(x, y, *e) < 256 for e in exits):
            continue
        if any(math.hypot(x - a, y - b) < 96 for a, b in starts):
            continue
        if any(math.hypot(x - a, y - b) < 64 for a, b in others):
            continue
        if sc.check(x, y) is not None:
            continue
        cands.append((x, y))
    rep = {"area": int(area), "strict": use_strict, "candidates": len(cands), "added": []}
    if not cands:
        rep["note"] = "no candidate spots"
        return rep
    taken = list(others) + list(starts)
    added = []

    def put(x, y, tp, flag, how):
        m.things.append(N.Thing(int(x), int(y), 0, 0, tp, 7 | flag, 0))
        taken.append((x, y))
        added.append((tp, int(x), int(y)))
        rep["added"].append({"type": tp, "name": NAMES.get(tp, str(tp)), "x": int(x), "y": int(y), "how": how})

    def free(x, y, d=64):
        return all(math.hypot(x - a, y - b) >= d for a, b in taken)

    def farthest(pool, refs):
        best = None
        for (x, y) in pool:
            if not free(x, y):
                continue
            md = min((math.hypot(x - a, y - b) for a, b in refs), default=1e9)
            k = (md, -x, -y)
            if best is None or k > best[0]:
                best = (k, (x, y))
        return best[1] if best else None

    def near(x, y, lo=48, hi=160):
        best = None
        for (cx, cy) in cands:
            d = math.hypot(cx - x, cy - y)
            if lo <= d <= hi and free(cx, cy, 48):
                k = (abs(d - 80), cx, cy)
                if best is None or k < best[0]:
                    best = (k, (cx, cy))
        return best[1] if best else None

    # the big gun first, on the most central spot
    if area >= 1.5e6:
        big = UNMAKER if mapnum % 2 else BFG
        best = None
        for (x, y) in cands:
            if not free(x, y, 128):
                continue
            k = (sum(math.hypot(x - a, y - b) for a, b in dmstarts), x, y)
            if best is None or k < best[0]:
                best = (k, (x, y))
        if best:
            x, y = best[1]
            put(x, y, big, MTF_DMWEAPON, "central spot")
            a = near(x, y)
            if a:
                put(a[0], a[1], AMMO[big], MTF_DMWEAPON, "ammo for %s" % NAMES[big])
    nweap = max(3, min(8, int(round(area / 4e5))))
    refs = lambda: [(t.x, t.y) for t in m.things if t.type in WEAPONS or t.type == 11]
    for i in range(nweap):
        tp = MIX[(i + mapnum) % len(MIX)] if i else SSG
        if tp in (LAUNCHER, PLASMA) and area < 6e5 and i >= 2:
            tp = SHOTGUN if tp == LAUNCHER else CHAINGUN
        spot = farthest(cands, refs())
        if spot is None:
            break
        put(spot[0], spot[1], tp, MTF_DMWEAPON, "spread")
        if tp in HEAVY or i % 2 == 0:
            a = near(*spot)
            if a:
                put(a[0], a[1], AMMO[tp], MTF_DMWEAPON, "ammo for %s" % NAMES[tp])
    npow = 2 if area >= 1e6 else 1
    for j in range(npow):
        tp = POWERUPS[(mapnum + 2 * j) % len(POWERUPS)]
        spot = farthest(cands, [(x, y) for _t, x, y in added] + dmstarts)
        if spot is None:
            break
        put(spot[0], spot[1], tp, MTF_DMPOWERUP, "powerup")
    return rep


def describe(rep):
    return ", ".join("%s (%d,%d)" % (a["name"], a["x"], a["y"]) for a in rep["added"])
