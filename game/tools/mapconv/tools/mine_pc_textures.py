"""Dev tool: sizes of the stock Doom / Doom II wall textures and the button box of each switch
texture, for maps (LIMEWAR) whose textures all come from the IWAD, which the converter does not
have at build time.  Writes data/pc_textures.json (numbers only, no art):

    "sizes":   {"BRNSMAL1": [64, 64], ...}
    "buttons": {"SW1MET2": [u0, u1, v0, v1], ...}   pixels that differ between SW1xxx and SW2xxx

    python tools/mine_pc_textures.py --iwad DOOM2.WAD [--iwad DOOM.WAD]
"""
import argparse, json, os, sys
sys.path.insert(0, os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
from mapconv.wad import Wad
from mapconv.pctex import PCTextureSource, tex_defs
from mapconv.texmap import DATA_DIR


def palette(w):
    p = w.get("PLAYPAL").data
    return [(p[3 * i], p[3 * i + 1], p[3 * i + 2]) for i in range(256)]


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--iwad", action="append", required=True)
    a = ap.parse_args()
    sizes, buttons = {}, {}
    for path in a.iwad:
        w = Wad.load(path)
        src = PCTextureSource([w], palette(w))
        for name, (tw, th, _) in tex_defs(w).items():
            sizes.setdefault(name, [tw, th])
        for name in sorted(src.defs):
            if not name.startswith("SW1") or name in buttons:
                continue
            alt = "SW2" + name[3:]
            if alt not in src.defs:
                continue
            i1, i2 = src.texture_image(name), src.texture_image(alt)
            if not i1 or not i2 or i1[:2] != i2[:2]:
                continue
            W, H = i1[0], i1[1]
            box = None
            for v in range(H):
                for u in range(W):
                    p, q = i1[2][v * W + u], i2[2][v * W + u]
                    if abs(p[0] - q[0]) + abs(p[1] - q[1]) + abs(p[2] - q[2]) > 48:
                        box = [u, u, v, v] if box is None else [min(box[0], u), max(box[1], u),
                                                                min(box[2], v), max(box[3], v)]
            if box:
                buttons[name] = box
                buttons[alt] = box
    out = os.path.join(DATA_DIR, "pc_textures.json")
    with open(out, "w") as f:
        json.dump({"_comment": "Doom/Doom II IWAD wall texture sizes and switch button boxes "
                               "(tools/mine_pc_textures.py); numbers only",
                   "sizes": dict(sorted(sizes.items())), "buttons": dict(sorted(buttons.items()))},
                  f, indent=0, sort_keys=False)
    print("%d sizes, %d switch buttons -> %s" % (len(sizes), len(buttons), out))


if __name__ == "__main__":
    main()
