"""Dev tool: (re)generate data/bd64_texture_map.json from a Brutal Doom 64 install.

    python tools/build_bd64_texmap.py --d64 romdata/DOOM64.WAD --bd64 "<BD64 dir>" [--iwad DOOM2.WAD]

The palette (for BD64's Doom-format patches) comes from --iwad or a doom2.wad found in
the BD64 directory.  Output holds names only."""
import argparse
import json
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.dirname(os.path.abspath(__file__))))

from mapconv.wad import Wad                       # noqa: E402
from mapconv.d64data import D64Data               # noqa: E402
from mapconv.pcmap import PCMap, find_maps        # noqa: E402
from mapconv import bd64, images                  # noqa: E402
from mapconv.texmap import DATA_DIR               # noqa: E402


def used_names(w):
    names = set()
    for name, lumps in find_maps(w):
        if name not in bd64.DM_MAPS:
            continue
        m = PCMap.from_lumps(name, lumps)
        for s in m.sides:
            for t in (s.top, s.bottom, s.mid):
                if t and t != "-":
                    names.add((t, "wall"))
        for s in m.sectors:
            names.add((s.floorpic, "flat"))
            names.add((s.ceilpic, "flat"))
    return sorted(names)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--d64", required=True)
    ap.add_argument("--bd64", required=True)
    ap.add_argument("--iwad")
    ap.add_argument("--out", default=os.path.join(DATA_DIR, "bd64_texture_map.json"))
    a = ap.parse_args()
    d64 = D64Data(a.d64)
    w, path = bd64.find_bd64_maps(a.bd64)
    pal = images.read_playpal(Wad.load(a.iwad).get("PLAYPAL").data) if a.iwad else bd64.find_palette(a.bd64)
    names = [(n, k) for n, k in used_names(w) if not n.upper().startswith(("F_SKY", "SKY"))]
    tab = bd64.build_table(d64, w, pal, names)
    tab["_overrides_key"] = "bd64_overrides"
    # Bake the image-dependent role picks (door faces, 2-sided middles) into the table so a
    # patch-time conversion without a Doom 2 palette gives exactly the reviewed result.
    import tempfile
    from mapconv.texmap import TextureMapper
    from mapconv.pctex import PCTextureSource
    from mapconv.roles import MapRoles
    fd, tmp = tempfile.mkstemp(suffix=".json")
    os.close(fd)
    json.dump(tab, open(tmp, "w"))
    tm = TextureMapper(d64, extra_tables=[tmp], source=PCTextureSource([w], pal))
    os.remove(tmp)
    baked = 0
    for name, lumps in find_maps(w):
        if name not in bd64.DM_MAPS:
            continue
        roles = MapRoles(PCMap.from_lumps(name, lumps), tm)
        for (n, kind), u in roles.usage.items():
            if kind != "wall" or n not in tab["walls"]:
                continue
            for r in ("door", "mid2"):
                if r in u:
                    pick = tm.resolve(n, "wall", r)[0]
                    e = tab["walls"][n]
                    if not isinstance(e, dict):
                        e = tab["walls"][n] = {"tex": e}
                    e[r] = pick
                    baked += 1
    print("baked %d door/mid2 role picks" % baked)
    tab["_comment"] = ("Brutal Doom 64 texture names -> Doom 64 (N64) textures, identified by pixel "
                       "comparison (tools/build_bd64_texmap.py). _match_distance: lower is better "
                       "(< 0.02 is an exact art match). Names only.")
    with open(a.out, "w") as f:
        json.dump(tab, f, indent=1, sort_keys=True)
    q = tab["_match_distance"]
    bad = {k: v for k, v in q.items() if v > 0.05}
    print("walls %d flats %d (weak matches: %d) -> %s" % (len(tab["walls"]), len(tab["flats"]), len(bad), a.out))
    for k, v in sorted(bad.items(), key=lambda kv: -kv[1])[:30]:
        print("  weak", k, tab["walls"].get(k) or tab["flats"].get(k[2:]), v)


if __name__ == "__main__":
    main()
