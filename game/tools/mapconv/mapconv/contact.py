"""Texture contact sheets: every distinct PC texture/flat a map uses, drawn next to the
Doom 64 texture it was mapped to, with the names, the roles it plays in the map and how
the choice was made.  Used to review the texture tables (see README, "Texture review")."""
from .images import encode_png

# 3x5 pixel font
_F = {
    "A": "010101111101101", "B": "110101110101110", "C": "011100100100011", "D": "110101101101110",
    "E": "111100110100111", "F": "111100110100100", "G": "011100101101011", "H": "101101111101101",
    "I": "111010010010111", "J": "001001001101010", "K": "101101110101101", "L": "100100100100111",
    "M": "101111111101101", "N": "110101101101101", "O": "010101101101010", "P": "110101110100100",
    "Q": "010101101110011", "R": "110101110101101", "S": "011100010001110", "T": "111010010010010",
    "U": "101101101101111", "V": "101101101101010", "W": "101101111111101", "X": "101101010101101",
    "Y": "101101010010010", "Z": "111001010100111", "0": "111101101101111", "1": "010110010010111",
    "2": "111001111100111", "3": "111001111001111", "4": "101101111001001", "5": "111100111001111",
    "6": "111100111101111", "7": "111001001001001", "8": "111101111101111", "9": "111101111001111",
    "_": "000000000000111", "-": "000000111000000", ">": "100010001010100", ".": "000000000000010",
    ":": "000010000010000", "?": "111001011000010", "/": "001001010100100", "(": "010100100100010",
    ")": "010001001001010", "+": "000010111010000", "=": "000111000111000", " ": "000000000000000",
    ",": "000000000010100", "!": "010010010000010", "*": "101010101000000", "%": "101001010100101",
}


def text(img, x, y, s, col=(255, 255, 255), scale=1):
    for i, ch in enumerate(s.upper()):
        g = _F.get(ch, _F["?"])
        for p in range(15):
            if g[p] == "1":
                for sy in range(scale):
                    for sx in range(scale):
                        px = x + (i * 4 + p % 3) * scale + sx
                        py = y + (p // 3) * scale + sy
                        if 0 <= py < len(img) and 0 <= px * 3 < len(img[0]):
                            img[py][px * 3:px * 3 + 3] = bytes(col)


def blit(img, x, y, w, h, rgb, tw, th, gain=1.0, alpha=None):
    """Draw rgb (w*h) scaled to tw x th at (x, y)."""
    for yy in range(th):
        sy = yy * h // th
        row = img[y + yy]
        for xx in range(tw):
            sx = xx * w // tw
            k = sy * w + sx
            if alpha is not None and not alpha[k]:
                c = (40, 0, 40) if (xx // 4 + yy // 4) % 2 else (70, 0, 70)
            else:
                r, g, b = rgb[k]
                c = (min(255, int(r * gain)), min(255, int(g * gain)), min(255, int(b * gain)))
            o = (x + xx) * 3
            row[o:o + 3] = bytes(c)


def sheet(entries, path, d64, pcsrc, title="", d64gain=2.6, cols=3):
    """entries: list of dicts {pc, kind ('wall'/'flat'), d64, how, roles, note}.
    Layout: `cols` columns; each cell = PC art | Doom 64 art, names and role below."""
    cw, chh = 520, 112
    rows = (len(entries) + cols - 1) // cols
    W = cw * cols
    H = 22 + chh * rows + 6
    img = [bytearray(b"" * W) for _ in range(H)]
    text(img, 6, 4, title, (255, 230, 120), 3)
    for i, e in enumerate(entries):
        x0 = (i % cols) * cw + 6
        y = 24 + (i // cols) * chh
        img_pc = None
        try:
            img_pc = pcsrc.flat_image(e["pc"]) if e["kind"] == "flat" else pcsrc.texture_image(e["pc"])
            if img_pc is None:
                img_pc = pcsrc.texture_image(e["pc"]) if e["kind"] == "flat" else pcsrc.flat_image(e["pc"])
        except Exception:
            img_pc = None
        if img_pc:
            w, h, rgb, a = img_pc
            sc = min(72.0 / h, 200.0 / w, 1.0)
            blit(img, x0, y, w, h, rgb, max(1, int(w * sc)), max(1, int(h * sc)), 1.0, a)
            dims = "%dX%d" % (w, h)
        else:
            dims = "NO ART"
        try:
            w, h, rgb = d64.texture_image(e["d64"])
            sc = min(72.0 / h, 200.0 / w, 1.125)
            blit(img, x0 + 250, y, w, h, rgb, max(1, int(w * sc)), max(1, int(h * sc)), d64gain)
            d64dims = "%dX%d" % (w, h)
        except Exception:
            d64dims = "?"
        text(img, x0, y + 75, "%s%s %s" % ("F:" if e["kind"] == "flat" else "", e["pc"], dims), (255, 255, 255), 2)
        text(img, x0 + 250, y + 75, "%s %s" % (e["d64"], d64dims), (120, 255, 120), 2)
        text(img, x0, y + 89, (e.get("roles", "") + "  " + e.get("how", ""))[:125], (255, 200, 150), 1)
        if e.get("note"):
            text(img, x0, y + 97, e["note"][:125], (190, 190, 190), 1)
    with open(path, "wb") as f:
        f.write(encode_png(W, H, img))
