#!/usr/bin/env python3
"""Doom 64 Splitscreen patcher.

Builds a playable ROM from YOUR OWN Doom 64 (USA) cartridge dump. No Doom 64 data ships with this tool.

  python patcher_gui.py                        (window)
  python patch.py                              (asks for everything in the console)
  python patch.py --rom "Doom 64 (USA).z64" [--out doom64-splitscreen.z64] [--no-limewar]
                  [--bd64 "C:\\Games\\Brutal Doom 64" | --no-bd64]

What it does:
  1. checks the ROM (original USA release, any byte order: .z64/.v64/.n64; MD5-verified)
  2. takes the game data and the console boot code from it
  3. adds the LIMEWAR deathmatch levels by Vio (episode "Limewar", maps 40-50; already converted, shipped
     in data/limewar_maps.wad) unless --no-limewar, and, if you point it at a Brutal Doom 64 install, converts
     its 9 deathmatch maps (episode "Brutal Doom 64 DM", maps 60-68)
  4. adds co-op and deathmatch starts to the original maps, and a blue palette for player 4
  5. writes a 16 MB ROM (Expansion Pak required for multiplayer)

Nothing is written next to the input ROM except the output you choose; scratch files go to a temporary
folder that is deleted afterwards. No network access, no admin rights.
"""
import argparse
import hashlib
import json
import os
import re
import shutil
import struct
import sys
import tempfile

if getattr(sys, "frozen", False):
    # one-file .exe (build_exe.py): engine/, data/ (pack-in + mapconv data) and the modules are in the bundle
    HERE = TOOLS = getattr(sys, "_MEIPASS", os.path.dirname(sys.executable))
else:
    HERE = os.path.dirname(os.path.abspath(__file__))
    TOOLS = os.path.normpath(os.path.join(HERE, ".."))
sys.path.insert(0, HERE)
sys.path.insert(0, os.path.join(TOOLS, "romtools"))
sys.path.insert(0, os.path.join(TOOLS, "mapconv"))

import d64rom      # noqa: E402
import n64crc      # noqa: E402
import wadpatch    # noqa: E402
from version import VERSION  # noqa: E402

USA_MD5 = "b67748b64a2cc7efd2f3ad4504561e0e"   # Doom 64 (USA) rev 0, big-endian (.z64) order
USA_SIZE = 8 << 20
OUT_NAME = "doom64-splitscreen.z64"
LIMEWAR_PACK = os.path.join(HERE, "data", "limewar_maps.wad")
LIMEWAR_TOOLTIP = "Levels by Vio, the romhack author. Eleven unique deathmatch levels converted from Doom 2 to Doom 64."


class PatchError(Exception):
    """A problem the user can fix (wrong ROM, unwritable output...). The message is shown as is."""


# ---------------------------------------------------------------------------------------------- ROM check

def check_rom(path):
    """Verify that `path` is Doom 64 (USA), original release. Returns (rom_bytes_z64, byte_order).
    Raises PatchError with a message that says what is wrong."""
    if not path:
        raise PatchError("Choose your Doom 64 (USA) ROM first.")
    if not os.path.isfile(path):
        raise PatchError("ROM not found:\n%s" % path)
    size = os.path.getsize(path)
    if size < 0x101000 or size > 64 << 20:
        raise PatchError("This file is not an N64 ROM (%d bytes). The Doom 64 (USA) ROM is 8 MB." % size)
    try:
        with open(path, "rb") as f:
            magic = f.read(4)
        order = {b"\x80\x37\x12\x40": ".z64", b"\x37\x80\x40\x12": ".v64",
                 b"\x40\x12\x37\x80": ".n64"}.get(magic)
        if not order:
            raise PatchError("This file is not an N64 ROM (unknown header). Choose your Doom 64 (USA) dump "
                             "(.z64, .v64 or .n64).")
        rom = d64rom.load_z64(path)
    except OSError as ex:
        raise PatchError("Could not read the ROM:\n%s" % ex)
    name = rom[0x20:0x34].decode("latin1", "replace").strip()
    if rom[0x20:0x34].startswith(b"DOOM64 SPLITSCREEN"):
        raise PatchError("This ROM is already patched (Doom 64 Splitscreen). Choose the original Doom 64 (USA) ROM.")
    try:
        region = d64rom.region_of(rom)
    except ValueError:
        raise PatchError("This is not Doom 64 (the ROM's internal name is \"%s\"). Choose your Doom 64 (USA) ROM."
                         % name)
    if region != 0:
        raise PatchError("This is the %s release of Doom 64. The patcher needs the original USA release "
                         "(NUS-NDME-USA, revision 1.0)." % {1: "European", 2: "Japanese", 3: "USA revision 1.1"}[region])
    md5 = hashlib.md5(rom).hexdigest()
    if md5 != USA_MD5:
        why = ("it is %d bytes instead of 8 MB" % len(rom)) if len(rom) != USA_SIZE else \
            "its contents differ from the known good dump"
        raise PatchError("This looks like Doom 64 (USA), but %s.\n"
                         "MD5 %s, expected %s (in .z64 byte order).\n"
                         "It may be a bad, trimmed or modified dump. Use a clean dump of your cartridge."
                         % (why, md5, USA_MD5))
    return rom, order


def default_output(rom_path):
    """doom64-splitscreen.z64 next to the input ROM."""
    return os.path.join(os.path.dirname(os.path.abspath(rom_path)), OUT_NAME)


def check_output(out_path, rom_path):
    if not out_path:
        raise PatchError("Choose where to save the patched ROM.")
    out_abs = os.path.abspath(out_path)
    if os.path.normcase(out_abs) == os.path.normcase(os.path.abspath(rom_path)) or \
            (os.path.exists(out_abs) and os.path.samefile(out_abs, rom_path)):
        raise PatchError("The output would overwrite your original ROM. Choose another file name.")
    d = os.path.dirname(out_abs)
    if not os.path.isdir(d):
        raise PatchError("The output folder does not exist:\n%s" % d)
    if os.path.isdir(out_abs):
        raise PatchError("The output is a folder. Choose a file name, e.g. %s" % OUT_NAME)
    return out_abs


def find_bd64(path):
    """Accept a BD64 install folder, a folder inside it, or the maps pk3 directly. None if not given."""
    if not path:
        return None
    if os.path.isfile(path):
        return os.path.dirname(os.path.abspath(path))
    if os.path.isdir(path):
        return path
    raise PatchError("Brutal Doom 64 folder not found:\n%s" % path)


# ---------------------------------------------------------------------------------------------- LIMEWAR pack

def load_limewar_pack(path=LIMEWAR_PACK):
    """Return (map lumps MAP40-MAP50 ready for DOOM64.WAD, MPINFO text block) from the pack-in."""
    from mapconv.wad import Wad
    try:
        w = Wad.load(path, n64=True)
    except (OSError, ValueError) as ex:
        raise PatchError("The LIMEWAR level pack is missing or damaged (%s). Re-download the patcher." % ex)
    maps = [l for l in w.lumps if re.fullmatch(r"MAP\d\d", l.name)]
    mp = w.get("MPINFO")
    if len(maps) != 11 or mp is None or not all(l.compressed for l in maps):
        raise PatchError("The LIMEWAR level pack is incomplete. Re-download the patcher.")
    return maps, mp.data.decode("ascii", "replace").replace("\r\n", "\n")


def add_limewar(wad_path, maps, block):
    """Insert the pack's map lumps after MAP33 (before any BD64 maps) and its episode into MPINFO, first."""
    from mapconv.wad import Wad, Lump
    wad = Wad.load(wad_path, n64=True)
    names = wad.names()
    if any(l.name in names for l in maps):
        raise PatchError("internal error: LIMEWAR maps already present")
    at = wad.index("MAP33") + 1
    wad.lumps[at:at] = maps
    i = wad.index("MPINFO")
    old = wad.lumps[i].data.decode("ascii", "replace").replace("\r\n", "\n").split("\n")
    head = 0
    while head < len(old) and old[head].startswith("#"):
        head += 1
    text = "\n".join(old[:head] + [""] + block.rstrip("\n").split("\n") + old[head:])
    wad.lumps[i] = Lump("MPINFO", text.encode("ascii", "replace").replace(b"\n", b"\r\n"))
    wad.save(wad_path, align=4)


def stamp_mpinfo(wad_path, line):
    """Add a comment line (patcher version and options) at the top of MPINFO. The engine skips comments."""
    from mapconv.wad import Wad, Lump
    wad = Wad.load(wad_path, n64=True)
    i = wad.index("MPINFO")
    text = ("# " + line + "\r\n").encode("ascii", "replace") + wad.lumps[i].data
    wad.lumps[i] = Lump("MPINFO", text)
    wad.save(wad_path, align=4)


# ---------------------------------------------------------------------------------------------- build

def align(n, a):
    return (n + a - 1) & ~(a - 1)


class _Progress:
    """Turns the converter's log lines into a 0..100 progress value."""

    def __init__(self, log, progress, bd64):
        self.log, self.cb = log, progress
        self.lo_orig = 35 if bd64 else 12
        self.value = 0

    def set(self, v, msg=None):
        self.value = max(self.value, v)
        if self.cb:
            self.cb(self.value, msg)

    def line(self, text):
        self.log(text)
        m = re.search(r"-> MAP6(\d)", text)
        if m:
            self.set(12 + (int(m.group(1)) + 1) * 23 // 9, "Converting Brutal Doom 64 maps")
        m = re.match(r"\s+MAP(\d\d): \+\d+ starts", text)
        if m:
            self.set(self.lo_orig + int(m.group(1)) * (88 - self.lo_orig) // 32,
                     "Adding multiplayer starts to the original maps")


def load_original_things():
    """The precomputed multiplayer starts and items for the original maps (data/original_things.json, made by
    make_original_things.py), or None: the patcher then places them itself, which takes minutes."""
    try:
        with open(os.path.join(HERE, "data", "original_things.json")) as f:
            return json.load(f)
    except (OSError, ValueError):
        return None


def build_rom(rom_path, out_path, limewar=True, bd64_dir=None, log=print, progress=None, keep_temp=False):
    """Build the patched ROM. Raises PatchError on user-fixable problems. Returns a summary string.

    log(text) gets progress text lines; progress(percent, message_or_None) gets 0..100."""
    p = _Progress(log, progress, bd64_dir)
    p.set(1, "Checking the ROM")
    rom, order = check_rom(rom_path)
    out_path = check_output(out_path, rom_path)
    bd64_dir = find_bd64(bd64_dir)
    log("Doom 64 Splitscreen patcher %s" % VERSION)
    log("ROM OK: Doom 64 (USA), %s byte order" % order)

    try:
        manifest = json.load(open(os.path.join(HERE, "engine", "manifest.json")))
        engine = bytearray(open(os.path.join(HERE, "engine", "engine.bin"), "rb").read())
    except (OSError, ValueError) as ex:
        raise PatchError("The patcher's engine files are missing (%s). Re-download the patcher." % ex)
    lw = load_limewar_pack() if limewar else None

    work = tempfile.mkdtemp(prefix="d64ss_")
    try:
        p.set(5, "Extracting game data")
        for name, (offs, sizes) in d64rom.OFFSETS.items():
            with open(os.path.join(work, name), "wb") as f:
                f.write(rom[offs[0]:offs[0] + sizes[0]])

        from mapconv import api
        built = os.path.join(work, "DOOM64_built.WAD")
        p.set(10, "Adding multiplayer starts to the original maps" if not bd64_dir else "Converting Brutal Doom 64 maps")
        api.build_wad(os.path.join(work, "DOOM64.WAD"), built, None, bd64_dir, log=p.line,
                      original_things=load_original_things())
        if lw:
            log("LIMEWAR: adding MAP40-MAP50 (levels by Vio)")
            add_limewar(built, *lw)
        opts = ["LIMEWAR" if limewar else "no LIMEWAR"] + (["Brutal Doom 64 DM"] if bd64_dir else [])
        stamp_mpinfo(built, "Doom 64 Splitscreen patcher %s (%s)" % (VERSION, ", ".join(opts)))

        p.set(89, "Assembling the ROM")
        wad = wadpatch.patch(open(built, "rb").read())
        boot0, boot1 = manifest["boot_range"]
        engine[boot0:boot1] = rom[boot0:boot1]
        out = bytearray(engine)
        a = manifest["align"]
        for key, name in (("wmd", "DOOM64.WMD"), ("wsd", "DOOM64.WSD"), ("wdd", "DOOM64.WDD")):
            pos = manifest[key]
            if len(out) > pos:
                raise PatchError("internal error: layout overlap at %s" % name)
            out += b"\xFF" * (pos - len(out))
            out += open(os.path.join(work, name), "rb").read()
            out += b"\0" * (align(len(out), a) - len(out))
        pos = manifest["wad"]
        if len(out) != pos:
            raise PatchError("internal error: layout mismatch before the WAD (%x != %x)" % (len(out), pos))
        out += wad
        out += b"\0" * (align(len(out), a) - len(out))

        limit = manifest["rom_size_mb"] << 20
        if len(out) > limit:
            raise PatchError("The ROM would be too large (%d bytes, limit %d MB)." % (len(out), manifest["rom_size_mb"]))
        out += b"\xFF" * (limit - len(out))
        c1, c2 = n64crc.crc6102(out)
        struct.pack_into(">II", out, 0x10, c1, c2)

        p.set(97, "Writing the ROM")
        try:
            with open(out_path, "wb") as f:
                f.write(out)
        except OSError as ex:
            try:
                os.remove(out_path)
            except OSError:
                pass
            raise PatchError("Could not write the output ROM:\n%s" % ex)
    finally:
        if not keep_temp:
            shutil.rmtree(work, ignore_errors=True)
        else:
            log("Kept temporary files in %s" % work)
    p.set(100, "Done")
    summary = "Wrote %s\n(16 MB, %s). Multiplayer needs the Expansion Pak." % (out_path, ", ".join(opts))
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
    ap.add_argument("--out", help="output ROM path (default: %s next to the input ROM)" % OUT_NAME)
    ap.add_argument("--no-limewar", action="store_true", help="leave out the LIMEWAR deathmatch levels")
    ap.add_argument("--bd64", help="Brutal Doom 64 install folder (optional, advanced)")
    ap.add_argument("--no-bd64", action="store_true", help="don't ask for Brutal Doom 64")
    ap.add_argument("--gui", action="store_true", help="open the patcher window")
    ap.add_argument("--keep-temp", action="store_true", help=argparse.SUPPRESS)
    ap.add_argument("--version", action="version", version="Doom 64 Splitscreen patcher %s" % VERSION)
    a = ap.parse_args(argv)

    if a.gui:
        import patcher_gui
        return patcher_gui.main([])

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
        out = a.out or (ask("Output ROM", default_output(rom)) if interactive else default_output(rom))
        build_rom(rom, out, limewar, bd64 or None, keep_temp=a.keep_temp)
    except PatchError as ex:
        print("\nERROR: %s" % ex, file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
