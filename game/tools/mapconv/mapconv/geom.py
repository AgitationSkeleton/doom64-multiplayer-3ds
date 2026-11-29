"""Geometry helpers shared by the converter, validator, start placer and previews."""
import math


def _sector_by_ray(m, x, y):
    """Nearest linedef hit by a ray towards +x decides the sector (no BSP needed)."""
    best = None
    for l in m.lines:
        x1, y1 = m.vx[l.v1] / 65536.0, m.vy[l.v1] / 65536.0
        x2, y2 = m.vx[l.v2] / 65536.0, m.vy[l.v2] / 65536.0
        if (y1 > y) == (y2 > y):
            continue
        t = (y - y1) / (y2 - y1)
        ix = x1 + (x2 - x1) * t
        if ix < x:
            continue
        d = ix - x
        if best is None or d < best[0]:
            best = (d, l, x1, y1, x2, y2)
    if best is None:
        return None
    _, l, x1, y1, x2, y2 = best
    # front side = right of v1->v2
    cross = (x2 - x1) * (y - y1) - (y2 - y1) * (x - x1)
    side = l.side0 if cross < 0 else l.side1
    if side is None or side < 0:
        return None
    return m.sides[side].sector


def point_in_sector_finder(m):
    """Returns f(x, y) -> sector index or None.  Uses the BSP when present."""
    if m.nodes or m.ssectors:
        def f(x, y):
            ss = point_in_subsector(m, x, y)
            if ss is None:
                return None
            n, first = m.ssectors[ss]
            seg = m.segs[first]
            line = m.lines[seg.line]
            sd = line.side0 if seg.side == 0 else line.side1
            return m.sides[sd].sector
        return f
    return lambda x, y: _sector_by_ray(m, x, y)


def point_on_side(x, y, node):
    """R_PointOnSide on map units (node partition is int16 map units)."""
    if node.dx == 0:
        if x <= node.x:
            return 1 if node.dy > 0 else 0
        return 1 if node.dy < 0 else 0
    if node.dy == 0:
        if y <= node.y:
            return 1 if node.dx < 0 else 0
        return 1 if node.dx > 0 else 0
    left = node.dy * (x - node.x)
    right = (y - node.y) * node.dx
    return 0 if right < left else 1


def point_in_subsector(m, x, y):
    if not m.nodes:
        return 0 if m.ssectors else None
    n = len(m.nodes) - 1
    while not (n & 0x8000):
        node = m.nodes[n]
        n = node.children[point_on_side(x, y, node)]
    return n & 0x7FFF


def leaf_polygon(m, ss):
    return [(m.vx[v] / 65536.0, m.vy[v] / 65536.0) for v, _ in m.leafs[ss]]


def polygon_area(poly):
    a = 0.0
    n = len(poly)
    for i in range(n):
        x1, y1 = poly[i]
        x2, y2 = poly[(i + 1) % n]
        a += x1 * y2 - x2 * y1
    return a / 2.0


def polygon_centroid(poly):
    a = polygon_area(poly)
    if abs(a) < 1e-9:
        return (sum(p[0] for p in poly) / len(poly), sum(p[1] for p in poly) / len(poly))
    cx = cy = 0.0
    n = len(poly)
    for i in range(n):
        x1, y1 = poly[i]
        x2, y2 = poly[(i + 1) % n]
        c = x1 * y2 - x2 * y1
        cx += (x1 + x2) * c
        cy += (y1 + y2) * c
    return cx / (6 * a), cy / (6 * a)


def segments_intersect(ax, ay, bx, by, cx, cy, dx, dy):
    def orient(px, py, qx, qy, rx, ry):
        v = (qx - px) * (ry - py) - (qy - py) * (rx - px)
        return (v > 1e-9) - (v < -1e-9)
    o1 = orient(ax, ay, bx, by, cx, cy)
    o2 = orient(ax, ay, bx, by, dx, dy)
    o3 = orient(cx, cy, dx, dy, ax, ay)
    o4 = orient(cx, cy, dx, dy, bx, by)
    return o1 != o2 and o3 != o4 and o1 != 0 and o2 != 0


def dist_point_segment(px, py, x1, y1, x2, y2):
    dx, dy = x2 - x1, y2 - y1
    L = dx * dx + dy * dy
    if L == 0:
        return math.hypot(px - x1, py - y1)
    t = max(0.0, min(1.0, ((px - x1) * dx + (py - y1) * dy) / L))
    return math.hypot(px - (x1 + t * dx), py - (y1 + t * dy))
