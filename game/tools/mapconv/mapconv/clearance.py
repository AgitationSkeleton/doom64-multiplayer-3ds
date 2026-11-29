"""Clearance check: places a PC Doom player can reach that the bigger Doom 64 player cannot.

The Doom 64 player is radius 19, height 64 (doominfo.c MT_PLAYER); the PC player is radius 16,
height 56.  So a converted map can have walkable openings 56-63 units tall, gaps 32-37 units
wide, and switches the PC player reaches that a Doom 64 player bumps into.  Doom 64 also checks
the height of a switch when it is used (P_CheckUseHeight, p_map.c): the point
"switch row offset + 32" (relative to the line's back floor, back ceiling or front floor,
depending on the switch flags) must lie between the player's z and z + 64.  PC Doom has no such
check, so a PC switch high on a tall lower wall can be unusable in Doom 64.  Use range is 70 in
Doom 64 (USERANGE, p_local.h) against 64 on PC.

Two parts:

* fix_vertical(m, macros) - converter fix (runs on the converted map before nodes matter):
  raises the ceiling of a low sector, or of the lower side of a low two-sided opening, so that
  every opening a PC player walks through (>= 56 tall, floor step <= 24, not ML_BLOCKING) is
  >= 64 tall.  Moving sectors (doors, lifts, crushers) are left alone: their heights change at run
  time.  A raise never exceeds 8 units, so the look barely changes.  Doors open to the lowest
  surrounding ceiling - 4, so for a walk-in door that would open to only 56-63 units, the
  surrounding (non-moving) ceilings that limit it are raised until it opens to 64.

* check(m) - report.  Flood-fills the map on an 8-unit grid with both hulls (the collision test
  is SpawnChecker's, i.e. the engine's PM_CheckPosition rules), and lists
    - "narrow"/"low" passages: a PC walk region that the Doom 64 hull splits into separate
      parts (each part at least MIN_PART cells), with the cells where the split happens;
    - usable lines (switches, use-doors) the PC player can use but the Doom 64 player cannot,
      because no spot the Doom 64 hull fits is within use range, or because P_CheckUseHeight
      fails from every such spot.
  Doors are taken open (ceiling = lowest surrounding ceiling - 4, as EV_DoDoor), so closed doors
  do not split regions.
"""
import math

from . import n64map as N
from .spawncheck import SpawnChecker, FRAC, _seg_cross

PC_RADIUS, PC_HEIGHT, PC_USERANGE = 16, 56, 64
D64_RADIUS, D64_HEIGHT, D64_USERANGE = 19, 64, 70
MAXSTEP = 24
GRID = 8
MIN_PART = 6            # cells (8x8 units) a region needs to count (switch reach)
BIG_PART = 48           # cells both sides of a cut need (3072 square units, a small room)
MAX_RAISE = 8           # fix_vertical never raises a ceiling by more than this

# Doom 64 manual (untagged) door specials: they move the line's back sector
MANUAL_DOORS = {1, 26, 27, 28, 31, 32, 33, 34, 117, 118}


def moving_sectors(m, macros=None):
    """Sectors a special or macro can move: tagged targets plus the back sectors of manual doors."""
    macros = m.macros if macros is None else macros
    tags = {l.tag for l in m.lines if (l.special & 0xFF) and l.tag}
    for mac in macros or ():
        tags.update(e[1] for e in mac if e[2] not in (202, 203, 204))
    out = {i for i, x in enumerate(m.sectors) if x.tag and x.tag in tags}
    for l in m.lines:
        if (l.special & 0xFF) in MANUAL_DOORS and l.side1 >= 0:
            out.add(m.sides[l.side1].sector)
    return out


DOOR_SPECIALS = {1, 2, 3, 4, 16, 26, 27, 28, 31, 32, 33, 34, 108, 109, 110, 117, 118}


def door_sectors(m, macros=None):
    """Sectors whose ceiling opens like a door (to the lowest surrounding ceiling - 4): back sectors
    of manual doors and the tagged targets of door specials, macros included."""
    macros = m.macros if macros is None else macros
    tags, out = set(), set()
    for l in m.lines:
        sp = l.special & 0x1FF
        if not sp:
            continue
        if sp >= 256:
            k = sp - 256
            if macros and k < len(macros):
                tags.update(e[1] for e in macros[k][:-1] if (e[2] & 0xFF) in DOOR_SPECIALS and e[1])
            continue
        if sp in MANUAL_DOORS and not l.tag:
            if l.side1 >= 0:
                out.add(m.sides[l.side1].sector)
        elif sp in DOOR_SPECIALS and l.tag:
            tags.add(l.tag)
    out.update(i for i, s in enumerate(m.sectors) if s.tag and s.tag in tags)
    return out


def _neighbours(m):
    nb = {}
    for i, l in enumerate(m.lines):
        if l.side0 >= 0 and l.side1 >= 0:
            a, b = m.sides[l.side0].sector, m.sides[l.side1].sector
            if a != b:
                nb.setdefault(a, []).append((i, b))
                nb.setdefault(b, []).append((i, a))
    return nb


# ------------------------------------------------------------------ converter fix
def fix_vertical(m, macros=None, sky_base=None):
    """Raise low ceilings so that openings a PC player walks through fit the Doom 64 player.
    Returns a list of (sector, old_ceiling, new_ceiling, why)."""
    moving = moving_sectors(m, macros)
    nb = _neighbours(m)
    done = []
    doors = door_sectors(m, macros)

    def walkable(s):
        return s.ceilh - s.floorh >= PC_HEIGHT

    for _ in range(4):                      # a raise can expose the next opening; a few passes
        changed = False
        # 1. sectors a PC player fits in but a Doom 64 player does not
        for si, s in enumerate(m.sectors):
            h = s.ceilh - s.floorh
            if si in moving or not (PC_HEIGHT <= h < D64_HEIGHT):
                continue
            entered = False
            for li, o in nb.get(si, ()):
                if m.lines[li].flags & N.ML_BLOCKING:
                    continue
                t = m.sectors[o]
                if walkable(t) and abs(t.floorh - s.floorh) <= MAXSTEP and \
                        min(t.ceilh, s.ceilh) - max(t.floorh, s.floorh) >= PC_HEIGHT:
                    entered = True
                    break
            if entered and D64_HEIGHT - h <= MAX_RAISE:
                delta = s.floorh + D64_HEIGHT - s.ceilh
                done.append((si, s.ceilh, s.floorh + D64_HEIGHT, "sector %d units tall" % h))
                # a block hanging inside one other sector (an exit sign, a beam): that sector's ceiling goes up by
                # the same amount, so the wall strip between them (the sign) keeps its height
                around = {o for _, o in nb.get(si, ())}
                one_sided = any(l.side1 < 0 and m.sides[l.side0].sector == si for l in m.lines)
                if len(around) == 1 and not one_sided:
                    t_i = next(iter(around))
                    t = m.sectors[t_i]
                    if t_i not in moving and t.ceilh > s.ceilh:
                        done.append((t_i, t.ceilh, t.ceilh + delta,
                                     "around hanging sector %d, keeping its wall strip" % si))
                        t.ceilh += delta
                s.ceilh = s.floorh + D64_HEIGHT
                changed = True
        # 2. two-sided openings between sectors that are each tall enough
        for li, l in enumerate(m.lines):
            if l.side0 < 0 or l.side1 < 0 or l.flags & N.ML_BLOCKING:
                continue
            ia, ib = m.sides[l.side0].sector, m.sides[l.side1].sector
            a, b = m.sectors[ia], m.sectors[ib]
            if abs(a.floorh - b.floorh) > MAXSTEP:
                continue
            op = min(a.ceilh, b.ceilh) - max(a.floorh, b.floorh)
            if not (PC_HEIGHT <= op < D64_HEIGHT):
                continue
            if a.ceilh - a.floorh < D64_HEIGHT or b.ceilh - b.floorh < D64_HEIGHT:
                continue                      # handled (or refused) by the sector rule
            lo_i, lo = (ia, a) if a.ceilh <= b.ceilh else (ib, b)
            need = D64_HEIGHT - op
            if lo_i in moving or need > MAX_RAISE:
                continue
            done.append((lo_i, lo.ceilh, lo.ceilh + need, "opening %d units tall at line %d" % (op, li)))
            lo.ceilh += need
            changed = True
        # 3. doors: they open to the lowest surrounding ceiling - 4 (EV_DoDoor), so a door between
        #    sectors 60-67 units above its floor opens to 56-63 (the PC player passes, the Doom 64
        #    player does not).  Raise those surrounding ceilings so the door opens to 64.
        for di in doors:
            d = m.sectors[di]
            ns = {o for _, o in nb.get(di, ())}
            if not ns:
                continue
            top = max(d.ceilh, min(m.sectors[o].ceilh for o in ns) - 4)
            op = top - d.floorh
            if not (PC_HEIGHT <= op < D64_HEIGHT):
                continue
            if not any(abs(m.sectors[o].floorh - d.floorh) <= MAXSTEP for o in ns):
                continue                      # a door you cannot walk into (a raised niche, a window)
            want = d.floorh + D64_HEIGHT + 4
            low = [o for o in ns if m.sectors[o].ceilh < want]
            if any(o in moving or want - m.sectors[o].ceilh > MAX_RAISE for o in low):
                continue
            for o in low:
                t = m.sectors[o]
                done.append((o, t.ceilh, want, "door sector %d opened only %d units tall" % (di, op)))
                t.ceilh = want
            changed = True
        if not changed:
            break
    return done


def fix_props(m):
    """Solid decorations (lamps, pillars, trees) that leave a gap a PC player walks through
    (32-37 units to a wall or ledge) but the Doom 64 player cannot (needs 38): moved straight
    away from that wall until the gap is 39, if the new spot stays in the same sector and does
    not narrow a gap on another side below 39.  Returns [(type, (x, y), (nx, ny), gap)]."""
    from .spawncheck import SOLID_PROPS
    from .geom import dist_point_segment
    need = 2 * D64_RADIUS + 1
    segs = []
    for l in m.lines:
        X1, Y1, X2, Y2 = m.vx[l.v1] / FRAC, m.vy[l.v1] / FRAC, m.vx[l.v2] / FRAC, m.vy[l.v2] / FRAC
        if l.side1 >= 0 and not (l.flags & N.ML_BLOCKING):
            a, b = m.sectors[m.sides[l.side0].sector], m.sectors[m.sides[l.side1].sector]
            if abs(a.floorh - b.floorh) <= MAXSTEP and min(a.ceilh, b.ceilh) - max(a.floorh, b.floorh) >= D64_HEIGHT:
                continue                  # passable: not an obstacle
        segs.append((X1, Y1, X2, Y2))
    from .geom import point_in_sector_finder
    sec_at = point_in_sector_finder(m)

    def gaps(x, y, r):
        out = []
        for sg in segs:
            if abs((sg[0] + sg[2]) / 2 - x) > 400 and abs((sg[1] + sg[3]) / 2 - y) > 400:
                if min(abs(sg[0] - x), abs(sg[2] - x)) > 200 and min(abs(sg[1] - y), abs(sg[3] - y)) > 200:
                    continue
            d = dist_point_segment(x, y, *sg) - r
            if d < need + 8:
                out.append((d, sg))
        return out
    moved = []
    for t in m.things:
        r = SOLID_PROPS.get(t.type)
        if r is None or not (t.options & 7):
            continue
        g = gaps(t.x, t.y, r)
        narrow = [(d, sg) for d, sg in g if 2 * PC_RADIUS <= d < 2 * D64_RADIUS]
        if not narrow:
            continue
        d, sg = min(narrow)
        X1, Y1, X2, Y2 = sg
        L = math.hypot(X2 - X1, Y2 - Y1) or 1.0
        # nearest point on the segment, then push away from it
        u = max(0.0, min(1.0, ((t.x - X1) * (X2 - X1) + (t.y - Y1) * (Y2 - Y1)) / (L * L)))
        qx, qy = X1 + u * (X2 - X1), Y1 + u * (Y2 - Y1)
        vx, vy = t.x - qx, t.y - qy
        vl = math.hypot(vx, vy) or 1.0
        shift = need - d + 0.5
        nx, ny = int(round(t.x + vx / vl * shift)), int(round(t.y + vy / vl * shift))
        if sec_at(nx, ny) != sec_at(t.x, t.y):
            continue
        before = {id(s_): dd for dd, s_ in g}
        ok = True
        for dd, s_ in gaps(nx, ny, r):
            if dd < need and dd < before.get(id(s_), 1e9) and s_ is not sg:
                ok = False
                break
        if ok:
            moved.append((t.type, (t.x, t.y), (nx, ny), int(d)))
            t.x, t.y = nx, ny
    return moved


# ------------------------------------------------------------------ report
class _Hull:
    def __init__(self, radius, height, userange):
        self.radius, self.height, self.userange = radius, height, userange


PC = _Hull(PC_RADIUS, PC_HEIGHT, PC_USERANGE)
D64 = _Hull(D64_RADIUS, D64_HEIGHT, D64_USERANGE)


class ClearanceChecker(SpawnChecker):
    def __init__(self, m, macros=None):
        super().__init__(m)
        self.moving = moving_sectors(m, macros)
        # doors open: ceiling to the lowest surrounding ceiling - 4 (EV_DoDoor / P_FindLowestCeilingSurrounding)
        nb = _neighbours(m)
        self.ceil = [s.ceilh for s in m.sectors]
        self.floor = [s.floorh for s in m.sectors]
        self.fhi = list(self.floor)          # highest floor a mover can bring a sector to (reach.py)
        for si in self.moving:
            ns = [m.sectors[o].ceilh for _, o in nb.get(si, ())]
            if ns:
                self.ceil[si] = max(self.ceil[si], min(ns) - 4)

    def box(self, x, y, hull):
        """(floorz, ceilingz, highest floorz) under a box of the hull at (x, y), or None when a wall,
        blocking line, closed sector or solid prop is crossed (PM_CheckPosition rules, doors open;
        floorz is the lowest a lift can take it to, highest floorz the highest)."""
        sec, inside = self.sector_at(x, y)
        if sec is None or not inside:
            return None
        fx, fy, R = int(round(x * FRAC)), int(round(y * FRAC)), hull.radius * FRAC
        bl, br, bb, bt = fx - R, fx + R, fy - R, fy + R
        tmfloor, tmceil, tmhi = self.floor[sec], self.ceil[sec], self.fhi[sec]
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
                    if o.back is None or o.blocking:
                        return None
                    fa, ca, fb, cb = self.floor[o.front], self.ceil[o.front], self.floor[o.back], self.ceil[o.back]
                    if ca <= fa or cb <= fb:
                        return None
                    tmceil = min(tmceil, ca, cb)
                    tmfloor = max(tmfloor, fa, fb)
                    tmhi = max(tmhi, self.fhi[o.front], self.fhi[o.back])
        from .spawncheck import SOLID_PROPS
        for t in self.props:
            bd = (SOLID_PROPS[t.type] + hull.radius) * FRAC
            ax, ay = abs(t.x * FRAC - fx), abs(t.y * FRAC - fy)
            if max(ax, ay) + (min(ax, ay) >> 1) < bd:
                return None
        return tmfloor, tmceil, tmhi

    def fill(self, hull):
        """{cell: (floorz, ceilz)} for grid cells where the hull fits, and the walk regions
        (union of 8-neighbour cells whose step is <= 24 and whose shared opening fits)."""
        m = self.m
        xs = [v / FRAC for v in m.vx]
        ys = [v / FRAC for v in m.vy]
        x0, x1 = int(min(xs)) // GRID, int(max(xs)) // GRID + 1
        y0, y1 = int(min(ys)) // GRID, int(max(ys)) // GRID + 1
        fit = {}
        for cx in range(x0, x1 + 1):
            for cy in range(y0, y1 + 1):
                r = self.box(cx * GRID + GRID / 2, cy * GRID + GRID / 2, hull)
                if r is not None and r[1] - r[0] >= hull.height:
                    fit[(cx, cy)] = r
        parent = {c: c for c in fit}

        def find(c):
            while parent[c] != c:
                parent[c] = parent[parent[c]]
                c = parent[c]
            return c
        for (cx, cy), (fa, ca, _ha) in fit.items():
            for d in ((1, 0), (0, 1), (1, 1), (1, -1)):
                n = (cx + d[0], cy + d[1])
                r = fit.get(n)
                if r is None:
                    continue
                fb, cb = r[0], r[1]
                if abs(fa - fb) <= MAXSTEP and min(ca, cb) - max(fa, fb) >= hull.height:
                    ra, rb = find((cx, cy)), find(n)
                    if ra != rb:
                        parent[ra] = rb
        region = {c: find(c) for c in fit}
        return fit, region

    def joined_fine(self, cells, dreg, parts, fine=2, pad=40):
        """Exact second look at a cut: flood the window around the cut cells on a 2-unit grid
        with the Doom 64 hull, starting from the coarse cells of every big part inside the window.
        True when two different parts meet (the 8-unit grid just missed a narrow fit)."""
        x0 = min(c[0] for c in cells) * GRID - pad
        x1 = (max(c[0] for c in cells) + 1) * GRID + pad
        y0 = min(c[1] for c in cells) * GRID - pad
        y1 = (max(c[1] for c in cells) + 1) * GRID + pad
        label = {}
        todo = []
        for gx in range(int(x0) // GRID, int(x1) // GRID + 1):
            for gy in range(int(y0) // GRID, int(y1) // GRID + 1):
                d = dreg.get((gx, gy))
                if d in parts:
                    k = (int((gx * GRID + GRID / 2 - x0) // fine), int((gy * GRID + GRID / 2 - y0) // fine))
                    if k not in label:
                        label[k] = d
                        todo.append(k)
        if len({v for v in label.values()}) < 2:
            return False
        nx, ny = int((x1 - x0) // fine) + 1, int((y1 - y0) // fine) + 1
        box = {}

        def at(k):
            if k not in box:
                r = self.box(x0 + k[0] * fine, y0 + k[1] * fine, D64)
                box[k] = r if r is not None and r[1] - r[0] >= D64_HEIGHT else None
            return box[k]
        while todo:
            k = todo.pop()
            ra = at(k)
            if ra is None:
                continue
            for d in ((1, 0), (-1, 0), (0, 1), (0, -1)):
                n = (k[0] + d[0], k[1] + d[1])
                if not (0 <= n[0] < nx and 0 <= n[1] < ny):
                    continue
                rb = at(n)
                if rb is None or abs(ra[0] - rb[0]) > MAXSTEP or min(ra[1], rb[1]) - max(ra[0], rb[0]) < D64_HEIGHT:
                    continue
                if n in label:
                    if label[n] != label[k]:
                        return True
                    continue
                label[n] = label[k]
                todo.append(n)
        return False

    # ---- usable lines
    def usable(self, li, hull, fit, region, sizes):
        """Can a hull standing on a fitting cell (in a region of >= MIN_PART cells) use line li?
        Returns (True, None) or (False, reason)."""
        m = self.m
        l = m.lines[li]
        X1, Y1, X2, Y2 = m.vx[l.v1] / FRAC, m.vy[l.v1] / FRAC, m.vx[l.v2] / FRAC, m.vy[l.v2] / FRAC
        dx, dy = X2 - X1, Y2 - Y1
        L2 = dx * dx + dy * dy or 1.0
        R = hull.userange
        reach = height = False
        for cx in range(int(min(X1, X2) - R) // GRID - 1, int(max(X1, X2) + R) // GRID + 2):
            for cy in range(int(min(Y1, Y2) - R) // GRID - 1, int(max(Y1, Y2) + R) // GRID + 2):
                f = fit.get((cx, cy))
                if f is None or sizes.get(region[(cx, cy)], 0) < MIN_PART:
                    continue
                px, py = cx * GRID + GRID / 2, cy * GRID + GRID / 2
                if dx * (py - Y1) - dy * (px - X1) > 0:
                    continue            # behind the line (P_PointOnLineSide != 0)
                t = max(0.0, min(1.0, ((px - X1) * dx + (py - Y1) * dy) / L2))
                qx, qy = X1 + t * dx, Y1 + t * dy
                if math.hypot(qx - px, qy - py) > R - 1:
                    continue
                if not self._trace_clear(px, py, qx, qy, li):
                    continue
                reach = True
                if hull is PC or any(self.use_height_ok(l, z) for z in range(f[0], f[2] + 1, 8))                         or self.use_height_ok(l, f[2]):
                    return True, None
                height = True
        if not reach:
            return False, "no spot within use range"
        return False, "switch out of reach in height (P_CheckUseHeight)"

    def _trace_clear(self, x0, y0, x1, y1, li):
        X0, Y0, X1, Y1 = x0 * FRAC, y0 * FRAC, x1 * FRAC, y1 * FRAC
        G = self.G
        for gx in range(int(min(X0, X1)) // G, int(max(X0, X1)) // G + 1):
            for gy in range(int(min(Y0, Y1)) // G, int(max(Y0, Y1)) // G + 1):
                for o in self.grid.get((gx, gy), ()):
                    if o.idx == li or not _seg_cross(X0, Y0, X1, Y1, o):
                        continue
                    if o.back is None:
                        return False
                    if min(self.ceil[o.front], self.ceil[o.back]) <= max(self.floor[o.front], self.floor[o.back]):
                        return False
        return True

    def use_height_ok(self, l, z):
        return use_height_ok(self.m, l, z)


def use_height_ok(m, l, z):
    """P_CheckUseHeight (p_map.c) for a player standing at z."""
    flags = l.flags & (N.ML_CHECKFLOORHEIGHT | N.ML_SWITCHX08)
    roff = m.sides[l.side0].yoff
    if flags == N.ML_SWITCHX08:
        check = m.sectors[m.sides[l.side1].sector].ceilh + roff + 32
    elif flags == N.ML_CHECKFLOORHEIGHT:
        check = m.sectors[m.sides[l.side1].sector].floorh + roff - 32
    elif flags == (N.ML_CHECKFLOORHEIGHT | N.ML_SWITCHX08):
        check = m.sectors[m.sides[l.side0].sector].floorh + roff + 32
    else:
        return True
    return z <= check <= z + 64


def check(m, macros=None):
    """List of findings: dicts {kind, where: (x, y), detail}."""
    from .reach import Reach
    R = Reach(m, hull=D64)              # doors open, lifts span their range, teleports
    c = R.c
    pfit, preg = c.fill(PC)
    dfit, dreg = R.fit, R.region
    rep_cell = {}
    for cell, d in dreg.items():
        rep_cell.setdefault(d, cell)
    out = []
    psize, dsize = {}, {}
    for r in preg.values():
        psize[r] = psize.get(r, 0) + 1
    for r in dreg.values():
        dsize[r] = dsize.get(r, 0) + 1
    # PC regions split by the Doom 64 hull
    seen_pairs = set()
    parts = {}
    for cell, r in preg.items():
        d = dreg.get(cell)
        if d is not None and dsize[d] >= MIN_PART:
            parts.setdefault(r, set()).add(d)
    for r, ds in parts.items():
        if len(ds) < 2:
            continue
        # cells of r where the Doom 64 hull does not fit, next to two different big parts
        cut = []
        for cell, rr in preg.items():
            if rr != r:
                continue
            near = set()
            for ddx in range(-3, 4):
                for ddy in range(-3, 4):
                    d = dreg.get((cell[0] + ddx, cell[1] + ddy))
                    if d in ds:
                        near.add(d)
            if len(near) >= 2 and (cell not in dfit or dreg[cell] not in ds):
                cut.append(cell)
        if not cut:
            continue
        # cluster the cut cells
        cut = set(cut)
        while cut:
            seed = cut.pop()
            grp, todo = [seed], [seed]
            while todo:
                a = todo.pop()
                for ddx in (-1, 0, 1):
                    for ddy in (-1, 0, 1):
                        n = (a[0] + ddx, a[1] + ddy)
                        if n in cut:
                            cut.discard(n)
                            grp.append(n)
                            todo.append(n)
            near = set()
            for (gx, gy) in grp:
                for ddx in range(-3, 4):
                    for ddy in range(-3, 4):
                        d = dreg.get((gx + ddx, gy + ddy))
                        if d in ds and dsize[d] >= BIG_PART:
                            near.add(d)
            if len(near) < 2:
                continue                      # only cuts off a ledge or nook the hull barely fits
            big = tuple(sorted(near, key=lambda d: -dsize[d])[:2])
            if big in seen_pairs:
                continue
            if R.comp[rep_cell[big[0]]] == R.comp[rep_cell[big[1]]]:
                continue                      # the Doom 64 player gets there another way (lift, door, teleport)
            if c.joined_fine(grp, dreg, set(near)):
                continue                      # the coarse grid missed a path the hull does fit
            seen_pairs.add(big)
            gx = sum(g[0] for g in grp) / len(grp) * GRID + GRID / 2
            gy = sum(g[1] for g in grp) / len(grp) * GRID + GRID / 2
            why = _why(c, grp)
            out.append({"kind": "passage", "where": (int(gx), int(gy)),
                        "detail": "%s; separates areas of %d and %d cells" % (
                            why, dsize[big[0]], dsize[big[1]])})
    # usable lines
    for li, l in enumerate(m.lines):
        if not (l.special & 0x4000) or l.side0 < 0:
            continue
        ok_pc, _ = c.usable(li, PC, pfit, preg, psize)
        if not ok_pc:
            continue
        ok, why = c.usable(li, D64, dfit, dreg, dsize)
        if not ok:
            X = (m.vx[l.v1] + m.vx[l.v2]) // 2 // FRAC
            Y = (m.vy[l.v1] + m.vy[l.v2]) // 2 // FRAC
            out.append({"kind": "use", "where": (X, Y), "line": li,
                        "detail": "line %d (special %d): %s" % (li, l.special & 0xFF, why)})
    return out


def _why(c, cells):
    """Short reason for a cut: too low (height) or too narrow (walls/things)."""
    low = narrow = 0
    for (cx, cy) in cells:
        x, y = cx * GRID + GRID / 2, cy * GRID + GRID / 2
        r = c.box(x, y, D64)
        if r is None:
            narrow += 1
        elif r[1] - r[0] < D64_HEIGHT:
            low += 1
        else:
            narrow += 1
    secs = sorted({c.sector_at(cx * GRID + GRID / 2, cy * GRID + GRID / 2)[0] for cx, cy in cells} - {None})
    return "%s (sectors %s)" % ("too low for 64" if low >= narrow else "too narrow for radius 19",
                                ",".join(map(str, secs[:6])))
