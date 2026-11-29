"""Brutal Doom 64 support: locate the DM maps in a user's BD64 install, read MAPINFO names,
and map BD64/GZDoom texture names back to Doom 64 textures.

BD64's map textures are Doom 64 art re-imported under hashed names (TILExxxx walls,
FTILExxx flats, CUSTOMx/NEWx/SPECIALx ...).  We identify each one by comparing its
pixels (16x16 thumbnail, brightness-normalised, both orientations of the N64 row
swizzle irrelevant at that scale) with every DOOM64.WAD texture of the same aspect.
The result is cached in data/bd64_texture_map.json (names only) so patching normally
needs no image work; unknown names fall back to the same matcher at patch time."""
import json
import os
import re
import zipfile

from .wad import Wad
from . import images
from .pctex import PCTextureSource

DM_MAPS = ["64DM1", "64DM2", "64DM3", "64DM4", "64DM5", "64DM6", "64DM7", "64DM11", "64DM25"]


def find_bd64_maps(path):
    """path: BD64 install dir, a pk3/wad file.  Returns (Wad, filepath) holding 64DM maps."""
    cands = []
    if os.path.isfile(path):
        cands = [path]
    else:
        for root, _, files in os.walk(path):
            for f in files:
                if f.lower().endswith((".pk3", ".wad", ".pk7", ".zip")):
                    cands.append(os.path.join(root, f))
        cands.sort(key=lambda p: (0 if "map" in os.path.basename(p).lower() else 1, p.lower()))
    for p in cands:
        w = _open_any(p, want="64DM1")
        if w is not None:
            return w, p
    raise FileNotFoundError("no Brutal Doom 64 deathmatch maps (64DM1...) found under %s" % path)


def _open_any(p, want):
    try:
        with open(p, "rb") as f:
            head = f.read(4)
        if head in (b"PWAD", b"IWAD"):
            w = Wad.load(p)
            return w if want in w.names() else None
        if head[:2] == b"PK":
            z = zipfile.ZipFile(p)
            for n in z.namelist():
                base = os.path.basename(n).upper()
                if base.startswith(want) and base.endswith(".WAD"):
                    return Wad.from_bytes(z.read(n))
                if base.endswith(".WAD"):
                    data = z.read(n)
                    try:
                        w = Wad.from_bytes(data)
                        if want in w.names():
                            return w
                    except Exception:
                        pass
    except (OSError, ValueError, zipfile.BadZipFile):
        return None
    return None


def find_palette(path):
    """PLAYPAL from a Doom 2 / Freedoom IWAD next to the BD64 install (BD64 requires doom2.wad)."""
    base = path if os.path.isdir(path) else os.path.dirname(path)
    for root in (base, os.path.dirname(base), os.path.dirname(os.path.dirname(base))):
        if not root or not os.path.isdir(root):
            continue
        for f in os.listdir(root):
            if f.lower() in ("doom2.wad", "doom.wad", "freedoom2.wad", "freedoom1.wad", "tnt.wad", "plutonia.wad"):
                try:
                    w = Wad.load(os.path.join(root, f))
                    if w.get("PLAYPAL"):
                        return images.read_playpal(w.get("PLAYPAL").data)
                except Exception:
                    pass
    return None


def map_names(w):
    names = {}
    for l in w.lumps:
        if l.name in ("MAPINFO", "ZMAPINFO"):
            t = l.data.decode("latin1", "replace")
            for m in re.finditer(r'(?im)^\s*map\s+(\w+)\s+(?:lookup\s+)?"([^"]*)"', t):
                names.setdefault(m.group(1).upper(), m.group(2))
    return names


# ------------------------------------------------------------------ fine image matching
D64_GAIN = 1.0   # BD64 re-imports keep the raw Doom 64 texel brightness (median ratio 0.98 on exact matches)

EXCLUDE = ("TITLE", "SPORT", "F_SKY", "?", "BLANK")


def thumb_abs(w, h, rgb, n=8, gain=1.0):
    out = []
    for gy in range(n):
        for gx in range(n):
            r = g = b = c = 0
            for y in range(gy * h // n, max(gy * h // n + 1, (gy + 1) * h // n)):
                for x in range(gx * w // n, max(gx * w // n + 1, (gx + 1) * w // n)):
                    p = rgb[y * w + x]
                    r += p[0]
                    g += p[1]
                    b += p[2]
                    c += 1
            out.append((min(255, r * gain / c), min(255, g * gain / c), min(255, b * gain / c)))
    return out


def thumb(w, h, rgb, alpha=None, n=16):
    out = []
    for gy in range(n):
        for gx in range(n):
            x0, x1 = gx * w // n, max(gx * w // n + 1, (gx + 1) * w // n)
            y0, y1 = gy * h // n, max(gy * h // n + 1, (gy + 1) * h // n)
            r = g = b = c = 0
            for y in range(y0, y1):
                for x in range(x0, x1):
                    p = rgb[y * w + x]
                    r += p[0]
                    g += p[1]
                    b += p[2]
                    c += 1
            out.append((r / c, g / c, b / c))
    tot = sum(sum(p) for p in out) / (3 * len(out)) + 1e-6
    return [(p[0] / tot, p[1] / tot, p[2] / tot) for p in out]


def thumb_dist(a, b):
    return sum((x[0] - y[0]) ** 2 + (x[1] - y[1]) ** 2 + (x[2] - y[2]) ** 2 for x, y in zip(a, b)) / len(a)


class D64Thumbs:
    def __init__(self, d64):
        self.d64 = d64
        self.t = {}
        self.a = {}
        for n in d64.textures:
            if n in ("?",) or n.startswith("F_SKY"):
                continue
            try:
                w, h, rgb = d64.texture_image(n)
            except Exception:
                continue
            self.t[n] = (w, h, thumb(w, h, rgb))
            self.a[n] = thumb_abs(w, h, rgb, gain=D64_GAIN)

    def match_abs(self, w, h, rgb, flat):
        """Absolute-colour match for art that is not a Doom 64 texture (BD64-only art)."""
        th = thumb_abs(w, h, rgb)
        mean = [sum(p[k] for p in th) / len(th) for k in range(3)]
        best = None
        usage = self.d64.usage
        from .texmap import D64_EXCLUDE_AUTO
        for n, ta in self.a.items():
            if n.startswith(EXCLUDE) or D64_EXCLUDE_AUTO.match(n) or n in ("C88", "C500", "C97", "C98"):
                continue
            u = usage.get(n, [0, 0])
            if flat and u[1] == 0 and u[0] > 0:
                continue
            if not flat and u[0] == 0 and u[1] > 0:
                continue
            tw, thh, _ = self.t[n]
            tm = [sum(p[k] for p in ta) / len(ta) for k in range(3)]
            dmean = sum((a - b) ** 2 for a, b in zip(mean, tm)) ** 0.5
            dpat = sum(((p[0] - mean[0]) - (q[0] - tm[0])) ** 2 + ((p[1] - mean[1]) - (q[1] - tm[1])) ** 2 +
                       ((p[2] - mean[2]) - (q[2] - tm[2])) ** 2 for p, q in zip(th, ta)) ** 0.5 / len(th) ** 0.5
            pen = 0 if (tw <= 32) == (w <= 32) else 60
            d = dmean + 0.5 * dpat + pen
            if best is None or d < best[0]:
                best = (d, n)
        return best

    def match(self, w, h, rgb, alpha=None):
        th = thumb(w, h, rgb, alpha)
        ar = h / float(w)
        best = None
        for n, (tw, thh, tt) in self.t.items():
            if n.startswith(EXCLUDE):
                continue
            far = thh / float(tw)
            pen = 0 if abs(far - ar) < 0.01 else (0.05 if (far > 1) == (ar > 1) else 0.3)
            d = thumb_dist(th, tt) + pen
            if best is None or d < best[0]:
                best = (d, n)
        return best


def build_table(d64, w, palette, names, d64thumbs=None, log=None):
    """names: list of (name, kind).  Returns {'walls':{}, 'flats':{}} with match quality."""
    src = PCTextureSource([w], palette)
    th = d64thumbs or D64Thumbs(d64)
    walls, flats, quality, absq = {}, {}, {}, {}
    for name, kind in names:
        img = src.flat_image(name) if kind == "flat" else src.texture_image(name)
        if img is None:
            img = src.texture_image(name) if kind == "flat" else src.flat_image(name)
        if img is None:
            continue
        wd, ht, rgb, a = img
        best = th.match(wd, ht, rgb, a)
        if best is None:
            continue
        key = ("F:" if kind == "flat" else "") + name
        if best[0] > 0.05:
            # not Doom 64 art: closest by absolute colour + pattern instead
            ab = th.match_abs(wd, ht, rgb, kind == "flat")
            if ab:
                best = (best[0], ab[1])
                absq[key] = round(ab[0], 1)
        (flats if kind == "flat" else walls)[name] = best[1]
        quality[key] = round(best[0], 4)
    return {"walls": walls, "flats": flats, "_match_distance": quality, "_abs_colour_distance": absq}
