#!/usr/bin/env python3
"""Doom 64 ROM helpers: normalise byte order, identify region, extract game data and boot code.

Port of DOOM64-RE's Tools/dm64ex.c (offset table by [GEC]) plus a few extras the
build and the patcher need. Never commit the outputs: they are Nintendo/Midway data.

  python d64rom.py extract ROM OUTDIR     -> DOOM64.WAD/WMD/WSD/WDD + boot6102.bin
  python d64rom.py info ROM
"""
import hashlib
import os
import sys

# region index: 0 USA, 1 EUR, 2 JAP, 3 USA rev 1   (from dm64ex.c)
REGION_NAMES = ["USA", "EUR", "JAP", "USA rev1"]
OFFSETS = {
    "DOOM64.WAD": ([0x63D10, 0x63F60, 0x64580, 0x63DC0], [0x5D18B0, 0x5D6CDC, 0x5D8478, 0x5D301C]),
    "DOOM64.WMD": ([0x6355C0, 0x63AC40, 0x63CA00, 0x636DE0], [0xB9E0] * 4),
    "DOOM64.WSD": ([0x640FA0, 0x646620, 0x6483E0, 0x6427C0], [0x142F8] * 4),
    "DOOM64.WDD": ([0x6552A0, 0x65A920, 0x65C6E0, 0x656AC0], [0x1716C4] * 4),
}


def load_z64(path):
    """Return ROM bytes in big-endian (.z64) order regardless of input format."""
    d = bytearray(open(path, "rb").read())
    magic = bytes(d[:4])
    if magic == b"\x80\x37\x12\x40":
        pass
    elif magic == b"\x37\x80\x40\x12":  # .v64, byte-swapped 16-bit
        d[0::2], d[1::2] = d[1::2], d[0::2]
    elif magic == b"\x40\x12\x37\x80":  # .n64, little-endian 32-bit
        for i in range(0, len(d) - 3, 4):
            d[i:i + 4] = d[i:i + 4][::-1]
    else:
        raise ValueError("not an N64 ROM: %s" % path)
    return bytes(d)


def region_of(rom):
    name = rom[0x20:0x26]
    if name not in (b"Doom64", b"DOOM64"):
        raise ValueError("not a Doom 64 ROM (internal name %r)" % rom[0x20:0x34])
    c = rom[0x3E]
    if c == 0x45:
        if rom[0x10] == 0xA8:
            return 0
        if rom[0x10] == 0x42:
            return 3
        raise ValueError("unknown USA revision")
    if c == 0x50:
        return 1
    if c == 0x4A:
        return 2
    raise ValueError("unknown region byte 0x%02X" % c)


def extract(rom_path, outdir):
    rom = load_z64(rom_path)
    r = region_of(rom)
    os.makedirs(outdir, exist_ok=True)
    for name, (offs, sizes) in OFFSETS.items():
        o, s = offs[r], sizes[r]
        with open(os.path.join(outdir, name), "wb") as f:
            f.write(rom[o:o + s])
    with open(os.path.join(outdir, "boot6102.bin"), "wb") as f:
        f.write(rom[0x40:0x1000])
    return r


def main(argv):
    if len(argv) < 3:
        print(__doc__)
        return 1
    cmd, rom = argv[1], argv[2]
    if cmd == "info":
        d = load_z64(rom)
        print("region:", REGION_NAMES[region_of(d)], " md5(z64):", hashlib.md5(d).hexdigest())
    elif cmd == "extract":
        r = extract(rom, argv[3])
        print("extracted", REGION_NAMES[r], "data to", argv[3])
    else:
        print(__doc__)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
