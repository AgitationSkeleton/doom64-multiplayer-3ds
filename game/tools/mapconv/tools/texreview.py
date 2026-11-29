"""Texture review: one contact sheet per converted map showing every distinct PC texture /
flat (per role) next to the Doom 64 texture chosen for it.

    python tools/texreview.py --set limewar --source tools/patcher/data/limewar_maps.wad \
        --iwad DOOM2.WAD --out out/texreview
    python tools/texreview.py --set bd64 --source "<BD64 dir>" --iwad DOOM2.WAD --out out/texreview

Writes out/texreview/<set>/MAPnn_<src>.png and <set>.json (all choices with roles)."""
import argparse
import json
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.dirname(os.path.abspath(__file__))))

from mapconv import api, images                     # noqa: E402
from mapconv.wad import Wad                         # noqa: E402
from mapconv.d64data import D64Data                 # noqa: E402
from mapconv.pcmap import PCMap, find_maps          # noqa: E402
from mapconv.pctex import PCTextureSource           # noqa: E402
from mapconv.roles import MapRoles                  # noqa: E402
from mapconv.contact import sheet                   # noqa: E402

HERE = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))


def review(set_id, source, iwads, d64path, outdir):
    cfg = api.load_set(set_id)
    d64 = D64Data(d64path)
    w, srcpath = api._source_wad(cfg, source)
    tm = api.make_mapper(cfg, d64, w, source)
    wads = [Wad.load(p) for p in iwads] + [w]
    pal = images.read_playpal(wads[0].get("PLAYPAL").data)
    src = PCTextureSource(wads, pal)
    pcmaps = dict(find_maps(w))
    od = os.path.join(outdir, cfg["id"])
    os.makedirs(od, exist_ok=True)
    # BD64 art keeps Doom 64's raw (dark) texel values; PC Doom art is ~2.6x brighter
    gain = 1.0 if cfg.get("source_kind") == "bd64" else 2.6
    allc = {}
    for i, mn in enumerate(cfg["maps"]):
        if mn not in pcmaps:
            continue
        pc = PCMap.from_lumps(mn, pcmaps[mn])
        roles = MapRoles(pc, tm)
        ents = {}
        for (name, kind), u in sorted(roles.usage.items()):
            if name in ("-", ""):
                continue
            rset = []
            for r in (sorted(u) if kind == "wall" else [None]):
                if r == "pitedge":
                    rset += [(r, lq) for lq in sorted(roles.pit_liquids.get(name, {None}), key=str)]
                else:
                    rset.append((r, None))
            for r, lq in rset:
                d, info = tm.resolve(name, kind, r if kind == "wall" else None, lq)
                if lq:
                    r = "pitedge-" + lq
                key = (name, kind, d)
                e = ents.get(key)
                if e is None:
                    e = ents[key] = {"pc": name, "kind": kind, "d64": d, "how": info.get("how", ""),
                                     "roles": roles.describe(name, kind), "note": info.get("why", ""),
                                     "role_list": []}
                if r:
                    e["role_list"].append(r)
                if r and info.get("how", "").startswith("role"):
                    e["how"] = info["how"]
        lst = sorted(ents.values(), key=lambda e: (e["kind"], e["pc"], e["d64"]))
        for e in lst:
            if e["role_list"]:
                e["how"] += " (AS %s)" % ",".join(e["role_list"])
        num = cfg["first_map"] + i
        path = os.path.join(od, "MAP%02d_%s.png" % (num, mn))
        sheet(lst, path, d64, src, title="MAP%02d %s (%s) PC -> DOOM 64" % (num, mn, cfg["id"]), d64gain=gain)
        allc["MAP%02d" % num] = [{k: v for k, v in e.items() if k != "role_list"} for e in lst]
        print(path, len(lst))
    json.dump(allc, open(os.path.join(od, "%s.json" % cfg["id"]), "w"), indent=1)
    # set-wide pages: every distinct choice once (for reviewing the tables)
    uniq = {}
    for lst in allc.values():
        for e in lst:
            uniq.setdefault((e["kind"], e["pc"], e["d64"]), e)
    ul = [uniq[k] for k in sorted(uniq)]
    exact = [e for e in ul if tm.match_distance.get(("F:" if e["kind"] == "flat" else "") + e["pc"], 1) <= 0.02
             and not e["how"].startswith(("role", "table:"))]
    if exact:
        # identical Doom 64 art re-imported under another name: listed, not drawn
        with open(os.path.join(od, "_exact_matches.txt"), "w") as f:
            for e in exact:
                f.write("%s%s -> %s\n" % ("F:" if e["kind"] == "flat" else "", e["pc"], e["d64"]))
        ul = [e for e in ul if e not in exact]
    for p in range(0, len(ul), 60):
        path = os.path.join(od, "_all_%d.png" % (p // 60))
        sheet(ul[p:p + 60], path, d64, src, title="%s ALL CHOICES %d" % (cfg["id"], p // 60), d64gain=gain)
        print(path)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--set", required=True)
    ap.add_argument("--source", required=True)
    ap.add_argument("--iwad", action="append", required=True)
    ap.add_argument("--d64", default=os.path.join(HERE, "romdata", "DOOM64.WAD"))
    ap.add_argument("--out", default=os.path.join(HERE, "out", "texreview"))
    a = ap.parse_args()
    review(a.set, a.source, a.iwad, a.d64, a.out)


if __name__ == "__main__":
    main()
