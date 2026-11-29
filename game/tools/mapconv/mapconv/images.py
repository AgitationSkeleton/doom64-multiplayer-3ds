"""Tiny pure-Python image helpers: Doom 64 N64 textures, Doom patches/flats, PNG decode/encode,
and small colour signatures used for texture matching."""
import struct
import zlib

from . import d64codec


# ---------------------------------------------------------------- Doom 64 textures
def decode_d64_texture(data):
    """Return (w, h, rgb list) for a decompressed Doom 64 wall/flat texture lump.
    Layout: int16 BE id, numpal, wshift, hshift; 4bpp indices (odd rows have 32-bit
    words swapped for TMEM); then numpal x 16 RGBA5551 BE palette entries."""
    _, numpal, ws, hs = struct.unpack(">4h", data[:8])
    w, h = 1 << ws, 1 << hs
    npix = w * h // 2
    pix = bytearray(data[8:8 + npix])
    rowb = w // 2
    if rowb >= 8:
        for y in range(1, h, 2):
            r = y * rowb
            for x in range(0, rowb, 8):
                a = r + x
                pix[a:a + 4], pix[a + 4:a + 8] = pix[a + 4:a + 8], pix[a:a + 4]
    pal = []
    po = 8 + npix
    for i in range(16):
        if po + 2 * i + 2 > len(data):
            pal.append((0, 0, 0))
            continue
        c = struct.unpack_from(">H", data, po + 2 * i)[0]
        pal.append((((c >> 11) & 31) * 255 // 31, ((c >> 6) & 31) * 255 // 31, ((c >> 1) & 31) * 255 // 31))
    out = []
    for b in pix:
        out.append(pal[b >> 4])
        out.append(pal[b & 15])
    return w, h, out


def load_d64_texture(lump):
    data = d64codec.decode_d64(lump.data) if lump.compressed else lump.data
    return decode_d64_texture(data)


# ---------------------------------------------------------------- Doom formats
def decode_doom_patch(data, palette):
    """Doom picture format -> (w, h, rgb list, alpha list)."""
    w, h, lo, to = struct.unpack_from("<hhhh", data, 0)
    if w <= 0 or h <= 0 or w > 4096 or h > 4096:
        raise ValueError("bad patch")
    rgb = [(0, 0, 0)] * (w * h)
    alpha = [0] * (w * h)
    for x in range(w):
        p = struct.unpack_from("<I", data, 8 + 4 * x)[0]
        last = -1
        while p < len(data):
            top = data[p]
            if top == 255:
                break
            if top <= last:
                top += last          # tall patches
            last = top
            ln = data[p + 1]
            for i in range(ln):
                y = top + i
                if 0 <= y < h and p + 3 + i < len(data):
                    c = data[p + 3 + i]
                    rgb[y * w + x] = palette[c]
                    alpha[y * w + x] = 1
            p += ln + 4
    return w, h, rgb, alpha


def decode_flat(data, palette):
    n = len(data)
    w = 64
    h = n // 64 if n >= 64 else 1
    return w, h, [palette[b] for b in data[:w * h]]


def read_playpal(data):
    return [tuple(data[i * 3:i * 3 + 3]) for i in range(256)]


# ---------------------------------------------------------------- PNG
def decode_png(data):
    """Decode a PNG to (w, h, rgb list, alpha list).  Supports 8-bit gray/RGB/RGBA/palette
    and 1/2/4-bit palette/gray, non-interlaced."""
    if data[:8] != b"\x89PNG\r\n\x1a\n":
        raise ValueError("not png")
    p = 8
    idat = b""
    plte = None
    trns = None
    while p < len(data):
        ln, typ = struct.unpack_from(">I4s", data, p)
        chunk = data[p + 8:p + 8 + ln]
        p += 12 + ln
        if typ == b"IHDR":
            w, h, bd, ct, _, _, il = struct.unpack(">IIBBBBB", chunk)
        elif typ == b"PLTE":
            plte = [tuple(chunk[i:i + 3]) for i in range(0, len(chunk), 3)]
        elif typ == b"tRNS":
            trns = chunk
        elif typ == b"IDAT":
            idat += chunk
        elif typ == b"IEND":
            break
    if il:
        raise ValueError("interlaced png unsupported")
    raw = zlib.decompress(idat)
    chans = {0: 1, 2: 3, 3: 1, 4: 2, 6: 4}[ct]
    bpp = max(1, chans * bd // 8)
    stride = (w * chans * bd + 7) // 8
    rows = []
    prev = bytearray(stride)
    i = 0
    for y in range(h):
        f = raw[i]
        line = bytearray(raw[i + 1:i + 1 + stride])
        i += 1 + stride
        if f == 1:
            for x in range(bpp, stride):
                line[x] = (line[x] + line[x - bpp]) & 255
        elif f == 2:
            for x in range(stride):
                line[x] = (line[x] + prev[x]) & 255
        elif f == 3:
            for x in range(stride):
                a = line[x - bpp] if x >= bpp else 0
                line[x] = (line[x] + ((a + prev[x]) >> 1)) & 255
        elif f == 4:
            for x in range(stride):
                a = line[x - bpp] if x >= bpp else 0
                b = prev[x]
                c = prev[x - bpp] if x >= bpp else 0
                pa, pb, pc = abs(b - c), abs(a - c), abs(a + b - 2 * c)
                pr = a if (pa <= pb and pa <= pc) else (b if pb <= pc else c)
                line[x] = (line[x] + pr) & 255
        rows.append(line)
        prev = line
    rgb = []
    alpha = []
    for line in rows:
        if bd < 8:
            vals = []
            for byte in line:
                for k in range(8 // bd):
                    vals.append((byte >> (8 - bd * (k + 1))) & ((1 << bd) - 1))
            vals = vals[:w]
        else:
            vals = None
        for x in range(w):
            if ct == 3:
                idx = vals[x] if vals is not None else line[x]
                rgb.append(plte[idx] if plte and idx < len(plte) else (0, 0, 0))
                alpha.append(0 if (trns and idx < len(trns) and trns[idx] < 128) else 1)
            elif ct == 0:
                v = vals[x] * 255 // ((1 << bd) - 1) if vals is not None else line[x]
                rgb.append((v, v, v))
                alpha.append(1)
            elif ct == 4:
                v = line[x * 2]
                rgb.append((v, v, v))
                alpha.append(1 if line[x * 2 + 1] >= 128 else 0)
            elif ct == 2:
                o = x * 3 * (bd // 8)
                step = bd // 8
                rgb.append((line[o], line[o + step], line[o + 2 * step]))
                alpha.append(1)
            elif ct == 6:
                step = bd // 8
                o = x * 4 * step
                rgb.append((line[o], line[o + step], line[o + 2 * step]))
                alpha.append(1 if line[o + 3 * step] >= 128 else 0)
    return w, h, rgb, alpha


def encode_png(w, h, rgb_rows):
    """rgb_rows: list of bytearray rows (3*w bytes)."""
    raw = b"".join(b"\0" + bytes(r) for r in rgb_rows)

    def chunk(t, d):
        return struct.pack(">I", len(d)) + t + d + struct.pack(">I", zlib.crc32(t + d) & 0xFFFFFFFF)
    return (b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 2, 0, 0, 0)) +
            chunk(b"IDAT", zlib.compress(raw, 6)) + chunk(b"IEND", b""))


# ---------------------------------------------------------------- signatures
def signature(w, h, rgb, alpha=None, grid=4):
    """Average colour + grid x grid mean colours (opaque pixels only)."""
    tot = [0, 0, 0, 0]
    cells = [[0, 0, 0, 0] for _ in range(grid * grid)]
    for y in range(h):
        gy = y * grid // h
        row = y * w
        for x in range(w):
            if alpha is not None and not alpha[row + x]:
                continue
            r, g, b = rgb[row + x]
            c = cells[gy * grid + x * grid // w]
            c[0] += r
            c[1] += g
            c[2] += b
            c[3] += 1
            tot[0] += r
            tot[1] += g
            tot[2] += b
            tot[3] += 1
    n = max(1, tot[3])
    avg = [tot[0] / n, tot[1] / n, tot[2] / n]
    # edge energy (mean absolute luminance gradient / mean luminance): plain vs busy art
    lum = [(p[0] * 3 + p[1] * 6 + p[2]) / 10.0 for p in rgb]
    ed = 0.0
    cnt = 0
    for y in range(0, h - 1, max(1, h // 32)):
        row = y * w
        for x in range(0, w - 1, max(1, w // 32)):
            ed += abs(lum[row + x] - lum[row + x + 1]) + abs(lum[row + x] - lum[row + w + x])
            cnt += 1
    edge = ed / max(1, cnt) / (sum(avg) / 3 + 1e-6)
    cl = []
    for c in cells:
        k = c[3]
        cl.extend([c[0] / k, c[1] / k, c[2] / k] if k else avg)
    return {"avg": [round(v, 1) for v in avg], "grid": [round(v, 1) for v in cl], "w": w, "h": h,
            "opaque": round(tot[3] / max(1, w * h), 3), "edge": round(edge, 4)}


def _norm(v):
    s = sum(v) / 3.0 + 1e-6
    return [x / s for x in v]


def sig_distance(a, b):
    """Distance between two signatures: chroma + brightness of the mean colour, plus
    brightness-normalised structure.  Doom 64 art is darker than PC art, so brightness
    is down-weighted."""
    aa, ba = a["avg"], b["avg"]
    la, lb = sum(aa) / 3, sum(ba) / 3
    ca, cb = _norm(aa), _norm(ba)
    chroma = sum((x - y) ** 2 for x, y in zip(ca, cb)) ** 0.5
    bright = abs(la - lb) / 255.0
    ga = a["grid"]
    gb = b["grid"]
    # structure: luminance pattern normalised by mean
    sa = [(ga[i] + ga[i + 1] + ga[i + 2]) / (3 * la + 1e-6) for i in range(0, len(ga), 3)]
    sb = [(gb[i] + gb[i + 1] + gb[i + 2]) / (3 * lb + 1e-6) for i in range(0, len(gb), 3)]
    struct_d = (sum((x - y) ** 2 for x, y in zip(sa, sb)) / len(sa)) ** 0.5
    # size/aspect: a narrow strip (<= 32 wide) should map to a narrow trim and a wide wall to
    # a wide texture; a short strip (<= 24 tall, e.g. 64x16 steps) to something read from the top
    aspect = 0.0
    na, nb = a["w"] <= 32, b["w"] <= 32
    if na != nb:
        aspect += 0.6
    ra = a["h"] / max(1, a["w"])
    rb = b["h"] / max(1, b["w"])
    if (ra > 1.5) != (rb > 1.5):
        aspect += 0.15
    edge = abs(a.get("edge", 0) - b.get("edge", 0)) if "edge" in a and "edge" in b else 0.0
    return chroma * 2.0 + bright * 0.6 + struct_d * 0.5 + aspect + edge * 0.8
