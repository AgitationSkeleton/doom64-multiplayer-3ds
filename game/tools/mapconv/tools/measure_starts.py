"""Dev tool: measure how the Doom 1/2 IWADs place coop (2-4) and deathmatch (11) starts.
Writes data/start_stats.json, which tools/mapconv/mapconv/starts.py uses for its defaults.

    python tools/measure_starts.py DOOM.WAD DOOM2.WAD
"""
import json
import math
import os
import statistics as st
import sys

sys.path.insert(0, os.path.dirname(os.path.dirname(os.path.abspath(__file__))))

from mapconv.wad import Wad                  # noqa: E402
from mapconv.pcmap import PCMap, find_maps   # noqa: E402
from mapconv.geom import dist_point_segment  # noqa: E402

WEAPONS = {2001, 82, 2002, 2003, 2004, 2005, 2006}


def sector_area(m):
    """Sum of |signed area| of each sector's boundary edges (shoelace over sides)."""
    acc = {}
    for l in m.lines:
        x1, y1 = m.verts[l.v1]
        x2, y2 = m.verts[l.v2]
        if l.side0 >= 0:
            s = m.sides[l.side0].sector
            acc[s] = acc.get(s, 0) + (x1 * y2 - x2 * y1)
        if l.side1 >= 0:
            s = m.sides[l.side1].sector
            acc[s] = acc.get(s, 0) + (x2 * y1 - x1 * y2)
    return sum(abs(v) / 2 for v in acc.values())


def main(paths):
    coop_d, coop_facing_same, coop_row, dm_counts, dm_spacing, dm_wall, dm_weapon, areas = [], [], [], [], [], [], [], []
    per_map = []
    for p in paths:
        w = Wad.load(p)
        for name, lumps in find_maps(w):
            m = PCMap.from_lumps(name, lumps)
            ps = {t.type: t for t in m.things if t.type in (1, 2, 3, 4)}
            dms = [t for t in m.things if t.type == 11]
            area = sector_area(m)
            if 1 in ps:
                p1 = ps[1]
                ds = []
                for k in (2, 3, 4):
                    if k in ps:
                        d = math.hypot(ps[k].x - p1.x, ps[k].y - p1.y)
                        ds.append(d)
                        coop_d.append(d)
                        coop_facing_same.append(ps[k].angle == p1.angle)
                if len(ps) == 4:
                    xs = [ps[k].x for k in (1, 2, 3, 4)]
                    ys = [ps[k].y for k in (1, 2, 3, 4)]
                    coop_row.append(len(set(xs)) == 1 or len(set(ys)) == 1)
            walls = [l for l in m.lines if l.side1 < 0]
            if dms:
                dm_counts.append(len(dms))
                areas.append(area)
                for i, a in enumerate(dms):
                    md = min((math.hypot(a.x - b.x, a.y - b.y) for j, b in enumerate(dms) if j != i), default=0)
                    dm_spacing.append(md)
                    wd = min(dist_point_segment(a.x, a.y, *m.verts[l.v1], *m.verts[l.v2]) for l in walls)
                    dm_wall.append(wd)
                    wp = [t for t in m.things if t.type in WEAPONS]
                    if wp:
                        dm_weapon.append(min(math.hypot(a.x - t.x, a.y - t.y) for t in wp))
            per_map.append({"wad": os.path.basename(p), "map": name, "dm": len(dms), "coop": len(ps),
                            "area": int(area)})
    q = lambda v: [round(x) for x in st.quantiles(v, n=4)] if len(v) > 3 else v
    dens = [c / (a / 1e6) for c, a in zip(dm_counts, areas) if a > 0]
    out = {
        "maps_measured": len(per_map),
        "coop_distance_quartiles": q(coop_d),
        "coop_distance_median": round(st.median(coop_d)),
        "coop_same_facing_ratio": round(sum(coop_facing_same) / len(coop_facing_same), 3),
        "coop_in_a_row_ratio": round(sum(coop_row) / max(1, len(coop_row)), 3),
        "dm_count_quartiles": q(dm_counts),
        "dm_count_min_max": [min(dm_counts), max(dm_counts)],
        "dm_per_million_units2_median": round(st.median(dens), 2),
        "dm_min_spacing_quartiles": q(dm_spacing),
        "dm_wall_distance_quartiles": q(dm_wall),
        "dm_nearest_weapon_quartiles": q(dm_weapon),
        "per_map": per_map,
    }
    dst = os.path.join(os.path.dirname(os.path.dirname(os.path.abspath(__file__))), "data", "start_stats.json")
    json.dump(out, open(dst, "w"), indent=1)
    print(json.dumps({k: v for k, v in out.items() if k != "per_map"}, indent=1))


if __name__ == "__main__":
    main(sys.argv[1:])
