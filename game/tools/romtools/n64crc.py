#!/usr/bin/env python3
"""Fix the CIC-6102 boot checksum of a big-endian (.z64) N64 ROM in place (replaces SDK makemask)."""
import struct
import sys

M = 0xFFFFFFFF


def rol(v, n):
    return ((v << n) | (v >> (32 - n))) & M


def crc6102(rom):
    seed = 0xF8CA4DDC
    t1 = t2 = t3 = t4 = t5 = t6 = seed
    words = struct.unpack_from(">%dI" % (0x100000 // 4), rom, 0x1000)
    for d in words:
        if (t6 + d) & M < t6:
            t4 = (t4 + 1) & M
        t6 = (t6 + d) & M
        t3 ^= d
        r = rol(d, d & 0x1F)
        t5 = (t5 + r) & M
        if t2 > d:
            t2 ^= r
        else:
            t2 ^= t6 ^ d
        t1 = (t1 + (t5 ^ d)) & M
    return (t6 ^ t4 ^ t3) & M, (t5 ^ t2 ^ t1) & M


def main(path, pad_mb=0):
    rom = bytearray(open(path, "rb").read())
    if len(rom) < 0x101000:
        rom += b"\xFF" * (0x101000 - len(rom))
    if pad_mb:
        target = pad_mb << 20
        if len(rom) > target:
            raise SystemExit("ROM is %d bytes, larger than %d MB" % (len(rom), pad_mb))
        rom += b"\xFF" * (target - len(rom))
    c1, c2 = crc6102(rom)
    struct.pack_into(">II", rom, 0x10, c1, c2)
    open(path, "wb").write(rom)
    print("CRC1=%08X CRC2=%08X" % (c1, c2))


if __name__ == "__main__":
    main(sys.argv[1], int(sys.argv[2]) if len(sys.argv) > 2 else 0)
