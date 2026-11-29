"""Neutral banner, icon and banner sound for builds that are published (the builder's engine files).

  python tools/3ds/make_public_art.py OUTDIR      -> OUTDIR/banner.png (256x128), icon.png (48x48), banner.wav

Nothing here comes from a game or from other people's art: the background is the classic "Doom fire" cellular
automaton (an algorithm, seeded, so every build is identical), the lettering is a 5x7 pixel font drawn in code, and
the banner sound is 3 seconds of silence in the format the console needs (16-bit stereo PCM, 16364 Hz, 49,092
frames). Private builds use scripts/build_3ds.ps1's normal art instead (see packaging/BANNER_ASSETS.md).
"""
import os
import random
import struct
import sys
import wave

from PIL import Image

FONT = {   # 5x7, rows top to bottom, '#' = on
    "D": ["####.", "#...#", "#...#", "#...#", "#...#", "#...#", "####."],
    "O": [".###.", "#...#", "#...#", "#...#", "#...#", "#...#", ".###."],
    "M": ["#...#", "##.##", "#.#.#", "#.#.#", "#...#", "#...#", "#...#"],
    "6": [".###.", "#....", "#....", "####.", "#...#", "#...#", ".###."],
    "4": ["...#.", "..##.", ".#.#.", "#..#.", "#####", "...#.", "...#."],
    "U": ["#...#", "#...#", "#...#", "#...#", "#...#", "#...#", ".###."],
    "L": ["#....", "#....", "#....", "#....", "#....", "#....", "#####"],
    "T": ["#####", "..#..", "..#..", "..#..", "..#..", "..#..", "..#.."],
    "I": ["###", ".#.", ".#.", ".#.", ".#.", ".#.", "###"],
    "P": ["####.", "#...#", "#...#", "####.", "#....", "#....", "#...."],
    "A": [".###.", "#...#", "#...#", "#####", "#...#", "#...#", "#...#"],
    "Y": ["#...#", "#...#", ".#.#.", "..#..", "..#..", "..#..", "..#.."],
    "E": ["#####", "#....", "#....", "####.", "#....", "#....", "#####"],
    "R": ["####.", "#...#", "#...#", "####.", "#.#..", "#..#.", "#...#"],
    "3": ["####.", "....#", "....#", ".###.", "....#", "....#", "####."],
    "S": [".####", "#....", "#....", ".###.", "....#", "....#", "####."],
    " ": ["...", "...", "...", "...", "...", "...", "..."],
}


def fire(w, h, seed):
    """Doom fire: a bottom row at full heat spreading upwards, cooling and drifting at random."""
    rnd = random.Random(seed)
    heat = [[0] * w for _ in range(h)]
    heat[h - 1] = [36] * w
    for _ in range(h * 3):
        for y in range(1, h):
            for x in range(w):
                r = rnd.randint(0, 3)
                nx = min(w - 1, max(0, x - r + 1))
                heat[y - 1][nx] = max(0, heat[y][x] - (r & 1))
    img = Image.new("RGB", (w, h))
    px = img.load()
    for y in range(h):
        for x in range(w):
            t = heat[y][x] / 36.0
            px[x, y] = (int(255 * min(1, t * 1.6)), int(255 * max(0, min(1, (t - 0.35) * 1.7))),
                        int(255 * max(0, (t - 0.8) * 3)))
    return img


def text(img, s, x, y, scale, colour=(200, 20, 10), outline=(0, 0, 0)):
    px = img.load()
    w, h = img.size

    def plot(cx, cy, c):
        for dy in range(scale):
            for dx in range(scale):
                xx, yy = cx + dx, cy + dy
                if 0 <= xx < w and 0 <= yy < h:
                    px[xx, yy] = c
    for pass_ in (0, 1):
        cx = x
        for ch in s:
            g = FONT[ch]
            for gy, row in enumerate(g):
                for gx, on in enumerate(row):
                    if on != "#":
                        continue
                    if pass_ == 0:
                        for ox in (-1, 0, 1):
                            for oy in (-1, 0, 1):
                                plot(cx + (gx * scale) + ox * scale // 2, y + gy * scale + oy * scale // 2, outline)
                    else:
                        shade = 1.0 - 0.35 * gy / 6
                        plot(cx + gx * scale, y + gy * scale, tuple(int(c * shade) for c in colour))
            cx += (len(g[0]) + 1) * scale


def width(s, scale):
    return sum((len(FONT[c][0]) + 1) * scale for c in s) - scale


def main(out):
    os.makedirs(out, exist_ok=True)
    banner = fire(256, 128, 64)
    banner = Image.blend(Image.new("RGB", banner.size), banner, 0.85)
    t1, s1 = "DOOM 64", 5
    text(banner, t1, (256 - width(t1, s1)) // 2, 22, s1, colour=(230, 40, 20))
    t2, s2 = "MULTIPLAYER", 2
    text(banner, t2, (256 - width(t2, s2)) // 2, 70, s2, colour=(240, 200, 120))
    banner.save(os.path.join(out, "banner.png"))

    icon = fire(48, 48, 3)
    icon = Image.blend(Image.new("RGB", icon.size), icon, 0.8)
    t, s = "64", 3
    text(icon, t, (48 - width(t, s)) // 2, 12, s, colour=(235, 45, 20))
    icon.save(os.path.join(out, "icon.png"))

    with wave.open(os.path.join(out, "banner.wav"), "wb") as wv:
        wv.setnchannels(2)
        wv.setsampwidth(2)
        wv.setframerate(16364)
        wv.writeframes(struct.pack("<h", 0) * 2 * 49092)
    print("wrote %s/banner.png, icon.png, banner.wav" % out)


if __name__ == "__main__":
    if len(sys.argv) != 2:
        raise SystemExit(__doc__)
    main(sys.argv[1])
