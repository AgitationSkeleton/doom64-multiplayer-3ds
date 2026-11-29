#!/usr/bin/env python3
"""Precompute the multiplayer starts and deathmatch items the patcher adds to the original maps (developer step).

  python make_original_things.py ROM|DOOM64.WAD        writes data/original_things.json
  python make_original_things.py ROM|DOOM64.WAD --check exit 1 if data/original_things.json is out of date

Placing them takes several minutes (a reachability analysis per map); the result only depends on the original
WAD, so the patcher ships it and applies it in seconds. Run this again after any change to the start placer
(tools/mapconv/mapconv/starts.py, spawncheck.py, reach.py, clearance.py) or the item placer (dmitems.py).
The file holds thing positions, types and flags only; no game data.
"""
import argparse
import json
import os
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.normpath(os.path.join(HERE, "..", ".."))
sys.path.insert(0, os.path.join(ROOT, "tools", "mapconv"))
sys.path.insert(0, os.path.join(ROOT, "tools", "romtools"))
OUT = os.path.join(HERE, "data", "original_things.json")


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("source", help="your Doom 64 (USA) ROM, or a DOOM64.WAD extracted from it")
    ap.add_argument("--check", action="store_true")
    a = ap.parse_args()

    from mapconv import origthings
    src = a.source
    tmp = None
    if not src.lower().endswith(".wad"):
        import d64rom
        rom = d64rom.load_z64(src)
        offs, sizes = d64rom.OFFSETS["DOOM64.WAD"]
        tmp = tempfile.mkdtemp(prefix="d64ss_ot_")
        src = os.path.join(tmp, "DOOM64.WAD")
        with open(src, "wb") as f:
            f.write(rom[offs[0]:offs[0] + sizes[0]])
    try:
        data = origthings.make(src)
    finally:
        if tmp:
            import shutil
            shutil.rmtree(tmp, ignore_errors=True)
    text = json.dumps(data, indent=0, separators=(",", ":"), sort_keys=True) + "\n"
    if a.check:
        old = open(OUT).read() if os.path.isfile(OUT) else ""
        if old != text:
            print("data/original_things.json is out of date: run make_original_things.py")
            return 1
        print("data/original_things.json is up to date")
        return 0
    with open(OUT, "w", newline="\n") as f:
        f.write(text)
    print("wrote %s (%d maps, %d bytes)" % (OUT, len(data["maps"]), len(text)))
    return 0


if __name__ == "__main__":
    sys.exit(main())
