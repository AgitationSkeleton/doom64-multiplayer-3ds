"""PC map reader: vanilla Doom/Doom 2 binary format and Hexen (ZDoom) binary format."""
import struct

MAP_LUMP_NAMES = ("THINGS", "LINEDEFS", "SIDEDEFS", "VERTEXES", "SEGS", "SSECTORS", "NODES",
                  "SECTORS", "REJECT", "BLOCKMAP", "BEHAVIOR", "SCRIPTS", "LEAFS", "LIGHTS", "MACROS",
                  "GL_VERT", "GL_SEGS", "GL_SSECT", "GL_NODES", "GL_PVS")


def _name(b):
    return b.split(b"\0")[0].decode("latin1").upper()


class PCThing:
    __slots__ = ("tid", "x", "y", "z", "angle", "type", "flags", "special", "args")

    def __init__(self, x, y, angle, type, flags, tid=0, z=0, special=0, args=(0, 0, 0, 0, 0)):
        self.x, self.y, self.angle, self.type, self.flags = x, y, angle, type, flags
        self.tid, self.z, self.special, self.args = tid, z, special, tuple(args)


class PCLine:
    __slots__ = ("v1", "v2", "flags", "special", "tag", "args", "side0", "side1")

    def __init__(self, v1, v2, flags, special, tag, side0, side1, args=(0, 0, 0, 0, 0)):
        self.v1, self.v2, self.flags, self.special, self.tag = v1, v2, flags, special, tag
        self.side0, self.side1, self.args = side0, side1, tuple(args)


class PCSide:
    __slots__ = ("xoff", "yoff", "top", "bottom", "mid", "sector")

    def __init__(self, xoff, yoff, top, bottom, mid, sector):
        self.xoff, self.yoff, self.top, self.bottom, self.mid, self.sector = xoff, yoff, top, bottom, mid, sector


class PCSector:
    __slots__ = ("floorh", "ceilh", "floorpic", "ceilpic", "light", "special", "tag")

    def __init__(self, floorh, ceilh, floorpic, ceilpic, light, special, tag):
        self.floorh, self.ceilh, self.floorpic, self.ceilpic = floorh, ceilh, floorpic, ceilpic
        self.light, self.special, self.tag = light, special, tag


class PCMap:
    def __init__(self, name, fmt):
        self.name = name
        self.format = fmt          # "doom" or "hexen"
        self.things = []
        self.lines = []
        self.sides = []
        self.verts = []            # (x, y) ints
        self.sectors = []
        self.scripts = ""          # Hexen SCRIPTS source if present

    @classmethod
    def from_lumps(cls, name, lumps):
        """lumps: dict name -> bytes for one map."""
        hexen = "BEHAVIOR" in lumps
        m = cls(name, "hexen" if hexen else "doom")
        d = lumps["VERTEXES"]
        m.verts = [struct.unpack_from("<hh", d, i * 4) for i in range(len(d) // 4)]
        d = lumps["SECTORS"]
        for i in range(len(d) // 26):
            fh, ch, fp, cp, li, sp, tg = struct.unpack_from("<hh8s8shhh", d, i * 26)
            m.sectors.append(PCSector(fh, ch, _name(fp), _name(cp), li, sp, tg))
        d = lumps["SIDEDEFS"]
        for i in range(len(d) // 30):
            xo, yo, t, b, mi, sec = struct.unpack_from("<hh8s8s8sh", d, i * 30)
            m.sides.append(PCSide(xo, yo, _name(t), _name(b), _name(mi), sec))
        d = lumps["LINEDEFS"]
        if hexen:
            for i in range(len(d) // 16):
                v1, v2, fl, sp, a0, a1, a2, a3, a4, s0, s1 = struct.unpack_from("<HHHB5BHH", d, i * 16)
                m.lines.append(PCLine(v1, v2, fl, sp, a0, _sn(s0), _sn(s1), (a0, a1, a2, a3, a4)))
        else:
            for i in range(len(d) // 14):
                v1, v2, fl, sp, tg, s0, s1 = struct.unpack_from("<HHHHhHH", d, i * 14)
                m.lines.append(PCLine(v1, v2, fl, sp, tg, _sn(s0), _sn(s1)))
        d = lumps["THINGS"]
        if hexen:
            for i in range(len(d) // 20):
                tid, x, y, z, an, ty, fl, sp, a0, a1, a2, a3, a4 = struct.unpack_from("<hhhhhhHB5B", d, i * 20)
                m.things.append(PCThing(x, y, an, ty, fl, tid, z, sp, (a0, a1, a2, a3, a4)))
        else:
            for i in range(len(d) // 10):
                x, y, an, ty, fl = struct.unpack_from("<hhhhH", d, i * 10)
                m.things.append(PCThing(x, y, an, ty, fl))
        if "SCRIPTS" in lumps:
            m.scripts = lumps["SCRIPTS"].decode("latin1", "replace")
        return m


def _sn(v):
    return -1 if v == 0xFFFF else v


def find_maps(wad):
    """Return list of (mapname, {lumpname: bytes}) for every binary-format map in a WAD."""
    out = []
    names = wad.names()
    i = 0
    while i < len(names):
        if i + 1 < len(names) and names[i + 1] == "THINGS" and wad.lumps[i].size == 0 or (
                i + 1 < len(names) and names[i + 1] == "THINGS"):
            lumps = {}
            j = i + 1
            while j < len(names) and names[j] in MAP_LUMP_NAMES:
                lumps[names[j]] = wad.lumps[j].data
                j += 1
            if all(k in lumps for k in ("THINGS", "LINEDEFS", "SIDEDEFS", "VERTEXES", "SECTORS")):
                out.append((names[i], lumps))
            i = j
        else:
            i += 1
    return out
