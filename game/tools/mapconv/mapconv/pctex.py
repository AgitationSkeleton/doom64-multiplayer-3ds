"""Read textures/flats (as images) from PC WADs: TEXTURE1/2 + PNAMES composites, flats,
GZDoom-style TX_START/FF_START lumps (Doom patch or PNG)."""
import struct
from . import images


def tex_defs(wad):
    """name -> (w, h, [(patchname, ox, oy)])"""
    pn = wad.get("PNAMES")
    if pn is None:
        return {}
    d = pn.data
    n = struct.unpack_from("<i", d)[0]
    pnames = [d[4 + 8 * i:12 + 8 * i].split(b"\0")[0].decode("latin1").upper() for i in range(n)]
    out = {}
    for tl in ("TEXTURE1", "TEXTURE2"):
        l = wad.get(tl)
        if l is None:
            continue
        t = l.data
        nt = struct.unpack_from("<i", t)[0]
        offs = struct.unpack_from("<%di" % nt, t, 4)
        for o in offs:
            name = t[o:o + 8].split(b"\0")[0].decode("latin1").upper()
            w, h, _, pc = struct.unpack_from("<hhih", t, o + 12)
            ps = []
            for k in range(pc):
                ox, oy, pi, _, _ = struct.unpack_from("<hhhhh", t, o + 22 + 10 * k)
                if 0 <= pi < len(pnames):
                    ps.append((pnames[pi], ox, oy))
            out.setdefault(name, (w, h, ps))
    return out


def _range(wad, start, end):
    names = wad.names()
    res = {}
    for s, e in ((start, end), (start[0] + start, end[0] + end)):
        if s in names and e in names:
            for i in range(names.index(s) + 1, names.index(e)):
                res[names[i]] = wad.lumps[i]
    return res


def decode_any(data, palette, flat=False):
    if data[:4] == b"\x89PNG":
        w, h, rgb, a = images.decode_png(data)
        return w, h, rgb, a
    if flat or (palette and len(data) in (4096, 8192, 16384) and not _looks_patch(data)):
        w, h, rgb = images.decode_flat(data, palette)
        return w, h, rgb, None
    return images.decode_doom_patch(data, palette)


def _looks_patch(d):
    if len(d) < 8:
        return False
    w, h = struct.unpack_from("<hh", d)
    if not (0 < w <= 1024 and 0 < h <= 1024) or len(d) < 8 + 4 * w:
        return False
    first = struct.unpack_from("<I", d, 8)[0]
    return first == 8 + 4 * w


class PCTextureSource:
    """Resolve PC texture/flat names to images from a list of WADs (later WADs override)."""

    def __init__(self, wads, palette):
        self.palette = palette
        self.defs = {}
        self.patches = {}
        self.flats = {}
        self.txlumps = {}
        self._all = {}          # patches may also live outside P_START/P_END
        for w in wads:
            self.defs.update(tex_defs(w))
            self.patches.update(_range(w, "P_START", "P_END"))
            self.flats.update(_range(w, "F_START", "F_END"))
            self.txlumps.update(_range(w, "TX_START", "TX_END"))
            for l in w.lumps:
                self._all[l.name] = l

    def texture_image(self, name):
        name = name.upper()
        if name in self.txlumps:
            try:
                return decode_any(self.txlumps[name].data, self.palette)
            except Exception:
                pass
        d = self.defs.get(name)
        if d is None or self.palette is None and not d[2]:
            return None
        w, h, ps = d
        rgb = [(0, 0, 0)] * (w * h)
        alpha = [0] * (w * h)
        for pname, ox, oy in ps:
            l = self.patches.get(pname) or self._all.get(pname)
            if l is None or not l.data:
                continue
            try:
                pw, ph, prgb, pa = decode_any(l.data, self.palette)
            except Exception:
                continue
            for y in range(ph):
                ty = oy + y
                if not 0 <= ty < h:
                    continue
                for x in range(pw):
                    tx = ox + x
                    if 0 <= tx < w and (pa is None or pa[y * pw + x]):
                        rgb[ty * w + tx] = prgb[y * pw + x]
                        alpha[ty * w + tx] = 1
        return w, h, rgb, alpha

    def flat_image(self, name):
        name = name.upper()
        l = self.flats.get(name) or self.txlumps.get(name)
        if l is None or not l.data:
            return None
        try:
            return decode_any(l.data, self.palette, flat=l.data[:4] != b"\x89PNG")
        except Exception:
            return None

    def signature(self, name, flat):
        img = self.flat_image(name) if flat else self.texture_image(name)
        if img is None and not flat:
            img = self.flat_image(name)
        if img is None and flat:
            img = self.texture_image(name)
        if img is None:
            return None
        w, h, rgb, a = img
        return images.signature(w, h, rgb, a)
