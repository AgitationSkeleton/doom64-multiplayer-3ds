/*
 * gbi_tex.c - RDP TMEM emulation and decoded texture cache.
 *
 * TMEM is modelled byte-for-byte (4 KB, N64 byte order) including LoadBlock's dxt odd-line word swap and the
 * matching odd-row swap on fetch, so Doom 64's pre-interleaved WAD textures decode correctly. TLUT loads are
 * stored quadrupled in the upper half as on hardware. 32-bit loads (screen wipes only) use a linear layout.
 *
 * Every load is hashed while it is copied; a decoded texture is keyed by the tile descriptor plus the hashes of
 * the loads that cover its TMEM range (and the TLUT), so CPU-animated textures (fire sky) re-decode on their
 * own while static ones stay cached across frames.
 *
 * [3DS] Loads are lazy: a load records what it would copy plus a cheap content hash (all of a small source, else its
 * address, size and 16 spread samples), and TMEM is filled by replaying the recorded loads only when a texture misses
 * the cache. Most frames hit for every draw, so the per-byte TMEM copies and full-content hashes, ~40% of the
 * interpreter's time in a gprof run of the host build, are skipped. Doom 64 reloads every texture each frame
 * (I_ClearFrame resets globallump), so the queue is dropped at the start of a frame.
 */
#include <string.h>
#include <stdlib.h>
#include "gbi_tex.h"
#include "gfx_backend.h"
#include "plat.h"

typedef struct {
    int fmt, siz, line, tmem, pal, cmt, maskt, shiftt, cms, masks, shifts;
    int uls, ult, lrs, lrt;
} Tile;

typedef struct { int lo, hi; u32 hash; } LoadRec;

typedef struct {
    u64   key;
    void *tex;
    int   lastframe;
    int   bytes;
} CacheEnt;

#define TMEM_SIZE   8192
#define CACHE_SIZE  4096
#define MAX_LOADS   16

static Tile     tiles[8];
static struct { int fmt, siz, width; const u8 *addr; } timg;
static u8       tmem[TMEM_SIZE];
static LoadRec  loads[MAX_LOADS];
static int      nloads;
static CacheEnt cache[CACHE_SIZE];
static int      cache_count, cache_bytes, cache_budget = 8 * 1024 * 1024;
static int      frame;
static int      st_uploads, st_hits;
static u32     *decbuf;

/* ------------------------------------------------------------------ hashing */

static u32 hash_bytes(const u8 *p, int n, u32 h)
{
    while (n >= 4) {
        u32 w;
        memcpy(&w, p, 4);
        h = (h ^ w) * 16777619u;
        h ^= h >> 15;
        p += 4; n -= 4;
    }
    while (n-- > 0) h = (h ^ *p++) * 16777619u;
    return h;
}

static void record_load(int lo, int hi, u32 hash)
{
    int i, j = 0;
    for (i = 0; i < nloads; i++) {
        if (loads[i].lo >= lo && loads[i].hi <= hi) continue;   /* fully overwritten */
        loads[j++] = loads[i];
    }
    nloads = j;
    if (nloads == MAX_LOADS) {
        memmove(loads, loads + 1, sizeof(LoadRec) * (MAX_LOADS - 1));
        nloads--;
    }
    loads[nloads].lo = lo; loads[nloads].hi = hi; loads[nloads].hash = hash;
    nloads++;
}

static u32 region_hash(int lo, int hi)
{
    u32 h = 0x9e3779b9u;
    int i;
    for (i = 0; i < nloads; i++) {
        if (loads[i].hi <= lo || loads[i].lo >= hi) continue;
        h = (h ^ loads[i].hash) * 0x01000193u;
        h ^= (u32)loads[i].lo * 0x85ebca6bu;
    }
    return h;
}

/* ------------------------------------------------------------------ commands */

void gtex_set_timg(u32 w0, u32 w1)
{
    timg.fmt = (w0 >> 21) & 7;
    timg.siz = (w0 >> 19) & 3;
    timg.width = (w0 & 0xfff) + 1;
    timg.addr = (const u8 *)w1;
}

void gtex_set_tile(u32 w0, u32 w1)
{
    Tile *t = &tiles[(w1 >> 24) & 7];
    t->fmt = (w0 >> 21) & 7;
    t->siz = (w0 >> 19) & 3;
    t->line = (w0 >> 9) & 0x1ff;
    t->tmem = w0 & 0x1ff;
    t->pal = (w1 >> 20) & 0xf;
    t->cmt = (w1 >> 18) & 3;
    t->maskt = (w1 >> 14) & 0xf;
    t->shiftt = (w1 >> 10) & 0xf;
    t->cms = (w1 >> 8) & 3;
    t->masks = (w1 >> 4) & 0xf;
    t->shifts = w1 & 0xf;
}

void gtex_set_tile_size(u32 w0, u32 w1)
{
    Tile *t = &tiles[(w1 >> 24) & 7];
    t->uls = (w0 >> 12) & 0xfff; t->ult = w0 & 0xfff;
    t->lrs = (w1 >> 12) & 0xfff; t->lrt = w1 & 0xfff;
}

static int bytes_for(int siz, int texels)
{
    switch (siz) {
    case G_IM_SIZ_4b:  return (texels + 1) >> 1;
    case G_IM_SIZ_8b:  return texels;
    case G_IM_SIZ_16b: return texels * 2;
    default:           return texels * 4;
    }
}

/* [3DS] lazy loads: record what a load would copy; replay into TMEM only on a texture-cache miss (see top) */
enum { OP_BLOCK, OP_TILE, OP_TLUT };
typedef struct {
    int kind;
    const u8 *src;
    int a, b, c, d, e, f, g;
    int lo, hi;                  /* TMEM byte range it writes */
} PendingOp;
#define MAX_PENDING 1024
static PendingOp pending[MAX_PENDING];
static int npending;

static void apply_op(const PendingOp *op)
{
    int i, k, r, b;
    switch (op->kind) {
    case OP_BLOCK: {                                  /* src, base, nbytes, dxt */
        const u8 *src = op->src;
        int base = op->a, nbytes = op->b, dxt = op->c, words = (nbytes + 7) >> 3, counter = 0;
        u8 tmp[8];
        for (i = 0; i < words; i++) {
            int n = nbytes - i * 8, d = (base + i * 8) & 4095;
            if (n > 8) n = 8;
            memset(tmp, 0, 8);
            memcpy(tmp, src + i * 8, n);
            if ((counter >> 11) & 1) {
                for (k = 0; k < 4; k++) { tmem[(d + k) & 4095] = tmp[k + 4]; tmem[(d + k + 4) & 4095] = tmp[k]; }
            } else if (d + 8 <= 4096) {
                memcpy(tmem + d, tmp, 8);
            } else {
                for (k = 0; k < 8; k++) tmem[(d + k) & 4095] = tmp[k];
            }
            counter += dxt;
        }
        break;
    }
    case OP_TILE: {                                   /* addr, base, x0, y0, x1, y1, siz|width<<4, line */
        int base = op->a, x0 = op->b, y0 = op->c, x1 = op->d, y1 = op->e, siz = op->f & 15, width = op->f >> 4;
        int line = op->g, rowbytes = bytes_for(siz, x1 - x0 + 1);
        for (r = 0; r <= y1 - y0; r++) {
            const u8 *src = op->src + bytes_for(siz, (y0 + r) * width + x0);
            if (siz == G_IM_SIZ_32b) {
                int d = base + r * line * 16;
                for (b = 0; b < rowbytes; b++) tmem[(d + b) & (TMEM_SIZE - 1)] = src[b];
            } else {
                int d = base + r * line * 8, x = (r & 1) ? 4 : 0;
                for (b = 0; b < rowbytes; b++) tmem[((d + b) ^ x) & 4095] = src[b];
            }
        }
        break;
    }
    default: {                                        /* src, base, count */
        const u8 *src = op->src;
        for (i = 0; i < op->b; i++) {
            int d = (op->a + i * 8) & 4095;
            for (k = 0; k < 4; k++) { tmem[(d + k * 2) & 4095] = src[i * 2]; tmem[(d + k * 2 + 1) & 4095] = src[i * 2 + 1]; }
        }
        break;
    }
    }
}

static void materialize(void)
{
    int i;
    for (i = 0; i < npending; i++) apply_op(&pending[i]);
    npending = 0;
}

/* Make TMEM [lo,hi) current: replay, in order, only the pending loads that touch it, starting from the newest one
   that covers all of it (everything before that is overwritten anyway). The queue is kept: other ranges may still
   need older loads. A typical miss replays one load and one palette load. */
static void materialize_range(int lo, int hi)
{
    int i, start = 0;
    for (i = npending - 1; i >= 0; i--)
        if (pending[i].lo <= lo && pending[i].hi >= hi) { start = i; break; }
    for (i = start; i < npending; i++)
        if (pending[i].hi > lo && pending[i].lo < hi) apply_op(&pending[i]);
}

static void push_op(const PendingOp *op)
{
    if (npending == MAX_PENDING) materialize();
    pending[npending++] = *op;
}

/* the whole source when small, else its address, size and 16 spread 8-byte samples */
static u32 cheap_hash(const u8 *p, int n, u32 seed)
{
    u32 h;
    int i;
    if (n <= 256) return hash_bytes(p, n, seed);
    h = seed ^ (u32)(size_t)p ^ ((u32)n * 2654435761u);
    for (i = 0; i < 16; i++) h = hash_bytes(p + (int)(((long long)(n - 8) * i) / 15), 8, h);
    return h;
}

void gtex_load_block(u32 w0, u32 w1)
{
    Tile *t = &tiles[(w1 >> 24) & 7];
    int uls = (w0 >> 12) & 0xfff, ult = w0 & 0xfff;
    int lrs = (w1 >> 12) & 0xfff, dxt = w1 & 0xfff;
    int nbytes = bytes_for(timg.siz, lrs - uls + 1);
    const u8 *src = timg.addr + bytes_for(timg.siz, ult * timg.width + uls);
    int base = t->tmem * 8, words;
    PendingOp op;

    if (!timg.addr || nbytes <= 0) return;
    if (nbytes > 4096) nbytes = 4096;
    words = (nbytes + 7) >> 3;
    op.kind = OP_BLOCK; op.src = src; op.a = base; op.b = nbytes; op.c = dxt;
    op.lo = base; op.hi = base + words * 8;
    push_op(&op);
    record_load(base, base + words * 8, cheap_hash(src, nbytes, 0x811c9dc5u ^ (u32)dxt));
}

void gtex_load_tile(u32 w0, u32 w1)
{
    Tile *t = &tiles[(w1 >> 24) & 7];
    int x0 = ((w0 >> 12) & 0xfff) >> 2, y0 = (w0 & 0xfff) >> 2;
    int x1 = ((w1 >> 12) & 0xfff) >> 2, y1 = (w1 & 0xfff) >> 2;
    int rowbytes = bytes_for(timg.siz, x1 - x0 + 1);
    int base = t->tmem * 8, r;
    u32 h = 0x811c9dc5u;
    PendingOp op;

    t->uls = (w0 >> 12) & 0xfff; t->ult = w0 & 0xfff;
    t->lrs = (w1 >> 12) & 0xfff; t->lrt = w1 & 0xfff;
    if (!timg.addr) return;
    for (r = 0; r <= y1 - y0; r++)
        h = cheap_hash(timg.addr + bytes_for(timg.siz, (y0 + r) * timg.width + x0), rowbytes, h);
    op.kind = OP_TILE; op.src = timg.addr; op.a = base; op.b = x0; op.c = y0; op.d = x1; op.e = y1;
    op.f = timg.siz | (timg.width << 4); op.g = t->line;
    op.lo = base; op.hi = base + (y1 - y0 + 1) * t->line * (timg.siz == G_IM_SIZ_32b ? 16 : 8);
    push_op(&op);
    if (timg.siz == G_IM_SIZ_32b) record_load(base, base + (y1 - y0 + 1) * t->line * 16, h);
    else record_load(base, base + (y1 - y0 + 1) * t->line * 8, h);
}

void gtex_load_tlut(u32 w0, u32 w1)
{
    Tile *t = &tiles[(w1 >> 24) & 7];
    int count = ((w1 >> 14) & 0x3ff) + 1, base = t->tmem * 8;
    const u8 *src = timg.addr;
    PendingOp op;
    if (!src) return;
    op.kind = OP_TLUT; op.src = src; op.a = base; op.b = count;
    op.lo = base; op.hi = base + count * 8;
    push_op(&op);
    record_load(base, base + count * 8, hash_bytes(src, count * 2, 0x7a1u));
}

/* ------------------------------------------------------------------ decode */

static u8 ex5(int v) { return (u8)((v << 3) | (v >> 2)); }

static u32 rgba(int r, int g, int b, int a)
{
    u8 px[4];
    u32 o;
    px[0] = (u8)r; px[1] = (u8)g; px[2] = (u8)b; px[3] = (u8)a;
    memcpy(&o, px, 4);
    return o;
}

static u32 from5551(int c)
{
    return rgba(ex5((c >> 11) & 31), ex5((c >> 6) & 31), ex5((c >> 1) & 31), (c & 1) ? 255 : 0);
}

static u32 tlut_color(int idx, int tlut)
{
    int a = (0x800 + idx * 8) & 4095;
    int c = (tmem[a] << 8) | tmem[a + 1];
    if (tlut == 3) return rgba(c >> 8, c >> 8, c >> 8, c & 0xff);   /* IA16 */
    return from5551(c);
}

/* [3DS] what the last decode produced, for the backend's texture format choice (gfx_backend.h gfxb_tex_hint):
   1 = every texel came from RGBA5551 (lossless as 16-bit), 0 = anything else */
int gfxb_tex_hint;

/* [3DS] fast paths for the formats Doom 64 uses almost everywhere: CI4/CI8 with an RGBA16 palette (walls, flats,
   sprites, the fire sky) and RGBA16. The palette is expanded once per decode instead of once per texel. */
static int decode_fast(const Tile *t, int w, int h, int tlut, u32 *out)
{
    u32 pal[256];
    int x, y, i, base = t->tmem * 8;
    if (t->fmt == G_IM_FMT_CI && tlut == 2 && (t->siz == G_IM_SIZ_8b || t->siz == G_IM_SIZ_4b)) {
        int n = (t->siz == G_IM_SIZ_4b) ? 16 : 256, off = (t->siz == G_IM_SIZ_4b) ? (t->pal << 4) : 0;
        for (i = 0; i < n; i++) pal[i] = tlut_color(off + i, tlut);
        for (y = 0; y < h; y++) {
            int row = base + y * t->line * 8, sw = (y & 1) ? 4 : 0;
            u32 *o = out + y * w;
            if (t->siz == G_IM_SIZ_8b) {
                for (x = 0; x < w; x++) o[x] = pal[tmem[((row + x) ^ sw) & 4095]];
            } else {
                for (x = 0; x < w; x += 2) {
                    int v = tmem[((row + (x >> 1)) ^ sw) & 4095];
                    o[x] = pal[v >> 4];
                    if (x + 1 < w) o[x + 1] = pal[v & 15];
                }
            }
        }
        gfxb_tex_hint = 1;
        return 1;
    }
    if (t->fmt == G_IM_FMT_RGBA && t->siz == G_IM_SIZ_16b) {
        for (y = 0; y < h; y++) {
            int row = base + y * t->line * 8, sw = (y & 1) ? 4 : 0;
            u32 *o = out + y * w;
            for (x = 0; x < w; x++) {
                int a = ((row + x * 2) ^ sw) & 4095;
                o[x] = from5551((tmem[a] << 8) | tmem[(a + 1) & 4095]);
            }
        }
        gfxb_tex_hint = 1;
        return 1;
    }
    gfxb_tex_hint = 0;
    return 0;
}

static void decode(const Tile *t, int w, int h, int tlut, u32 *out)
{
    int x, y, base = t->tmem * 8;
    if (decode_fast(t, w, h, tlut, out)) return;
    for (y = 0; y < h; y++) {
        int row = base + y * t->line * 8, sw = (y & 1) ? 4 : 0;
        u32 *o = out + y * w;
        for (x = 0; x < w; x++) {
            int a, v, n;
            switch (t->siz) {
            case G_IM_SIZ_4b:
                a = ((row + (x >> 1)) ^ sw) & 4095;
                n = (x & 1) ? (tmem[a] & 15) : (tmem[a] >> 4);
                if (t->fmt == G_IM_FMT_CI) o[x] = tlut ? tlut_color((t->pal << 4) | n, tlut) : rgba(n * 17, n * 17, n * 17, n * 17);
                else if (t->fmt == G_IM_FMT_IA) { v = ((n >> 1) << 5) | ((n >> 1) << 2) | ((n >> 1) >> 1); o[x] = rgba(v, v, v, (n & 1) ? 255 : 0); }
                else o[x] = rgba(n * 17, n * 17, n * 17, n * 17);
                break;
            case G_IM_SIZ_8b:
                a = ((row + x) ^ sw) & 4095;
                v = tmem[a];
                if (t->fmt == G_IM_FMT_CI) o[x] = tlut ? tlut_color(v, tlut) : rgba(v, v, v, v);
                else if (t->fmt == G_IM_FMT_IA) o[x] = rgba((v >> 4) * 17, (v >> 4) * 17, (v >> 4) * 17, (v & 15) * 17);
                else o[x] = rgba(v, v, v, v);
                break;
            case G_IM_SIZ_16b:
                a = ((row + x * 2) ^ sw) & 4095;
                v = (tmem[a] << 8) | tmem[(a + 1) & 4095];
                if (t->fmt == G_IM_FMT_IA || t->fmt == G_IM_FMT_I) o[x] = rgba(v >> 8, v >> 8, v >> 8, v & 0xff);
                else if (t->fmt == G_IM_FMT_CI && tlut) o[x] = tlut_color(v >> 8, tlut);
                else o[x] = from5551(v);
                break;
            default: {
                int b = (base + y * t->line * 16 + x * 4) & (TMEM_SIZE - 1);
                o[x] = rgba(tmem[b], tmem[(b + 1) & (TMEM_SIZE - 1)], tmem[(b + 2) & (TMEM_SIZE - 1)], tmem[(b + 3) & (TMEM_SIZE - 1)]);
                break;
            }
            }
        }
    }
}

/* ------------------------------------------------------------------ cache */

static u64 mix64(u64 h, u64 v)
{
    h ^= v + 0x9e3779b97f4a7c15ull + (h << 6) + (h >> 2);
    return h * 0xff51afd7ed558ccdull;
}

static void evict(void)
{
    int i;
    /* drop everything not used in this frame or the last one */
    for (i = 0; i < CACHE_SIZE; i++) {
        if (cache[i].tex && cache[i].lastframe < frame) {   /* (over budget: keep only this frame's) */
            gfxb_tex_destroy(cache[i].tex);
            cache_bytes -= cache[i].bytes;
            cache[i].tex = NULL;
            cache_count--;
        }
    }
    /* rebuild probe chains */
    {
        static CacheEnt tmp[CACHE_SIZE];
        memcpy(tmp, cache, sizeof(cache));
        memset(cache, 0, sizeof(cache));
        for (i = 0; i < CACHE_SIZE; i++) {
            if (tmp[i].tex) {
                u32 j = (u32)(tmp[i].key ^ (tmp[i].key >> 32)) & (CACHE_SIZE - 1);
                while (cache[j].tex) j = (j + 1) & (CACHE_SIZE - 1);
                cache[j] = tmp[i];
            }
        }
    }
}

int gtex_bind(int tile, u32 omh, GTexInfo *out)
{
    const Tile *t = &tiles[tile & 7];
    int tw = ((t->lrs - t->uls) >> 2) + 1, th = ((t->lrt - t->ult) >> 2) + 1;
    int w, h, ws, wt, tlut = (omh >> G_MDSFT_TEXTLUT) & 3;
    int base = t->tmem * 8, size;
    u64 key;
    u32 j;

    if (tw < 1) tw = 1;
    if (th < 1) th = 1;
    if (t->masks && !(t->cms & G_TX_CLAMP)) { w = 1 << t->masks; ws = (t->cms & G_TX_MIRROR) ? 1 : 0; }
    else { w = tw; ws = 2; if (t->masks && (1 << t->masks) < w) { w = 1 << t->masks; ws = (t->cms & G_TX_MIRROR) ? 1 : 0; } }
    if (t->maskt && !(t->cmt & G_TX_CLAMP)) { h = 1 << t->maskt; wt = (t->cmt & G_TX_MIRROR) ? 1 : 0; }
    else { h = th; wt = 2; if (t->maskt && (1 << t->maskt) < h) { h = 1 << t->maskt; wt = (t->cmt & G_TX_MIRROR) ? 1 : 0; } }
    if (w > 1024) w = 1024;
    if (h > 1024) h = 1024;
    if (t->fmt != G_IM_FMT_CI) tlut = 0;

    size = (t->siz == G_IM_SIZ_32b) ? h * t->line * 16 : h * t->line * 8;
    if (size <= 0) size = bytes_for(t->siz, w * h);

    key = 0x1234;
    key = mix64(key, (u64)t->fmt | (u64)t->siz << 4 | (u64)t->line << 8 | (u64)t->tmem << 20 | (u64)t->pal << 32 |
                     (u64)tlut << 36 | (u64)ws << 40 | (u64)wt << 42);
    key = mix64(key, (u64)w | (u64)h << 16);
    key = mix64(key, region_hash(base, base + size));
    if (tlut) key = mix64(key, region_hash(0x800, 0x1000));

    out->w = w; out->h = h;
    out->shift_s = t->shifts; out->shift_t = t->shiftt;
    out->uls = t->uls / 4.0f; out->ult = t->ult / 4.0f;

    j = (u32)(key ^ (key >> 32)) & (CACHE_SIZE - 1);
    while (cache[j].tex) {
        if (cache[j].key == key) {
            cache[j].lastframe = frame;
            out->handle = cache[j].tex;
            st_hits++;
            return 1;
        }
        j = (j + 1) & (CACHE_SIZE - 1);
    }

    if (cache_count > CACHE_SIZE * 3 / 4 || cache_bytes > cache_budget) {
        evict();
        j = (u32)(key ^ (key >> 32)) & (CACHE_SIZE - 1);
        while (cache[j].tex) j = (j + 1) & (CACHE_SIZE - 1);
    }
    /* [3DS] TMEM is filled only when something has to be decoded, and only where this texture reads it */
    materialize_range(base, base + size);
    if (tlut) {
        if (t->siz == G_IM_SIZ_4b) materialize_range(0x800 + (t->pal << 4) * 8, 0x800 + ((t->pal << 4) + 16) * 8);
        else materialize_range(0x800, 0x1000);
    }
    decode(t, w, h, tlut, decbuf);
    cache[j].key = key;
    cache[j].tex = gfxb_tex_create(w, h, decbuf, ws, wt);
    if (!cache[j].tex) {
        /* backend memory full: drop what was not used this frame or the last, then try once more */
        evict();
        j = (u32)(key ^ (key >> 32)) & (CACHE_SIZE - 1);
        while (cache[j].tex) j = (j + 1) & (CACHE_SIZE - 1);
        cache[j].key = key;
        cache[j].tex = gfxb_tex_create(w, h, decbuf, ws, wt);
        if (!cache[j].tex) { out->handle = NULL; return 0; }
    }
    cache[j].lastframe = frame;
    cache[j].bytes = w * h * 4;
    cache_count++;
    cache_bytes += w * h * 4;
    st_uploads++;
    out->handle = cache[j].tex;
    return out->handle != NULL;
}

void gtex_begin_frame(void)
{
    frame++;
    npending = 0;   /* [3DS] every texture is loaded again within the frame that draws it */
    if (gfxb_tex_pool_full()) {
        int i;
        for (i = 0; i < CACHE_SIZE; i++) {
            if (cache[i].tex) gfxb_tex_destroy(cache[i].tex);
            cache[i].tex = NULL;
        }
        cache_count = cache_bytes = 0;
        gfxb_tex_pool_reset();
        plat_log("texture pool full: cache flushed");
    }
    st_uploads = st_hits = 0;
}

void gtex_init(void)
{
    memset(tiles, 0, sizeof(tiles));
    nloads = 0;
    if (!decbuf) decbuf = (u32 *)malloc(1024 * 1024 * 4);
}

void gtex_set_budget(int bytes) { cache_budget = bytes; }

void gtex_stats(int *uploads, int *cached) { *uploads = st_uploads; *cached = cache_count; }
