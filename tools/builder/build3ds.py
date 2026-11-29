#!/usr/bin/env python3
"""Doom 64 Multiplayer 3DS builder.

Builds the 3DS game from YOUR OWN Doom 64 (USA) cartridge dump. No Doom 64 data ships with this tool.

  python builder_gui.py                          (window)
  python build3ds.py                             (asks for everything in the console)
  python build3ds.py --rom "Doom 64 (USA).z64" [--out FOLDER] [--no-limewar]
                     [--bd64 "C:\\Games\\Brutal Doom 64" | --no-bd64]

What it does:
  1. checks the ROM (original USA release, any byte order: .z64/.v64/.n64; MD5-verified)
  2. takes the game data from it
  3. adds the LIMEWAR deathmatch levels by Vio (episode "Limewar", maps 40-50; already converted, shipped in
     the N64 patcher's data/limewar_maps.wad) unless --no-limewar, and, if you point it at a Brutal Doom 64
     install, converts its 9 deathmatch maps (episode "Brutal Doom 64 DM", maps 60-68)
  4. adds co-op and deathmatch starts to the original maps, and a blue palette for player 4
     (steps 1-4 are the N64 patcher's own code, so both builds get the same levels)
  5. writes Doom64MP.cia (install with FBI) and Doom64MP.3dsx (Homebrew Launcher), with the data inside

Nothing is written next to the input ROM except the two outputs, in the folder you choose; scratch files go to a
temporary folder that is deleted afterwards. No network access, no admin rights.
"""
import argparse
import hashlib
import json
import os
import shutil
import sys
import tempfile

if getattr(sys, "frozen", False):
    # one-file .exe (build_exe.py): engine/, the patcher's data and the modules are in the bundle
    HERE = TOOLS = getattr(sys, "_MEIPASS", os.path.dirname(sys.executable))
    PATCHER = HERE
else:
    HERE = os.path.dirname(os.path.abspath(__file__))
    TOOLS = os.path.normpath(os.path.join(HERE, "..", "..", "game", "tools"))
    PATCHER = os.path.join(TOOLS, "patcher")
sys.path.insert(0, HERE)
sys.path.insert(1, PATCHER)
sys.path.insert(2, os.path.join(TOOLS, "romtools"))
sys.path.insert(3, os.path.join(TOOLS, "mapconv"))

import ctrpack     # noqa: E402
import d64rom      # noqa: E402
import wadpatch    # noqa: E402
import patch as n64patch   # noqa: E402  (the N64 patcher: ROM check, LIMEWAR, Brutal Doom 64, MPINFO)
from version3ds import VERSION  # noqa: E402

PatchError = n64patch.PatchError
LIMEWAR_TOOLTIP = n64patch.LIMEWAR_TOOLTIP
check_rom = n64patch.check_rom
find_bd64 = n64patch.find_bd64
STEM = "Doom64MP"
OUT_FILES = (STEM + ".cia", STEM + ".3dsx")


def default_output(rom_path):
    """The folder of the input ROM."""
    return os.path.dirname(os.path.abspath(rom_path))


def check_output(out_dir):
    if not out_dir:
        raise PatchError("Choose the folder to save the 3DS files in.")
    out_abs = os.path.abspath(out_dir)
    if os.path.isfile(out_abs):
        raise PatchError("The output must be a folder, not a file:\n%s" % out_abs)
    parent = os.path.dirname(out_abs)
    if not os.path.isdir(out_abs) and not os.path.isdir(parent):
        raise PatchError("The output folder does not exist:\n%s" % out_abs)
    return out_abs


def load_engine():
    """The prebuilt programs (engine/): manifest, .3dsx template, .cia template. Checked against the manifest."""
    d = os.path.join(HERE, "engine")
    try:
        manifest = json.load(open(os.path.join(d, "manifest.json")))
        e3dsx = open(os.path.join(d, "engine.3dsx"), "rb").read()
        ecia = open(os.path.join(d, "engine.cia"), "rb").read()
    except (OSError, ValueError) as ex:
        raise PatchError("The builder's engine files are missing (%s). Re-download the builder." % ex)
    for name, blob in (("engine.3dsx", e3dsx), ("engine.cia", ecia)):
        if hashlib.sha256(blob).hexdigest() != manifest.get("sha256", {}).get(name):
            raise PatchError("The builder's %s is damaged. Re-download the builder." % name)
    return manifest, e3dsx, ecia


def build_data(rom, limewar, bd64_dir, work, log, p):
    """The N64 patcher's data steps, writing DOOM64.WAD/WMD/WSD/WDD into `work`. Returns the option names."""
    lw = n64patch.load_limewar_pack() if limewar else None
    p.set(5, "Extracting game data")
    for name, (offs, sizes) in d64rom.OFFSETS.items():
        with open(os.path.join(work, name), "wb") as f:
            f.write(rom[offs[0]:offs[0] + sizes[0]])
    from mapconv import api
    built = os.path.join(work, "DOOM64_built.WAD")
    p.set(10, "Adding multiplayer starts to the original maps" if not bd64_dir else "Converting Brutal Doom 64 maps")
    api.build_wad(os.path.join(work, "DOOM64.WAD"), built, None, bd64_dir, log=p.line,
                  original_things=n64patch.load_original_things())
    if lw:
        log("LIMEWAR: adding MAP40-MAP50 (levels by Vio)")
        n64patch.add_limewar(built, *lw)
    opts = ["LIMEWAR" if limewar else "no LIMEWAR"] + (["Brutal Doom 64 DM"] if bd64_dir else [])
    n64patch.stamp_mpinfo(built, "Doom 64 Multiplayer 3DS builder %s (%s)" % (VERSION, ", ".join(opts)))
    wad = wadpatch.patch(open(built, "rb").read())
    with open(os.path.join(work, "DOOM64.WAD"), "wb") as f:
        f.write(wad)
    return opts


def build_3ds(rom_path, out_dir, limewar=True, bd64_dir=None, log=print, progress=None, keep_temp=False):
    """Build Doom64MP.cia and Doom64MP.3dsx. Raises PatchError on user-fixable problems. Returns a summary.

    log(text) gets progress text lines; progress(percent, message_or_None) gets 0..100."""
    p = n64patch._Progress(log, progress, bd64_dir)
    p.set(1, "Checking the ROM")
    rom, order = check_rom(rom_path)
    out_dir = check_output(out_dir)
    bd64_dir = find_bd64(bd64_dir)
    log("Doom 64 Multiplayer 3DS builder %s" % VERSION)
    log("ROM OK: Doom 64 (USA), %s byte order" % order)
    manifest, e3dsx, ecia = load_engine()
    log("Engine: build %s" % manifest.get("build", "?"))

    work = tempfile.mkdtemp(prefix="d64mp3ds_")
    try:
        opts = build_data(rom, limewar, bd64_dir, work, log, p)
        files = {n: open(os.path.join(work, n), "rb").read()
                 for n in ("DOOM64.WAD", "DOOM64.WMD", "DOOM64.WSD", "DOOM64.WDD")}
        tree = {"data": files}

        p.set(90, "Building the .cia")
        cia = ctrpack.make_cia(ecia, ctrpack.build_romfs(tree, style="makerom"))
        p.set(95, "Building the .3dsx")
        x = ctrpack.make_3dsx(e3dsx, ctrpack.build_romfs(tree))

        p.set(97, "Writing the files")
        os.makedirs(out_dir, exist_ok=True)
        written = []
        try:
            for name, blob in ((OUT_FILES[0], cia), (OUT_FILES[1], x)):
                path = os.path.join(out_dir, name)
                with open(path, "wb") as f:
                    f.write(blob)
                written.append(path)
        except OSError as ex:
            raise PatchError("Could not write the 3DS files:\n%s" % ex)
    finally:
        if not keep_temp:
            shutil.rmtree(work, ignore_errors=True)
        else:
            log("Kept temporary files in %s" % work)
    p.set(100, "Done")
    summary = ("Wrote %s and %s to\n%s\n(%s).\nInstall the .cia with FBI, or copy the .3dsx to sdmc:/3ds/ for the "
               "Homebrew Launcher." % (OUT_FILES[0], OUT_FILES[1], out_dir, ", ".join(opts)))
    log(summary)
    return summary


# ---------------------------------------------------------------------------------------------- CLI

def ask(prompt, default=""):
    try:
        v = input(prompt + (" [%s]" % default if default else "") + ": ").strip().strip('"')
    except EOFError:
        v = ""
    return v or default


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--rom", help="your Doom 64 (USA) ROM")
    ap.add_argument("--out", help="output folder (default: the ROM's folder)")
    ap.add_argument("--no-limewar", action="store_true", help="leave out the LIMEWAR deathmatch levels")
    ap.add_argument("--bd64", help="Brutal Doom 64 install folder (optional, advanced)")
    ap.add_argument("--no-bd64", action="store_true", help="don't ask for Brutal Doom 64")
    ap.add_argument("--gui", action="store_true", help="open the builder window")
    ap.add_argument("--keep-temp", action="store_true", help=argparse.SUPPRESS)
    ap.add_argument("--version", action="version", version="Doom 64 Multiplayer 3DS builder %s" % VERSION)
    a = ap.parse_args(argv)

    if a.gui:
        import builder_gui
        return builder_gui.main([])

    interactive = not a.rom
    try:
        rom = a.rom or ask("Path to your Doom 64 (USA) ROM")
        check_rom(rom)
        limewar = not a.no_limewar
        if interactive and not a.no_limewar:
            limewar = ask("Include the LIMEWAR deathmatch levels (%s) Y/n" % LIMEWAR_TOOLTIP, "y").lower() != "n"
        bd64 = a.bd64
        if bd64 is None and interactive and not a.no_bd64:
            bd64 = ask("Advanced: Brutal Doom 64 install folder for its deathmatch maps (Enter to skip)")
        out = a.out or (ask("Output folder", default_output(rom)) if interactive else default_output(rom))
        build_3ds(rom, out, limewar, bd64 or None, keep_temp=a.keep_temp)
    except PatchError as ex:
        print("\nERROR: %s" % ex, file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
