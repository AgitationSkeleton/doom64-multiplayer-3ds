"""PCMap -> N64Map conversion (geometry, textures, lights, specials, things), then BSP,
limit checks and automatic fixes."""
import math
import re

from . import n64map as N
from .n64map import N64Map, Thing, Line, Side, Sector, Light
from . import specials as SP
from .nodebuild import NodeBuilder, build_blockmap, build_reject
from . import limits
from . import acs
from .roles import MapRoles


class _Shim:
    """PCMap view with the geometry after prefix_geometry (split lines / added sides)."""

    def __init__(self, pc, lines, sides):
        self.format, self.sectors, self.lines, self.sides = pc.format, pc.sectors, lines, sides

SWITCH_BITS_ONESIDED = N.ML_CHECKFLOORHEIGHT | N.ML_SWITCHX08 | N.ML_SWITCHX02   # switch art in top slot
SWITCH_BITS_LOWER = N.ML_CHECKFLOORHEIGHT | N.ML_SWITCHX02 | N.ML_SWITCHX04       # switch art in mid slot
SWITCH_BITS_UPPER = N.ML_SWITCHX08 | N.ML_SWITCHX02 | N.ML_SWITCHX04              # switch art in mid slot

LIQUID_TINT = {"nukage": (0.75, 1.0, 0.7), "water": (0.8, 0.9, 1.0), "lava": (1.0, 0.72, 0.6),
               "blood": (1.0, 0.75, 0.75), "sludge": (1.0, 0.9, 0.7)}

# masked (transparent colour 0) Doom 64 textures for 2-sided middle textures (grates, bars)
MASKED_D64 = ["C88", "C500", "C97", "C98"]

# Doom 64 eye height (p_local.h VIEWHEIGHT) and how far above it a low sky ceiling must be before
# the sky behind it is safe to show (see fix_low_sky)
VIEWHEIGHT = 56
SKY_EYE_MARGIN = 32
SKY_VIEW_RANGE = 2048
# lines below the horizon the sky backdrop covers, per Doom 64 sky (R_SetupSky; None = whole view)
SKY_BAND_BELOW = {1: 0, 2: 0, 3: 50, 4: 0, 5: 0, 6: 8, 7: None, 8: None, 9: 0, 10: 50, 11: 50}

_PC_TABLE = None


def pc_table():
    """data/pc_textures.json: Doom/Doom II IWAD texture sizes and switch button boxes, for sets
    (LIMEWAR) whose art is in the IWAD, which the converter does not have."""
    global _PC_TABLE
    if _PC_TABLE is None:
        import json
        import os
        from .texmap import DATA_DIR
        p = os.path.join(DATA_DIR, "pc_textures.json")
        _PC_TABLE = json.load(open(p)) if os.path.exists(p) else {"sizes": {}, "buttons": {}}
    return _PC_TABLE


# Height of dart projectors above their map spot.  GZDoom fires Thing_Projectile from the spot's
# z (the floor here); Doom 64's own projectors sit 27-32 units up, so darts fly at body height.
DART_Z = 32


def _norm_block(block):
    """2-D block of RGB tuples -> same, divided by the block's mean channel value."""
    tot = sum(c for row in block for px in row for c in px)
    mean = tot / max(1, 3 * sum(len(row) for row in block)) + 1e-6
    return [[(px[0] / mean, px[1] / mean, px[2] / mean) for px in row] for row in block]


def light_to_level(l):
    """PC sector light (0-255) -> Doom 64 colour level.  Calibrated against the original
    maps, whose sector colours sit mostly between 15 and 100 (median ~50)."""
    l = max(0, min(255, l))
    return int(round(10 + 118 * (l / 255.0) ** 1.6))


class Report:
    def __init__(self):
        self.fixes = []
        self.warnings = []
        self.dropped_things = {}
        self.dropped_specials = {}
        self.approx_specials = {}
        self.unresolved_textures = {}

    def drop_thing(self, t, why):
        self.dropped_things[str(t)] = self.dropped_things.get(str(t), {"count": 0, "why": why})
        self.dropped_things[str(t)]["count"] += 1

    def drop_special(self, s, why):
        k = str(s)
        self.dropped_specials.setdefault(k, {"count": 0, "why": why})
        self.dropped_specials[k]["count"] += 1

    def approx_special(self, s, why):
        k = str(s)
        self.approx_specials.setdefault(k, {"count": 0, "why": why})
        self.approx_specials[k]["count"] += 1


class Converter:
    def __init__(self, d64, texmapper, opts=None):
        self.d64 = d64
        self.tm = texmapper
        self.opts = opts or {}

    # ------------------------------------------------------------------ helpers
    def tex(self, name, kind, rep, role=None, liquid=None):
        if not name or name == "-":
            return 0, {}
        d64name, info = self.tm.resolve(name, kind, role, liquid)
        if d64name == "-":
            return 0, info
        if info.get("how") in ("default", "image", "pattern", "weak-image"):
            rep.unresolved_textures[("F:" if kind == "flat" else "") + name] = "%s (%s)" % (d64name, info["how"])
        try:
            return self.d64.tex(d64name), info
        except KeyError:
            rep.warnings.append("texture map names unknown Doom 64 texture %s for %s" % (d64name, name))
            return self.d64.tex(self.tm.table["defaults"][kind]), info

    def switch_index(self, info, pcname, special_is_exit):
        sw = info.get("switch")
        if sw in (None, "auto"):
            sw = "SWXSFA" if special_is_exit else "SWXCA"
        try:
            return self.d64.tex(sw)
        except KeyError:
            return self.d64.tex("SWXCA")

    # ------------------------------------------------------------------ switches
    # Mean brightness-normalised colour difference (0 = identical) under which a PC switch button is
    # taken to be that Doom 64 switch art.  BD64's re-imported copies of the D64 art score 0.07-0.22;
    # unrelated switches score 0.3 and up.
    SWITCH_ART_MAX = 0.26

    def _pc_image(self, name):
        cache = self.__dict__.setdefault("_pc_images", {})
        if name not in cache:
            img = None
            src = getattr(self.tm, "source", None)
            if src is not None and name:
                try:
                    img = src.texture_image(name)
                except Exception:
                    img = None
            cache[name] = img
        return cache[name]

    def _pc_height(self, name):
        """Height of a PC wall texture: the source's own art, else the IWAD size table."""
        if not name or name == "-":
            return None
        img = self._pc_image(name)
        if img is not None:
            return img[1]
        wh = pc_table()["sizes"].get(name.upper())
        return wh[1] if wh else None

    def _table_switch_images(self, name):
        """(img, alt) stand-ins for an IWAD switch texture the source has no art for: blank
        images of the texture's size whose only difference is the button box from the table."""
        cache = self.__dict__.setdefault("_tsw", {})
        key = name.upper()
        if key not in cache:
            t = pc_table()
            wh, box = t["sizes"].get(key), t["buttons"].get(key)
            r = None
            if wh and box:
                W, H = wh
                a = [(0, 0, 0)] * (W * H)
                b = list(a)
                for v in range(box[2], box[3] + 1):
                    for u in range(box[0], box[1] + 1):
                        b[v * W + u] = (255, 255, 255)
                r = ((W, H, a), (W, H, b))
            cache[key] = r
        return cache[key]

    def _swx_arrays(self):
        """Doom 64 switch textures as brightness-normalised 32x32 RGB arrays, by texture index."""
        if getattr(self, "_swx_cache", None) is None:
            self._swx_cache = {}
            for i, n in enumerate(self.d64.textures):
                if not self.d64.is_switch(i):
                    continue
                try:
                    w, h, rgb = self.d64.texture_image(n)
                except Exception:
                    continue
                if w >= 32 and h >= 32:
                    self._swx_cache[i] = _norm_block([[rgb[y * w + x] for x in range(32)] for y in range(32)])
        return self._swx_cache

    def _match_switch_art(self, img, col, row):
        """Score every Doom 64 switch against the 32x32 button of a PC texture centred at (col, row),
        allowing +-4 pixels of slack.  Returns {texture index: score}."""
        W, H, rgb = img[0], img[1], img[2]
        crop = _norm_block([[rgb[((row + y) % H) * W + (col + x) % W] for x in range(-20, 20)]
                            for y in range(-20, 20)])
        out = {}
        for idx, ref in self._swx_arrays().items():
            best = 1e9
            for oy in range(9):
                for ox in range(9):
                    s = 0.0
                    for y in range(0, 32, 2):
                        pr, rr = crop[oy + y], ref[y]
                        for x in range(0, 32, 2):
                            p, q = pr[ox + x], rr[x]
                            s += abs(p[0] - q[0]) + abs(p[1] - q[1]) + abs(p[2] - q[2])
                    best = min(best, s)
            out[idx] = best / (16 * 16 * 3)
        return out

    def place_switch(self, pc, l, sd, other_sd, part, pcname, seglen, swidx, rep):
        """Row offset (and Doom 64 switch art) for a switch converted from a PC switch texture.

        Doom 64 does not draw the switch from the wall texture: it draws a separate 32x32 SWX*
        overlay centred on the line, whose height comes from the side's row offset
        (R_WallPrep: one-sided top = floor + rowoffset + 48; lower top = back floor + rowoffset - 16;
        upper top = back ceiling + rowoffset + 48).  The PC wall shows its button wherever the texture
        and offsets put it; with row offset 0 the overlay sat 16-48 units above the floor regardless,
        e.g. half above the 32-tall exit alcove of BD64 Simple Death.
        The button is found as the pixels that differ between SW1xxx and SW2xxx inside the part of the
        texture the wall shows; the overlay is centred on it, and always kept inside the wall part.
        When that button is the very art of a Doom 64 switch (BD64 re-uses D64 art), that switch
        is used instead of the table pick."""
        fs = pc.sectors[sd.sector]
        bs = pc.sectors[other_sd.sector] if other_sd is not None else None
        if part == "mid":
            zt, zb = fs.ceilh, fs.floorh
        elif part == "bottom":
            zt, zb = bs.floorh, fs.floorh
        else:
            zt, zb = fs.ceilh, bs.ceilh
        h = zt - zb
        zc = None
        img = self._pc_image(pcname)
        alt = None
        if pcname[:3] in ("SW1", "SW2"):
            alt = self._pc_image(pcname[:2] + ("2" if pcname[2] == "1" else "1") + pcname[3:])
        synthetic = False
        if img is None or alt is None:
            # no art in the source (IWAD textures): the button box comes from data/pc_textures.json
            t = self._table_switch_images(pcname)
            if t is not None:
                img, alt = t
                synthetic = True
        L = int(round(seglen))
        if img is not None and 0 < h <= 1024 and 0 < L <= 2048:
            W, H, rgb = img[0], img[1], img[2]
            # texture row shown at the top of the wall part (PC pegging rules)
            if part == "mid":
                t0 = (H + sd.yoff - h) if l.flags & N.ML_DONTPEGBOTTOM else sd.yoff
            elif part == "bottom":
                t0 = (fs.ceilh - bs.floorh + sd.yoff) if l.flags & N.ML_DONTPEGBOTTOM else sd.yoff
            else:
                t0 = sd.yoff if l.flags & N.ML_DONTPEGTOP else (H + sd.yoff - h)
            box = None
            if alt is not None and alt[0] == W and alt[1] == H:
                rgb2 = alt[2]
                u0 = u1 = d0 = d1 = None
                for dz in range(h):
                    r = ((t0 + dz) % H) * W
                    for u in range(L):
                        i = r + (sd.xoff + u) % W
                        a, b = rgb[i], rgb2[i]
                        if abs(a[0] - b[0]) + abs(a[1] - b[1]) + abs(a[2] - b[2]) > 48:
                            if u0 is None:
                                u0 = u1 = u
                                d0 = d1 = dz
                            else:
                                u0, u1, d0, d1 = min(u0, u), max(u1, u), min(d0, dz), max(d1, dz)
                if u0 is not None:
                    box = (u0, u1, d0, d1)
            if box is not None:
                self._switch_stats["button"] += 1
                uc, dc = (box[0] + box[1] + 1) // 2, (box[2] + box[3] + 1) // 2
                zc = zt - dc
                # the 32x32 art around the button, kept inside the shown window when it is big enough
                cu = min(max(uc, 16), L - 16) if L >= 32 else uc
                cd = min(max(dc, 16), h - 16) if h >= 32 else dc
                col, row = sd.xoff + cu, t0 + cd
                key = (pcname, col % W, row % H)
                cache = self.__dict__.setdefault("_art_cache", {})
                if synthetic:
                    cache[key] = None             # no art to match against
                if key not in cache:
                    s1 = self._match_switch_art(img, col, row)
                    s2 = self._match_switch_art(alt, col, row)
                    first = self.d64.firstswx
                    # an A/B pair must fit both states: SW1 -> this texture, SW2 -> its partner
                    pair = {i: s1[i] + s2.get(((i - first) ^ 1) + first, 9) for i in s1}
                    best = min(pair, key=pair.get) if pair else None
                    pick = None
                    if best is not None and s1[best] <= self.SWITCH_ART_MAX:
                        rivals = [v for i, v in pair.items() if (i - first) >> 1 != (best - first) >> 1]
                        if not rivals or min(rivals) >= 1.3 * pair[best]:
                            pick = best
                    cache[key] = pick
                if cache[key] is not None and cache[key] != swidx:
                    self._switch_art.add("%s->%s" % (pcname, self.d64.textures[cache[key]]))
                    swidx = cache[key]
        if zc is None:
            zc = {"mid": zb + 32, "bottom": zt - 32, "top": zb + 32}[part]    # Doom 64's own default
        if h >= 32:
            zc2 = min(max(zc, zb + 16), zt - 16)
        else:
            zc2 = (zt + zb) // 2
        if zc2 != zc:
            self._switch_stats["clamped"] += 1
        self._switch_stats["placed"] += 1
        zc = zc2
        # Doom 64 only lets a player use a switch whose overlay centre is between its feet and
        # 64 units up (P_CheckUseHeight; the checked point is exactly zc for all three kinds).
        # PC Doom has no such test, so a button high on a tall lower wall could not be used.
        # Pull the overlay into reach from the front floor while it stays on the wall.
        lo, hi = fs.floorh + 8, fs.floorh + 56
        if not lo <= zc <= hi:
            if h <= 0:
                wl, wh = lo, hi       # the part is not drawn at all (no upper/lower): place freely
            else:
                wl, wh = (zb + 16, zt - 16) if h >= 32 else ((zt + zb) // 2, (zt + zb) // 2)
            z2 = min(max(min(max(zc, lo), hi), wl), wh)
            if lo <= z2 <= hi:
                zc = z2
                self._switch_stats["reach"] += 1
            else:
                self._switch_stats["unreachable"] += 1
                rep.warnings.append("switch %s cannot be placed within use height of the front floor" % pcname)
        if part == "mid":
            roff = zc + 16 - zb - 48
        elif part == "bottom":
            roff = zc + 32 - zt
        else:
            roff = zc + 16 - zb - 48
        return swidx, int(roff)

    def fix_mid_pegging(self, m, macros, rep):
        """Middle textures on upper-unpegged lines.  PC Doom ignores ML_DONTPEGTOP for middles (they
        hang from the ceiling, or from the lower ceiling for 2-sided ones).  Doom 64 does not:
        R_WallPrep anchors such a middle to absolute height 0 (texture row = rowoffset - z), so it
        shifts by the ceiling height (e.g. the TILEE574 pillars by the Simple Death exit: 40 rows).
        One-sided lines have no upper part, so the flag is cleared.  On 2-sided lines it is cleared
        when no upper part is drawn; otherwise each side whose middle is its only part gets the
        row offset that puts the same texture row at the lower ceiling."""
        moving = self.moving_sectors(m, macros)
        sky = self.d64.sky_base
        fixed = 0
        for l in m.lines:
            if (l.flags & (N.ML_DONTPEGTOP | N.ML_DONTPEGBOTTOM)) != N.ML_DONTPEGTOP:
                continue
            if l.flags & (N.ML_SWITCHX02 | N.ML_SWITCHX04 | N.ML_SWITCHX08):
                continue
            if l.side1 < 0:
                if l.side0 >= 0 and m.sides[l.side0].mid:
                    l.flags &= ~N.ML_DONTPEGTOP
                    fixed += 1
                continue
            if not (l.flags & N.ML_DRAWMASKED):
                continue
            a, b = m.sides[l.side0], m.sides[l.side1]
            if not (a.mid or b.mid):
                continue
            sa, sb = m.sectors[a.sector], m.sectors[b.sector]
            if a.sector in moving or b.sector in moving:
                continue
            upper = lambda f, k: k.ceilh < f.ceilh and not sky <= k.ceilpic < sky + 11   # R_WallPrep
            up_a, up_b = upper(sa, sb), upper(sb, sa)
            if not up_a and not up_b:
                l.flags &= ~N.ML_DONTPEGTOP
                fixed += 1
                continue
            anchor = min(sa.ceilh, sb.ceilh)
            for s, f, k, up in ((a, sa, sb, up_a), (b, sb, sa, up_b)):
                if s.mid and not up and k.floorh <= f.floorh:
                    s.yoff = (s.yoff + anchor) % 128
                    fixed += 1
        if fixed:
            rep.fixes.append("%d upper-unpegged middle texture(s) re-anchored to the ceiling as in PC Doom "
                             "(Doom 64 pins them to height 0)" % fixed)

    # ------------------------------------------------------------------ main
    def convert(self, pc, mapnum, sky, music=None, lumpname=None):
        rep = Report()
        from collections import Counter
        self._switch_stats = Counter()
        self._switch_art = set()
        m = N64Map(lumpname or "MAP%02d" % mapnum)
        verts = [list(v) for v in pc.verts]
        lines = pc.lines
        sides = pc.sides

        # -------- geometry pre-fixes (operate on PC data copies)
        verts, lines, sides = self.prefix_geometry(pc, verts, rep)
        acs_info = acs.parse(pc.scripts) if pc.scripts else None
        tagcolors = acs_info.sector_colors if acs_info else {}
        # dart traps (Thing_Projectile): projector groups made while converting the specials
        self._dart_groups = {}
        used = [t.tid for t in pc.things] + [l.args[0] for l in pc.lines] + [x.tag for x in pc.sectors]
        self._dart_next = max([2000] + [u + 1 for u in used])
        if acs_info is not None and pc.format == "hexen":
            pc = self.bake_enter_scripts(pc, lines, sides, acs_info, rep)
        roles = MapRoles(_Shim(pc, lines, sides), self.tm)
        aligned = 0

        # -------- sectors
        lights = {}

        def color_index(level, tint=None):
            if tint is None:
                return max(0, min(255, level))
            r = int(min(255, level * tint[0]))
            g = int(min(255, level * tint[1]))
            b = int(min(255, level * tint[2]))
            key = (r, g, b)
            if key not in lights:
                lights[key] = len(lights)
            return 256 + lights[key]

        sky_idx = self.d64.sky_base + (sky - 1)
        secinfo = []
        for si, s in enumerate(pc.sectors):
            fp, finfo = self.tex(s.floorpic, "flat", rep)
            cp, cinfo = self.tex(s.ceilpic, "flat", rep)
            flags = 0
            if cinfo.get("sky"):
                cp = sky_idx
            if finfo.get("sky"):
                fp = sky_idx
            liquid = finfo.get("liquid")
            if liquid:
                flags |= N.MS_LIQUIDFLOOR
            special, sflags, note = self.sector_special(pc, s, rep)
            flags |= sflags
            level = light_to_level(s.light)
            tint = LIQUID_TINT.get(liquid)
            if pc.format == "hexen" and s.tag in tagcolors:
                r, g, b = tagcolors[s.tag]
                tint = (r / 255.0, g / 255.0, b / 255.0)
                level = int(level * 1.15)
            ci = color_index(level, tint)
            sec = Sector(s.floorh, s.ceilh, fp, cp, [ci] * 5, special, s.tag, flags)
            m.sectors.append(sec)
            secinfo.append({"liquid": liquid, "sky": bool(cinfo.get("sky")), "level": level})

        # -------- sidedefs
        for sd in sides:
            m.sides.append(Side(sd.xoff, sd.yoff, 0, 0, 0, sd.sector))
        side_tex = [None] * len(sides)   # resolved later per line context

        # -------- lines
        m.vx = [int(round(x * 65536)) for x, y in verts]
        m.vy = [int(round(y * 65536)) for x, y in verts]
        macros = []
        for li, l in enumerate(lines):
            flags = l.flags & 0x1FF
            special, tag = self.line_special(pc, l, rep, macros, acs_info)
            if isinstance(special, tuple):       # line flag effects
                special, extra = special
                flags |= extra
            nl = Line(l.v1, l.v2, flags, special, tag, l.side0, l.side1)
            two = l.side0 >= 0 and l.side1 >= 0
            if two:
                nl.flags |= N.ML_TWOSIDED
            else:
                nl.flags &= ~N.ML_TWOSIDED
            # textures
            for sidenum, back in ((l.side0, False), (l.side1, True)):
                if sidenum < 0:
                    continue
                sd = sides[sidenum]
                out = m.sides[sidenum]
                rtop = roles.role(sidenum, "top")
                rbot = roles.role(sidenum, "bottom")
                rmid = roles.role(sidenum, "mid")
                top, tinfo = self.tex(sd.top, "wall", rep, rtop)
                bot, binfo = self.tex(sd.bottom, "wall", rep, rbot, roles.side_liquid.get(sidenum))
                mid, minfo = self.tex(sd.mid, "wall", rep, rmid)
                if two and sd.mid not in ("", "-") and mid and not minfo.get("switch"):
                    # 2-sided middle texture: drawn masked (role mid2 picks a transparent grate)
                    nl.flags |= N.ML_DRAWMASKED
                same_art = self.tm.match_distance.get(sd.bottom.upper(), 1) <= 0.05 and                     not binfo.get("how", "").startswith(("role", "table:"))
                if rbot in ("step", "pitedge") and rtop is None and not binfo.get("switch") and not same_art:
                    # Doom 64 risers show the top rows of their art (yoff 0, lower unpegged):
                    # that is where its trims/bands are.  PC offsets were for the PC art (often
                    # 128 tall); BD64 textures that are the identical Doom 64 art keep theirs.
                    other = l.side1 if sidenum == l.side0 else l.side0
                    mids = (sd.mid not in ("", "-")) or (other >= 0 and sides[other].mid not in ("", "-"))
                    if not mids:
                        if sd.yoff or l.flags & N.ML_DONTPEGBOTTOM:
                            aligned += 1
                        m.sides[sidenum].yoff = 0
                        nl.flags &= ~N.ML_DONTPEGBOTTOM
                is_exit = (special & 0xFF) in (52, 124)
                if not back:
                    # Doom 64 draws the switch as a separate 32x32 overlay centred on the line, at a
                    # height set by the side's row offset; place_switch puts it where the PC button is
                    other_sd = sides[l.side1] if two else None
                    seglen = math.hypot(verts[l.v2][0] - verts[l.v1][0], verts[l.v2][1] - verts[l.v1][1])
                    if not two and minfo.get("switch"):
                        out.top, out.yoff = self.place_switch(
                            pc, l, sd, other_sd, "mid", sd.mid, seglen,
                            self.switch_index(minfo, sd.mid, is_exit), rep)
                        out.mid, out.bottom = mid, bot
                        nl.flags |= SWITCH_BITS_ONESIDED
                        continue
                    if two and binfo.get("switch"):
                        out.top, out.bottom = top, bot
                        out.mid, out.yoff = self.place_switch(
                            pc, l, sd, other_sd, "bottom", sd.bottom, seglen,
                            self.switch_index(binfo, sd.bottom, is_exit), rep)
                        nl.flags = (nl.flags | SWITCH_BITS_LOWER) & ~N.ML_DRAWMASKED
                        continue
                    if two and tinfo.get("switch"):
                        out.top, out.bottom = top, bot
                        out.mid, out.yoff = self.place_switch(
                            pc, l, sd, other_sd, "top", sd.top, seglen,
                            self.switch_index(tinfo, sd.top, is_exit), rep)
                        nl.flags = (nl.flags | SWITCH_BITS_UPPER) & ~N.ML_DRAWMASKED
                        continue
                out.top, out.bottom, out.mid = top, bot, mid
            m.lines.append(nl)

        self.fix_partial_mids(m, lines, sides, rep)
        self.fix_one_sided_masks(m, macros, rep)
        self.fix_low_sky(m, macros, rep, sky)
        from .clearance import fix_vertical
        raised = fix_vertical(m, macros)
        if raised:
            rep.fixes.append("%d low ceiling(s) raised by up to 8 units so the Doom 64 player (height 64) "
                             "fits where the PC player (56) walks: %s" % (
                                 len(raised), ", ".join("sector %d %d->%d (%s)" % r for r in raised)))
        self.fill_untextured(m, sides, macros, rep)
        self.fix_mid_pegging(m, macros, rep)
        sw = self._switch_stats
        if sw["placed"]:
            rep.fixes.append("%d switch overlay(s) placed on the PC button (%d from the SW1/SW2 art, %d clamped "
                             "into the wall, %d moved into use height)%s" % (
                                 sw["placed"], sw["button"], sw["clamped"], sw["reach"],
                                 "; art matched: " + ", ".join(sorted(self._switch_art)) if self._switch_art else ""))
        if aligned:
            rep.fixes.append("re-aligned %d step/pit-edge riser(s) to show the Doom 64 trim (yoff 0, "
                             "lower unpegged)" % aligned)
        # teleport destinations: Doom 64 matches line tag against the destination thing's tid
        self.things(pc, m, rep, lines)
        from .clearance import fix_props
        props = fix_props(m)
        if props:
            rep.fixes.append("%d solid decoration(s) moved so the Doom 64 player (radius 19) fits past them where "
                             "the PC player (16) did: %s" % (len(props), ", ".join(
                                 "type %d (%d,%d)->(%d,%d)" % (tp, a[0], a[1], b[0], b[1]) for tp, a, b, _g in props)))
        self.fix_teleports(pc, m, rep)
        m.macros = macros
        if self.opts.get("auto_colors") and not tagcolors:
            self.auto_colors(pc, m, verts, lines, sides, secinfo, lights, rep)
        m.lights = [Light(r, g, b, 255, 0) for (r, g, b), i in sorted(lights.items(), key=lambda kv: kv[1])]

        # -------- BSP + lumps
        self.build_bsp(m, rep)
        return m, rep

    # ------------------------------------------------------------------ geometry
    def auto_colors(self, pc, m, verts, lines, sides, secinfo, lights, rep):
        """Optional coloured lighting where the PC map shows a coloured light source (autolight.py)."""
        from . import autolight
        out, blend, notes = autolight.plan(pc, verts, lines, sides, [x["liquid"] for x in secinfo],
                                           [x["sky"] for x in secinfo])

        def index(rgb):
            if rgb not in lights:
                lights[rgb] = len(lights)
            return 256 + lights[rgb]

        n = 0
        for si, slots in enumerate(out):
            if not slots or si >= len(m.sectors):
                continue
            level = secinfo[si]["level"]
            cols = m.sectors[si].colors
            for k, v in enumerate(slots):
                if v is not None:
                    cols[k] = index(autolight.mix(level, v[0], v[1]))
            n += 1
        nb = 0
        for nl, l in zip(m.lines, lines):
            for sn in (l.side0, l.side1):
                if sn >= 0 and sides[sn].sector in blend:
                    nl.flags |= N.ML_BLENDING
                    nb += 1
                    break
        if n:
            rep.fixes.append("coloured lighting: %d sector(s) in %d room(s) (%d glowing floors, %d coloured lights, "
                             "%d coloured surroundings), %d line(s) blend wall colours"
                             % (n, notes["rooms"], notes["glow"], notes["light"], notes["ambient"], nb))

    def prefix_geometry(self, pc, verts, rep):
        """Split linedefs longer than the seg length limit; centre map if out of int16 range."""
        lines = [l for l in pc.lines]
        sides = [s for s in pc.sides]
        from .pcmap import PCLine, PCSide
        # remove zero-length lines
        keep = []
        for l in lines:
            if verts[l.v1] == verts[l.v2]:
                rep.fixes.append("removed zero-length linedef (%d,%d)" % tuple(verts[l.v1]))
                continue
            keep.append(l)
        lines = keep
        # coordinate range
        xs = [v[0] for v in verts]
        ys = [v[1] for v in verts]
        if xs and (max(xs) > 32000 or min(xs) < -32000 or max(ys) > 32000 or min(ys) < -32000):
            cx = (max(xs) + min(xs)) // 2
            cy = (max(ys) + min(ys)) // 2
            verts = [[x - cx, y - cy] for x, y in verts]
            for t in pc.things:
                t.x -= cx
                t.y -= cy
            rep.fixes.append("map recentred by (%d,%d) to fit int16 coordinates" % (-cx, -cy))
        # long lines: Doom 64 stores seg length as (short)(len*16) -> must stay < 2048 units
        maxlen = limits.MAX_SEG_LENGTH
        out = []
        nsplit = 0
        for l in lines:
            x1, y1 = verts[l.v1]
            x2, y2 = verts[l.v2]
            ln = math.hypot(x2 - x1, y2 - y1)
            if ln < maxlen:
                out.append(l)
                continue
            parts = int(ln // maxlen) + 1
            prev = l.v1
            # duplicate sidedefs per piece so x offsets stay continuous
            for k in range(1, parts + 1):
                if k < parts:
                    nx = int(round(x1 + (x2 - x1) * k / parts))
                    ny = int(round(y1 + (y2 - y1) * k / parts))
                    verts.append([nx, ny])
                    nv = len(verts) - 1
                else:
                    nv = l.v2
                s0, s1 = l.side0, l.side1
                if k > 1:
                    px, py = verts[prev]
                    d0 = int(round(math.hypot(px - x1, py - y1)))
                    if s0 >= 0:
                        o = sides[s0]
                        sides.append(PCSide(o.xoff + d0, o.yoff, o.top, o.bottom, o.mid, o.sector))
                        s0 = len(sides) - 1
                if s1 >= 0 and k < parts:
                    ex, ey = verts[nv]
                    d1 = int(round(math.hypot(x2 - ex, y2 - ey)))
                    o = sides[l.side1]
                    sides.append(PCSide(o.xoff + d1, o.yoff, o.top, o.bottom, o.mid, o.sector))
                    s1 = len(sides) - 1
                out.append(PCLine(prev, nv, l.flags, l.special, l.tag, s0, s1, l.args))
                prev = nv
            nsplit += 1
        if nsplit:
            rep.fixes.append("split %d linedef(s) longer than %d units (seg length limit)" % (nsplit, maxlen))
        return verts, out, sides

    # ------------------------------------------------------------------ textures
    def masked_for(self, pcname):
        n = pcname.upper()
        if "BAR" in n or "BRN" in n or "VINE" in n:
            return "C97"
        if "SPACE" in n or "GRAT" in n:
            return "C500"
        return MASKED_D64[0]

    # ------------------------------------------------------------------ sectors
    def sector_special(self, pc, s, rep):
        sp = s.special
        flags = 0
        if pc.format == "hexen":
            if sp & 1024:
                flags |= N.MS_SECRET
            dmg = sp & 768
            if dmg == 256:
                flags |= N.MS_DAMAGEX5
            elif dmg == 512:
                flags |= N.MS_DAMAGEX10
            elif dmg == 768:
                flags |= N.MS_DAMAGEX20
            base = sp & 255
            if 65 <= base <= 81:
                vs = base - 64
            elif base == 0:
                vs = 0
            else:
                rep.drop_special("sector %d" % base, "ZDoom sector special without Doom 64 equivalent")
                vs = 0
        else:
            vs = sp & 31 if sp < 32 else sp
            if sp >= 32:      # Boom generalized bits
                if sp & 128:
                    flags |= N.MS_SECRET
                d = (sp >> 5) & 3
                flags |= (0, N.MS_DAMAGEX5, N.MS_DAMAGEX10, N.MS_DAMAGEX20)[d]
                vs = sp & 31
        if vs not in SP.VANILLA_SECTORS:
            rep.drop_special("sector %d" % vs, "unknown sector special")
            return 0, flags, ""
        d64s, f, note = SP.VANILLA_SECTORS[vs]
        if "dropped" in note:
            rep.drop_special("sector %d" % vs, note)
        elif "approx" in note:
            rep.approx_special("sector %d" % vs, note)
        return d64s, flags | f, note

    # ------------------------------------------------------------------ lines
    def line_special(self, pc, l, rep, macros, acs_info):
        if pc.format == "hexen":
            return self.hexen_special(l, rep, macros, acs_info)
        sp = l.special
        if sp == 0:
            return 0, l.tag
        if sp in SP.VANILLA_LINE_FLAGS:
            fl = {"scrollleft": N.ML_SCROLLLEFT, "scrollright": N.ML_SCROLLRIGHT}[SP.VANILLA_LINE_FLAGS[sp]]
            return (0, fl), l.tag
        if sp in SP.VANILLA_LINES:
            act, bits, note = SP.VANILLA_LINES[sp]
            if "approx" in note:
                rep.approx_special("line %d" % sp, note)
            tag = l.tag
            if act == 124:
                tag = self.opts.get("secret_target", 0)
            return act | bits, tag
        rep.drop_special("line %d" % sp, SP.VANILLA_DROPPED.get(sp, "no Doom 64 equivalent / Boom generalized"))
        return 0, l.tag

    def hexen_special(self, l, rep, macros, acs_info):
        sp = l.special
        a = l.args
        if sp == 0:
            return 0, 0
        spac = (l.flags >> 10) & 7
        rep_ = SP.HEXEN_REPEAT & l.flags
        trig = {SP.SPAC_CROSS: N.MLU_CROSS, SP.SPAC_USE: N.MLU_USE, SP.SPAC_MCROSS: N.MLU_CROSS,
                SP.SPAC_IMPACT: N.MLU_SHOOT, SP.SPAC_PUSH: N.MLU_USE, SP.SPAC_PCROSS: N.MLU_CROSS}.get(spac, N.MLU_USE)
        bits = trig | (N.MLU_REPEAT if rep_ else 0)
        fast = a[1] >= 64 if len(a) > 1 else False
        if sp in (100, 101, 102, 103):
            fl = {100: N.ML_SCROLLLEFT, 101: N.ML_SCROLLRIGHT, 102: N.ML_SCROLLUP, 103: N.ML_SCROLLDOWN}[sp]
            return (0, fl), 0
        if sp == 12 or sp == 13:      # Door_Raise / Door_LockedRaise
            key = SP.HEXEN_LOCKS.get(a[3], 0) if sp == 13 else 0
            if key and self.opts.get("dm_only"):
                # keys never spawn in deathmatch (MF_NOTDMATCH): a locked door would never open
                rep.approx_special("hexen 13 (lock %d)" % a[3], "key lock dropped (deathmatch-only set: "
                                   "keys do not spawn in deathmatch)")
                key = 0
            if a[0] == 0:
                return (117 if fast else 1) | N.MLU_USE | N.MLU_REPEAT | key, 0
            return (108 if fast else 4) | bits | key, a[0]
        if sp == 11:                  # Door_Open
            if a[0] == 0:
                return (118 if fast else 31) | N.MLU_USE | (N.MLU_REPEAT if rep_ else 0), 0
            return (109 if fast else 2) | bits, a[0]
        if sp == 10:
            return (110 if fast else 3) | bits, a[0]
        byvalue = {20: "floor_lowerbyvalue", 23: "floor_raisebyvalue", 40: "ceiling_lowerbyvalue",
                   41: "ceiling_raisebyvalue", 65: "plat_upbyvalue", 63: "plat_downbyvalue"}
        if sp in byvalue:
            # exact height through a Doom 64 macro: set the global integer (204), run a custom mover
            act, fastact, hi, mul, sign = acs.BYVALUE[byvalue[sp]]
            h = a[hi] * mul * sign
            ent = [(10, h, 204), (10, a[0], fastact if a[1] >= 64 else act)]
            return self.macro_or_special(ent, bits, macros)
        simple = {21: 38, 22: (19, "lower to nearest approximated"),
                  25: 119, 24: (5, "raise to highest approximated"),
                  28: 56, 44: 57, 61: 54, 60: 53, 207: 53, 217: 8,
                  196: (25, "crush-and-raise variant approximated"),
                  62: 10, 206: 10, 64: 122}
        if sp in simple:
            v = simple[sp]
            if isinstance(v, tuple):
                rep.approx_special("hexen %d" % sp, v[1])
                v = v[0]
            if v == 10 and fast:
                v = 121
            return v | bits, a[0]
        if sp in (70, 71):            # Teleport(tid, tag)
            tid = a[0]
            if tid == 0:
                tid = 1000 + a[1]     # resolved in fix_teleports via sector tag
                self._pending_tele = getattr(self, "_pending_tele", {})
                self._pending_tele[tid] = a[1]
            return 39 | bits, tid
        if sp in (243, 74, 75):
            return 52 | bits, 0
        if sp == 244:
            return 124 | bits, self.opts.get("secret_target", 0)
        if sp == 80 and acs_info is not None:    # ACS_Execute(script, map, ...)
            ent, notes = acs_info.script_macro(a[0], dart=self.dart_group)
            if ent:
                for n in notes:
                    rep.approx_special("hexen 80 (ACS script %d)" % a[0], n)
                return self.macro_or_special(ent, bits, macros)
            rep.drop_special("hexen 80 (ACS script %d)" % a[0],
                             "script not convertible to a Doom 64 macro (%s)" % notes)
            return 0, 0
        names = {9: "Line_Horizon", 121: "Line_SetIdentification", 181: "Plane_Align (slopes unsupported)",
                 160: "Sector_Set3DFloor (3D floors unsupported)", 208: "TranslucentLine",
                 135: "Thing_Spawn", 237: "ChangeCamera", 242: "unsupported"}
        rep.drop_special("hexen %d" % sp, names.get(sp, "no Doom 64 equivalent"))
        return 0, 0

    @staticmethod
    def moving_sectors(m, macros):
        """Sectors some line special or macro moves (by tag)."""
        tags = {l.tag for l in m.lines if l.special and l.tag}
        for mac in macros:
            tags.update(e[1] for e in mac if e[2] not in (202, 203, 204))
        return {i for i, x in enumerate(m.sectors) if x.tag and x.tag in tags}

    def fix_partial_mids(self, m, lines, sides, rep):
        """2-sided middle textures that cover only part of their opening.  PC Doom draws a 2-sided
        middle once, without vertical tiling, so a 64-tall grate under the top of a 184-tall
        arch is a band at the top and the rest of the arch is open.  Doom 64 tiles a masked middle
        over the whole opening (R_WallPrep draws it from m_top to m_bottom), so the grate filled
        the arch (LIMEWAR Slime Time).  On lines the player walks through (not ML_BLOCKING) a
        middle whose PC image leaves more than 8 units of the opening uncovered is dropped.  On
        blocking lines it is kept: a fence that fills the gap matches what the line does."""
        dropped = 0
        names = set()
        for li, nl in enumerate(m.lines):
            if not (nl.flags & N.ML_DRAWMASKED) or nl.flags & N.ML_BLOCKING:
                continue
            if nl.side0 < 0 or nl.side1 < 0:
                continue
            pl = lines[li]
            a, b = m.sectors[m.sides[nl.side0].sector], m.sectors[m.sides[nl.side1].sector]
            top, bot = min(a.ceilh, b.ceilh), max(a.floorh, b.floorh)
            op = top - bot
            if op <= 0:
                continue
            partial = []
            for sn in (nl.side0, nl.side1):
                if not m.sides[sn].mid:
                    continue
                sd = sides[sn]
                H = self._pc_height(sd.mid)
                if H is None:
                    partial.append(False)
                    continue
                # PC: texture top at the lower ceiling (or floor + height when lower-unpegged) + yoff
                t = (bot + H if pl.flags & N.ML_DONTPEGBOTTOM else top) + sd.yoff
                cov = max(0, min(t, top) - max(t - H, bot))
                partial.append(op - cov > 8)
                if op - cov > 8:
                    names.add(sd.mid.upper())
            if partial and all(partial):
                for sn in (nl.side0, nl.side1):
                    m.sides[sn].mid = 0
                nl.flags &= ~N.ML_DRAWMASKED
                dropped += 1
        if dropped:
            rep.fixes.append("%d 2-sided middle texture(s) dropped that cover only part of a walk-through "
                             "opening on PC (Doom 64 would tile them over the whole opening): %s" % (
                                 dropped, ", ".join(sorted(names))))

    def fix_low_sky(self, m, macros, rep, skynum=1):
        """Sky below the horizon.  Doom 64 does not draw sky ceilings: the sky is a backdrop that
        covers the view only down to about the horizon (R_RenderSkyPic / the cloud and fire
        quads), and an upper wall is never drawn when the back ceiling is sky (R_WallPrep).  PC
        maps use sky "hacks": a closed sky sector (floor = ceiling) as the top of a boundary wall,
        or a sky void at the bottom of a pit, next to an area with a higher (sky) ceiling.  Seen
        from that area, the skipped upper shows sky down to the low ceiling; when that ceiling is
        below (or barely above) the viewer's eye, the sky is needed below the horizon, where Doom 64
        has nothing to draw: hall-of-mirrors at the bottom of the sky (LIMEWAR Alive Complex,
        Satan's Coney Island Disco Palace).
        How far below the horizon the backdrop reaches depends on the sky (SKY_BAND_BELOW, in lines
        of the 240-line view, horizon at 120): mountains 50 (the MOUNT* picture ends at line 170),
        space 8 (SPACE ends at 128), clouds and fire 0 (their quads end at the horizon); the evil
        and void skies fill the whole view and need nothing.  A gap edge at height Z seen from eye
        height E at distance d is (E - Z) * 160 / d lines below the horizon (90-degree view, 160
        units of projection), so every walkable sector within SKY_VIEW_RANGE asks for
        Z >= E - band * d / 160 (+ SKY_EYE_MARGIN when the band is 0).  The viewer can be anywhere
        nearby, not just next to the line: a tower floor at 448 sees the sky above a 480 boundary
        from below (Satan's Coney Island).
        Fix: such a low sky sector is raised to the highest of those heights (at most to the higher
        neighbour's ceiling); its own walls rise that far and, when it was a void or wall top nobody
        stood in, it takes the neighbour's light.  A sector that was impassable
        (opening < 56) gets ML_BLOCKING on the lines that became passable, so a void stays a wall."""
        sky = self.d64.sky_base
        is_sky = lambda s: sky <= s.ceilpic < sky + 11
        moving = self.moving_sectors(m, macros)
        before = {}
        for li, l in enumerate(m.lines):
            if l.side0 >= 0 and l.side1 >= 0:
                a, b = m.sectors[m.sides[l.side0].sector], m.sectors[m.sides[l.side1].sector]
                before[li] = min(a.ceilh, b.ceilh) - max(a.floorh, b.floorh)
        # bounding boxes of walkable sectors, for "who can see this line"
        bb = {}
        for l in m.lines:
            for sn in (l.side0, l.side1):
                if sn < 0:
                    continue
                si = m.sides[sn].sector
                for v in (l.v1, l.v2):
                    x, y = m.vx[v] / 65536.0, m.vy[v] / 65536.0
                    b0 = bb.get(si)
                    bb[si] = (x, y, x, y) if b0 is None else (min(b0[0], x), min(b0[1], y),
                                                              max(b0[2], x), max(b0[3], y))
        walk = [(si, b) for si, b in bb.items()
                if m.sectors[si].ceilh - m.sectors[si].floorh >= 56 and si not in moving]

        band = SKY_BAND_BELOW.get(skynum, 0)
        if band is None:
            return                        # this sky fills the whole view: nothing to fix
        margin = SKY_EYE_MARGIN if band == 0 else 0

        def eye_near(l):
            """Lowest gap edge height that keeps the sky inside the backdrop for every nearby eye."""
            x1, y1 = m.vx[l.v1] / 65536.0, m.vy[l.v1] / 65536.0
            x2, y2 = m.vx[l.v2] / 65536.0, m.vy[l.v2] / 65536.0
            R = SKY_VIEW_RANGE
            e = None
            for si, b in walk:
                # distance from the line to the sector's bounding box (0 when they overlap)
                dx = max(b[0] - max(x1, x2), min(x1, x2) - b[2], 0.0)
                dy = max(b[1] - max(y1, y2), min(y1, y2) - b[3], 0.0)
                d = (dx * dx + dy * dy) ** 0.5
                if d > R:
                    continue
                z = m.sectors[si].floorh + VIEWHEIGHT - max(band - 4, 0) * d / 160.0 + margin
                e = z if e is None else max(e, z)
            return e
        eyes = {}
        raised = {}
        donor = {}
        for _ in range(8):
            want = {}
            for li, l in enumerate(m.lines):
                if l.side0 < 0 or l.side1 < 0:
                    continue
                ia, ib = m.sides[l.side0].sector, m.sides[l.side1].sector
                for fi, bi in ((ia, ib), (ib, ia)):
                    f, b = m.sectors[fi], m.sectors[bi]
                    if bi in moving or not is_sky(b) or b.ceilh >= f.ceilh:
                        continue
                    if f.ceilh - f.floorh < 56:
                        continue                  # nobody stands in the front sector
                    if li not in eyes:
                        eyes[li] = eye_near(l)
                    eye = max(f.floorh + VIEWHEIGHT + margin, eyes[li] if eyes[li] is not None else -32768)
                    if b.ceilh >= eye:
                        continue                  # the gap edge stays inside the sky backdrop
                    # just high enough that the sky starts above every nearby eye (less wall, more
                    # of the sky picture), never above the neighbour's ceiling
                    need = -(-int(math.ceil(eye)) // 8) * 8
                    want[bi] = max(want.get(bi, b.ceilh), min(f.ceilh, need))
                    donor.setdefault(bi, fi)
            if not want:
                break
            for bi, h in want.items():
                raised.setdefault(bi, m.sectors[bi].ceilh)
                m.sectors[bi].ceilh = h
        if not raised:
            return
        # a sky hack sector nobody stood in (void, wall top) is usually unlit; its walls are now seen,
        # so it takes the light of the area next to it
        for bi, old in raised.items():
            if old - m.sectors[bi].floorh < 56 and bi in donor:
                m.sectors[bi].colors = list(m.sectors[donor[bi]].colors)
        blocked = 0
        for li, l in enumerate(m.lines):
            if li not in before or before[li] >= 56 or l.flags & N.ML_BLOCKING:
                continue
            a, b = m.sides[l.side0].sector, m.sides[l.side1].sector
            if a not in raised and b not in raised:
                continue
            sa, sb = m.sectors[a], m.sectors[b]
            if min(sa.ceilh, sb.ceilh) - max(sa.floorh, sb.floorh) >= 56:
                l.flags |= N.ML_BLOCKING
                blocked += 1
        rep.fixes.append("%d low sky sector(s) raised so the sky starts above every nearby eye and none shows below the "
                         "horizon (Doom 64 has no sky there): %s; %d line(s) made blocking to keep them "
                         "impassable" % (len(raised), ", ".join(
                             "%d %d->%d" % (k, v, m.sectors[k].ceilh) for k, v in sorted(raised.items())),
                             blocked))

    def fix_one_sided_masks(self, m, macros, rep):
        """A 2-sided middle texture on only one side.  GZDoom draws it from that side only; Doom 64
        sets ML_DRAWMASKED per line and draws each seg's own middle, so the bare side shows the '?'
        texture.  A dart-trap slot on BD64's Simple Death does this: its mouth has a wall picture on
        the closet side, and the player looks at the bare side.
        If the bare side can be seen: drop the middle when its own side cannot be seen (it faces a
        closet no player fits in), else give both sides the texture."""
        moving = self.moving_sectors(m, macros)

        def roomy(si):
            x = m.sectors[si]
            return x.ceilh - x.floorh >= 56 or si in moving

        links = {}
        for l in m.lines:
            if l.side0 >= 0 and l.side1 >= 0:
                s0, s1 = m.sides[l.side0].sector, m.sides[l.side1].sector
                links.setdefault(s0, []).append((l, s1))
                links.setdefault(s1, []).append((l, s0))

        def seen(si, line):
            """A side is seen from its own sector or through it from a neighbour a player fits in."""
            return roomy(si) or any(roomy(o) for l2, o in links.get(si, ()) if l2 is not line)

        dropped = copied = 0
        for l in m.lines:
            if not (l.flags & N.ML_DRAWMASKED) or l.side0 < 0 or l.side1 < 0:
                continue
            a, b = m.sides[l.side0], m.sides[l.side1]
            if bool(a.mid) == bool(b.mid):
                continue
            has, bare = (a, b) if a.mid else (b, a)
            if not seen(bare.sector, l):
                continue              # nobody sees the bare side
            if not seen(has.sector, l):
                has.mid = 0
                l.flags &= ~N.ML_DRAWMASKED
                dropped += 1
            else:
                bare.mid = has.mid
                bare.yoff = has.yoff
                copied += 1
        if dropped or copied:
            rep.fixes.append("2-sided middle on one side only: %d dropped (faces a closet no player fits "
                             "in), %d copied to the bare side (Doom 64 would draw '?')" % (dropped, copied))

    def fill_untextured(self, m, sides, macros, rep):
        """Wall parts the source left empty ('-') that Doom 64 would draw: one-sided middles,
        uppers (back ceiling lower and not sky) and lowers (back floor higher).  GZDoom hides some
        of these (dart-trap closets behind see-through slots, sky hacks, HOM nobody sees); Doom 64
        draws its '?' texture there.  Fill them from the side's own parts, else the sector's most
        used wall, else the neighbouring sectors'.  Parts next to a sector that a special or macro
        moves are filled too, since they show once it moves."""
        from collections import Counter
        sky = self.d64.sky_base
        bad = {self.d64.index.get(n) for n in ("BLANK", "?")}
        sw = lambda t: self.d64.is_switch(t) or t in bad
        moving = self.moving_sectors(m, macros)
        per_sec = {}
        nbr = {}
        for l in m.lines:
            two = l.side0 >= 0 and l.side1 >= 0
            for sn, on in ((l.side0, l.side1), (l.side1, l.side0)):
                if sn < 0:
                    continue
                out = m.sides[sn]
                c = per_sec.setdefault(out.sector, Counter())
                for t in ((out.top, out.bottom) if two else (out.mid, out.top, out.bottom)):
                    if t and not sw(t) and t < sky:
                        c[t] += 1
                if on >= 0:
                    nbr.setdefault(out.sector, set()).add(m.sides[on].sector)
        filled = Counter()
        for l in m.lines:
            two = l.side0 >= 0 and l.side1 >= 0
            for sn, on in ((l.side0, l.side1), (l.side1, l.side0)):
                if sn < 0:
                    continue
                out, sd = m.sides[sn], sides[sn]
                parts = ("top", "bottom") if two else ("mid",)
                fs = m.sectors[out.sector]
                bs = m.sectors[m.sides[on].sector] if on >= 0 else None
                mov = out.sector in moving or (on >= 0 and m.sides[on].sector in moving)
                if fs.ceilh <= fs.floorh and not mov:
                    continue              # inside a closed, static sector: never seen
                for part in parts:
                    if getattr(out, part) or getattr(sd, part) not in ("", "-"):
                        continue
                    if part == "top" and (bs.ceilpic >= sky or (bs.ceilh >= fs.ceilh and not mov)):
                        continue          # no upper below a sky ceiling / never visible
                    if part == "bottom" and bs.floorh <= fs.floorh and not mov:
                        continue
                    pick = None
                    for t in (out.top, out.bottom, out.mid):
                        if t and not sw(t) and t < sky and not (two and t == out.mid):
                            pick = t
                            break
                    if pick is None and per_sec.get(out.sector):
                        pick = per_sec[out.sector].most_common(1)[0][0]
                    if pick is None:
                        c = Counter()
                        for n in nbr.get(out.sector, ()):
                            c.update(per_sec.get(n, {}))
                        if c:
                            pick = c.most_common(1)[0][0]
                    if pick is None and on >= 0:
                        o = m.sides[on]
                        pick = next((t for t in (o.top, o.bottom, o.mid) if t and not sw(t) and t < sky), None)
                    if pick is None:
                        pick = self.d64.tex(self.tm.table["defaults"]["wall"])
                    setattr(out, part, pick)
                    filled[(part, self.d64.textures[pick])] += 1
        if filled:
            rep.fixes.append("filled %d untextured wall part(s) Doom 64 would draw as '?': %s" % (
                sum(filled.values()), ", ".join("%s->%s x%d" % (k[0], k[1], v) for k, v in filled.most_common())))

    def macro_or_special(self, ent, bits, macros):
        """ent: [(batch, tag, special)].  A single plain action stays a line special (no macro:
        Doom 64 runs only one macro at a time); anything else becomes a MACRO."""
        if len(ent) == 1 and ent[0][2] not in (203, 204):
            return ent[0][2] | bits, ent[0][1]
        # Lines may share a macro only when they all repeat: a one-shot line disables its macro
        # (P_SuspendMacro sets its id to 0) for every line that uses it.
        reuse = getattr(self, "_repeat_macros", None)
        if reuse is None or reuse[0] is not macros:
            reuse = self._repeat_macros = (macros, {})
        key = tuple(ent)
        if bits & N.MLU_REPEAT and key in reuse[1]:
            return (256 + reuse[1][key]) | bits, 0
        macros.append(list(ent) + [(0, 0, 0)])
        if bits & N.MLU_REPEAT:
            reuse[1][key] = len(macros) - 1
        return (256 + len(macros) - 1) | bits, 0

    def dart_group(self, pairs):
        """[(spot_tid, byte_angle)] fired together -> tid of Doom 64 dart projectors (2050)."""
        key = tuple(sorted(set(pairs)))
        if key not in self._dart_groups:
            self._dart_groups[key] = self._dart_next
            self._dart_next += 1
        return self._dart_groups[key]

    # ------------------------------------------------------------------ enter scripts
    def bake_enter_scripts(self, pc, lines, sides, acs_info, rep):
        """Apply what the map's "enter" scripts do at map start to the sectors (Doom 64 has no
        map-start trigger).  In the BD64 deathmatch maps these open the arena: their monster-wave
        waits are already satisfied in deathmatch, where no waves spawn."""
        import copy
        nb = {}
        for l in lines:
            if l.side0 >= 0 and l.side1 >= 0:
                a, b = sides[l.side0].sector, sides[l.side1].sector
                if a != b:
                    nb.setdefault(a, set()).add(b)
                    nb.setdefault(b, set()).add(a)
        secs = None
        for n in acs_info.enter_scripts():
            st, notes = acs_info.steps(n, keep=("light_strobe", "light_strobedoom"))
            if st is None:
                rep.warnings.append("enter script %d not baked (%s)" % (n, notes))
                continue
            for s in st:
                if s[0] != "call" or not s[2]:
                    continue
                _, fn, v = s
                if secs is None:
                    secs = [copy.copy(x) for x in pc.sectors]
                tagged = [i for i, x in enumerate(secs) if v[0] and x.tag == v[0]]
                done = True
                for i in tagged:
                    x = secs[i]
                    nf = [secs[j].floorh for j in nb.get(i, ())]
                    nc = [secs[j].ceilh for j in nb.get(i, ())]
                    if fn == "floor_lowertolowest":
                        x.floorh = min([x.floorh] + nf)
                    elif fn == "floor_lowertonearest":
                        x.floorh = max([f for f in nf if f < x.floorh] or [x.floorh])
                    elif fn == "floor_raisetonearest":
                        x.floorh = min([f for f in nf if f > x.floorh] or [x.floorh])
                    elif fn in ("floor_raisebyvalue", "floor_lowerbyvalue") and len(v) > 2:
                        x.floorh += v[2] if fn == "floor_raisebyvalue" else -v[2]
                    elif fn in ("ceiling_raisebyvalue", "ceiling_lowerbyvalue") and len(v) > 2:
                        x.ceilh += v[2] if fn == "ceiling_raisebyvalue" else -v[2]
                    elif fn == "door_open":
                        x.ceilh = max(x.ceilh, min(nc or [x.ceilh]) - 4)
                    elif fn == "door_close":
                        x.ceilh = x.floorh
                    elif fn in ("light_strobe", "light_strobedoom"):
                        x.special = (x.special & ~255) | (64 + 2)     # Doom "strobe fast"
                    else:
                        done = False
                if not tagged:
                    continue
                if done:
                    rep.fixes.append("enter script %d: %s(%s) applied at map start (%d sector(s))" % (
                        n, fn, ", ".join(map(str, v)), len(tagged)))
                else:
                    rep.warnings.append("enter script %d: %s not baked" % (n, fn))
            for note in notes:
                rep.approx_special("enter script %d" % n, note)
        if secs is None:
            return pc
        pc2 = copy.copy(pc)
        pc2.sectors = secs
        return pc2

    # ------------------------------------------------------------------ things
    def things(self, pc, m, rep, lines):
        # dart projectors: one Doom 64 MT_DEST_PROJECTILE (2050) per map spot and group, facing the
        # Thing_Projectile angle (Doom 64 darts fly along the projector's angle)
        groups = getattr(self, "_dart_groups", {})
        if groups:
            spots = {}
            for t in pc.things:
                if t.tid:
                    spots.setdefault(t.tid, []).append(t)
            for key, gtid in sorted(groups.items(), key=lambda kv: kv[1]):
                n = 0
                for tid, ang in key:
                    for t in spots.get(tid, []):
                        a = int(round(ang * 360 / 256.0)) % 360
                        m.things.append(Thing(t.x, t.y, max(t.z, 0) + DART_Z, a - a % 45, 2050, 7, gtid))
                        n += 1
                rep.fixes.append("dart trap tid %d: %d projector(s) from map spots %s" % (
                    gtid, n, ", ".join("%d@%d" % p for p in key)))
        for t in pc.things:
            ty = t.type
            d = SP.THINGS.get(ty)
            if d is None and pc.format == "hexen":
                d = SP.BD64_THINGS.get(ty)
            if d is None:
                why = SP.THINGS_DROPPED.get(ty) or (SP.ZDOOM_HELPERS.get(ty) if pc.format == "hexen" else None)
                rep.drop_thing(ty, why or "no Doom 64 equivalent")
                continue
            if pc.format == "hexen":
                opt = t.flags & 0xF
                single, coop, dm = t.flags & 0x100, t.flags & 0x200, t.flags & 0x400
                if not single and (coop or dm):
                    opt |= N.MTF_MULTI
                if not dm and (single or coop):
                    opt |= N.MTF_NODEATHMATCH
                if not coop and single:
                    opt |= N.MTF_NONETGAME
                tid = t.tid
                z = t.z
            else:
                opt = t.flags & 0x1F
                tid = 0
                z = 0
            if ty in (1, 2, 3, 4, 11):
                opt |= 7          # starts appear on all skills
            m.things.append(Thing(t.x, t.y, z, t.angle, d, opt, tid))

    def fix_teleports(self, pc, m, rep):
        # map sector tag -> destination things in sectors with that tag
        from .geom import point_in_sector_finder
        find = point_in_sector_finder(m)
        dests = [t for t in m.things if t.type == 14]
        pending = getattr(self, "_pending_tele", {})
        bytag = {}
        for t in dests:
            sec = find(t.x, t.y)
            if sec is not None:
                bytag.setdefault(m.sectors[sec].tag, []).append(t)
        if pc.format == "hexen":
            for tid, stag in pending.items():
                for t in bytag.get(stag, []):
                    if t.tid == 0:
                        t.tid = tid
            self._pending_tele = {}
            return
        used = set()
        for l in m.lines:
            if (l.special & 0xFF) in (39, 125) and l.tag:
                ds = bytag.get(l.tag, [])
                if not ds:
                    rep.warnings.append("teleport line tag %d has no destination" % l.tag)
                for t in ds:
                    t.tid = l.tag
                    used.add(l.tag)

    # ------------------------------------------------------------------ BSP
    def build_bsp(self, m, rep, split_weight=None):
        verts = [(x / 65536.0, y / 65536.0) for x, y in zip(m.vx, m.vy)]
        nb = NodeBuilder(verts, m.lines, m.sides, rep.warnings)
        if split_weight:
            nb.split_cost = split_weight
        nb.run()
        if nb.unmatched:
            rep.warnings.append("%d segs could not be placed on their leaf polygon" % nb.unmatched)
        m.vx = [int(round(x * 65536)) for x in nb.vxf]
        m.vy = [int(round(y * 65536)) for y in nb.vyf]
        m.segs = [N.Seg(*s) for s in nb.out_segs]
        m.ssectors = list(nb.out_ss)
        m.leafs = nb.out_leafs
        m.nodes = []
        for (px, py, dx, dy, bbf, bbb, cf, cb) in nb.out_nodes:
            m.nodes.append(N.Node(px, py, dx, dy, [list(bbf), list(bbb)], [cf, cb]))
        bm, _ = build_blockmap(nb.vxf, nb.vyf, m.lines)
        m.blockmap = bm
        m.reject = build_reject(len(m.sectors))
        prune_vertices(m)


def prune_vertices(m):
    used = set()
    for l in m.lines:
        used.add(l.v1)
        used.add(l.v2)
    for s in m.segs:
        used.add(s.v1)
        used.add(s.v2)
    for lf in m.leafs:
        for v, _ in lf:
            used.add(v)
    remap = {}
    nx, ny = [], []
    for i in sorted(used):
        remap[i] = len(nx)
        nx.append(m.vx[i])
        ny.append(m.vy[i])
    m.vx, m.vy = nx, ny
    for l in m.lines:
        l.v1, l.v2 = remap[l.v1], remap[l.v2]
    for s in m.segs:
        s.v1, s.v2 = remap[s.v1], remap[s.v2]
    m.leafs = [[(remap[v], s) for v, s in lf] for lf in m.leafs]
