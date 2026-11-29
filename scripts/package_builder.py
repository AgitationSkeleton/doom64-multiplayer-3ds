#!/usr/bin/env python3
"""Make the builder release zip: dist/doom64-3ds-builder-<version>.zip

  python scripts/package_builder.py [--dist DIR]

Only git-tracked files go in. The zip keeps the repository layout (tools/builder, game/tools/...) so the scripts
find each other, and adds a double-clickable "Doom 64 3DS Builder.pyw" launcher at the top. A content check refuses
ROMs, game data and anything big outside the allowlist, so a mistake fails the build instead of shipping.
"""
import argparse
import os
import re
import subprocess
import sys
import zipfile

ROOT = os.path.normpath(os.path.join(os.path.dirname(os.path.abspath(__file__)), ".."))
sys.path.insert(0, os.path.join(ROOT, "tools", "builder"))
from version3ds import VERSION  # noqa: E402

INCLUDE = ["tools/builder/build3ds.py", "tools/builder/builder_gui.py", "tools/builder/ctrpack.py",
           "tools/builder/version3ds.py", "tools/builder/README.md", "tools/builder/engine/",
           "game/tools/patcher/patch.py", "game/tools/patcher/version.py", "game/tools/patcher/data/",
           "game/tools/romtools/d64rom.py", "game/tools/romtools/n64crc.py", "game/tools/romtools/wadpatch.py",
           "game/tools/mapconv/mapconv/", "game/tools/mapconv/data/",
           "LICENSE", "CHANGELOG.md", "CONTRIBUTORS.md", "docs/CONTROLS.md"]
ALLOWED_BINARIES = {"game/tools/patcher/data/limewar_maps.wad": 2 << 20,
                    "tools/builder/engine/engine.3dsx": 4 << 20, "tools/builder/engine/engine.cia": 4 << 20}
FORBIDDEN = re.compile(r"\.(z64|v64|n64|rom|wad|wmd|wsd|wdd|pk3|pk7|ipk3|zip|7z|bps|ips|o|a|elf|exe|dll|3dsx|cia)$",
                       re.I)
LAUNCHER = '''import os, sys
sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "tools", "builder"))
import builder_gui
sys.exit(builder_gui.main([]))
'''


def tracked(paths):
    out = subprocess.check_output(["git", "ls-files", "-z", "--"] + paths, cwd=ROOT).decode().split("\0")
    return sorted(f for f in out if f and "__pycache__" not in f)


def audit(files):
    bad = []
    for f in files:
        size = os.path.getsize(os.path.join(ROOT, f))
        if f in ALLOWED_BINARIES:
            if size > ALLOWED_BINARIES[f]:
                bad.append("%s is unexpectedly large (%d bytes)" % (f, size))
        elif FORBIDDEN.search(f):
            bad.append("%s: file type not allowed in a release" % f)
        elif size > 1 << 20:
            bad.append("%s: over 1 MB" % f)
    return bad


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--dist", default=os.path.join(ROOT, "dist"))
    a = ap.parse_args()
    files = tracked(INCLUDE)
    for f in ("tools/builder/engine/engine.3dsx", "tools/builder/engine/engine.cia",
              "tools/builder/engine/manifest.json", "game/tools/patcher/data/limewar_maps.wad", "LICENSE"):
        if f not in files:
            raise SystemExit("%s is not tracked by git" % f)
    bad = audit(files)
    if bad:
        raise SystemExit("refusing to package:\n  " + "\n  ".join(bad))
    os.makedirs(a.dist, exist_ok=True)
    top = "doom64-3ds-builder-%s" % VERSION
    out = os.path.join(a.dist, top + ".zip")
    with zipfile.ZipFile(out, "w", zipfile.ZIP_DEFLATED) as z:
        for f in files:
            z.write(os.path.join(ROOT, f), "%s/%s" % (top, f))
        z.writestr("%s/Doom 64 3DS Builder.pyw" % top, LAUNCHER)
        z.writestr("%s/README.md" % top, open(os.path.join(ROOT, "tools", "builder", "README.md"),
                                              encoding="utf-8").read())
    print("wrote %s (%d files)" % (out, len(files) + 2))


if __name__ == "__main__":
    main()
