#!/usr/bin/env python3
"""Build the one-file Windows builder, dist/doom64-3ds-builder-<version>.exe, with PyInstaller.

  pip install pyinstaller
  python tools/builder/build_exe.py [--dist DIR]

The .exe runs builder_gui.py and bundles engine/ (the prebuilt .3dsx and .cia without data), the N64 patcher's
data (LIMEWAR pack-in, precomputed things), the git-tracked files of game/tools/mapconv/data, and the Python modules
of tools/builder, game/tools/patcher, game/tools/romtools and game/tools/mapconv. No game data is bundled.
PyInstaller's work files go to a temporary folder, which is deleted afterwards.
"""
import argparse
import os
import shutil
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.normpath(os.path.join(HERE, "..", ".."))
GT = os.path.join(ROOT, "game", "tools")
sys.path.insert(0, HERE)
from version3ds import VERSION  # noqa: E402


def tracked(path):
    out = subprocess.check_output(["git", "ls-files", "-z", "--", path], cwd=ROOT).decode().split("\0")
    return [f for f in out if f]


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--dist", default=os.path.join(ROOT, "dist"))
    a = ap.parse_args()
    a.dist = os.path.abspath(a.dist)
    try:
        import PyInstaller  # noqa: F401
    except ImportError:
        raise SystemExit("PyInstaller is not installed: pip install pyinstaller")
    need = [os.path.join(HERE, "engine", n) for n in ("engine.3dsx", "engine.cia", "manifest.json")] + \
           [os.path.join(GT, "patcher", "data", n) for n in ("limewar_maps.wad", "original_things.json")]
    for f in need:
        if not os.path.isfile(f):
            raise SystemExit("missing %s" % f)

    sep = os.pathsep
    datas = [(need[0], "engine"), (need[1], "engine"), (need[2], "engine"), (need[3], "data"), (need[4], "data")]
    for f in tracked("game/tools/mapconv/data"):
        rel = os.path.relpath(os.path.dirname(f), "game/tools/mapconv")
        datas.append((os.path.join(ROOT, f), rel))

    name = "doom64-3ds-builder-%s" % VERSION
    work = tempfile.mkdtemp(prefix="d64mp3ds_pyi_")
    try:
        cmd = [sys.executable, "-m", "PyInstaller", "--noconfirm", "--clean", "--onefile", "--windowed",
               "--name", name, "--distpath", a.dist, "--workpath", os.path.join(work, "build"), "--specpath", work,
               "--paths", HERE, "--paths", os.path.join(GT, "patcher"), "--paths", os.path.join(GT, "romtools"),
               "--paths", os.path.join(GT, "mapconv"),
               "--collect-submodules", "mapconv", "--hidden-import", "patch", "--hidden-import", "build3ds",
               "--hidden-import", "ctrpack", "--hidden-import", "version", "--hidden-import", "version3ds"]
        for src, dst in datas:
            cmd += ["--add-data", "%s%s%s" % (src, sep, dst)]
        cmd.append(os.path.join(HERE, "builder_gui.py"))
        subprocess.check_call(cmd, cwd=work)
    finally:
        shutil.rmtree(work, ignore_errors=True)
    print("built %s" % os.path.join(a.dist, name + (".exe" if os.name == "nt" else "")))


if __name__ == "__main__":
    main()
