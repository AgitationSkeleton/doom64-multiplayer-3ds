#!/usr/bin/env python3
"""Make the builder's engine files (tools/builder/engine/) from a finished scripts/build_3ds.ps1 run.

  python scripts/make_engine.py [--allow-variant testhooks]

  engine.3dsx    build/3ds/d64mp.elf through 3dsxtool with the icon and no RomFS
  engine.cia     the Slim CIA (makerom; its placeholder RomFS is what the builder replaces)
  manifest.json  build id, source commits, variant, SHA-256 of both

The 3DS toolchain may be redistributed in this form: the programs are this project's code linked with libctru and
citro3d (zlib licence). No game data is in either file (the Slim CIA's RomFS holds one text file).
"""
import argparse
import hashlib
import json
import os
import shutil
import subprocess
import sys

ROOT = os.path.normpath(os.path.join(os.path.dirname(os.path.abspath(__file__)), ".."))
OUT = os.path.join(ROOT, "tools", "builder", "engine")


def git(*args, cwd=ROOT):
    return subprocess.check_output(["git"] + list(args), cwd=cwd).decode().strip()


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--allow-variant", default="release", help="accept this build variant (tests only)")
    ap.add_argument("--devkitpro", default=os.environ.get("DEVKITPRO_ROOT", r"C:\devkitPro"))
    a = ap.parse_args()

    variant = open(os.path.join(ROOT, "build", "3ds", "variant.txt")).read().strip()
    if variant != a.allow_variant:
        raise SystemExit("build/3ds is a %s build; build a release (scripts/build_3ds.ps1 without -Dev/-TestHooks)"
                         % variant)
    slims = [os.path.join(ROOT, d, "Doom64MP-Slim.cia") for d in ("dist", os.path.join("deploy", "3ds"))]
    slims = [p for p in slims if os.path.isfile(p)]
    if not slims:
        raise SystemExit("no Doom64MP-Slim.cia in dist/ or deploy/3ds/: run scripts/build_3ds.ps1 (with CIAs)")
    slim = max(slims, key=os.path.getmtime)
    elf = os.path.join(ROOT, "build", "3ds", "d64mp.elf")
    if os.path.getmtime(slim) < os.path.getmtime(elf):
        raise SystemExit("the Slim CIA is older than the ELF: rebuild with scripts/build_3ds.ps1")

    # the tree's state before this writes the engine files (the previous engine is tracked: it would read as a change)
    build = git("describe", "--always", "--dirty") + "-" + git("rev-parse", "--short", "HEAD", cwd=os.path.join(ROOT, "game"))
    dirty = bool(git("status", "--porcelain", "--untracked-files=no"))

    os.makedirs(OUT, exist_ok=True)
    tool = os.path.join(a.devkitpro, "tools", "bin", "3dsxtool" + (".exe" if os.name == "nt" else ""))
    subprocess.check_call([tool, elf, os.path.join(OUT, "engine.3dsx"),
                           "--smdh=" + os.path.join(ROOT, "build", "3ds", "d64mp.smdh")])
    shutil.copyfile(slim, os.path.join(OUT, "engine.cia"))

    sha = {n: hashlib.sha256(open(os.path.join(OUT, n), "rb").read()).hexdigest() for n in ("engine.3dsx", "engine.cia")}
    manifest = {"build": build, "variant": variant,
                "source": git("rev-parse", "HEAD"),
                "dirty": dirty,
                "sha256": sha}
    with open(os.path.join(OUT, "manifest.json"), "w", newline="\n") as f:
        json.dump(manifest, f, indent=2)
        f.write("\n")
    print(json.dumps(manifest, indent=2))


if __name__ == "__main__":
    sys.exit(main())
