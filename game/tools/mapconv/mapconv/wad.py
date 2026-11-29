"""Minimal WAD reader/writer (little-endian directory, as used by PC Doom and the N64 DOOM64.WAD)."""
import struct


class Lump:
    __slots__ = ("name", "data", "rawname", "size")

    def __init__(self, name, data, rawname=None, size=None):
        self.name = name          # clean name (high bit stripped)
        self.data = data          # bytes as stored in the file
        self.rawname = rawname if rawname is not None else name.encode("ascii")
        self.size = len(data) if size is None else size  # directory size field

    @property
    def compressed(self):
        return bool(self.rawname[:1] and self.rawname[0] & 0x80)

    def __repr__(self):
        return "<Lump %s %d%s>" % (self.name, self.size, " C" if self.compressed else "")


class Wad:
    def __init__(self, ident="PWAD", lumps=None):
        self.ident = ident
        self.lumps = lumps or []

    @classmethod
    def from_bytes(cls, buf, n64=False):
        ident = buf[:4].decode("latin1")
        if ident not in ("IWAD", "PWAD"):
            raise ValueError("not a WAD (ident %r)" % ident)
        n, ofs = struct.unpack_from("<ii", buf, 4)
        ents = [struct.unpack_from("<ii8s", buf, ofs + 16 * i) for i in range(n)]
        lumps = []
        for i, (pos, size, raw) in enumerate(ents):
            raw = raw.split(b"\0")[0]
            name = (bytes([raw[0] & 0x7F]) + raw[1:]) if raw else b""
            name = name.decode("latin1").upper()
            if n64 and raw and raw[0] & 0x80:
                # compressed: stored length runs to the next lump's filepos (W_ReadLump)
                end = ents[i + 1][0] if i + 1 < n else ofs
                data = buf[pos:end]
            else:
                data = buf[pos:pos + size]
            lumps.append(Lump(name, data, raw, size))
        return cls(ident, lumps)

    @classmethod
    def load(cls, path, n64=False):
        with open(path, "rb") as f:
            return cls.from_bytes(f.read(), n64)

    def index(self, name, start=0):
        name = name.upper()
        for i in range(start, len(self.lumps)):
            if self.lumps[i].name == name:
                return i
        return -1

    def get(self, name):
        i = self.index(name)
        return self.lumps[i] if i >= 0 else None

    def names(self):
        return [l.name for l in self.lumps]

    def to_bytes(self, align=4):
        out = bytearray(b"\0" * 12)
        dirent = []
        for l in self.lumps:
            pos = len(out)
            out += l.data
            if align:
                while len(out) % align:
                    out += b"\0"
            dirent.append((pos, l.size, l.rawname))
        ofs = len(out)
        for pos, size, raw in dirent:
            out += struct.pack("<ii8s", pos, size, raw[:8])
        out[0:12] = self.ident.encode("ascii") + struct.pack("<ii", len(self.lumps), ofs)
        return bytes(out)

    def save(self, path, align=4):
        with open(path, "wb") as f:
            f.write(self.to_bytes(align))
