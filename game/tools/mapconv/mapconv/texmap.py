"""PC texture/flat name -> Doom 64 texture resolution (name first, then role, then image).

Resolution for a PC name used in a given *role* (see roles.py):
  1. switches table (switch overlay + wall behind it)
  2. explicit table entry ("walls" / "flats"); an entry may carry per-role picks, e.g.
     {"tex": "C46", "step": "C65", "why": "..."}.  Hand-picked entries have a "why".
  3. role rules (data/texture_map.json "role_rules"):
       pitedge  -> Doom 64's own pit-edge art for that liquid and theme (what the original
                   maps put around WATERA/SLIMEA/BLOODA/SLUDGEA)
       step     -> keep the wall pick if Doom 64 uses it as a riser or it is a plain
                   64-wide texture; otherwise the closest texture from Doom 64's riser set
       mid2     -> a masked grate/bars texture
  4. regex "patterns" on the name (family rules)
  5. image match of the PC art against a Doom 64 pool (decorative/special art excluded,
     size/aspect/edges weighted) when the source supplies graphics
  6. category default
Every resolution is recorded with how it was made; texreview.py renders it."""
import json
import os
import re

from . import images

DATA_DIR = os.path.join(os.path.dirname(os.path.dirname(os.path.abspath(__file__))), "data")

# Doom 64 textures never chosen by automatic matching (special function or one-off art)
D64_EXCLUDE_AUTO = re.compile(r"^(\?|BLANK|SWX.*|F_SKY.|TITLE.|SPORT.|CTEL|HTEL.|SMON.*|CFACE.|SPACAMM|"
                              r"WATER.|SLIME.|SLUDGE.|BLOOD.|WFALL|SEXIT.?|C307B|CASFL98|STRAK.|.*TRAKA?|"
                              r"CTRAK.|HTRAC.|STRAC.|SDOOR.*|HDOR.*|CDOR.*|"
                              # decorative faces / symbols / one-off pictures
                              r"C1|C2|C19|C21|C22|C24|C26|C27|C30[2-8]|C41|C42|C58|C59|C6[0-3]|C77|CASFL28|"
                              r"H12|H13|H2[67]|H3[0-2]|H48|H5[34]|H66|H68|H69|H82|H90|HELLA[P-S])$")

LIQUIDS = {"WATERA": "water", "WATERB": "water", "SLIMEA": "nukage", "SLIMEB": "nukage",
           "SLUDGEA": "sludge", "SLUDGEB": "sludge", "BLOODA": "lava", "BLOODB": "lava"}


def theme(d64name):
    if d64name.startswith("HELLA"):
        return "marble"
    c = d64name[:1]
    return {"C": "castle", "S": "tech", "H": "hell"}.get(c, "castle")


class TextureMapper:
    def __init__(self, d64, table_path=None, extra_tables=(), source=None, log=None):
        """d64: D64Data; source: optional PCTextureSource for image matching."""
        self.d64 = d64
        self.table = json.load(open(table_path or os.path.join(DATA_DIR, "texture_map.json")))
        self.weak = set()
        self.match_distance = {}
        for t in extra_tables:
            if isinstance(t, str):
                t = json.load(open(t))
            q = t.get("_match_distance", {})
            self.match_distance.update(q)
            # The extra table describes the art *in that source* (BD64 reuses Doom 2 names such as
            # BFALL1 or FIREMAG1 for its own Doom 64 art), so it overrides the Doom 2 meaning;
            # liquids/sky keep their flags, and switches keep the overlay but take the matched wall.
            for k in ("walls", "flats"):
                main = self.table.setdefault(k, {})
                for name, v in t.get(k, {}).items():
                    key = ("F:" if k == "flats" else "") + name
                    old = main.get(name)
                    if isinstance(old, dict) and (old.get("liquid") or old.get("sky")):
                        continue
                    if k == "walls" and name in self.table.get("switches", {}):
                        sw = dict(self.table["switches"][name])
                        sw["wall"] = v
                        self.table["switches"][name] = sw
                        continue
                    main[name] = v
                    if q.get(key, 0) > 0.1:
                        self.weak.add(key)
            ov = self.table.get(t.get("_overrides_key", ""), {})
            for k in ("walls", "flats"):
                for name, v in ov.get(k, {}).items():
                    if k == "walls" and name in self.table.get("switches", {}):
                        sw = dict(self.table["switches"][name])
                        sw["wall"] = v["tex"] if isinstance(v, dict) else v
                        sw["why"] = v.get("why", "") if isinstance(v, dict) else ""
                        self.table["switches"][name] = sw
                        continue
                    self.table.setdefault(k, {})[name] = v
                    self.weak.discard(("F:" if k == "flats" else "") + name)
            self.table["patterns"] = t.get("patterns", []) + self.table.get("patterns", [])
        self.patterns = [(re.compile(p["match"], re.I), p) for p in self.table.get("patterns", [])]
        self.rules = self.table.get("role_rules", {})
        vp = os.path.join(DATA_DIR, "d64_role_vocab.json")
        self.vocab = json.load(open(vp))["roles"] if os.path.exists(vp) else {}
        self.source = source
        self.log = log if log is not None else {}
        self._wallpool = None
        self._flatpool = None
        self._cache = {}

    # ---------------------------------------------------------------- pools
    def pools(self):
        if self._wallpool is None:
            sigs = self.d64.sigs
            usage = self.d64.usage
            wall, flat = [], []
            for n, s in sigs.items():
                if D64_EXCLUDE_AUTO.match(n):
                    continue
                u = usage.get(n, [0, 0])
                if u[0] == 0 and u[1] == 0:
                    continue
                if u[0] >= u[1]:
                    wall.append(n)
                else:
                    flat.append(n)
            self._wallpool = sorted(wall)
            self._flatpool = sorted(flat)
        return self._wallpool, self._flatpool

    def best_match(self, sig, flat, pool=None):
        wall, flt = self.pools()
        pool = pool or (flt if flat else wall)
        best = None
        for n in pool:
            s = self.d64.sigs.get(n)
            if s is None:
                continue
            d = images.sig_distance(sig, s)
            if best is None or d < best[0]:
                best = (d, n)
        return best[1] if best else None

    # ---------------------------------------------------------------- resolve
    def _record(self, kind, name, result, how):
        self.log.setdefault(how, {})[("F:" if kind == "flat" else "") + name] = result

    LIQUIDS = LIQUIDS

    def resolve(self, name, kind, role=None, liquid=None):
        """kind: 'wall' or 'flat'; role: see roles.py; liquid: liquid type for 'pitedge'.
        Returns (d64 name, info dict)."""
        key = (name.upper(), kind, role, liquid)
        if key in self._cache:
            return self._cache[key]
        base = self._base(name.upper(), kind)
        r = base
        if kind == "wall" and role:
            r = self._role(name.upper(), base, role, liquid)
        if kind == "flat" and r[0] in LIQUIDS and "liquid" not in r[1]:
            r[1]["liquid"] = LIQUIDS[r[0]]
        if (("F:" if kind == "flat" else "") + name.upper()) in self.weak and r is base:
            r[1]["how"] = "weak-image"
        self._cache[key] = r
        self._record(kind, name.upper(), r[0], r[1]["how"])
        return r

    def _base(self, name, kind):
        key = (name, kind, None, None)
        if key in self._cache:
            return self._cache[key]
        r = self._resolve(name, kind)
        self._cache[key] = r
        return r

    def _role(self, name, base, role, liquid):
        tex, info = base
        if info.get("switch"):
            return base
        ent = self.table.get("walls", {}).get(name)
        if isinstance(ent, dict):
            if liquid and ent.get("pitedge_" + liquid):
                return ent["pitedge_" + liquid], dict(info, how="table:pitedge_" + liquid, why=ent.get("why", ""))
            if ent.get(role):
                return ent[role], dict(info, how="table:" + role, why=ent.get("why", ""))
        rules = self.rules
        if role == "pitedge" and liquid:
            if isinstance(ent, dict) and ent.get("pitedge_keep"):
                return base
            th = self.theme(tex)
            pick = rules.get("pitedge", {}).get(liquid, {}).get(th)
            if pick == "keep":
                return base
            if pick:
                return pick, dict(info, how="role:pitedge(%s,%s)" % (liquid, th))
            role = "step"
        if role == "step":
            if self.theme(tex) == "liquid":
                return base
            steps = set(self.vocab.get("step", {})) | set(self.vocab.get("pitedge", {}))
            sig = self.d64.sigs.get(tex)
            plain = sig is not None and sig["w"] >= 64 and not D64_EXCLUDE_AUTO.match(tex)
            if tex in steps or plain:
                return base
            pool = [n for n in rules.get("step_pool", sorted(steps)) if theme(n) == theme(tex)] or \
                rules.get("step_pool", sorted(steps))
            psig = self._pc_sig(name, "wall") or sig
            pick = self.best_match(psig, False, pool) if psig else pool[0]
            return pick, dict(info, how="role:step")
        if role == "door":
            doors = [n for n in self.vocab.get("door", {}) if re.match(r"^(SDOOR|HDOR|CDOR)", n)] or                 ["SDOORA", "SDOORB", "SDOORE"]
            if re.match(r"^(SDOOR|HDOR|CDOR|C102|C99|STRAK|.*TRAK)", tex) or info.get("how") == "table"                     or tex in self.vocab.get("door", {}) or self.match_distance.get(name, 1) <= 0.05:
                return base     # Doom 64 itself puts plain walls on door faces; identical art stays
            psig = self._pc_sig(name, "wall")
            if psig is None:
                return base
            return self.best_match(psig, False, doors), dict(info, how="role:door")
        if role == "mid2":
            if tex in rules.get("masked", []) or info.get("how") == "table":
                return base
            img = None
            if self.source is not None:
                try:
                    img = self.source.texture_image(name)
                except Exception:
                    img = None
            if img is not None:
                a = img[3]
                if a is not None and sum(a) >= 0.97 * len(a):
                    return base       # opaque picture on a 2-sided line: keep it solid
            n = name
            if re.search(r"BAR|BRN|VINE", n):
                return "C97", dict(info, how="role:mid2(bars)")
            if re.search(r"SPACE|WIN", n):
                return "C500", dict(info, how="role:mid2(window grid)")
            return "C88", dict(info, how="role:mid2(grate)")
        return base

    def theme(self, d64name):
        for th, names in self.rules.get("themes", {}).items():
            if d64name in names:
                return th
        return theme(d64name)

    def _resolve(self, name, kind):
        t = self.table
        if kind == "wall" and name in t.get("switches", {}):
            sw = t["switches"][name]
            return sw["wall"], {"how": "table" if sw.get("why") else "table-auto", "switch": sw["switch"],
                                "why": sw.get("why", "")}
        tab = t.get("flats" if kind == "flat" else "walls", {})
        if name in tab:
            v = tab[name]
            if isinstance(v, dict):
                info = {k: x for k, x in v.items() if k not in ("tex",)}
                info["how"] = "table" if v.get("why") else "table-auto"
                return v["tex"], info
            return v, {"how": "table-auto"}
        other = t.get("walls" if kind == "flat" else "flats", {})
        for p, ent in self.patterns:
            if ent.get("kind", kind) != kind and ent.get("kind") != "any":
                continue
            if p.search(name):
                info = {k: v for k, v in ent.items() if k not in ("match",)}
                info["how"] = "pattern"
                if "switch" in ent:
                    tex = ent.get("wall") or self._auto(name, "wall") or t["defaults"]["wall"]
                    return tex, info
                return ent["tex"], info
        a = self._auto(name, kind)
        if a:
            return a, {"how": "image"}
        if name in other:
            v = other[name]
            return (v["tex"] if isinstance(v, dict) else v), {"how": "table-other-kind"}
        return t["defaults"][kind], {"how": "default"}

    def _pc_sig(self, name, kind):
        if self.source is None:
            return None
        try:
            return self.source.signature(name, kind == "flat")
        except Exception:
            return None

    def _auto(self, name, kind):
        sig = self._pc_sig(name, kind)
        if sig is None:
            return None
        return self.best_match(sig, kind == "flat")

    def index(self, d64name):
        return self.d64.tex(d64name)


def _is_hand(v):
    return isinstance(v, dict) and bool(v.get("why"))
