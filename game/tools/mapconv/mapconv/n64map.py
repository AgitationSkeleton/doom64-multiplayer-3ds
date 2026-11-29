"""Doom 64 (N64) map data: in-memory model, parser and writer.

Layout follows DOOM64-RE p_setup.c / doomdata.h.  Every MAPxx lump in DOOM64.WAD
is itself a small IWAD (compressed as a whole with the D64 codec, high bit set on
the first character of the lump name) holding these lumps, in this order:

  MAPxx(label, 0 bytes) THINGS LINEDEFS SIDEDEFS VERTEXES SEGS SSECTORS NODES
  SECTORS REJECT BLOCKMAP LEAFS LIGHTS MACROS

All integers are little-endian (the engine byte-swaps on load).

  THINGS   14 bytes: x,y,z,angle,type,options,tid           (int16 x7)
  LINEDEFS 16 bytes: v1,v2 (int16), flags (int32), special,tag,side0,side1 (int16)
  SIDEDEFS 12 bytes: xoff,yoff,toptex,bottomtex,midtex,sector (int16)
  VERTEXES  8 bytes: x,y (16.16 fixed int32)
  SEGS     12 bytes: v1,v2,angle(BAM>>16),linedef,side,offset (int16)
  SSECTORS  4 bytes: numsegs,firstseg
  NODES    28 bytes: x,y,dx,dy, bbox[2][4] (top,bottom,left,right), children[2] (0x8000 = subsector)
  SECTORS  24 bytes: floorh,ceilh,floorpic,ceilpic,colors[5] (floor,ceiling,thing,upper wall,lower wall),
                     special,tag,flags
  REJECT   bit matrix ceil(numsectors^2/8)
  BLOCKMAP int16 words: orgx,orgy,width,height, offsets[w*h], lists (0 ... -1)
  LEAFS    per subsector: int16 numverts, then numverts x (int16 vertex, int16 seg or -1)
  LIGHTS    6 bytes: r,g,b,a (uint8), tag (int16) -> referenced by sector colors as 256+index
  MACROS   int16 nummacros, int16 total specials, then per macro:
           int16 count, then (count+1) x (id, tag, special) int16 triples

Texture/flat numbers are indices into the T_START..T_END range of DOOM64.WAD
(walls and flats share one list).  Index >= index(F_SKYA) on a ceiling means sky.
"""
import struct
from .wad import Wad, Lump
from . import d64codec

MAP_LUMPS = ["THINGS", "LINEDEFS", "SIDEDEFS", "VERTEXES", "SEGS", "SSECTORS", "NODES",
             "SECTORS", "REJECT", "BLOCKMAP", "LEAFS", "LIGHTS", "MACROS"]

# line flags (doomdata.h)
ML_BLOCKING = 1
ML_BLOCKMONSTERS = 2
ML_TWOSIDED = 4
ML_DONTPEGTOP = 8
ML_DONTPEGBOTTOM = 16
ML_SECRET = 32
ML_SOUNDBLOCK = 64
ML_DONTDRAW = 128
ML_MAPPED = 256
ML_DRAWMASKED = 0x200
ML_DONTOCCLUDE = 0x400
ML_BLOCKPROJECTILES = 0x800
ML_THINGTRIGGER = 0x1000
ML_SWITCHX02 = 0x2000
ML_SWITCHX04 = 0x4000
ML_SWITCHX08 = 0x8000
ML_CHECKFLOORHEIGHT = 0x10000
ML_SCROLLRIGHT = 0x20000
ML_SCROLLLEFT = 0x40000
ML_SCROLLUP = 0x80000
ML_SCROLLDOWN = 0x100000
ML_BLENDFULLTOP = 0x200000
ML_BLENDFULLBOTTOM = 0x400000
ML_BLENDING = 0x800000
ML_TRIGGERFRONT = 0x1000000
ML_HIDEAUTOMAPTRIGGER = 0x2000000
ML_INVERSEBLEND = 0x4000000

# line special bits
MLU_MACRO = 0x100
MLU_RED = 0x200
MLU_BLUE = 0x400
MLU_YELLOW = 0x800
MLU_CROSS = 0x1000
MLU_SHOOT = 0x2000
MLU_USE = 0x4000
MLU_REPEAT = 0x8000

# sector flags
MS_REVERB = 1
MS_REVERBHEAVY = 2
MS_LIQUIDFLOOR = 4
MS_SYNCSPECIALS = 8
MS_SCROLLFAST = 16
MS_SECRET = 32
MS_DAMAGEX5 = 64
MS_DAMAGEX10 = 128
MS_DAMAGEX20 = 256
MS_HIDESSECTOR = 512
MS_SCROLLCEILING = 1024
MS_SCROLLFLOOR = 2048
MS_SCROLLLEFT = 4096
MS_SCROLLRIGHT = 8192
MS_SCROLLUP = 16384
MS_SCROLLDOWN = 32768

# thing flags
MTF_EASY = 1
MTF_NORMAL = 2
MTF_HARD = 4
MTF_AMBUSH = 8
MTF_MULTI = 16
MTF_SPAWN = 32
MTF_ONTOUCH = 64
MTF_ONDEATH = 128
MTF_SECRET = 256
MTF_NOINFIGHTING = 512
MTF_NODEATHMATCH = 1024
MTF_NONETGAME = 2048


class Thing:
    __slots__ = ("x", "y", "z", "angle", "type", "options", "tid")

    def __init__(self, x=0, y=0, z=0, angle=0, type=0, options=7, tid=0):
        self.x, self.y, self.z, self.angle, self.type, self.options, self.tid = x, y, z, angle, type, options, tid


class Line:
    __slots__ = ("v1", "v2", "flags", "special", "tag", "side0", "side1")

    def __init__(self, v1, v2, flags=0, special=0, tag=0, side0=-1, side1=-1):
        self.v1, self.v2, self.flags, self.special, self.tag, self.side0, self.side1 = v1, v2, flags, special, tag, side0, side1


class Side:
    __slots__ = ("xoff", "yoff", "top", "bottom", "mid", "sector")

    def __init__(self, xoff=0, yoff=0, top=0, bottom=0, mid=0, sector=0):
        self.xoff, self.yoff, self.top, self.bottom, self.mid, self.sector = xoff, yoff, top, bottom, mid, sector


class Sector:
    __slots__ = ("floorh", "ceilh", "floorpic", "ceilpic", "colors", "special", "tag", "flags")

    def __init__(self, floorh=0, ceilh=128, floorpic=0, ceilpic=0, colors=None, special=0, tag=0, flags=0):
        self.floorh, self.ceilh, self.floorpic, self.ceilpic = floorh, ceilh, floorpic, ceilpic
        self.colors = list(colors) if colors else [0, 0, 0, 0, 0]
        self.special, self.tag, self.flags = special, tag, flags


class Seg:
    __slots__ = ("v1", "v2", "angle", "line", "side", "offset")

    def __init__(self, v1, v2, angle, line, side, offset):
        self.v1, self.v2, self.angle, self.line, self.side, self.offset = v1, v2, angle, line, side, offset


class Node:
    __slots__ = ("x", "y", "dx", "dy", "bbox", "children")

    def __init__(self, x, y, dx, dy, bbox, children):
        self.x, self.y, self.dx, self.dy, self.bbox, self.children = x, y, dx, dy, bbox, children


class Light:
    __slots__ = ("r", "g", "b", "a", "tag")

    def __init__(self, r, g, b, a=0, tag=0):
        self.r, self.g, self.b, self.a, self.tag = r, g, b, a, tag


class N64Map:
    """Doom 64 map.  Vertices are kept as 16.16 fixed ints (vx, vy lists)."""

    def __init__(self, name="MAP01"):
        self.name = name
        self.things = []
        self.lines = []
        self.sides = []
        self.vx = []
        self.vy = []
        self.segs = []
        self.ssectors = []     # (numsegs, firstseg)
        self.nodes = []
        self.sectors = []
        self.reject = b""
        self.blockmap = []     # list of int16
        self.leafs = []        # per subsector: list of (vertex, seg)
        self.lights = []
        self.macros = []       # list of list of (id, tag, special); the last triple's id is ignored

    # ---------------------------------------------------------------- parse
    @classmethod
    def from_wad(cls, mwad, name="MAP01"):
        m = cls(name)
        g = {l.name: l.data for l in mwad.lumps}
        d = g["THINGS"]
        for i in range(len(d) // 14):
            m.things.append(Thing(*struct.unpack_from("<7h", d, i * 14)))
        d = g["LINEDEFS"]
        for i in range(len(d) // 16):
            v1, v2, fl, sp, tg, s0, s1 = struct.unpack_from("<hhIHhhh", d, i * 16)
            m.lines.append(Line(v1 & 0xFFFF, v2 & 0xFFFF, fl, sp, tg, s0, s1))
        d = g["SIDEDEFS"]
        for i in range(len(d) // 12):
            m.sides.append(Side(*struct.unpack_from("<6h", d, i * 12)))
        d = g["VERTEXES"]
        for i in range(len(d) // 8):
            x, y = struct.unpack_from("<ii", d, i * 8)
            m.vx.append(x)
            m.vy.append(y)
        d = g["SEGS"]
        for i in range(len(d) // 12):
            v1, v2, an, ln, sd, of = struct.unpack_from("<HHhHhh", d, i * 12)
            m.segs.append(Seg(v1, v2, an, ln, sd, of))
        d = g["SSECTORS"]
        for i in range(len(d) // 4):
            m.ssectors.append(struct.unpack_from("<hh", d, i * 4))
        d = g["NODES"]
        for i in range(len(d) // 28):
            v = struct.unpack_from("<4h8h2H", d, i * 28)
            m.nodes.append(Node(v[0], v[1], v[2], v[3], [list(v[4:8]), list(v[8:12])], [v[12], v[13]]))
        d = g["SECTORS"]
        for i in range(len(d) // 24):
            v = struct.unpack_from("<4h5h3h", d, i * 24)
            m.sectors.append(Sector(v[0], v[1], v[2], v[3], v[4:9], v[9], v[10], v[11] & 0xFFFF))
        m.reject = g["REJECT"]
        d = g["BLOCKMAP"]
        m.blockmap = list(struct.unpack("<%dh" % (len(d) // 2), d[:len(d) // 2 * 2]))
        d = g["LEAFS"]
        p = 0
        while p + 2 <= len(d):
            n = struct.unpack_from("<h", d, p)[0]
            p += 2
            lf = []
            for _ in range(n):
                vv, ss = struct.unpack_from("<Hh", d, p)
                p += 4
                lf.append((vv, ss))
            m.leafs.append(lf)
        d = g["LIGHTS"]
        for i in range(len(d) // 6):
            m.lights.append(Light(*struct.unpack_from("<4Bh", d, i * 6)))
        d = g.get("MACROS", b"")
        if len(d) >= 4:
            nm = struct.unpack_from("<h", d, 0)[0]
            p = 4
            for _ in range(nm):
                cnt = struct.unpack_from("<h", d, p)[0]
                p += 2
                mac = []
                for _ in range(cnt + 1):
                    mac.append(struct.unpack_from("<3h", d, p))
                    p += 6
                m.macros.append(mac)
        return m

    @classmethod
    def from_lump(cls, lump, name=None):
        """Parse a MAPxx lump as stored in DOOM64.WAD (compressed or not)."""
        data = d64codec.decode_d64(lump.data) if lump.compressed else lump.data
        return cls.from_wad(Wad.from_bytes(data), name or lump.name)

    # ---------------------------------------------------------------- write
    def lump_bytes(self):
        out = {}
        out["THINGS"] = b"".join(struct.pack("<7h", t.x, t.y, t.z, t.angle, t.type, t.options, t.tid) for t in self.things)
        out["LINEDEFS"] = b"".join(struct.pack("<HHIHhhh", l.v1, l.v2, l.flags & 0xFFFFFFFF, l.special & 0xFFFF, l.tag,
                                               l.side0, l.side1) for l in self.lines)
        out["SIDEDEFS"] = b"".join(struct.pack("<6h", s.xoff, s.yoff, s.top, s.bottom, s.mid, s.sector) for s in self.sides)
        out["VERTEXES"] = b"".join(struct.pack("<ii", x, y) for x, y in zip(self.vx, self.vy))
        out["SEGS"] = b"".join(struct.pack("<HHhHhh", s.v1, s.v2, s.angle, s.line, s.side, s.offset) for s in self.segs)
        out["SSECTORS"] = b"".join(struct.pack("<hh", n, f) for n, f in self.ssectors)
        out["NODES"] = b"".join(struct.pack("<4h8h2H", n.x, n.y, n.dx, n.dy, *(n.bbox[0] + n.bbox[1]), *n.children)
                                for n in self.nodes)
        out["SECTORS"] = b"".join(struct.pack("<4h5h2hH", s.floorh, s.ceilh, s.floorpic, s.ceilpic, *s.colors,
                                              s.special, s.tag, s.flags & 0xFFFF) for s in self.sectors)
        out["REJECT"] = bytes(self.reject)
        out["BLOCKMAP"] = struct.pack("<%dh" % len(self.blockmap), *self.blockmap)
        lf = bytearray()
        for leaf in self.leafs:
            lf += struct.pack("<h", len(leaf))
            for v, s in leaf:
                lf += struct.pack("<Hh", v, s)
        out["LEAFS"] = bytes(lf)
        out["LIGHTS"] = b"".join(struct.pack("<4Bh", l.r, l.g, l.b, l.a, l.tag) for l in self.lights)
        mc = bytearray(struct.pack("<hh", len(self.macros), sum(len(m) - 1 for m in self.macros)))
        for mac in self.macros:
            mc += struct.pack("<h", len(mac) - 1)
            for trip in mac:
                mc += struct.pack("<3h", *trip)
        if not self.macros:
            mc = bytearray(struct.pack("<hh", 0, 0))
        out["MACROS"] = bytes(mc)
        return out

    def to_wad(self):
        lb = self.lump_bytes()
        w = Wad("IWAD", [Lump(self.name, b"")] + [Lump(n, lb[n]) for n in MAP_LUMPS])
        return w

    def to_raw(self):
        """Uncompressed map WAD bytes (what DecodeD64 must produce)."""
        return self.to_wad().to_bytes(align=4)

    def to_lump(self, compress=True):
        """Return a Lump ready to drop into DOOM64.WAD (name MAPxx, compressed with D64)."""
        raw = self.to_raw()
        if not compress:
            return Lump(self.name, raw)
        enc = d64codec.encode_d64(raw)
        rawname = bytes([ord(self.name[0]) | 0x80]) + self.name[1:].encode("ascii")
        return Lump(self.name, enc, rawname, len(raw))

    # ---------------------------------------------------------------- misc
    def vertex(self, i):
        return self.vx[i] / 65536.0, self.vy[i] / 65536.0

    def memory_estimate(self):
        """Approximate zone memory (bytes) needed at P_SetupLevel, from RE struct sizes."""
        nv, nseg, nsec, nss, nn, nl, ns = (len(self.vx), len(self.segs), len(self.sectors), len(self.ssectors),
                                            len(self.nodes), len(self.lines), len(self.sides))
        nleaf = sum(len(l) for l in self.leafs)
        bm = len(self.blockmap) * 2
        bw, bh = (self.blockmap[2], self.blockmap[3]) if len(self.blockmap) >= 4 else (0, 0)
        raw = len(self.to_raw())
        # sizes of runtime structs in RE r_local.h / p_local.h (32-bit MIPS)
        est = (nv * 12 + nseg * 40 + nsec * 92 + nss * 16 + nn * 56 + nl * 80 + ns * 24 + nleaf * 8 +
               bm + bw * bh * 4 + len(self.reject) + (len(self.lights) + 256) * 8 + len(self.things) * 14 +
               (nl * 2) * 4)
        return est, raw
