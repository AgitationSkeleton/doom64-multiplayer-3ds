#!/usr/bin/env python3
"""Build the one-file Windows patcher, dist/doom64-splitscreen-patcher-<version>.exe, with PyInstaller.

  pip install pyinstaller
  python tools/patcher/build_exe.py [--dist DIR]

The .exe runs patcher_gui.py and bundles:
  - engine/engine.bin and engine/manifest.json;
  - data/limewar_maps.wad;
  - the git-tracked files of tools/mapconv/data;
  - the Python modules of tools/patcher, tools/romtools and tools/mapconv.
No game data is bundled. Only tracked files go in, so stray local outputs (romdata/, out/) can never leak.
PyInstaller's work files go to a temporary folder, which is deleted afterwards. Binaries are never committed:
the release workflow attaches the .exe to the GitHub Release.
"""
import argparse
import os
import shutil
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.normpath(os.path.join(HERE, "..", ".."))
sys.path.insert(0, HERE)
from version import VERSION  # noqa: E402


def tracked(path):
    out = subprocess.check_output(["git", "ls-files", "-z", "--", path], cwd=ROOT).decode().split("\0")
    return [f for f in out if f]


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--dist", default=os.path.join(ROOT, "dist"))
    a = ap.parse_args()
    a.dist = os.path.abspath(a.dist)   # PyInstaller runs in a scratch folder: a relative --dist would land there
    try:
        import PyInstaller  # noqa: F401
    except ImportError:
        raise SystemExit("PyInstaller is not installed: pip install pyinstaller")
    for f in ("engine/engine.bin", "engine/manifest.json", "data/limewar_maps.wad", "data/original_things.json"):
        if not os.path.isfile(os.path.join(HERE, f)):
            raise SystemExit("missing tools/patcher/%s" % f)

    sep = os.pathsep
    datas = ["engine/engine.bin%sengine" % sep, "engine/manifest.json%sengine" % sep,
             "data/limewar_maps.wad%sdata" % sep, "data/original_things.json%sdata" % sep]
    # mapconv looks for its data in <bundle>/data (its package sits at <bundle>/mapconv)
    for f in tracked("tools/mapconv/data"):
        rel = os.path.relpath(os.path.dirname(f), "tools/mapconv")
        datas.append("%s%s%s" % (os.path.join(ROOT, f), sep, rel))

    name = "doom64-splitscreen-patcher-%s" % VERSION
    work = tempfile.mkdtemp(prefix="d64ss_pyi_")
    try:
        cmd = [sys.executable, "-m", "PyInstaller", "--noconfirm", "--clean", "--onefile", "--windowed",
               "--name", name, "--distpath", a.dist, "--workpath", os.path.join(work, "build"),
               "--specpath", work,
               "--paths", HERE, "--paths", os.path.join(ROOT, "tools", "romtools"),
               "--paths", os.path.join(ROOT, "tools", "mapconv"),
               "--collect-submodules", "mapconv", "--hidden-import", "patch"]
        for d in datas:
            src, dst = d.rsplit(sep, 1)
            cmd += ["--add-data", "%s%s%s" % (os.path.join(HERE, src) if not os.path.isabs(src) else src, sep, dst)]
        cmd.append(os.path.join(HERE, "patcher_gui.py"))
        subprocess.check_call(cmd, cwd=work)
    finally:
        shutil.rmtree(work, ignore_errors=True)
    print("built %s" % os.path.join(a.dist, name + (".exe" if os.name == "nt" else "")))


if __name__ == "__main__":
    main()
