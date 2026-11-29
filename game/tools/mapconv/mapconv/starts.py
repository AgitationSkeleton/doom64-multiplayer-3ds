"""Automatic multiplayer start placement for Doom 64 (N64) maps.

Adds coop starts (types 2, 3, 4) next to player 1 and deathmatch starts (type 11) spread
over the map, following patterns measured on the Doom 1/2 IWADs (data/start_stats.json,
tools/measure_starts.py):
  * coop starts sit a median 91 units from P1 (quartiles 64/91/122), 82% face the same way
    as P1, and only ~21% form a straight row -> we use a tight cluster around P1
  * DM maps have 4-11 starts (quartiles 5/6/7), ~0.8 per million square units of sector
    area; nearest-neighbour spacing quartiles 555/846/1226 units; wall clearance
    quartiles 48/72/128; nearest weapon quartiles 316/672/1041
A spot is valid when it is inside a sector (BSP + leaf polygon), not damaging / secret /
liquid, has >= 56 units floor-to-ceiling, is 16+ units clear of walls, ledges and solid
things, and is reachable from P1 (sector graph through passable lines, doors, lifts and
teleporters; locked doors only if nothing else works).  Placement is deterministic.
Deathmatch starts must also lie in the map's main arena: the largest strongly connected area
of the Doom 64 player's reachability graph (reach.py: step 24, height 64, drops one-way, doors,
lifts, teleports), so a player can leave the spot and come back.  When the conservative graph
(remotely triggered doors and bars closed, as with "DM Trigger Fixes" off) still has a large
main area, starts are kept inside that one.  Nothing within 256 units of an exit line.
Per-map hand fixes: data/start_overrides.json.
"""
import json
import math
import os

from . import n64map as N
from .geom import point_in_subsector, leaf_polygon, polygon_centroid, polygon_area, dist_point_segment
from .specials import SOLID_THINGS

DATA_DIR = os.path.join(os.path.dirname(os.path.dirname(os.path.abspath(__file__))), "data")
RADIUS = 16
PLAYER_HEIGHT = 56
MAXSTEP = 24
WEAPONS = {2001, 82, 2002, 2003, 2004, 2005, 2006, 84}
DAMAGE = N.MS_DAMAGEX5 | N.MS_DAMAGEX10 | N.MS_DAMAGEX20
DOOR_ACTIONS = {1, 2, 4, 16, 31, 108, 109, 117, 118}
MOVER_ACTIONS = {5, 10, 19, 22, 36, 37, 38, 53, 56, 58, 59, 66, 67, 119, 121, 122, 123, 8, 100, 30, 212, 228, 229,
                 236, 237, 238, 239, 244, 247}
STATS = {"dm_per_msq": 0.81, "coop_dist": 91, "dm_spacing": 846, "wall_clear": 72, "weapon_near": 672}


def _load_stats():
    p = os.path.join(DATA_DIR, "start_stats.json")
    if os.path.exists(p):
        s = json.load(open(p))
        STATS.update({"dm_per_msq": s.get("dm_per_million_units2_median", 0.81),
                      "coop_dist": s.get("coop_distance_median", 91),
                      "dm_spacing": s.get("dm_min_spacing_quartiles", [0, 846])[1],
                      "wall_clear": s.get("dm_wall_distance_quartiles", [0, 72])[1],
                      "weapon_near": s.get("dm_nearest_weapon_quartiles", [0, 672])[1]})


class MapInfo:
    def __init__(self, m):
        self.m = m
        self.xs = [x / 65536.0 for x in m.vx]
        self.ys = [y / 65536.0 for y in m.vy]
        G = 128.0
        self.G = G
        self.grid = {}
        for li, l in enumerate(m.lines):
            x1, y1, x2, y2 = self.xs[l.v1], self.ys[l.v1], self.xs[l.v2], self.ys[l.v2]
            for gx in range(int(math.floor(min(x1, x2) / G)), int(math.floor(max(x1, x2) / G)) + 1):
                for gy in range(int(math.floor(min(y1, y2) / G)), int(math.floor(max(y1, y2) / G)) + 1):
                    self.grid.setdefault((gx, gy), []).append(li)
        self.secof = []
        for i, (n, f) in enumerate(m.ssectors):
            s = m.segs[f]
            l = m.lines[s.line]
            self.secof.append(m.sides[l.side0 if s.side == 0 else l.side1].sector)
        self.polys = [leaf_polygon(m, i) for i in range(len(m.leafs))]
        tagged = {}
        for i, s in enumerate(m.sectors):
            tagged.setdefault(s.tag, []).append(i)
        self.dynamic = set()          # doors / lifts / movers: treat as passable
        self.locked = set()
        acts = []          # (action, tag, line or None, keyed)
        for l in m.lines:
            keyed = l.special & (N.MLU_RED | N.MLU_BLUE | N.MLU_YELLOW)
            sp = l.special & 0x1FF
            if sp >= 256:       # Doom 64 macro: every special it runs counts
                if sp - 256 < len(m.macros):
                    for (_id, tag, spc) in m.macros[sp - 256][:-1]:
                        acts.append((spc & 0xFF, tag, None, keyed))
                continue
            acts.append((sp & 0xFF, l.tag, l, keyed))
        for act, tag, l, keyed in acts:
            targets = []
            if act in DOOR_ACTIONS and tag == 0 and l is not None and l.side1 >= 0:
                targets = [m.sides[l.side1].sector]
            elif act in DOOR_ACTIONS | MOVER_ACTIONS and tag:
                targets = tagged.get(tag, [])
            for t in targets:
                self.dynamic.add(t)
                if keyed:
                    self.locked.add(t)

    def lines_near(self, x, y, r):
        G = self.G
        seen = set()
        for gx in range(int(math.floor((x - r) / G)), int(math.floor((x + r) / G)) + 1):
            for gy in range(int(math.floor((y - r) / G)), int(math.floor((y + r) / G)) + 1):
                for li in self.grid.get((gx, gy), ()):
                    if li not in seen:
                        seen.add(li)
                        yield li

    def sector_at(self, x, y):
        ss = point_in_subsector(self.m, x, y)
        if ss is None:
            return None, None
        poly = self.polys[ss]
        if len(poly) < 3 or not _inside(poly, x, y):
            return None, None
        return self.secof[ss], ss

    def wall_clearance(self, x, y, cap=256):
        best = cap
        for li in self.lines_near(x, y, cap):
            l = self.m.lines[li]
            if l.side1 >= 0 and not (l.flags & N.ML_BLOCKING):
                continue
            d = dist_point_segment(x, y, self.xs[l.v1], self.ys[l.v1], self.xs[l.v2], self.ys[l.v2])
            best = min(best, d)
        return best

    def spot_ok(self, x, y, things, avoid=()):
        m = self.m
        sec, ss = self.sector_at(x, y)
        if sec is None:
            return False, "outside"
        s = m.sectors[sec]
        if s.flags & (DAMAGE | N.MS_SECRET):
            return False, "hazard/secret"
        if s.ceilh - s.floorh < PLAYER_HEIGHT:
            return False, "low ceiling"
        if sec in self.dynamic:
            return False, "door/lift sector"
        for li in self.lines_near(x, y, RADIUS + 2):
            l = m.lines[li]
            d = dist_point_segment(x, y, self.xs[l.v1], self.ys[l.v1], self.xs[l.v2], self.ys[l.v2])
            if d > RADIUS + 1:
                continue
            if l.side1 < 0 or l.flags & N.ML_BLOCKING:
                return False, "wall"
            a = m.sectors[m.sides[l.side0].sector]
            b = m.sectors[m.sides[l.side1].sector]
            if abs(a.floorh - b.floorh) > MAXSTEP or min(a.ceilh, b.ceilh) - max(a.floorh, b.floorh) < PLAYER_HEIGHT:
                return False, "ledge"
        for t in things:
            r = SOLID_THINGS.get(t.type)
            if r is not None and math.hypot(t.x - x, t.y - y) < r + RADIUS + 1:
                return False, "solid thing"
            if t.type in (1, 2, 3, 4, 11, 14) and math.hypot(t.x - x, t.y - y) < 2 * RADIUS + 8:
                return False, "start/teleport spot"
        for ax, ay in avoid:
            if math.hypot(ax - x, ay - y) < 2 * RADIUS + 8:
                return False, "too close"
        return True, sec

    def reachable(self, start_sec, allow_locked):
        m = self.m
        adj = {}
        for l in m.lines:
            if l.side0 < 0 or l.side1 < 0:
                continue
            a = m.sides[l.side0].sector
            b = m.sides[l.side1].sector
            if a == b:
                continue
            for u, v in ((a, b), (b, a)):
                su, sv = m.sectors[u], m.sectors[v]
                if (v in self.locked or u in self.locked) and not allow_locked:
                    continue
                dyn = u in self.dynamic or v in self.dynamic
                if not dyn:
                    if min(su.ceilh, sv.ceilh) - max(su.floorh, sv.floorh) < PLAYER_HEIGHT:
                        continue
                    if sv.floorh - su.floorh > MAXSTEP:
                        continue
                adj.setdefault(u, set()).add(v)
        # teleporters
        tid_sec = {}
        for t in m.things:
            if t.type == 14 and t.tid:
                sec, _ = self.sector_at(t.x, t.y)
                if sec is not None:
                    tid_sec.setdefault(t.tid, []).append(sec)
        for l in m.lines:
            if (l.special & 0xFF) == 39 and l.tag in tid_sec:
                for side in (l.side0, l.side1):
                    if side >= 0:
                        for d in tid_sec[l.tag]:
                            adj.setdefault(m.sides[side].sector, set()).add(d)
        seen = {start_sec}
        stack = [start_sec]
        while stack:
            u = stack.pop()
            for v in adj.get(u, ()):
                if v not in seen:
                    seen.add(v)
                    stack.append(v)
        return seen

    def open_angle(self, x, y):
        best = (-1, 0)
        for k in range(8):
            a = k * 45
            dx, dy = math.cos(math.radians(a)), math.sin(math.radians(a))
            d = self.ray(x, y, dx, dy)
            if d > best[0] + 1:
                best = (d, a)
        return best[1]

    def ray(self, x, y, dx, dy, maxd=2048):
        best = maxd
        for li in self.lines_near(x + dx * maxd / 2, y + dy * maxd / 2, maxd / 2 + 1):
            l = self.m.lines[li]
            if l.side1 >= 0 and not (l.flags & N.ML_BLOCKING):
                a = self.m.sectors[self.m.sides[l.side0].sector]
                b = self.m.sectors[self.m.sides[l.side1].sector]
                if min(a.ceilh, b.ceilh) - max(a.floorh, b.floorh) >= PLAYER_HEIGHT:
                    continue
            x1, y1, x2, y2 = self.xs[l.v1], self.ys[l.v1], self.xs[l.v2], self.ys[l.v2]
            ex, ey = x2 - x1, y2 - y1
            den = dx * ey - dy * ex
            if abs(den) < 1e-9:
                continue
            t = ((x1 - x) * ey - (y1 - y) * ex) / den
            u = ((x1 - x) * dy - (y1 - y) * dx) / den
            if t > 0 and 0 <= u <= 1:
                best = min(best, t)
        return best


def _inside(poly, x, y):
    n = len(poly)
    for i in range(n):
        x1, y1 = poly[i]
        x2, y2 = poly[(i + 1) % n]
        if (x2 - x1) * (y - y1) - (y2 - y1) * (x - x1) > 0.5:
            return False
    return True


def _overrides(mapname):
    p = os.path.join(DATA_DIR, "start_overrides.json")
    if not os.path.exists(p):
        return {}
    return json.load(open(p)).get(mapname, {})


def place_starts(m, d64=None, mapname=None, coop=True, dm=True, dm_min=4, dm_max=10, overrides=None):
    """Add missing multiplayer starts to N64Map m in place.  Returns a report dict."""
    _load_stats()
    ov = overrides if overrides is not None else (_overrides(mapname) if mapname else {})
    info = MapInfo(m)
    existing = {k: [t for t in m.things if t.type == k] for k in (1, 2, 3, 4, 11)}
    rep = {"added": [], "existing": {str(k): len(v) for k, v in existing.items()}, "notes": []}
    for a in ov.get("add", []):
        t = N.Thing(int(a["x"]), int(a["y"]), 0, int(a.get("angle", 0)), int(a["type"]), 7, 0)
        m.things.append(t)
        existing.setdefault(t.type, []).append(t)
        rep["added"].append({"type": t.type, "x": t.x, "y": t.y, "angle": t.angle, "how": "override"})
    if ov.get("skip_auto"):
        return rep
    if not existing[1]:
        # deathmatch-only map: create player 1 at the deathmatch start nearest the map centre
        dms = existing[11]
        if not dms:
            rep["notes"].append("no player 1 or deathmatch start; nothing placed")
            return rep
        cx = sum(t.x for t in dms) / len(dms)
        cy = sum(t.y for t in dms) / len(dms)
        best = None
        for t in sorted(dms, key=lambda t: (math.hypot(t.x - cx, t.y - cy), t.x, t.y)):
            if info.sector_at(t.x, t.y)[0] is not None:
                best = t
                break
        if best is None:
            rep["notes"].append("no usable deathmatch start for player 1")
            return rep
        p1 = N.Thing(best.x, best.y, 0, best.angle, 1, 7, 0)
        m.things.append(p1)
        existing[1] = [p1]
        rep["added"].append({"type": 1, "x": p1.x, "y": p1.y, "angle": p1.angle,
                             "how": "player 1 created on a central deathmatch start"})
    p1 = existing[1][0]
    p1sec, _ = info.sector_at(p1.x, p1.y)
    if p1sec is None:
        rep["notes"].append("player 1 start outside map")
        return rep
    reach = info.reachable(p1sec, False)
    reach_locked = info.reachable(p1sec, True)
    if len(reach_locked) < max(3, len(m.sectors) // 5):
        # progression through scripted/teleport/height tricks we do not model: don't trust it
        rep["notes"].append("P1 connectivity graph covers only %d/%d sectors; reachability check relaxed"
                            % (len(reach_locked), len(m.sectors)))
        reach = reach_locked = set(range(len(m.sectors)))

    # ---------------- coop
    if coop:
        need = [k for k in (2, 3, 4) if not existing[k]]
        if need:
            a = math.radians(p1.angle)
            fx, fy = math.cos(a), math.sin(a)
            rx, ry = math.sin(a), -math.cos(a)
            cands = []
            for d in (64, 96, 48, 128, 160, 192, 256):
                for (cf, cr) in ((-1, 0), (0, 1), (0, -1), (-1, 1), (-1, -1), (1, 1), (1, -1), (1, 0),
                                 (-2, 0), (0, 2), (0, -2)):
                    cands.append((p1.x + (fx * cf + rx * cr) * d, p1.y + (fy * cf + ry * cr) * d))
            # fallback: any spot on a 32-unit grid within 384 units, nearest first
            grid = [(p1.x + gx, p1.y + gy) for gx in range(-384, 385, 32) for gy in range(-384, 385, 32)]
            grid.sort(key=lambda q: (math.hypot(q[0] - p1.x, q[1] - p1.y), q[0], q[1]))
            cands += grid
            placed = [(p1.x, p1.y)] + [(t.x, t.y) for k in (2, 3, 4) for t in existing[k]]
            for k in need:
                for (x, y) in cands:
                    x, y = int(round(x)), int(round(y))
                    ok, sec = info.spot_ok(x, y, m.things, placed)
                    if ok and sec in reach:
                        t = N.Thing(x, y, 0, p1.angle, k, 7, 0)
                        m.things.append(t)
                        placed.append((x, y))
                        rep["added"].append({"type": k, "x": x, "y": y, "angle": p1.angle, "how": "coop cluster"})
                        break
                else:
                    rep["notes"].append("no valid spot for coop start %d near P1" % k)

    # ---------------- deathmatch
    if dm:
        from .reach import Reach, _line_actions
        R = Reach(m)
        RS = Reach(m, strict=True)
        main = R.main_cells()
        smain = RS.main_cells()
        smain = smain & main
        rep["main_area_cells"] = len(main)
        rep["strict_main_cells"] = len(smain)
        exits = []
        for act, tag, li in _line_actions(m):
            if act in (52, 124):
                l = m.lines[li]
                exits.append((info.xs[l.v1], info.ys[l.v1], info.xs[l.v2], info.ys[l.v2]))

        def arena_ok(x, y):
            k = R.cell_of(x, y)
            if k is None or k not in main:
                return False
            return all(dist_point_segment(x, y, *e) >= 256 for e in exits)

        def strict_ok(x, y):
            ks = RS.cell_of(x, y)
            return ks is not None and ks in smain
        have = existing[11]
        for t in have:
            if not arena_ok(t.x, t.y):
                rep["notes"].append("existing deathmatch start (%d,%d) is outside the main area" % (t.x, t.y))
        area = 0.0
        for i, p in enumerate(info.polys):
            if len(p) >= 3 and info.secof[i] in reach_locked:
                area += abs(polygon_area(p))
        target = max(dm_min, min(dm_max, int(round(area / 1e6 * STATS["dm_per_msq"]))))
        target = ov.get("dm_count", target)
        rep["dm_target"] = target
        rep["reachable_area"] = int(area)
        if len(have) < target:
            weapons = [t for t in m.things if t.type in WEAPONS]
            cands = []
            for i, p in enumerate(info.polys):
                if len(p) < 3:
                    continue
                sec = info.secof[i]
                ar = abs(polygon_area(p))
                if ar < 48 * 48:
                    continue
                pts = [polygon_centroid(p)]
                # extra samples for big leaves
                if ar > 256 * 256:
                    cx, cy = pts[0]
                    for (vx, vy) in p[::max(1, len(p) // 4)]:
                        pts.append(((cx * 2 + vx) / 3, (cy * 2 + vy) / 3))
                for (x, y) in pts:
                    x, y = int(round(x)), int(round(y))
                    ok, _s = info.spot_ok(x, y, m.things)
                    if not ok or not arena_ok(x, y):
                        continue
                    wc = info.wall_clearance(x, y)
                    if wc < RADIUS + 16:
                        continue
                    wd = min((math.hypot(x - t.x, y - t.y) for t in weapons), default=9999)
                    locked = sec not in reach
                    cands.append((x, y, sec, wc, wd, locked, strict_ok(x, y)))
            cands.sort(key=lambda c: (c[0], c[1]))
            chosen = [(t.x, t.y) for t in have] + [(p1.x, p1.y)]
            added = 0
            for spacing in (max(384, STATS["dm_spacing"] * 0.6), 256, 160, 96):
                while len(have) + added < target:
                    best = None
                    for (x, y, s, wc, wd, locked, strict) in cands:
                        md = min(math.hypot(x - a, y - b) for a, b in chosen)
                        if md < spacing:
                            continue
                        score = min(md, 1500) + 0.6 * min(wc, 160)
                        if 150 <= wd <= STATS["weapon_near"] * 1.5:
                            score += 120
                        if locked:
                            score -= 600
                        if not strict:
                            score -= 800     # depends on a remotely triggered door / bar being open
                        if m.sectors[s].flags & N.MS_LIQUIDFLOOR:
                            score -= 300
                        if best is None or score > best[0]:
                            best = (score, x, y)
                    if best is None:
                        break
                    _, x, y = best
                    ang = info.open_angle(x, y)
                    t = N.Thing(x, y, 0, ang, 11, 7, 0)
                    m.things.append(t)
                    chosen.append((x, y))
                    added += 1
                    rep["added"].append({"type": 11, "x": x, "y": y, "angle": ang,
                                         "how": "dm spread (min spacing %d)" % spacing})
                if len(have) + added >= target:
                    break
            if len(have) + added < target:
                rep["notes"].append("only %d of %d deathmatch starts could be placed" % (len(have) + added, target))
    return rep
