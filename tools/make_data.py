#!/usr/bin/env python3
"""Build the data folder (host and 3DS builds) from the user's own Doom 64 (USA) ROM.

  python tools/make_data.py ROM.z64 OUTDIR [--bd64 "<Brutal Doom 64 dir>"]

Runs the same data steps as the N64 patcher's build_rom (game/tools/patcher/patch.py, read-only, reused): d64rom
extract, mapconv api.build_wad with the precomputed original-map things (and optional BD64 DM maps), the LIMEWAR
pack-in (add_limewar), the MPINFO stamp, then wadpatch.patch. Instead of assembling a ROM it writes
DOOM64.WAD/WMD/WSD/WDD to OUTDIR. The WAD is byte-identical to the one in the N64 ROM.
"""
import argparse
import hashlib
import os
import shutil
import sys
import tempfile

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
TOOLS = os.path.join(ROOT, "game", "tools")
sys.path.insert(0, os.path.join(TOOLS, "romtools"))
sys.path.insert(0, os.path.join(TOOLS, "mapconv"))
sys.path.insert(0, os.path.join(TOOLS, "patcher"))

import d64rom     # noqa: E402
import wadpatch   # noqa: E402

try:
    from patch import USA_MD5   # noqa: E402
except Exception:
    USA_MD5 = None


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("rom")
    ap.add_argument("out")
    ap.add_argument("--bd64", default=None)
    a = ap.parse_args()

    rom = d64rom.load_z64(a.rom)
    region = d64rom.region_of(rom)
    md5 = hashlib.md5(rom).hexdigest()
    if region != 0 or (USA_MD5 and md5 != USA_MD5):
        raise SystemExit("This needs the original Doom 64 (USA) ROM; got %s (md5 %s)."
                         % (d64rom.REGION_NAMES[region], md5))

    import patch as pt   # the patcher's own steps, so this can never drift from the N64 build
    lw = pt.load_limewar_pack()
    work = tempfile.mkdtemp(prefix="d64ss_3ds_")
    try:
        d64rom.extract(a.rom, work)
        print("Converting maps (this takes a minute or two)")
        from mapconv import api
        built = os.path.join(work, "DOOM64_built.WAD")
        bd64 = a.bd64 if a.bd64 and os.path.isdir(a.bd64) else None
        api.build_wad(os.path.join(work, "DOOM64.WAD"), built, None, bd64, original_things=pt.load_original_things())
        pt.add_limewar(built, *lw)
        opts = ["LIMEWAR"] + (["Brutal Doom 64 DM"] if bd64 else [])
        pt.stamp_mpinfo(built, "Doom 64 Splitscreen patcher %s (%s)" % (pt.VERSION, ", ".join(opts)))
        wad = wadpatch.patch(open(built, "rb").read())
        os.makedirs(a.out, exist_ok=True)
        open(os.path.join(a.out, "DOOM64.WAD"), "wb").write(wad)
        for name in ("DOOM64.WMD", "DOOM64.WSD", "DOOM64.WDD"):
            shutil.copy(os.path.join(work, name), os.path.join(a.out, name))
    finally:
        shutil.rmtree(work, ignore_errors=True)
    for name in sorted(os.listdir(a.out)):
        print("  %-12s %9d" % (name, os.path.getsize(os.path.join(a.out, name))))


if __name__ == "__main__":
    main()
