"""Dev tool: (re)generate data/texture_map.json.

Automatic part: every Doom 1/2 texture and flat is rendered from the IWADs and
matched against a themed pool of Doom 64 textures by colour/structure
signature.  Manual part (MANUAL_* below) wins over the automatic match and
covers everything with a function: doors, tracks, switches, liquids, sky,
teleporters, lights, exit signs.

    python tools/build_texmap.py --d64 romdata/DOOM64.WAD --iwad DOOM2.WAD --iwad DOOM.WAD

Only names are written to the JSON (no game data), so it can ship with the patcher.
"""
import argparse
import json
import os
import re
import sys

sys.path.insert(0, os.path.dirname(os.path.dirname(os.path.abspath(__file__))))

from mapconv.wad import Wad                       # noqa: E402
from mapconv.d64data import D64Data               # noqa: E402
from mapconv.pctex import PCTextureSource         # noqa: E402
from mapconv import images                        # noqa: E402
from mapconv.texmap import TextureMapper, DATA_DIR  # noqa: E402

# ------------------------------------------------------------------ manual table
# Doom 64 theme pools used to steer the automatic match by PC name family
THEMES = [
    (r"^(SP_|SK|SKIN|MARB|GST|FIRE|BLOD|BFALL|SLOPPY|SKSNAKE|SKSPINE|WOODGARG|ZZZFACE|DBRAIN|ROCKRED|ASHWALL|SLAD)", "hell"),
    (r"^(COMP|PANEL|PAN|TEK|SILVER|SPACEW|METAL|MODWALL|PLAT|SUPPORT|LITE|STAR|SHAWN|GRAY|CRATE|BRONZE|NUKE|PIPE|PIPEWAL|SW1COMP|DOORSTOP|STEP|EXIT|BROWNPIP|CEMENT|ZDOOR|ZELDOOR)", "tech"),
    (r"^(BRICK|BIGBRIK|STONE|STUCCO|WOOD|ROCK|TANROCK|BSTONE|BROWN|BRN|ICK|ZIMMER|ZZWOLF|CRACKLE|BROVINE|GRAYVINE|BLAKWAL|REDWALL)", "castle"),
    (r"^(FLOOR|FLAT|CEIL|MFLR|SFLR|TLITE|CONS|DEM|GRASS|GRN|RROCK|SLIME1[3-6]|CRATOP|COMP01)", "any"),
]

D64_THEME = {
    "tech": re.compile(r"^S"),
    "hell": re.compile(r"^H"),
    "castle": re.compile(r"^C"),
}

MANUAL_WALLS = {
    # doors (tech -> SDOOR*, wood/hell -> HDOR*)
    "BIGDOOR1": "SDOORA", "BIGDOOR2": "SDOORB", "BIGDOOR3": "SDOORC", "BIGDOOR4": "SDOORD",
    "BIGDOOR5": "HDOR3A", "BIGDOOR6": "HDOR4A", "BIGDOOR7": "HDOR6A",
    "DOOR1": "SDOORE", "DOOR3": "SDOORE", "DOORHI": "SDOORE", "EXITDOOR": "SDOORE",
    "SPCDOOR1": "SDOORFA", "SPCDOOR2": "SDOORFB", "SPCDOOR3": "SDOORGA", "SPCDOOR4": "SDOORGB",
    "ZDOORB1": "HDOR9A", "ZDOORF1": "HDOR9A", "ZELDOOR": "HDOR10A", "ICKDOOR1": "SDOORD",
    "WOODGARG": "HDOR1TA",
    # door tracks / key-coloured frames
    "DOORTRAK": "CTRAK0", "DOORSTOP": "CTRAK1",
    "DOORBLU": "CBTRAKA", "DOORBLU2": "CBTRAKA", "DOORRED": "CRTRAKA", "DOORRED2": "CRTRAKA",
    "DOORYEL": "CYTRAKA", "DOORYEL2": "CYTRAKA",
    # signs / liquids on walls / falls
    "EXITSIGN": "SEXIT",
    "SFALL1": "SLIMEA", "SFALL2": "SLIMEA", "SFALL3": "SLIMEA", "SFALL4": "SLIMEA",
    "BFALL1": "BLOODA", "BFALL2": "BLOODA", "BFALL3": "BLOODA", "BFALL4": "BLOODA",
    "WFALL1": "WFALL", "WFALL2": "WFALL", "WFALL3": "WFALL", "WFALL4": "WFALL",
    "FIREBLU1": "WATERA", "FIREBLU2": "WATERA",
    "FIRELAVA": "SLUDGEA", "FIRELAV2": "SLUDGEA", "FIRELAV3": "SLUDGEA",
    "FIREMAG1": "BLOODA", "FIREMAG2": "BLOODA", "FIREMAG3": "BLOODA",
    "FIREWALA": "BLOODA", "FIREWALB": "BLOODA", "FIREWALL": "BLOODA",
    "NUKE24": "SLIMEA", "NUKEDGE1": "SLIMEA",
    # computer screens
    "COMPSTA1": "SMONAA", "COMPSTA2": "SMONBA", "COMPWERD": "SMONCA", "SPACEW3": "SMONDA",
    "COMPUTE1": "SMONEA", "COMPUTE2": "SMONAA", "COMPUTE3": "SMONBA",
    # sky walls
    # sky walls: F_SKY* lumps are placeholder art in DOOM64.WAD, never draw them on walls
    "SKY1": "BLANK", "SKY2": "BLANK", "SKY3": "BLANK", "SKY4": "BLANK",
}

MANUAL_FLATS = {
    "F_SKY1": {"tex": "F_SKYA", "sky": True},
    "NUKAGE1": {"tex": "SLIMEA", "liquid": "nukage"}, "NUKAGE2": {"tex": "SLIMEA", "liquid": "nukage"},
    "NUKAGE3": {"tex": "SLIMEA", "liquid": "nukage"},
    "FWATER1": {"tex": "WATERA", "liquid": "water"}, "FWATER2": {"tex": "WATERA", "liquid": "water"},
    "FWATER3": {"tex": "WATERA", "liquid": "water"}, "FWATER4": {"tex": "WATERA", "liquid": "water"},
    "LAVA1": {"tex": "BLOODA", "liquid": "lava"}, "LAVA2": {"tex": "BLOODA", "liquid": "lava"},
    "LAVA3": {"tex": "BLOODA", "liquid": "lava"}, "LAVA4": {"tex": "BLOODA", "liquid": "lava"},
    "BLOOD1": {"tex": "BLOODA", "liquid": "blood"}, "BLOOD2": {"tex": "BLOODA", "liquid": "blood"},
    "BLOOD3": {"tex": "BLOODA", "liquid": "blood"},
    "SLIME01": {"tex": "SLUDGEA", "liquid": "sludge"}, "SLIME02": {"tex": "SLUDGEA", "liquid": "sludge"},
    "SLIME03": {"tex": "SLUDGEA", "liquid": "sludge"}, "SLIME04": {"tex": "SLUDGEA", "liquid": "sludge"},
    "SLIME05": {"tex": "SLUDGEA", "liquid": "sludge"}, "SLIME06": {"tex": "SLUDGEA", "liquid": "sludge"},
    "SLIME07": {"tex": "SLUDGEA", "liquid": "sludge"}, "SLIME08": {"tex": "SLUDGEA", "liquid": "sludge"},
    "SLIME09": {"tex": "BLOODA", "liquid": "lava"}, "SLIME10": {"tex": "BLOODA", "liquid": "lava"},
    "SLIME11": {"tex": "BLOODA", "liquid": "lava"}, "SLIME12": {"tex": "BLOODA", "liquid": "lava"},
    "RROCK05": {"tex": "BLOODA", "liquid": "lava"}, "RROCK06": {"tex": "BLOODA", "liquid": "lava"},
    "RROCK07": {"tex": "BLOODA", "liquid": "lava"}, "RROCK08": {"tex": "BLOODA", "liquid": "lava"},
    "GATE1": "CTEL", "GATE2": "CTEL", "GATE3": "CTEL", "GATE4": "CTEL",
}

# switch textures: Doom 64 switch art (A/B pairs after the SWX marker) by family
SWITCH_FAMILIES = [
    (r"(EXIT)", "SWXSFA"),
    (r"(COMP|COMM|TEK|PANEL|MET|MOD|PIPE|BLUE|STRTN|STARG|GRAY|BRCOM|CMT|WDMET|SILV)", "SWXSAA SWXSCA SWXSDA SWXSEA SWXSGA"),
    (r"(SKIN|SKULL|GARG|LION|SATYR|MARB|HOT|SLAD|ZIM|VINE|GSTON)", "SWXHCA SWXCKA SWXCKLA"),
    (r".", "SWXCA SWXCLA SWXCKA"),
]

PATTERNS = [
    {"match": r"^SW[12]", "switch": "auto", "kind": "wall", "note": "PWAD switch: switch overlay + matched wall"},
    {"match": r"^F_SKY|^SKY", "tex": "F_SKYA", "kind": "flat", "sky": True},
    {"match": r"^SKY|^F_SKY", "tex": "BLANK", "kind": "wall", "note": "sky wall -> black"},
    {"match": r"NUK|SLIM|ACID|TOXIC", "tex": "SLIMEA", "kind": "flat", "liquid": "nukage"},
    {"match": r"LAVA|MAGMA|FIRE", "tex": "BLOODA", "kind": "flat", "liquid": "lava"},
    {"match": r"BLOOD|BLOD", "tex": "BLOODA", "kind": "flat", "liquid": "blood"},
    {"match": r"WATER|WATR|FWAT|POOL", "tex": "WATERA", "kind": "flat", "liquid": "water"},
    {"match": r"SLUDGE|MUD|OOZE", "tex": "SLUDGEA", "kind": "flat", "liquid": "sludge"},
    {"match": r"GATE|TELE|PORT", "tex": "CTEL", "kind": "flat"},
    {"match": r"DOORTRAK|TRAK|TRACK", "tex": "CTRAK0", "kind": "wall"},
    {"match": r"DOORBLU|BLUDOOR", "tex": "CBTRAKA", "kind": "wall"},
    {"match": r"DOORRED|REDDOOR", "tex": "CRTRAKA", "kind": "wall"},
    {"match": r"DOORYEL|YELDOOR", "tex": "CYTRAKA", "kind": "wall"},
    {"match": r"DOOR|DOR\d", "tex": "SDOORA", "kind": "wall"},
    {"match": r"EXIT", "tex": "SEXIT", "kind": "wall"},
    {"match": r"WFALL|WATERF", "tex": "WFALL", "kind": "wall"},
    {"match": r"LAVA|FIRE|MAGMA", "tex": "BLOODA", "kind": "wall"},
    {"match": r"NUK|SLIM", "tex": "SLIMEA", "kind": "wall"},
    {"match": r"COMP|PANEL|TEK|METAL|SILVER|SPACE|STAR", "tex": "SPACEC", "kind": "wall", "fallback_theme": "tech"},
    {"match": r"BRICK|BRIK|STONE|ROCK|WOOD", "tex": "C35", "kind": "wall", "fallback_theme": "castle"},
    {"match": r"SKIN|MARB|FLESH|GORE|HELL", "tex": "H10", "kind": "wall", "fallback_theme": "hell"},
]

DEFAULTS = {"wall": "C35", "flat": "CASFL1"}


def theme_of(name):
    for rx, th in THEMES:
        if re.search(rx, name):
            return th
    return "any"


def pick_switch(name, table_wall):
    fam = None
    for rx, opts in SWITCH_FAMILIES:
        if re.search(rx, name[3:]):
            fam = opts.split()
            break
    h = sum(ord(c) for c in name[3:])
    return fam[h % len(fam)]


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--d64", required=True)
    ap.add_argument("--iwad", action="append", required=True)
    ap.add_argument("--out", default=os.path.join(DATA_DIR, "texture_map.json"))
    a = ap.parse_args()
    d64 = D64Data(a.d64)
    wads = [Wad.load(p) for p in reversed(a.iwad)]
    pal = images.read_playpal(wads[-1].get("PLAYPAL").data)
    src = PCTextureSource(wads, pal)
    # bootstrap mapper (table = defaults only) for pools/matching
    tmp = os.path.join(os.path.dirname(a.out), "_tmp_texmap.json")
    json.dump({"walls": {}, "flats": {}, "defaults": DEFAULTS, "patterns": []}, open(tmp, "w"))
    tm = TextureMapper(d64, tmp)
    os.remove(tmp)
    wallpool, flatpool = tm.pools()

    def themed(pool, th):
        if th in D64_THEME:
            p = [n for n in pool if D64_THEME[th].match(n)]
            if p:
                return p
        return pool

    walls, flats, switches = {}, {}, {}
    names = sorted(set(src.defs))
    for n in names:
        sig = src.signature(n, False)
        if n[:3] in ("SW1", "SW2"):
            base = tm.best_match(sig, False, themed(wallpool, theme_of(n[3:]))) if sig else DEFAULTS["wall"]
            sw = pick_switch(n, base)
            if n.startswith("SW2"):
                sw = sw[:-1] + "B"
            switches[n] = {"switch": sw, "wall": base}
            continue
        if n in MANUAL_WALLS:
            walls[n] = MANUAL_WALLS[n]
            continue
        if sig is None:
            continue
        walls[n] = tm.best_match(sig, False, themed(wallpool, theme_of(n)))
    fnames = sorted(set(src.flats))
    for n in fnames:
        if n.endswith(("_START", "_END")):
            continue
        if n in MANUAL_FLATS:
            flats[n] = MANUAL_FLATS[n]
            continue
        sig = src.signature(n, True)
        if sig is None:
            continue
        flats[n] = tm.best_match(sig, True, themed(flatpool, theme_of(n)))
    out = {
        "_comment": "PC Doom 1/2 texture -> Doom 64 (N64) texture names. Generated by tools/build_texmap.py "
                    "(image matching) + manual entries for doors/tracks/switches/liquids/sky. Edit freely; "
                    "names only. 'switches': PC switch -> Doom 64 switch overlay (A/B pair) + wall behind it. "
                    "'flats' entries may carry liquid (nukage|water|lava|blood|sludge) or sky flags. "
                    "'patterns' are regex fallbacks for unknown PWAD names; 'defaults' is the last resort.",
        "walls": walls, "flats": flats, "switches": switches,
        "patterns": PATTERNS, "defaults": DEFAULTS,
    }
    # hand-picked entries (with a "why") and the role rules in the existing table always win
    if os.path.exists(a.out):
        old = json.load(open(a.out))
        for k in ("walls", "flats", "switches"):
            for n, v in old.get(k, {}).items():
                if isinstance(v, dict) and v.get("why"):
                    out[k][n] = v
        for k in ("role_rules", "_comment"):
            if k in old:
                out[k] = old[k]
    with open(a.out, "w") as f:
        json.dump(out, f, indent=1, sort_keys=False)
    print("walls %d flats %d switches %d -> %s" % (len(walls), len(flats), len(switches), a.out))


if __name__ == "__main__":
    main()
