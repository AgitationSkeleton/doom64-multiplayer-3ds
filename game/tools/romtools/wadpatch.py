#!/usr/bin/env python3
"""Small DOOM64.WAD (N64) patches the splitscreen engine needs.

  python wadpatch.py IN.WAD OUT.WAD

- PALPLAY3: a blue player palette (player 4), derived from PALPLAY0 (green) by rotating
  green-dominant colours to blue. Inserted (uncompressed) just before ENDOFWAD so the
  relative palette offsets used by the PLAY sprites are unchanged.
"""
import os
import struct
import sys

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "mapconv"))
from mapconv.d64codec import decode_jaguar  # noqa: E402


def read_wad(data):
    ident, n, ofs = struct.unpack_from("<4sii", data, 0)
    lumps = []
    for i in range(n):
        pos, size, name = struct.unpack_from("<ii8s", data, ofs + 16 * i)
        lumps.append([pos, size, name])
    return ident, lumps


def lump_name(raw):
    return (bytes([raw[0] & 0x7F]) + raw[1:]).rstrip(b"\0").decode("latin1")


def lump_bytes(data, lumps, i):
    pos, size, name = lumps[i]
    if name[0] & 0x80:
        return decode_jaguar(data[pos:lumps[i + 1][0]])[:size]
    return data[pos:pos + size]


def make_blue(pal):
    out = bytearray(pal)
    for j in range(256):
        c = struct.unpack_from(">H", pal, 8 + j * 2)[0]
        r, g, b, a = (c >> 11) & 31, (c >> 6) & 31, (c >> 1) & 31, c & 1
        if g > r + 2 and g > b + 2:          # green armour ramp -> blue
            r, g, b = r // 2, (g + b) // 3, min(31, g + 4)
        struct.pack_into(">H", out, 8 + j * 2, (r << 11) | (g << 6) | (b << 1) | a)
    return bytes(out)


def patch(data):
    ident, lumps = read_wad(data)
    names = [lump_name(l[2]) for l in lumps]
    if "PALPLAY3" in names:
        return data
    blue = make_blue(lump_bytes(data, lumps, names.index("PALPLAY0")))

    end = names.index("ENDOFWAD")
    # rebuild: all lump data up to ENDOFWAD's position, then PALPLAY3, then the rest
    split = lumps[end][0]
    body = bytearray(data[:split])
    while len(body) % 8:
        body.append(0)
    newpos = len(body)
    body += blue
    while len(body) % 8:
        body.append(0)
    shift = len(body) - split
    tail = data[split:struct.unpack_from("<i", data, 8)[0]]
    body += tail
    for l in lumps[end:]:
        l[0] += shift
    lumps.insert(end, [newpos, len(blue), b"PALPLAY3"])
    while len(body) % 4:
        body.append(0)
    dirofs = len(body)
    for pos, size, name in lumps:
        body += struct.pack("<ii8s", pos, size, name)
    struct.pack_into("<4sii", body, 0, ident, len(lumps), dirofs)
    return bytes(body)


if __name__ == "__main__":
    src = open(sys.argv[1], "rb").read()
    open(sys.argv[2], "wb").write(patch(src))
    print("wrote", sys.argv[2])
