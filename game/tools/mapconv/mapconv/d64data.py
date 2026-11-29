"""Facts pulled from the user's DOOM64.WAD: texture list (T_START..T_END), sky flats,
switch range, per-texture colour signatures and wall/flat usage in the original maps.

Results are cached as JSON next to the WAD path given (ROM-derived: keep it out of
public repos)."""
import json
import os
import hashlib

from .wad import Wad
from . import images

SKY_NAMES = ["F_SKYA", "F_SKYB", "F_SKYC", "F_SKYD", "F_SKYE", "F_SKYF", "F_SKYG", "F_SKYH",
             "F_SKYI", "F_SKYJ", "F_SKYK"]


class D64Data:
    def __init__(self, wad_path, cache_dir=None):
        self.wad_path = wad_path
        self.wad = Wad.load(wad_path, n64=True)
        names = self.wad.names()
        ts = names.index("T_START")
        te = names.index("T_END")
        self.textures = names[ts + 1:te]
        self.index = {}
        for i, n in enumerate(self.textures):
            self.index.setdefault(n, i)
        self.sky_base = self.index["F_SKYA"]
        self.firstswx = next(i for i, n in enumerate(self.textures) if n.startswith("SWX"))
        self.maps = sorted(n for n in names if n.startswith("MAP") and len(n) == 5 and n[3:].isdigit())
        self._cache_dir = cache_dir or os.path.dirname(os.path.abspath(wad_path))
        self._sigs = None
        self._usage = None

    def tex(self, name):
        """Index of a Doom 64 texture name (KeyError if missing)."""
        return self.index[name.upper()]

    def is_switch(self, idx):
        return idx >= self.firstswx and self.textures[idx].startswith("SWX")

    # ---------------------------------------------------------------- cached analysis
    def _cache_path(self):
        h = hashlib.sha1(open(self.wad_path, "rb").read(65536)).hexdigest()[:10]
        return os.path.join(self._cache_dir, "d64data_cache_%s.json" % h)

    def _load_cache(self):
        p = self._cache_path()
        if os.path.exists(p):
            try:
                d = json.load(open(p))
                self._sigs, self._usage = d["sigs"], d["usage"]
                return
            except Exception:
                pass
        self._compute()
        try:
            json.dump({"sigs": self._sigs, "usage": self._usage}, open(p, "w"))
        except OSError:
            pass

    def _compute(self):
        from .n64map import N64Map
        sigs = {}
        for n in self.textures:
            l = self.wad.get(n)
            if l is None or not l.data:
                continue
            try:
                w, h, rgb = images.load_d64_texture(l)
                sigs[n] = images.signature(w, h, rgb)
            except Exception:
                continue
        usage = {}
        for mn in self.maps:
            try:
                m = N64Map.from_lump(self.wad.get(mn))
            except Exception:
                continue
            for s in m.sectors:
                for t in (s.floorpic, s.ceilpic):
                    if 0 <= t < len(self.textures):
                        u = usage.setdefault(self.textures[t], [0, 0])
                        u[1] += 1
            for sd in m.sides:
                for t in (sd.top, sd.bottom, sd.mid):
                    if 0 < t < len(self.textures):
                        u = usage.setdefault(self.textures[t], [0, 0])
                        u[0] += 1
        self._sigs, self._usage = sigs, usage

    @property
    def sigs(self):
        if self._sigs is None:
            self._load_cache()
        return self._sigs

    @property
    def usage(self):
        """name -> [wall uses, flat uses] in the original 32 maps."""
        if self._usage is None:
            self._load_cache()
        return self._usage

    def texture_image(self, name):
        l = self.wad.get(name)
        return images.load_d64_texture(l)
