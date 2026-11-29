"""BSP node builder for Doom 64 (N64): SEGS, SSECTORS, NODES, LEAFS, BLOCKMAP, REJECT.

Doom 64 renders every subsector from its LEAFS entry: a closed convex polygon
(clockwise, interior on the right) listing (vertex, seg) pairs, where entry i
runs from vertex i to vertex i+1 and is either a real seg or -1 (an open edge
along a partition line).  Walls are drawn *only* from segs listed in the leaf,
so every seg of a subsector must appear in its leaf, and floors/ceilings are
drawn as a triangle fan clamped to 32 vertices (r_phase3.c R_RenderPlane), so
leaves are kept at <= 32 vertices.

Algorithm
  * segs from linedefs; recursive partition on (integer) linedef lines, with a
    cost of 8*splits + |front-back| over a deterministic candidate sample
  * a set becomes a subsector when it is convex and single-sector
  * leaf polygon = map bounding box clipped by every partition half-plane on
    the way down, then by the front half-plane of every seg in the leaf; its
    edges are then cut at seg endpoints and matched to segs
  * node partitions are int16 (x, y, dx, dy) as the N64 NODES lump requires;
    child bounding boxes come from leaf polygons (so floors in open areas are
    never culled)
New vertices are 16.16 fixed point, as VERTEXES stores them.
"""
import math

EPS = 1.0 / 256.0
MAXLEAFVERTS = 32
FRAC = 65536.0


class BuildError(Exception):
    pass


class _Seg:
    __slots__ = ("x1", "y1", "x2", "y2", "v1", "v2", "line", "side", "offset", "sector",
                 "px", "py", "pdx", "pdy", "angle")


class NodeBuilder:
    def __init__(self, verts, lines, sides, warnings=None):
        """verts: list of (x, y) numbers (map units); lines: objects with v1, v2, side0, side1;
        sides: objects with .sector."""
        self.vxf = [float(x) for x, y in verts]
        self.vyf = [float(y) for x, y in verts]
        self.vkey = {}
        for i, (x, y) in enumerate(verts):
            self.vkey.setdefault((int(round(x * FRAC)), int(round(y * FRAC))), i)
        self.lines = lines
        self.sides = sides
        self.warnings = warnings if warnings is not None else []
        self.out_segs = []       # (v1, v2, angle, line, side, offset)
        self.out_ss = []         # (numsegs, firstseg)
        self.out_leafs = []
        self.out_nodes = []      # (x, y, dx, dy, bbox_front, bbox_back, child_front, child_back)
        self.leaf_bboxes = []
        self.unmatched = 0
        self.bigleafs = 0
        self.split_cost = 8

    # ------------------------------------------------------------ vertices
    def addvert(self, x, y):
        k = (int(round(x * FRAC)), int(round(y * FRAC)))
        i = self.vkey.get(k)
        if i is None:
            i = len(self.vxf)
            self.vxf.append(k[0] / FRAC)
            self.vyf.append(k[1] / FRAC)
            self.vkey[k] = i
        return i

    # ------------------------------------------------------------ segs
    def make_segs(self):
        segs = []
        for li, l in enumerate(self.lines):
            x1, y1 = self.vxf[l.v1], self.vyf[l.v1]
            x2, y2 = self.vxf[l.v2], self.vyf[l.v2]
            if x1 == x2 and y1 == y2:
                self.warnings.append("zero-length linedef %d skipped by nodebuilder" % li)
                continue
            ang = math.atan2(y2 - y1, x2 - x1)
            for side in (0, 1):
                sn = l.side0 if side == 0 else l.side1
                if sn is None or sn < 0:
                    continue
                s = _Seg()
                if side == 0:
                    s.x1, s.y1, s.x2, s.y2, s.v1, s.v2 = x1, y1, x2, y2, l.v1, l.v2
                    s.angle = ang
                else:
                    s.x1, s.y1, s.x2, s.y2, s.v1, s.v2 = x2, y2, x1, y1, l.v2, l.v1
                    s.angle = ang + math.pi
                s.line, s.side, s.offset = li, side, 0.0
                s.sector = self.sides[sn].sector
                s.px, s.py = int(round(s.x1)), int(round(s.y1))
                s.pdx, s.pdy = int(round(s.x2)) - s.px, int(round(s.y2)) - s.py
                if s.pdx == 0 and s.pdy == 0:
                    s.pdx, s.pdy = (1 if s.x2 >= s.x1 else -1), 0
                segs.append(s)
        return segs

    # ------------------------------------------------------------ geometry
    @staticmethod
    def side_of(px, py, pdx, pdy, x, y):
        """>0 front (right of partition direction), <0 back; in map units of distance."""
        return (pdy * (x - px) - pdx * (y - py)) / math.hypot(pdx, pdy)

    def split_segs(self, segs, part):
        px, py, pdx, pdy = part
        L = math.hypot(pdx, pdy)
        front, back = [], []
        for s in segs:
            a = (pdy * (s.x1 - px) - pdx * (s.y1 - py)) / L
            b = (pdy * (s.x2 - px) - pdx * (s.y2 - py)) / L
            if abs(a) < EPS:
                a = 0.0
            if abs(b) < EPS:
                b = 0.0
            if a >= 0 and b >= 0:
                if a == 0 and b == 0:
                    # collinear: same direction -> front
                    if (s.x2 - s.x1) * pdx + (s.y2 - s.y1) * pdy > 0:
                        front.append(s)
                    else:
                        back.append(s)
                else:
                    front.append(s)
            elif a <= 0 and b <= 0:
                back.append(s)
            else:
                t = a / (a - b)
                ix = s.x1 + (s.x2 - s.x1) * t
                iy = s.y1 + (s.y2 - s.y1) * t
                vi = self.addvert(ix, iy)
                ix, iy = self.vxf[vi], self.vyf[vi]
                s1 = self.copy(s)
                s2 = self.copy(s)
                s1.x2, s1.y2, s1.v2 = ix, iy, vi
                s2.x1, s2.y1, s2.v1 = ix, iy, vi
                s2.offset = s.offset + math.hypot(ix - s.x1, iy - s.y1)
                if a > 0:
                    front.append(s1)
                    back.append(s2)
                else:
                    back.append(s1)
                    front.append(s2)
        return front, back

    @staticmethod
    def copy(s):
        n = _Seg()
        for k in _Seg.__slots__:
            setattr(n, k, getattr(s, k))
        return n

    def eval_part(self, segs, part, best):
        px, py, pdx, pdy = part
        L = math.hypot(pdx, pdy)
        f = b = sp = 0
        for s in segs:
            a = (pdy * (s.x1 - px) - pdx * (s.y1 - py)) / L
            c = (pdy * (s.x2 - px) - pdx * (s.y2 - py)) / L
            if abs(a) < EPS:
                a = 0.0
            if abs(c) < EPS:
                c = 0.0
            if a >= 0 and c >= 0:
                if a == 0 and c == 0:
                    if (s.x2 - s.x1) * pdx + (s.y2 - s.y1) * pdy > 0:
                        f += 1
                    else:
                        b += 1
                else:
                    f += 1
            elif a <= 0 and c <= 0:
                b += 1
            else:
                sp += 1
                # penalise tiny slivers
                t = a / (a - c)
                ln = math.hypot(s.x2 - s.x1, s.y2 - s.y1)
                if t * ln < 1.0 or (1 - t) * ln < 1.0:
                    sp += 4
            cost = sp * self.split_cost + abs(f - b)
            if cost >= best:
                return None
        if f + sp == 0 or b + sp == 0:
            return None
        cost = sp * self.split_cost + abs(f - b)
        if pdx != 0 and pdy != 0:
            cost += 2
        return cost

    def choose_partition(self, segs):
        cands = []
        seen = set()
        for s in segs:
            k = (s.px, s.py, s.pdx, s.pdy, s.line)
            if k in seen:
                continue
            seen.add(k)
            cands.append((s.px, s.py, s.pdx, s.pdy))
        if len(cands) > 48:
            step = len(cands) / 48.0
            cands = [cands[int(i * step)] for i in range(48)]
        best = None
        bestcost = 1 << 60
        for c in cands:
            cost = self.eval_part(segs, c, bestcost)
            if cost is not None and cost < bestcost:
                best, bestcost = c, cost
        return best

    def is_leaf(self, segs):
        sec = segs[0].sector
        for s in segs:
            if s.sector != sec:
                return False
        for s in segs:
            pdx, pdy = s.x2 - s.x1, s.y2 - s.y1
            L = math.hypot(pdx, pdy)
            if L == 0:
                continue
            for o in segs:
                if o is s:
                    continue
                a = (pdy * (o.x1 - s.x1) - pdx * (o.y1 - s.y1)) / L
                b = (pdy * (o.x2 - s.x1) - pdx * (o.y2 - s.y1)) / L
                if a < -EPS or b < -EPS:
                    return False
                if abs(a) < EPS and abs(b) < EPS and (o.x2 - o.x1) * pdx + (o.y2 - o.y1) * pdy < 0:
                    return False
        return True

    @staticmethod
    def clip(poly, px, py, pdx, pdy, keep_front):
        """Clip convex polygon to a half-plane (front = right side)."""
        if not poly:
            return poly
        L = math.hypot(pdx, pdy)
        out = []
        n = len(poly)
        ds = [(pdy * (x - px) - pdx * (y - py)) / L for x, y in poly]
        if not keep_front:
            ds = [-d for d in ds]
        for i in range(n):
            x1, y1 = poly[i]
            x2, y2 = poly[(i + 1) % n]
            d1, d2 = ds[i], ds[(i + 1) % n]
            if d1 >= -1e-9:
                out.append((x1, y1))
            if (d1 > 1e-9 and d2 < -1e-9) or (d1 < -1e-9 and d2 > 1e-9):
                t = d1 / (d1 - d2)
                out.append((x1 + (x2 - x1) * t, y1 + (y2 - y1) * t))
        # remove near-duplicates
        res = []
        for p in out:
            if not res or abs(p[0] - res[-1][0]) > 1e-7 or abs(p[1] - res[-1][1]) > 1e-7:
                res.append(p)
        if len(res) > 1 and abs(res[0][0] - res[-1][0]) <= 1e-7 and abs(res[0][1] - res[-1][1]) <= 1e-7:
            res.pop()
        return res

    # ------------------------------------------------------------ leafs
    def make_leaf(self, segs, region):
        poly = region
        for s in segs:
            poly = self.clip(poly, s.x1, s.y1, s.x2 - s.x1, s.y2 - s.y1, True)
        if len(poly) < 3:
            # fall back to the segs themselves (degenerate region)
            poly = []
        entries = []          # (vertex index, seg or None)
        used = set()
        n = len(poly)
        for i in range(n):
            ax, ay = poly[i]
            bx, by = poly[(i + 1) % n]
            ex, ey = bx - ax, by - ay
            el = math.hypot(ex, ey)
            if el < 1e-9:
                continue
            on = []
            for si, s in enumerate(segs):
                if si in used:
                    continue
                d1 = (ey * (s.x1 - ax) - ex * (s.y1 - ay)) / el
                d2 = (ey * (s.x2 - ax) - ex * (s.y2 - ay)) / el
                if abs(d1) < 0.02 and abs(d2) < 0.02 and (s.x2 - s.x1) * ex + (s.y2 - s.y1) * ey > 0:
                    t1 = ((s.x1 - ax) * ex + (s.y1 - ay) * ey) / el
                    t2 = ((s.x2 - ax) * ex + (s.y2 - ay) * ey) / el
                    if t2 > -0.02 and t1 < el + 0.02:
                        on.append((t1, si))
            on.sort()
            cur_t = 0.0
            cur_v = None
            for t1, si in on:
                s = segs[si]
                if t1 - cur_t > 0.05:
                    if cur_v is None:
                        cur_v = self.addvert(ax, ay)
                    entries.append([cur_v, None])
                elif cur_v is None and t1 > 0.02 and False:
                    pass
                entries.append([s.v1, s])
                used.add(si)
                cur_t = ((s.x2 - ax) * ex + (s.y2 - ay) * ey) / el
                cur_v = s.v2
            if cur_v is None:
                entries.append([self.addvert(ax, ay), None])
            elif el - cur_t > 0.05:
                entries.append([cur_v, None])
        if len(used) != len(segs) or len(poly) < 3:
            missing = [s for i, s in enumerate(segs) if i not in used]
            self.unmatched += len(missing)
            if len(poly) < 3:
                # build directly from segs (they are convex and ordered by angle around centroid)
                cx = sum(s.x1 + s.x2 for s in segs) / (2 * len(segs))
                cy = sum(s.y1 + s.y2 for s in segs) / (2 * len(segs))
                order = sorted(segs, key=lambda s: -math.atan2(s.y1 - cy, s.x1 - cx))
                entries = []
                for k, s in enumerate(order):
                    entries.append([s.v1, s])
                    nx = order[(k + 1) % len(order)]
                    if nx.v1 != s.v2:
                        entries.append([s.v2, None])
            else:
                for s in missing:
                    entries.append([s.v1, s])
                    entries.append([s.v2, None])
        # drop zero-length edges: consecutive identical vertices
        clean = []
        for e in entries:
            if clean and clean[-1][0] == e[0]:
                if clean[-1][1] is None:
                    clean[-1] = e
                    continue
                if e[1] is None:
                    continue
            clean.append(e)
        while len(clean) > 1 and clean[0][0] == clean[-1][0]:
            if clean[-1][1] is None:
                clean.pop()
            elif clean[0][1] is None:
                clean.pop(0)
            else:
                break
        # every seg entry must end exactly where the next entry starts
        fixed = []
        n = len(clean)
        for k, e in enumerate(clean):
            fixed.append(e)
            s = e[1]
            if s is None:
                continue
            nxt = clean[(k + 1) % n]
            if nxt[0] != s.v2:
                if nxt[1] is None and k + 1 < n:
                    nxt[0] = s.v2
                elif nxt[1] is None and k + 1 == n:
                    fixed[0][0] = s.v2 if fixed[0][1] is None else fixed[0][0]
                    if fixed[0][0] != s.v2:
                        fixed.append([s.v2, None])
                else:
                    fixed.append([s.v2, None])
        return fixed, poly

    # ------------------------------------------------------------ recursion
    def build(self, segs, region, depth=0):
        """Returns child reference (node index or 0x8000|subsector) and bbox (top,bottom,left,right)."""
        if depth > 200:
            raise BuildError("BSP too deep")
        leaf = self.is_leaf(segs)
        part = None
        if leaf:
            entries, poly = self.make_leaf(segs, region)
            if len(entries) <= MAXLEAFVERTS:
                return self.emit_leaf(segs, entries, poly)
            part = self.chord_partition(segs, poly)
            if part is None:
                self.bigleafs += 1
                self.warnings.append("subsector with %d leaf vertices (>32) could not be split; "
                                     "its floor will render clipped" % len(entries))
                return self.emit_leaf(segs, entries, poly)
        else:
            part = self.choose_partition(segs)
            if part is None:
                # cannot split (overlapping/degenerate lines): force a leaf
                self.warnings.append("unsplittable seg set of %d segs forced into one subsector" % len(segs))
                entries, poly = self.make_leaf(segs, region)
                return self.emit_leaf(segs, entries, poly)
        front, back = self.split_segs(segs, part)
        if not front or not back:
            self.warnings.append("partition produced an empty side; forcing subsector")
            entries, poly = self.make_leaf(segs, region)
            return self.emit_leaf(segs, entries, poly)
        px, py, pdx, pdy = part
        rf = self.clip(region, px, py, pdx, pdy, True)
        rb = self.clip(region, px, py, pdx, pdy, False)
        cf, bbf = self.build(front, rf, depth + 1)
        cb, bbb = self.build(back, rb, depth + 1)
        self.out_nodes.append((px, py, pdx, pdy, bbf, bbb, cf, cb))
        bb = (max(bbf[0], bbb[0]), min(bbf[1], bbb[1]), min(bbf[2], bbb[2]), max(bbf[3], bbb[3]))
        return len(self.out_nodes) - 1, bb

    def chord_partition(self, segs, poly):
        n = len(poly)
        if n < 4:
            return None
        best = None
        for i in range(n):
            for off in (n // 2, n // 2 - 1, n // 2 + 1, n // 3):
                j = (i + off) % n
                if j == i:
                    continue
                ax, ay = int(round(poly[i][0])), int(round(poly[i][1]))
                bx, by = int(round(poly[j][0])), int(round(poly[j][1]))
                if ax == bx and ay == by:
                    continue
                part = (ax, ay, bx - ax, by - ay)
                f, b = self.count_sides(segs, part)
                if f and b:
                    sc = abs(f - b)
                    if best is None or sc < best[0]:
                        best = (sc, part)
            if best is not None and best[0] <= 1:
                break
        return best[1] if best else None

    def count_sides(self, segs, part):
        px, py, pdx, pdy = part
        L = math.hypot(pdx, pdy)
        f = b = 0
        for s in segs:
            a = (pdy * ((s.x1 + s.x2) / 2 - px) - pdx * ((s.y1 + s.y2) / 2 - py)) / L
            if a > EPS:
                f += 1
            elif a < -EPS:
                b += 1
            else:
                if (s.x2 - s.x1) * pdx + (s.y2 - s.y1) * pdy > 0:
                    f += 1
                else:
                    b += 1
        return f, b

    def emit_leaf(self, segs, entries, poly):
        first = len(self.out_segs)
        segidx = {}
        # order segs in the order they appear in the leaf
        ordered = [e[1] for e in entries if e[1] is not None]
        for s in segs:
            if s not in ordered:
                ordered.append(s)
        for s in ordered:
            segidx[id(s)] = len(self.out_segs)
            ang = int(round(s.angle / (2 * math.pi) * 65536)) & 0xFFFF
            if ang >= 0x8000:
                ang -= 0x10000
            self.out_segs.append((s.v1, s.v2, ang, s.line, s.side, int(round(s.offset))))
        leaf = [(e[0], segidx[id(e[1])] if e[1] is not None else -1) for e in entries]
        self.out_ss.append((len(ordered), first))
        self.out_leafs.append(leaf)
        xs = [self.vxf[v] for v, _ in leaf] or [0]
        ys = [self.vyf[v] for v, _ in leaf] or [0]
        bb = (int(math.ceil(max(ys))), int(math.floor(min(ys))), int(math.floor(min(xs))), int(math.ceil(max(xs))))
        self.leaf_bboxes.append(bb)
        return 0x8000 | (len(self.out_ss) - 1), bb

    def run(self):
        segs = self.make_segs()
        if not segs:
            raise BuildError("no segs")
        xs = self.vxf
        ys = self.vyf
        minx, maxx = min(xs) - 64, max(xs) + 64
        miny, maxy = min(ys) - 64, max(ys) + 64
        region = [(minx, maxy), (maxx, maxy), (maxx, miny), (minx, miny)]  # clockwise
        root, bb = self.build(segs, region)
        if root & 0x8000:
            # single subsector map: the engine treats numnodes==0 specially
            pass
        return self


def build_blockmap(vx, vy, lines):
    """vx, vy: float map-unit vertex coords; lines: objects with v1, v2.  Returns list of int16."""
    xs = vx
    ys = vy
    used = set()
    for l in lines:
        used.add(l.v1)
        used.add(l.v2)
    minx = int(math.floor(min(xs[i] for i in used))) - 8
    miny = int(math.floor(min(ys[i] for i in used))) - 8
    maxx = int(math.ceil(max(xs[i] for i in used)))
    maxy = int(math.ceil(max(ys[i] for i in used)))
    bw = (maxx - minx) // 128 + 1
    bh = (maxy - miny) // 128 + 1
    blocks = [[] for _ in range(bw * bh)]
    for li, l in enumerate(lines):
        x1, y1 = xs[l.v1] - minx, ys[l.v1] - miny
        x2, y2 = xs[l.v2] - minx, ys[l.v2] - miny
        bx1, bx2 = int(min(x1, x2) // 128), int(max(x1, x2) // 128)
        by1, by2 = int(min(y1, y2) // 128), int(max(y1, y2) // 128)
        for by in range(max(0, by1), min(bh - 1, by2) + 1):
            for bx in range(max(0, bx1), min(bw - 1, bx2) + 1):
                if bx1 == bx2 or by1 == by2 or _line_hits_box(x1, y1, x2, y2, bx * 128, by * 128):
                    blocks[by * bw + bx].append(li)
    # share identical lists (saves space)
    words = [minx, miny, bw, bh] + [0] * (bw * bh)
    cache = {}
    for i, bl in enumerate(blocks):
        key = tuple(bl)
        if key in cache:
            words[4 + i] = cache[key]
            continue
        off = len(words)
        cache[key] = off
        words[4 + i] = off
        words.append(0)
        words.extend(bl)
        words.append(-1)
    return words, (bw, bh)


def _line_hits_box(x1, y1, x2, y2, bx, by):
    # Liang-Barsky style: does segment intersect box [bx,bx+128]x[by,by+128]?
    t0, t1 = 0.0, 1.0
    dx, dy = x2 - x1, y2 - y1
    for p, q in ((-dx, x1 - bx), (dx, bx + 128 - x1), (-dy, y1 - by), (dy, by + 128 - y1)):
        if p == 0:
            if q < 0:
                return False
        else:
            r = q / p
            if p < 0:
                if r > t1:
                    return False
                t0 = max(t0, r)
            else:
                if r < t0:
                    return False
                t1 = min(t1, r)
    return True


def build_reject(numsectors):
    """All-visible REJECT (valid; only disables the sight-check shortcut)."""
    return bytes((numsectors * numsectors + 7) // 8)
