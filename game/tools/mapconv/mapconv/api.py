"""High-level entry points for the CLI and the ROM patcher.

    convert_set(set_cfg, source, d64_wad, outdir)  -> metadata dict (+ files in outdir)
    build_wad(original_wad, out_path, limewar_wad, bd64_dir)  -> writes a new N64 DOOM64.WAD
    mpinfo_text(metadata_list) -> MPINFO lump text
"""
import json
import os
import time

from .wad import Wad, Lump
from .d64data import D64Data
from .texmap import TextureMapper, DATA_DIR
from .pcmap import PCMap, find_maps
from .convert import Converter
from .validate import validate
from .n64map import N64Map
from . import limits
from . import bd64 as bd64mod

SKY_FLATS = ["F_SKYA", "F_SKYB", "F_SKYC", "F_SKYD", "F_SKYE", "F_SKYF", "F_SKYG", "F_SKYH", "F_SKYI",
             "F_SKYJ", "F_SKYK"]
SKY_DESC = {1: "purple clouds + lightning", 2: "red clouds", 3: "orange clouds + mountains", 4: "fire (red)",
            5: "orange fog clouds", 6: "space", 7: "space (evil fade)", 8: "void (teal fog)", 9: "fire (green)",
            10: "purple clouds + mountains", 11: "space + mountains"}

DOOM64_KNOWN_TYPES = None


def load_set(cfg):
    if isinstance(cfg, dict):
        return cfg
    p = cfg
    if not os.path.exists(p):
        p = os.path.join(DATA_DIR, "sets", cfg + ".json")
    return json.load(open(p))


def assign_music_sky(cfg, i, n):
    pool = cfg.get("music_pool") or list(range(93, 113))
    mus = pool[(cfg.get("music_offset", 0) + i * cfg.get("music_stride", 7)) % len(pool)]
    sp = cfg.get("sky_pool") or list(range(1, 12))
    sky = sp[(i * cfg.get("sky_stride", 1)) % len(sp)]
    return mus, sky


def make_mapper(cfg, d64, w, source):
    """TextureMapper for a set: main table + BD64 table, with the source's own art for
    image matching of names the tables do not know."""
    from .pctex import PCTextureSource
    extra = []
    pal = None
    if cfg.get("source_kind") == "bd64":
        p = os.path.join(DATA_DIR, "bd64_texture_map.json")
        if os.path.exists(p):
            extra.append(p)
        pal = bd64mod.find_palette(source)
    src_images = PCTextureSource([w], pal) if (pal or cfg.get("source_kind") == "bd64") else None
    return TextureMapper(d64, extra_tables=extra, source=src_images)


def _source_wad(cfg, source):
    if cfg.get("source_kind") == "bd64":
        w, path = bd64mod.find_bd64_maps(source)
        return w, path
    return Wad.load(source), source


UNMAKER = 84
DUP_PRIORITY = [(2006, "BFG"), (2005, "chainsaw"), (2023, "berserk")]


def dup_to_unmaker(m):
    """LIMEWAR rule: a map with two or more BFGs, chainsaws or berserk packs gets one of them
    (BFG first, then chainsaw, then berserk; the copy with the highest thing index) turned
    into an Unmaker at the same spot, angle and flags.  At most one Unmaker per map; nothing
    changes when the map already has one.  Returns a report line or None."""
    if any(t.type == UNMAKER for t in m.things):
        return None
    for tp, name in DUP_PRIORITY:
        idx = [i for i, t in enumerate(m.things) if t.type == tp]
        if len(idx) >= 2:
            t = m.things[idx[-1]]
            t.type = UNMAKER
            return ("duplicate %s (%d on the map) at (%d,%d), thing %d, replaced by an Unmaker "
                    "(same spot, angle and flags)" % (name, len(idx), t.x, t.y, idx[-1]))
    return None


def convert_set(cfg, source, d64_wad, outdir=None, d64=None, preview=True, place_starts=True,
                vis=True, log=print, auto_colors=None):
    """Convert one map set.  Returns metadata dict; writes MAPnn.lmp files, <id>.json,
    <id>_report.txt and previews when outdir is given."""
    cfg = load_set(cfg)
    d64 = d64 or (d64_wad if isinstance(d64_wad, D64Data) else D64Data(d64_wad))
    w, srcpath = _source_wad(cfg, source)
    tm = make_mapper(cfg, d64, w, source)
    names = bd64mod.map_names(w)
    names.update({k.upper(): v for k, v in cfg.get("names", {}).items()})
    pcmaps = {n: l for n, l in find_maps(w)}
    meta = {"set": cfg["id"], "episode": cfg.get("episode", cfg["id"]), "flags": cfg.get("flags", "dm"),
            "credit": cfg.get("credit", ""), "source": os.path.basename(srcpath),
            "first_map": cfg["first_map"], "last_map": cfg["first_map"] + len(cfg["maps"]) - 1,
            "converter": "mapconv", "maps": []}
    conv = Converter(d64, tm)
    nmaps = len(cfg["maps"])
    if outdir:
        os.makedirs(outdir, exist_ok=True)
    for i, src in enumerate(cfg["maps"]):
        t0 = time.time()
        num = cfg["first_map"] + i
        ov = cfg.get("overrides", {}).get(src, {})
        mus, sky = assign_music_sky(cfg, i, nmaps)
        mus = ov.get("music", mus)
        sky = ov.get("sky", sky)
        nxt = ov.get("next", num + 1 if i + 1 < nmaps else 0)
        secret = ov.get("secret", 0)
        name = ov.get("name") or names.get(src.upper()) or src
        if src not in pcmaps:
            log("  %s: not found in source, skipped" % src)
            continue
        pc = PCMap.from_lumps(src, pcmaps[src])
        conv.opts = {"secret_target": secret or nxt, "dm_only": cfg.get("flags", "dm") == "dm",
                     # coloured lighting (autolight.py): the set's "auto_colors", or the caller's choice
                     "auto_colors": cfg.get("auto_colors", False) if auto_colors is None else auto_colors}
        m, rep = conv.convert(pc, num, sky, mus, "MAP%02d" % num)
        # exits: Doom 64 normal exit goes to gamemap+1; route other targets through the secret exit
        for l in m.lines:
            if (l.special & 0xFF) == 52 and nxt not in (0, num + 1):
                l.special = (l.special & ~0xFF) | 124
                l.tag = nxt
                rep.fixes.append("exit retargeted to MAP%02d via secret-exit special" % nxt)
        if cfg.get("dup_to_unmaker", cfg["id"] == "limewar"):
            ch = dup_to_unmaker(m)
            if ch:
                rep.fixes.append(ch)
        added = None
        if place_starts:
            from .starts import place_starts as _ps
            added = _ps(m, d64=d64, mapname="MAP%02d" % num)
            if added["added"]:
                rep.fixes.append("added %d multiplayer start(s) (%s)" % (
                    len(added["added"]), ", ".join(sorted(set(str(a["type"]) for a in added["added"])))))
        from .spawncheck import fix_starts, describe
        sfix = fix_starts(m, "MAP%02d" % num)
        for r in sfix:
            (rep.fixes if r["action"] != "unfixed" else rep.warnings).append("start " + describe(r))
        auto = autofix(m, rep, conv, d64)
        v = validate(m, len(d64.textures))
        vi = limits.visibility_estimate(m) if vis else None
        lim = limits.check(m, known_types=d64_known_types(), vis=vi)
        lump = m.to_lump(compress=True)
        raw = m.to_raw()
        est, _ = m.memory_estimate()
        entry = {
            "lump": "MAP%02d" % num, "mapnum": num, "source_map": src, "name": name,
            "music": mus, "sky": sky, "sky_flat": SKY_FLATS[sky - 1], "sky_desc": SKY_DESC.get(sky, ""),
            "next": nxt, "secret": secret,
            "size": {"raw": len(raw), "compressed": len(lump.data), "zone_estimate": est},
            "stats": v["stats"],
            "visibility": vi,
            "fixes": rep.fixes + auto,
            "warnings": rep.warnings + v["warnings"] + ["%s: %s" % (c, msg) for sev, c, msg in lim if sev != "error"],
            "errors": v["errors"] + ["%s: %s" % (c, msg) for sev, c, msg in lim if sev == "error"],
            "dropped_things": rep.dropped_things, "dropped_specials": rep.dropped_specials,
            "approximated_specials": rep.approx_specials,
            "textures_guessed": rep.unresolved_textures,
            "starts": dict({k: added[k] for k in ("added", "existing")} if added else {}, fixed=sfix),
        }
        meta["maps"].append(entry)
        if outdir:
            with open(os.path.join(outdir, "MAP%02d.lmp" % num), "wb") as f:
                f.write(lump.data)
            if preview:
                from .preview import render_map
                pdir = os.path.join(outdir, "preview")
                os.makedirs(pdir, exist_ok=True)
                render_map(m, d64, os.path.join(pdir, "MAP%02d_%s.png" % (num, src)),
                           title="MAP%02d %s" % (num, name), marks=(added or {}).get("added"))
        log("  %s -> MAP%02d %-28s %6d B lump  %4d lines %4d ss  err=%d warn=%d  %.1fs" % (
            src, num, '"%s"' % name, len(lump.data), len(m.lines), len(m.ssectors), len(entry["errors"]),
            len(entry["warnings"]), time.time() - t0))
        entry["_map"] = m
        entry["_lump"] = lump
    if outdir:
        clean = {k: v for k, v in meta.items() if k != "maps"}
        clean["maps"] = [{k: v for k, v in e.items() if not k.startswith("_")} for e in meta["maps"]]
        with open(os.path.join(outdir, "%s.json" % cfg["id"]), "w") as f:
            json.dump(clean, f, indent=1)
        with open(os.path.join(outdir, "MPINFO.txt"), "w", newline="\n") as f:
            f.write(mpinfo_text([meta]))
    return meta


def autofix(m, rep, conv, d64):
    """Limit-driven automatic changes after conversion.  Returns list of fix descriptions."""
    fixes = []
    # too many potentially visible subsectors: rebuild the BSP with fewer splits
    vi = limits.visibility_estimate(m, samples=48)
    if vi["max_subsectors"] > limits.VIS_SUBSECTOR_BUDGET:
        import copy
        best = (vi["max_subsectors"], len(m.ssectors), None)
        for w in (24, 64):
            trial = copy.deepcopy(m)
            # BSP output is rebuilt from lines/sides/vertexes, so drop old split vertices first
            conv.build_bsp(trial, rep, split_weight=w)
            v2 = limits.visibility_estimate(trial, samples=48)
            if (v2["max_subsectors"], len(trial.ssectors)) < best[:2]:
                best = (v2["max_subsectors"], len(trial.ssectors), (w, trial))
        if best[2]:
            w, trial = best[2]
            for k in ("vx", "vy", "segs", "ssectors", "leafs", "nodes", "blockmap", "reject", "lines"):
                setattr(m, k, getattr(trial, k))
            fixes.append("BSP rebuilt with split cost %d: estimated visible subsectors %d -> %d" % (
                w, vi["max_subsectors"], best[0]))
    # too many things potentially visible: drop purely decorative things
    deco = set(range(1005, 1050)) - {1042, 1043, 1044}
    vi = limits.visibility_estimate(m, samples=48)
    if vi["max_sprites"] > limits.MAXVISSPRITES:
        before = len(m.things)
        m.things = [t for t in m.things if t.type not in deco]
        fixes.append("dropped %d decorative things (estimated %d visible sprites > %d)" % (
            before - len(m.things), vi["max_sprites"], limits.MAXVISSPRITES))
    return fixes


def d64_known_types():
    global DOOM64_KNOWN_TYPES
    if DOOM64_KNOWN_TYPES is None:
        p = os.path.join(DATA_DIR, "doom64_doomednums.json")
        DOOM64_KNOWN_TYPES = (set(json.load(open(p))["types"]) | {0}) if os.path.exists(p) else None
    return DOOM64_KNOWN_TYPES


def mpinfo_text(metas, include_doom64=False):
    lines = ["# MPINFO - generated by tools/mapconv (see tools/mapconv/README.md)",
             "# episode \"<Title>\" <firstmap> <lastmap> <dm|coop|both>",
             "# map <num> \"<Display Name>\" music <seq> next <num|0> secret <num|0>"]
    if include_doom64:
        lines.append('episode "Doom 64" 1 28 both')
    for meta in metas:
        lines.append("")
        if meta.get("credit"):
            lines.append("# " + meta["credit"])
        lines.append('episode "%s" %d %d %s' % (meta["episode"], meta["first_map"], meta["last_map"], meta["flags"]))
        for e in meta["maps"]:
            nm = e["name"].replace('"', "'")
            lines.append('map %d "%s" music %d next %d secret %d' % (e["mapnum"], nm, e["music"], e["next"], e["secret"]))
    return "\n".join(lines) + "\n"


def build_wad(original_wad, out_path, limewar_wad=None, bd64_dir=None, outdir=None, place_original_starts=True,
              preview=False, log=print, dm_items=True, original_things=None):
    """Write a new N64 DOOM64.WAD: original lumps, original MAP01-MAP32 with multiplayer starts
    added (MAP33 untouched), converted maps inserted after MAP33, plus an MPINFO lump.
    original_things: precomputed changes for the original maps (origthings.make); a map they do not match is
    computed as usual."""
    d64 = D64Data(original_wad)
    wad = Wad.load(original_wad, n64=True)
    metas = []
    newlumps = []
    if limewar_wad:
        log("LIMEWAR:")
        meta = convert_set("limewar", limewar_wad, None, d64=d64, outdir=outdir and os.path.join(outdir, "limewar"),
                           preview=preview, log=log)
        metas.append(meta)
        newlumps += [e["_lump"] for e in meta["maps"]]
    if bd64_dir:
        log("Brutal Doom 64:")
        try:
            meta = convert_set("bd64", bd64_dir, None, d64=d64, outdir=outdir and os.path.join(outdir, "bd64"),
                               preview=preview, log=log)
            metas.append(meta)
            newlumps += [e["_lump"] for e in meta["maps"]]
        except FileNotFoundError as ex:
            log("  skipped: %s" % ex)
    starts_report = {}
    if place_original_starts:
        from .starts import place_starts as _ps
        log("Original maps: adding multiplayer starts")
        for i in range(1, 33):
            nm = "MAP%02d" % i
            idx = wad.index(nm)
            if idx < 0:
                continue
            m = N64Map.from_lump(wad.lumps[idx], nm)
            pre = (original_things or {}).get("maps", {}).get(nm)
            if pre is not None:
                from .origthings import apply as _apply
                if _apply(m, pre):
                    if pre["set"] or pre["add"]:
                        wad.lumps[idx] = m.to_lump(compress=True)
                    log("  %s: +%d starts" % (nm, len(pre["add"])))
                    continue
                log("  %s: precomputed things do not match this map; placing them" % nm)
            r = _ps(m, d64=d64, mapname=nm)
            from .spawncheck import fix_starts, describe
            sfix = fix_starts(m, nm)
            starts_report[nm] = {"added": r["added"], "existing": r["existing"], "notes": r.get("notes", []),
                                 "fixed": sfix}
            for f in sfix:
                log("  %s: start %s" % (nm, describe(f)))
            if dm_items:
                from .dmitems import add_dm_items, describe as idesc
                ir = add_dm_items(m, i)
                starts_report[nm]["dm_items"] = ir
                if ir["added"]:
                    log("  %s: +%d deathmatch-only things: %s" % (nm, len(ir["added"]), idesc(ir)))
            if r["added"] or sfix or (dm_items and ir["added"]):
                wad.lumps[idx] = m.to_lump(compress=True)
            if outdir and preview:
                from .preview import render_map
                pdir = os.path.join(outdir, "doom64", "preview")
                os.makedirs(pdir, exist_ok=True)
                render_map(m, d64, os.path.join(pdir, "%s_starts.png" % nm), title=nm + " starts",
                           marks=r["added"])
            log("  %s: +%d starts" % (nm, len(r["added"])))
    # insert converted maps after MAP33, plus MPINFO
    at = wad.index("MAP33")
    at = (at + 1) if at >= 0 else len(wad.lumps) - 1
    newlumps.sort(key=lambda l: l.name)
    mp = mpinfo_text(metas).encode("ascii", "replace").replace(b"\n", b"\r\n")
    ins = newlumps + [Lump("MPINFO", mp)]
    wad.lumps[at:at] = ins
    wad.save(out_path, align=4)
    log("wrote %s (%d lumps, %d bytes)" % (out_path, len(wad.lumps), os.path.getsize(out_path)))
    if outdir:
        os.makedirs(outdir, exist_ok=True)
        with open(os.path.join(outdir, "MPINFO.txt"), "w", newline="\n") as f:
            f.write(mpinfo_text(metas))
        with open(os.path.join(outdir, "original_starts.json"), "w") as f:
            json.dump(starts_report, f, indent=1)
    return metas, starts_report
