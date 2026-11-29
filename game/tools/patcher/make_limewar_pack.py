#!/usr/bin/env python3
"""Regenerate data/limewar_maps.wad, the LIMEWAR pack-in, from the map converter's output.

The pack holds the 11 LIMEWAR deathmatch levels (by Vio) already converted to Doom 64 map lumps
(MAP40-MAP50, D64-compressed, exactly as they go into DOOM64.WAD), the LIMEWAR block of the MPINFO
episode table, and a PACKINFO text lump that records where it came from. It contains no Doom 64 or
Doom 2 game data: only level geometry, things and texture indices.

Converted lumps refer to textures by index into the Doom 64 (USA) DOOM64.WAD. The patcher only accepts
that exact ROM (MD5 check), so lumps converted once are valid for every user.

  python make_limewar_pack.py                 # pack tools/mapconv/out/limewar (after `mapconv.py buildwad`
                                              #   or `mapconv.py convert --set limewar`)
  python make_limewar_pack.py --check         # exit 1 if data/limewar_maps.wad differs from out/limewar
  python make_limewar_pack.py --convert LIMEWAR.wad [--d64 tools/mapconv/romdata/DOOM64.WAD]
                                              # run the converter first (into a temp folder), then pack

Run it after every converter change that affects LIMEWAR, then test and commit data/limewar_maps.wad.
"""
import argparse
import hashlib
import json
import os
import shutil
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.normpath(os.path.join(HERE, "..", ".."))
MAPCONV = os.path.join(ROOT, "tools", "mapconv")
sys.path.insert(0, MAPCONV)

from mapconv.wad import Wad, Lump   # noqa: E402

PACK = os.path.join(HERE, "data", "limewar_maps.wad")
DEFAULT_OUT = os.path.join(MAPCONV, "out", "limewar")
SET_CFG = os.path.join(MAPCONV, "data", "sets", "limewar.json")
FIRST, LAST = 40, 50


def git_info():
    """Last commit that touched tools/mapconv, plus whether the converter has uncommitted changes."""
    try:
        h = subprocess.check_output(["git", "log", "-1", "--format=%h", "--", "tools/mapconv"],
                                    cwd=ROOT, stderr=subprocess.DEVNULL).decode().strip()
        dirty = subprocess.check_output(["git", "status", "--porcelain", "--", "tools/mapconv/mapconv",
                                         "tools/mapconv/data"], cwd=ROOT,
                                        stderr=subprocess.DEVNULL).decode().strip()
        return h + (" (with uncommitted converter changes)" if dirty else "")
    except (OSError, subprocess.CalledProcessError):
        return "unknown"


def mpinfo_block(meta, credit):
    """The LIMEWAR part of MPINFO, in the format tools/mapconv/mapconv/api.py mpinfo_text() writes."""
    lines = ["# " + credit,
             'episode "%s" %d %d %s' % (meta["episode"], meta["first_map"], meta["last_map"], meta["flags"])]
    for e in meta["maps"]:
        nm = e["name"].replace('"', "'")
        lines.append('map %d "%s" music %d next %d secret %d' % (e["mapnum"], nm, e["music"], e["next"], e["secret"]))
    return "\n".join(lines) + "\n"


def build_pack(outdir, commit=None):
    meta = json.load(open(os.path.join(outdir, "limewar.json")))
    cfg = json.load(open(SET_CFG))
    credit = cfg.get("credit") or meta.get("credit", "")
    maps = {e["mapnum"]: e for e in meta["maps"]}
    missing = [n for n in range(FIRST, LAST + 1) if n not in maps]
    if missing:
        raise SystemExit("converter output lacks MAP%s" % ", MAP".join("%02d" % n for n in missing))
    if meta.get("first_map") != FIRST or meta.get("last_map") != LAST:
        raise SystemExit("unexpected map range %s-%s (the engine and patcher expect %d-%d)"
                         % (meta.get("first_map"), meta.get("last_map"), FIRST, LAST))
    errors = {e["lump"]: e["errors"] for e in meta["maps"] if e.get("errors")}
    if errors:
        raise SystemExit("converter reported errors, not packing: %r" % errors)

    lumps, info = [], []
    for n in range(FIRST, LAST + 1):
        e = maps[n]
        name = "MAP%02d" % n
        data = open(os.path.join(outdir, name + ".lmp"), "rb").read()
        raw = bytes([ord(name[0]) | 0x80]) + name[1:].encode("ascii")   # compressed, like MAP01-MAP33
        lumps.append(Lump(name, data, raw, e["size"]["raw"]))
        info.append("%s %-34s %6d bytes (%6d unpacked) sha1 %s" % (
            name, '"%s"' % e["name"], len(data), e["size"]["raw"], hashlib.sha1(data).hexdigest()))
    mp = mpinfo_block(meta, credit)
    head = ["LIMEWAR pack-in for the Doom 64 Splitscreen patcher",
            "Levels by Vio, the romhack author. Eleven unique deathmatch levels converted from Doom 2 to Doom 64.",
            "Level data only (no Doom 2 or Doom 64 game data). Texture numbers refer to Doom 64 (USA) DOOM64.WAD.",
            "Source: %s" % meta.get("source", "LIMEWAR.wad"),
            "Converter: tools/mapconv, commit %s" % (commit or git_info()),
            "Regenerate: python tools/patcher/make_limewar_pack.py",
            ""]
    packinfo = "\n".join(head + info) + "\n"
    wad = Wad("PWAD", [Lump("PACKINFO", packinfo.encode("ascii"))] + lumps +
              [Lump("MPINFO", mp.encode("ascii", "replace"))])
    return wad.to_bytes(align=4), packinfo


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--from", dest="src", default=DEFAULT_OUT, help="converter output folder (default %(default)s)")
    ap.add_argument("--convert", metavar="LIMEWAR_WAD", help="run the converter on this LIMEWAR.wad first")
    ap.add_argument("--d64", default=os.path.join(MAPCONV, "romdata", "DOOM64.WAD"),
                    help="Doom 64 (USA) DOOM64.WAD for --convert (default %(default)s)")
    ap.add_argument("--out", default=PACK, help="pack to write (default %(default)s)")
    ap.add_argument("--commit", help="converter commit to record in PACKINFO (default: from git)")
    ap.add_argument("--check", action="store_true", help="only compare; exit 1 if the pack is out of date")
    a = ap.parse_args()

    tmp = None
    src = a.src
    try:
        if a.convert:
            from mapconv import api
            tmp = tempfile.mkdtemp(prefix="limewar_pack_")
            src = os.path.join(tmp, "limewar")
            api.convert_set("limewar", a.convert, a.d64, outdir=src, preview=False)
        data, packinfo = build_pack(src, a.commit)
    finally:
        if tmp:
            shutil.rmtree(tmp, ignore_errors=True)

    if a.check:
        old = open(a.out, "rb").read() if os.path.exists(a.out) else b""
        # PACKINFO's commit line may differ; compare the map and MPINFO lumps
        def payload(buf):
            w = Wad.from_bytes(buf, n64=True)
            return [(l.rawname, l.size, l.data) for l in w.lumps if l.name != "PACKINFO"]
        try:
            same = payload(old) == payload(data)
        except Exception:
            same = False
        print("%s is %s" % (a.out, "up to date" if same else "OUT OF DATE"))
        sys.exit(0 if same else 1)

    os.makedirs(os.path.dirname(os.path.abspath(a.out)), exist_ok=True)
    with open(a.out, "wb") as f:
        f.write(data)
    print(packinfo)
    print("wrote %s (%d bytes)" % (a.out, len(data)))


if __name__ == "__main__":
    main()
