"""Top-down PNG preview of a Doom 64 map (pure Python).

Floors are filled with the average colour of their Doom 64 flat (so you can eyeball the
texture-category mapping), sky sectors light blue, liquids by type, damaging floors
hatched red.  Walls: one-sided white, two-sided grey, special lines yellow, switches
orange.  Things: items small dots; P1 green, coop starts cyan, DM starts magenta;
starts added by the placer get a white ring and a facing tick."""
import math

from .images import encode_png
from . import n64map as N

LIQ = {"WATERA": (40, 80, 200), "SLIMEA": (60, 200, 40), "BLOODA": (200, 30, 20), "SLUDGEA": (140, 90, 30)}


def render_map(m, d64, path, title="", marks=None, size=1100):
    xs = [x / 65536.0 for x in m.vx]
    ys = [y / 65536.0 for y in m.vy]
    if not xs:
        return
    minx, maxx, miny, maxy = min(xs), max(xs), min(ys), max(ys)
    pad = 24
    sc = (size - 2 * pad) / max(maxx - minx, maxy - miny, 1)
    W = int((maxx - minx) * sc) + 2 * pad
    H = int((maxy - miny) * sc) + 2 * pad
    img = [bytearray(b"\x10\x10\x14" * W) for _ in range(H)]

    def P(x, y):
        return (pad + (x - minx) * sc, H - pad - (y - miny) * sc)

    def put(px, py, c):
        if 0 <= px < W and 0 <= py < H:
            o = px * 3
            img[py][o:o + 3] = bytes(c)

    sky_base = d64.sky_base if d64 else 10 ** 9
    sigs = d64.sigs if d64 else {}
    texnames = d64.textures if d64 else []

    def floor_color(sec):
        s = m.sectors[sec]
        name = texnames[s.floorpic] if 0 <= s.floorpic < len(texnames) else "?"
        if name in LIQ:
            return LIQ[name]
        sg = sigs.get(name)
        c = [min(255, int(v * 2.6)) for v in sg["avg"]] if sg else [90, 90, 90]
        if s.ceilpic >= sky_base:
            c = [int(c[0] * 0.6 + 60), int(c[1] * 0.6 + 80), int(c[2] * 0.6 + 110)]
        return [max(0, min(255, v)) for v in c]

    # fill leaves
    secof = []
    for i, (n, f) in enumerate(m.ssectors):
        sg = m.segs[f]
        l = m.lines[sg.line]
        secof.append(m.sides[l.side0 if sg.side == 0 else l.side1].sector)
    for i, lf in enumerate(m.leafs):
        poly = [P(xs[v], ys[v]) for v, _ in lf]
        if len(poly) < 3:
            continue
        sec = secof[i]
        c = floor_color(sec)
        dmg = m.sectors[sec].flags & (N.MS_DAMAGEX5 | N.MS_DAMAGEX10 | N.MS_DAMAGEX20)
        _fill(img, W, H, poly, c, hatch=(200, 40, 40) if dmg else None)
    # lines
    for l in m.lines:
        a = P(xs[l.v1], ys[l.v1])
        b = P(xs[l.v2], ys[l.v2])
        if l.flags & (N.ML_SWITCHX02 | N.ML_SWITCHX04):
            c = (255, 140, 0)
        elif l.special:
            c = (240, 220, 40)
        elif l.side1 < 0:
            c = (235, 235, 235)
        else:
            c = (120, 120, 120)
        _line(put, a, b, c)
    # things
    for t in m.things:
        x, y = P(t.x, t.y)
        if t.type == 1:
            col, r = (40, 255, 40), 5
        elif t.type in (2, 3, 4):
            col, r = (40, 230, 255), 5
        elif t.type == 11:
            col, r = (255, 60, 255), 5
        elif t.type == 14:
            col, r = (120, 120, 255), 2
        elif 2001 <= t.type <= 2006 or t.type in (82, 84):
            col, r = (255, 255, 255), 2
        elif t.type >= 3000 or t.type in (9, 16, 58, 67, 68, 69, 71):
            col, r = (255, 80, 80), 2
        else:
            col, r = (200, 200, 120), 1
        _disc(put, x, y, r, col)
        if t.type in (1, 2, 3, 4, 11):
            a = math.radians(t.angle)
            _line(put, (x, y), (x + math.cos(a) * 10, y - math.sin(a) * 10), col)
    for mk in marks or ():
        x, y = P(mk["x"], mk["y"])
        _ring(put, x, y, 9, (255, 255, 255))
    with open(path, "wb") as f:
        f.write(encode_png(W, H, img))


def _fill(img, W, H, poly, c, hatch=None):
    ys = [p[1] for p in poly]
    y0 = max(0, int(math.ceil(min(ys))))
    y1 = min(H - 1, int(math.floor(max(ys))))
    n = len(poly)
    cb = bytes(c)
    for y in range(y0, y1 + 1):
        xs = []
        for i in range(n):
            ax, ay = poly[i]
            bx, by = poly[(i + 1) % n]
            if (ay <= y < by) or (by <= y < ay):
                xs.append(ax + (y - ay) * (bx - ax) / (by - ay))
        if len(xs) < 2:
            continue
        xa = max(0, int(math.ceil(min(xs))))
        xb = min(W - 1, int(math.floor(max(xs))))
        row = img[y]
        for x in range(xa, xb + 1):
            if hatch and (x + y) % 6 == 0:
                row[x * 3:x * 3 + 3] = bytes(hatch)
            else:
                row[x * 3:x * 3 + 3] = cb


def _line(put, a, b, c):
    x0, y0 = a
    x1, y1 = b
    n = int(max(abs(x1 - x0), abs(y1 - y0))) + 1
    for i in range(n + 1):
        t = i / float(n)
        put(int(round(x0 + (x1 - x0) * t)), int(round(y0 + (y1 - y0) * t)), c)


def _disc(put, x, y, r, c):
    for dy in range(-r, r + 1):
        for dx in range(-r, r + 1):
            if dx * dx + dy * dy <= r * r:
                put(int(x) + dx, int(y) + dy, c)


def _ring(put, x, y, r, c):
    for k in range(64):
        a = k * math.pi / 32
        put(int(round(x + r * math.cos(a))), int(round(y + r * math.sin(a))), c)
