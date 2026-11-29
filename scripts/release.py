#!/usr/bin/env python3
"""Release helper: pre-tag checks and release notes. Never pushes.

  python scripts/release.py check [--tag v1.0.0-beta.1] [--no-engine]
        what CI checks before it publishes (--no-engine skips the engine provenance; the check workflow on ordinary
        pushes uses it, since engine/ is built and committed for releases):
          - the tag matches tools/builder/version3ds.py (semver, pre-release suffix allowed);
          - CHANGELOG.md has a non-empty section for the version;
          - engine/manifest.json matches the engine files and names a commit whose code is identical to this one;
          - no forbidden files are tracked, nothing big or binary outside the allowlist, no personal paths
  python scripts/release.py notes 1.0.0-beta.1
        print that version's CHANGELOG section (the GitHub Release body)
"""
import argparse
import hashlib
import json
import os
import re
import subprocess
import sys

ROOT = os.path.normpath(os.path.join(os.path.dirname(os.path.abspath(__file__)), ".."))
VERSION_PY = os.path.join(ROOT, "tools", "builder", "version3ds.py")
CHANGELOG = os.path.join(ROOT, "CHANGELOG.md")
ENGINE = os.path.join(ROOT, "tools", "builder", "engine")
SEMVER = re.compile(r"^(0|[1-9]\d*)\.(0|[1-9]\d*)\.(0|[1-9]\d*)(-[0-9A-Za-z.]+)?$")
# what the engine is built from: a change here after the engine's commit means the engine is stale
ENGINE_SOURCES = ["Makefile.3ds", "game_sources.txt", "game/doom64", "platform", "shaders", "packaging",
                  "tools/3ds/make_public_art.py"]

FORBIDDEN = re.compile(r"\.(z64|v64|n64|wmd|wsd|wdd|pk3|pk7|ipk3|bps|ips|elf|sav|eep|mpk|smdh|bnr)$",
                       re.I)
ALLOWED = {"game/tools/patcher/data/limewar_maps.wad", "tools/builder/engine/engine.3dsx",
           "tools/builder/engine/engine.cia",
           # inherited from upstream DOOM64-RE (kept as upstream ships them)
           "game/doom64/WESSLIB.o", "game/doom64/Tools/nrdc.exe", "game/doom64/Tools/Doom64Extractor.zip",
           "game/doom64/Tools/Tool64_v1.11.zip"}
BINARY_EXT = re.compile(r"\.(wad|bin|o|exe|zip|7z|dll|3dsx|cia|cxi|app)$", re.I)
PERSONAL = re.compile(r"[A-Za-z]:[\\/]+Users[\\/]+(?!you\b|<)|\b(?:192\.168|10\.\d+\.\d+)\.\d+\b")


def git(*args):
    return subprocess.check_output(["git"] + list(args), cwd=ROOT).decode()


def read_version():
    return re.search(r'VERSION\s*=\s*"([^"]+)"', open(VERSION_PY).read()).group(1)


def changelog_section(text, version):
    m = re.search(r"^## \[%s\][^\n]*\n(.*?)(?=^## \[|^\[[^\]]+\]: |\Z)" % re.escape(version), text, re.M | re.S)
    return m.group(1).strip() if m else None


def cmd_notes(a):
    sec = changelog_section(open(CHANGELOG, encoding="utf-8").read(), a.version.lstrip("v"))
    if not sec:
        raise SystemExit("no CHANGELOG section for %s" % a.version)
    print(sec)


def cmd_check(a):
    bad = []
    v = read_version()
    if not SEMVER.match(v):
        bad.append("version %r is not semver" % v)
    if a.tag and a.tag != "v" + v:
        bad.append("tag %s does not match version.py (%s)" % (a.tag, v))
    if not changelog_section(open(CHANGELOG, encoding="utf-8").read(), v):
        bad.append("CHANGELOG.md has no section for %s" % v)

    if not a.no_engine:
        try:
            man = json.load(open(os.path.join(ENGINE, "manifest.json")))
            for n, h in man["sha256"].items():
                if hashlib.sha256(open(os.path.join(ENGINE, n), "rb").read()).hexdigest() != h:
                    bad.append("engine/%s does not match its manifest" % n)
            if man.get("variant") != "release":
                bad.append("the engine is a %s build" % man.get("variant"))
            if man.get("dirty"):
                bad.append("the engine was built from a tree with uncommitted changes")
            diff = git("diff", "--name-only", man["source"], "HEAD", "--", *ENGINE_SOURCES).split()
            if diff:
                bad.append("the engine is older than these changes (rebuild it): %s" % ", ".join(diff[:8]))
        except (OSError, ValueError, KeyError, subprocess.CalledProcessError) as ex:
            bad.append("engine manifest: %s" % ex)

    for f in git("ls-files").split("\n"):
        if not f:
            continue
        p = os.path.join(ROOT, f)
        if f in ALLOWED:
            continue
        if FORBIDDEN.search(f):
            bad.append("forbidden file tracked: %s" % f)
        elif BINARY_EXT.search(f) or (os.path.isfile(p) and os.path.getsize(p) > (1 << 20) and not f.endswith(".png")):
            bad.append("binary or big file outside the allowlist: %s" % f)
        elif os.path.isfile(p) and not f.endswith((".png", ".jpg")):
            try:
                text = open(p, encoding="utf-8", errors="ignore").read()
            except OSError:
                continue
            if PERSONAL.search(text):
                bad.append("personal path or address in %s" % f)
    if bad:
        raise SystemExit("release check failed:\n  " + "\n  ".join(bad))
    print("release check OK (version %s)" % v)


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = ap.add_subparsers(dest="cmd", required=True)
    c = sub.add_parser("check")
    c.add_argument("--tag")
    c.add_argument("--no-engine", action="store_true")
    n = sub.add_parser("notes")
    n.add_argument("version")
    a = ap.parse_args()
    {"check": cmd_check, "notes": cmd_notes}[a.cmd](a)


if __name__ == "__main__":
    sys.exit(main())
