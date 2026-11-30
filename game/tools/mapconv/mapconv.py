#!/usr/bin/env python3
"""mapconv CLI - PC Doom/Doom 2/Hexen-format maps -> Doom 64 (N64) map lumps.

  python mapconv.py convert  --set limewar --source LIMEWAR.wad --d64 DOOM64.WAD --out out/limewar
  python mapconv.py convert  --set bd64    --source "<BD64 dir>" --d64 DOOM64.WAD --out out/bd64
  python mapconv.py buildwad --d64 DOOM64.WAD --out out/DOOM64.WAD --limewar LIMEWAR.wad [--bd64 "<BD64 dir>"]
  python mapconv.py starts   --d64 DOOM64.WAD --out out/doom64_starts [--maps MAP01,MAP02]
  python mapconv.py validate --d64 DOOM64.WAD [--wad other.wad] [--maps MAP01,...]
  python mapconv.py clearance --wad out/DOOM64.WAD [--maps MAP40,...]  (PC-vs-Doom 64 player fit)
  python mapconv.py report   --out out [--calibrate]  (out/REPORT.md over every <set>.json; originals)
"""
import argparse
import json
import os
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))

from mapconv import api                       # noqa: E402
from mapconv.d64data import D64Data           # noqa: E402
from mapconv.n64map import N64Map             # noqa: E402
from mapconv.wad import Wad                   # noqa: E402
from mapconv.validate import validate         # noqa: E402
from mapconv import limits                    # noqa: E402

HERE = os.path.dirname(os.path.abspath(__file__))
DEFAULT_D64 = os.path.join(HERE, "romdata", "DOOM64.WAD")


def cmd_convert(a):
    meta = api.convert_set(a.set, a.source, a.d64, outdir=a.out, preview=not a.no_preview,
                           place_starts=not a.no_starts, vis=not a.no_vis, auto_colors=a.auto_colors)
    errs = sum(len(e["errors"]) for e in meta["maps"])
    print("%d maps converted, %d structural errors -> %s" % (len(meta["maps"]), errs, a.out))
    return 1 if errs else 0


def cmd_buildwad(a):
    api.build_wad(a.d64, a.out, a.limewar, a.bd64, outdir=a.reports, preview=a.preview,
                  place_original_starts=not a.no_starts, dm_items=not a.no_dm_items)
    return 0


def cmd_starts(a):
    from mapconv.starts import place_starts
    from mapconv.spawncheck import fix_starts, describe
    from mapconv.preview import render_map
    d64 = D64Data(a.d64)
    os.makedirs(a.out, exist_ok=True)
    maps = a.maps.split(",") if a.maps else ["MAP%02d" % i for i in range(1, 33)]
    rep = {}
    for nm in maps:
        m = N64Map.from_lump(d64.wad.get(nm), nm)
        r = place_starts(m, d64=d64, mapname=nm)
        r["fixed"] = fix_starts(m, nm)
        rep[nm] = r
        for f in r["fixed"]:
            print("%s: start %s" % (nm, describe(f)))
        render_map(m, d64, os.path.join(a.out, "%s_starts.png" % nm), marks=r["added"])
        print("%s: existing %s, added %s %s" % (nm, r["existing"], [x["type"] for x in r["added"]],
                                                "; ".join(r["notes"])))
    json.dump(rep, open(os.path.join(a.out, "starts.json"), "w"), indent=1)
    return 0


def cmd_validate(a):
    d64 = D64Data(a.d64)
    w = Wad.load(a.wad or a.d64, n64=True)
    names = a.maps.split(",") if a.maps else [l.name for l in w.lumps
                                               if l.name.startswith("MAP") and l.name[3:].isdigit()]
    bad = 0
    for nm in names:
        t = time.time()
        m = N64Map.from_lump(w.get(nm), nm)
        lb = m.lump_bytes()
        r = validate(m, len(d64.textures))
        vi = limits.visibility_estimate(m) if not a.no_vis else None
        lim = limits.check(m, known_types=api.d64_known_types(), vis=vi)
        bad += len(r["errors"])
        print("%s %s errors=%s warnings=%s limits=%s vis=%s (%.1fs)" % (
            nm, r["stats"], r["errors"], r["warnings"], [x[2] for x in lim],
            vi and (vi["max_subsectors"], vi["max_sprites"]), time.time() - t))
    return 1 if bad else 0


def cmd_clearance(a):
    from mapconv.clearance import check
    w = Wad.load(a.wad, n64=True)
    names = a.maps.split(",") if a.maps else [l.name for l in w.lumps
                                               if l.name.startswith("MAP") and l.name[3:].isdigit()]
    total = 0
    for nm in names:
        t = time.time()
        m = N64Map.from_lump(w.get(nm), nm)
        found = check(m)
        total += len(found)
        print("%s: %d finding(s) (%.1fs)" % (nm, len(found), time.time() - t))
        for f in found:
            print("   %-8s at (%d,%d): %s" % (f["kind"], f["where"][0], f["where"][1], f["detail"]))
    return 1 if total and a.strict else 0


def cmd_report(a):
    from mapconv.report import write_summary, calibrate_originals
    if a.calibrate:
        calibrate_originals(D64Data(a.d64), a.out)
    p = write_summary(a.out)
    print("wrote", p)
    return 0


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = ap.add_subparsers(dest="cmd", required=True)
    c = sub.add_parser("convert")
    c.add_argument("--set", required=True, help="set id (data/sets/<id>.json) or path to a set JSON")
    c.add_argument("--source", required=True, help="source WAD (limewar) or BD64 install dir / pk3")
    c.add_argument("--d64", default=DEFAULT_D64)
    c.add_argument("--out", required=True)
    c.add_argument("--no-preview", action="store_true")
    c.add_argument("--no-starts", action="store_true")
    c.add_argument("--no-vis", action="store_true", help="skip the visibility estimate")
    c.add_argument("--auto-colors", dest="auto_colors", action="store_true", default=None,
                   help="add coloured lighting where the map shows coloured light sources (default: the set's "
                        "\"auto_colors\")")
    c.add_argument("--no-auto-colors", dest="auto_colors", action="store_false")
    c.set_defaults(fn=cmd_convert)
    b = sub.add_parser("buildwad")
    b.add_argument("--d64", default=DEFAULT_D64, help="original N64 DOOM64.WAD")
    b.add_argument("--out", required=True)
    b.add_argument("--limewar")
    b.add_argument("--bd64")
    b.add_argument("--reports", help="directory for metadata/reports/previews")
    b.add_argument("--preview", action="store_true")
    b.add_argument("--no-starts", action="store_true", help="do not add MP starts to the original maps")
    b.add_argument("--no-dm-items", action="store_true",
                   help="do not add deathmatch-only weapons/powerups to the original maps")
    b.set_defaults(fn=cmd_buildwad)
    s = sub.add_parser("starts")
    s.add_argument("--d64", default=DEFAULT_D64)
    s.add_argument("--out", required=True)
    s.add_argument("--maps")
    s.set_defaults(fn=cmd_starts)
    v = sub.add_parser("validate")
    v.add_argument("--d64", default=DEFAULT_D64)
    v.add_argument("--wad")
    v.add_argument("--maps")
    v.add_argument("--no-vis", action="store_true")
    v.set_defaults(fn=cmd_validate)
    k = sub.add_parser("clearance", help="places the PC player reaches that the Doom 64 player cannot")
    k.add_argument("--wad", required=True)
    k.add_argument("--maps")
    k.add_argument("--strict", action="store_true", help="exit 1 when anything is found")
    k.set_defaults(fn=cmd_clearance)
    r = sub.add_parser("report")
    r.add_argument("--out", required=True)
    r.add_argument("--d64", default=DEFAULT_D64)
    r.add_argument("--calibrate", action="store_true", help="also round-trip/validate the original maps")
    r.set_defaults(fn=cmd_report)
    a = ap.parse_args(argv)
    return a.fn(a)


if __name__ == "__main__":
    sys.exit(main())
