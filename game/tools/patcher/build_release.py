#!/usr/bin/env python3
"""Package the engine for the patcher (developer step, run after `make -f Makefile.gcc` in doom64/).

  python build_release.py

Writes, next to this script:
  engine/engine.bin      ROM bytes 0 .. end of code, with the CIC boot code region (0x40-0x1000) zeroed;
                         the patcher copies the boot code from the user's own ROM.
  engine/manifest.json   ROM addresses of the game data segments (from the linker map), sizes, the patcher
                         version, and the git commit the engine was built from (source_commit). source_dirty
                         is true if doom64/ had uncommitted changes; a release must not have that.

The LIMEWAR pack-in (data/limewar_maps.wad) is made separately by make_limewar_pack.py.
"""
import argparse
import json
import os
import re
import subprocess
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.normpath(os.path.join(HERE, "..", ".."))
BUILD = os.path.join(ROOT, "doom64", "build")


def symbols(mapfile):
    text = open(mapfile).read()
    out = {}
    for name in ("_doom64_wmdSegmentRomStart", "_doom64_wsdSegmentRomStart",
                 "_doom64_wddSegmentRomStart", "_doom64_wadSegmentRomStart",
                 "_codeSegmentRomEnd"):
        m = re.search(r"^\s+0x([0-9a-f]+)\s+" + name + r"\s*=?", text, re.M) or \
            re.search(r"0x([0-9a-f]+)\s+" + name, text)
        if not m:
            raise SystemExit("symbol %s not found in %s" % (name, mapfile))
        out[name] = int(m.group(1), 16)
    return out


def git(*args):
    try:
        return subprocess.check_output(["git"] + list(args), cwd=ROOT, stderr=subprocess.DEVNULL).decode().strip()
    except (OSError, subprocess.CalledProcessError):
        return ""


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--build", default=BUILD, help="engine build folder (default %(default)s)")
    a = ap.parse_args()
    sys.path.insert(0, HERE)
    from version import VERSION

    sym = symbols(os.path.join(a.build, "doom64.map"))
    rom = bytearray(open(os.path.join(a.build, "doom64.z64"), "rb").read())
    end = sym["_codeSegmentRomEnd"]
    if end > sym["_doom64_wmdSegmentRomStart"]:
        raise SystemExit("code overlaps the data area")

    engine = rom[:end]
    engine[0x40:0x1000] = b"\0" * (0x1000 - 0x40)   # CIC boot code comes from the user's ROM

    os.makedirs(os.path.join(HERE, "engine"), exist_ok=True)
    open(os.path.join(HERE, "engine", "engine.bin"), "wb").write(engine)
    manifest = {
        "engine_size": end,
        "boot_range": [0x40, 0x1000],
        "wmd": sym["_doom64_wmdSegmentRomStart"],
        "wsd": sym["_doom64_wsdSegmentRomStart"],
        "wdd": sym["_doom64_wddSegmentRomStart"],
        "wad": sym["_doom64_wadSegmentRomStart"],
        "align": 16,
        "rom_size_mb": 16,
        "version": VERSION,
        "source_commit": git("rev-parse", "HEAD"),
        "source_dirty": bool(git("status", "--porcelain", "--", "doom64")),
    }
    json.dump(manifest, open(os.path.join(HERE, "engine", "manifest.json"), "w"), indent=2)
    print("engine.bin %d bytes; manifest: version %s, commit %s%s" % (
        end, VERSION, manifest["source_commit"][:10] or "unknown",
        " (doom64/ HAS UNCOMMITTED CHANGES: not for a release)" if manifest["source_dirty"] else ""))


if __name__ == "__main__":
    main()
