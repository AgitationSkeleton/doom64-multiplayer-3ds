"""Structural validation of Doom 64 (N64) map data."""
import math

from .geom import point_in_subsector, leaf_polygon, polygon_area, polygon_centroid, point_in_sector_finder


def validate(m, numtextures=None, sky_base=None):
    """Returns dict with 'errors' and 'warnings' lists and some stats."""
    E, W = [], []
    nv, nl, ns, nsec, nseg, nss = len(m.vx), len(m.lines), len(m.sides), len(m.sectors), len(m.segs), len(m.ssectors)
    # ---- index ranges
    for i, l in enumerate(m.lines):
        if not (0 <= l.v1 < nv and 0 <= l.v2 < nv):
            E.append("line %d vertex out of range" % i)
        if not (0 <= l.side0 < ns):
            E.append("line %d has no valid front side" % i)
        if l.side1 != -1 and not (0 <= l.side1 < ns):
            E.append("line %d back side out of range" % i)
        if bool(l.flags & 4) != (l.side1 != -1):
            W.append("line %d TWOSIDED flag disagrees with sidedefs" % i)
    for i, s in enumerate(m.sides):
        if not 0 <= s.sector < nsec:
            E.append("side %d sector out of range" % i)
        if numtextures is not None:
            for t in (s.top, s.bottom, s.mid):
                if not 0 <= t < numtextures:
                    E.append("side %d texture %d out of range" % (i, t))
    for i, s in enumerate(m.sectors):
        if numtextures is not None:
            for t in (s.floorpic, s.ceilpic):
                if not 0 <= t < numtextures:
                    E.append("sector %d flat %d out of range" % (i, t))
        for c in s.colors:
            if not 0 <= c < 256 + len(m.lights):
                E.append("sector %d colour %d out of range" % (i, c))
    for i, s in enumerate(m.segs):
        if not (0 <= s.v1 < nv and 0 <= s.v2 < nv and 0 <= s.line < nl and s.side in (0, 1)):
            E.append("seg %d bad indices" % i)
            continue
        l = m.lines[s.line]
        if s.side == 1 and l.side1 == -1:
            E.append("seg %d on missing back side" % i)
    cover = [0] * nseg
    for i, (n, f) in enumerate(m.ssectors):
        if n <= 0 or f < 0 or f + n > nseg:
            E.append("subsector %d bad seg range" % i)
            continue
        for k in range(f, f + n):
            cover[k] += 1
        secs = set()
        for k in range(f, f + n):
            s = m.segs[k]
            l = m.lines[s.line]
            secs.add(m.sides[l.side0 if s.side == 0 else l.side1].sector)
        if len(secs) > 1:
            W.append("subsector %d mixes sectors %s" % (i, sorted(secs)))
    if any(c != 1 for c in cover):
        E.append("segs not covered exactly once by subsectors")
    for i, n in enumerate(m.nodes):
        for c in n.children:
            if c & 0x8000:
                if (c & 0x7FFF) >= nss:
                    E.append("node %d child subsector out of range" % i)
            elif c >= i:
                E.append("node %d child node %d not built before parent" % (i, c))
        if n.dx == 0 and n.dy == 0:
            E.append("node %d zero-length partition" % i)
    # ---- leafs
    if len(m.leafs) != nss:
        E.append("leaf count %d != subsector count %d" % (len(m.leafs), nss))
    bad_order = bad_conv = big = bad_bsp = 0
    for i, lf in enumerate(m.leafs[:nss]):
        n, f = m.ssectors[i]
        segset = set(range(f, f + n))
        lset = set(s for v, s in lf if s >= 0)
        if segset != lset:
            E.append("leaf %d seg set differs from its subsector" % i)
        for k, (v, s) in enumerate(lf):
            if not 0 <= v < nv:
                E.append("leaf %d vertex out of range" % i)
                break
            if s >= 0:
                sg = m.segs[s]
                v2 = lf[(k + 1) % len(lf)][0]
                if sg.v1 != v or sg.v2 != v2:
                    bad_order += 1
        if len(lf) > 32:
            big += 1
        poly = leaf_polygon(m, i)
        if len(poly) >= 3:
            a = polygon_area(poly)
            if a > 1e-6:
                bad_conv += 1
            # convexity (clockwise: all cross products <= 0)
            for k in range(len(poly)):
                x1, y1 = poly[k]
                x2, y2 = poly[(k + 1) % len(poly)]
                x3, y3 = poly[(k + 2) % len(poly)]
                if (x2 - x1) * (y3 - y2) - (y2 - y1) * (x3 - x2) > 0.5:
                    bad_conv += 1
                    break
            # BSP check: polygon centroid must land in this subsector
            if abs(a) > 4:
                cx, cy = polygon_centroid(poly)
                if point_in_subsector(m, cx, cy) != i:
                    bad_bsp += 1
    if bad_order:
        E.append("%d leaf edges whose seg does not run vertex[i] -> vertex[i+1]" % bad_order)
    if bad_conv:
        W.append("%d leaves not convex/clockwise" % bad_conv)
    if big:
        W.append("%d leaves exceed 32 vertices" % big)
    if bad_bsp > max(2, nss // 50):
        E.append("%d leaf centroids resolve to the wrong subsector through the BSP" % bad_bsp)
    elif bad_bsp:
        W.append("%d leaf centroid(s) on a partition boundary resolve to a neighbour (also seen in "
                 "original maps)" % bad_bsp)
    # ---- closed sectors: every sector's boundary edges must pair up into loops
    deg = {}
    for l in m.lines:
        for side, (a, b) in ((l.side0, (l.v1, l.v2)), (l.side1, (l.v2, l.v1))):
            if side is None or side < 0:
                continue
            sec = m.sides[side].sector
            if l.side0 >= 0 and l.side1 >= 0 and m.sides[l.side0].sector == m.sides[l.side1].sector:
                continue
            d = deg.setdefault(sec, {})
            d[a] = d.get(a, 0) + 1
            d[b] = d.get(b, 0) - 1
    unclosed = [s for s, d in deg.items() if any(v != 0 for v in d.values())]
    if unclosed:
        W.append("%d sector(s) not closed: %s" % (len(unclosed), unclosed[:10]))
    # ---- blockmap
    if len(m.blockmap) >= 4:
        bw, bh = m.blockmap[2], m.blockmap[3]
        for k in range(bw * bh):
            off = m.blockmap[4 + k]
            if not 0 <= off < len(m.blockmap):
                E.append("blockmap offset out of range")
                break
            j = off
            while j < len(m.blockmap) and m.blockmap[j] != -1:
                if not 0 <= m.blockmap[j] < nl:
                    E.append("blockmap line index out of range")
                    break
                j += 1
            else:
                if j >= len(m.blockmap):
                    E.append("blockmap list unterminated")
    else:
        E.append("blockmap missing")
    if len(m.reject) < (nsec * nsec + 7) // 8:
        E.append("reject too small")
    # ---- things inside map
    find = point_in_sector_finder(m)
    outside = 0
    for t in m.things:
        sec = find(t.x, t.y)
        if sec is None:
            outside += 1
            continue
        # point really inside the subsector polygon?
        ss = point_in_subsector(m, t.x, t.y)
        poly = leaf_polygon(m, ss)
        if len(poly) >= 3 and not _inside(poly, t.x, t.y, 1.0):
            outside += 1
    if outside:
        W.append("%d thing(s) outside the playable area" % outside)
    # ---- macros
    for i, l in enumerate(m.lines):
        sp = l.special & 0x1FF
        if sp >= 256 and sp - 256 >= len(m.macros):
            E.append("line %d references missing macro" % i)
    # ---- player / deathmatch starts: the player box must fit (engine collision rules)
    if m.ssectors and m.things:
        from .spawncheck import bad_starts
        for _i, t, why in bad_starts(m):
            E.append("start type %d at (%d,%d) does not fit: %s" % (t.type, t.x, t.y, why))
        # deathmatch starts must be in the main arena (largest strongly connected area), reach.py
        if any(t.type == 11 for t in m.things):
            from .reach import bad_dm_starts
            for t, why in bad_dm_starts(m):
                E.append("deathmatch start at (%d,%d): %s" % (t.x, t.y, why))
    return {"errors": E, "warnings": W,
            "stats": {"vertexes": nv, "lines": nl, "sides": ns, "sectors": nsec, "segs": nseg,
                      "subsectors": nss, "nodes": len(m.nodes), "things": len(m.things),
                      "lights": len(m.lights), "macros": len(m.macros),
                      "max_leaf_verts": max((len(l) for l in m.leafs), default=0),
                      "blockmap_words": len(m.blockmap)}}


def _inside(poly, x, y, tol):
    # clockwise polygon: inside if every edge has the point on its right (cross <= tol*len)
    n = len(poly)
    for i in range(n):
        x1, y1 = poly[i]
        x2, y2 = poly[(i + 1) % n]
        c = (x2 - x1) * (y - y1) - (y2 - y1) * (x - x1)
        if c > tol * math.hypot(x2 - x1, y2 - y1):
            return False
    return True
