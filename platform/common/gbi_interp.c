/*
 * gbi_interp.c - high-level F3DEX/RDP interpreter for the Doom 64 display lists.
 *
 * Walks the game's display list once per frame and turns it into clipped, transformed triangles plus decoded
 * RDP state for a gfx_backend.h backend. Only the subset of the GBI that Doom 64 uses is handled (see
 * platform/compat/PR/gbi.h). Texture memory is emulated (gbi_tex.c) so the N64-format WAD data loads as-is.
 */
#include <string.h>
#include <stdlib.h>
int gbi_wide_force;          /* [3DS] wipes: full-width rectangles are wide (i_platform.c) */
static int rectmode = -1;   /* test: D64_RECTFILT=none (default) | half | point */

#include <math.h>
#include "gfx_backend.h"
#include "gbi_tex.h"
#include "plat.h"

#define MAX_VB      64
#define MAX_BATCH   (3 * 2048)
#define NEAR_W      0.01f

typedef struct {
    float x, y, z, w;      /* clip, frame-normalised (viewport baked in) */
    float s, t;            /* texel units after gSPTexture scale, before tile shift */
    float r, g, b, a;
} XV;

static struct {
    float proj[4][4];
    float mv[10][4][4];
    int   mvsp;
    float mvp[4][4];
    int   mvp_dirty;

    short vscale[4], vtrans[4];
    float vp_sx, vp_tx, vp_sy, vp_ty;   /* baked viewport: X = x*sx + w*tx */

    int   fog_m, fog_o;
    u32   geom;

    float tex_s, tex_t;
    int   tex_tile, tex_on;

    u32   omh, oml;
    u32   cc0, cc1;
    u32   prim, env, fogc, blendc, fill;
    int   prim_lod;

    float sc[4];

    XV    vb[MAX_VB];

    int   state_dirty;
    GState st;                          /* state for triangles (derived) */
    int   tex_w, tex_h;                 /* size of the texture bound in st */
    int   tex_shift_s, tex_shift_t;
    float tex_uls, tex_ult;
    int   tex_bilerp;

    GState batch_st;
    GVtx  batch[MAX_BATCH];
    int   nbatch;

    int   in_rect;                      /* drawing an RDP rectangle: no RSP fog */
    int   wide_ctx;                     /* [3DS] inside the game's 3D view (R_WIDEMARK): drawn 5:3 in widescreen */
    int   stereo_layer;                 /* [3DS] the game's R_STEREOMARK depth layer (RS_*), in GState pad[1] */
    int   ntris, ndraws;                /* stats */
} g;

int gbi_dump_next;

/* ------------------------------------------------------------------ helpers */

static float c8(u32 v, int sh) { return (float)((v >> sh) & 0xff) * (1.0f / 255.0f); }

static void unpack_rgba(float *o, u32 c)
{
    o[0] = c8(c, 24); o[1] = c8(c, 16); o[2] = c8(c, 8); o[3] = c8(c, 0);
}

static void mtx_from_n64(float out[4][4], const Mtx *m)
{
    const u32 *w = (const u32 *)m->m;
    int k;
    for (k = 0; k < 16; k++) {
        u32 iw = w[k >> 1], fw = w[8 + (k >> 1)];
        s32 ip = (k & 1) ? (s16)(iw & 0xffff) : (s16)(iw >> 16);
        u32 fp = (k & 1) ? (fw & 0xffff) : (fw >> 16);
        out[k >> 2][k & 3] = (float)(s32)((ip << 16) | fp) * (1.0f / 65536.0f);
    }
}

static void mtx_mul(float out[4][4], float a[4][4], float b[4][4])
{
    float r[4][4];
    int i, j;
    for (i = 0; i < 4; i++)
        for (j = 0; j < 4; j++)
            r[i][j] = a[i][0] * b[0][j] + a[i][1] * b[1][j] + a[i][2] * b[2][j] + a[i][3] * b[3][j];
    memcpy(out, r, sizeof(r));
}

static void update_viewport(void)
{
    /* screen_x = ndc_x*vs0/4 + vt0/4 ; screen_y = -ndc_y*vs1/4 + vt1/4 (N64 pixels, 320x240 frame)
       frame NDC: X = sx/160-1, Y = 1-sy/120  ->  X = x*(vs0/640) + w*(vt0/640-1), Y = y*(vs1/480) + w*(1-vt1/480) */
    g.vp_sx = g.vscale[0] / 640.0f;
    g.vp_tx = g.vtrans[0] / 640.0f - 1.0f;
    g.vp_sy = g.vscale[1] / 480.0f;
    g.vp_ty = 1.0f - g.vtrans[1] / 480.0f;
}

/* ------------------------------------------------------------------ RDP state -> GState */

static const u8 mapA[16]  = { CC_COMBINED, CC_TEXEL0, CC_TEXEL1, CC_PRIM, CC_SHADE, CC_ENV, CC_ONE, CC_NOISE,
                              CC_ZERO, CC_ZERO, CC_ZERO, CC_ZERO, CC_ZERO, CC_ZERO, CC_ZERO, CC_ZERO };
static const u8 mapB[16]  = { CC_COMBINED, CC_TEXEL0, CC_TEXEL1, CC_PRIM, CC_SHADE, CC_ENV, CC_ZERO, CC_ZERO,
                              CC_ZERO, CC_ZERO, CC_ZERO, CC_ZERO, CC_ZERO, CC_ZERO, CC_ZERO, CC_ZERO };
static const u8 mapC[32]  = { CC_COMBINED, CC_TEXEL0, CC_TEXEL1, CC_PRIM, CC_SHADE, CC_ENV, CC_ZERO, CC_COMBINED_A,
                              CC_TEXEL0_A, CC_TEXEL1_A, CC_PRIM_A, CC_SHADE_A, CC_ENV_A, CC_ZERO, CC_PRIM_LOD, CC_ZERO,
                              CC_ZERO, CC_ZERO, CC_ZERO, CC_ZERO, CC_ZERO, CC_ZERO, CC_ZERO, CC_ZERO,
                              CC_ZERO, CC_ZERO, CC_ZERO, CC_ZERO, CC_ZERO, CC_ZERO, CC_ZERO, CC_ZERO };
static const u8 mapD[8]   = { CC_COMBINED, CC_TEXEL0, CC_TEXEL1, CC_PRIM, CC_SHADE, CC_ENV, CC_ONE, CC_ZERO };
static const u8 mapAA[8]  = { CC_COMBINED, CC_TEXEL0, CC_TEXEL1, CC_PRIM, CC_SHADE, CC_ENV, CC_ONE, CC_ZERO };
static const u8 mapAC[8]  = { CC_ZERO, CC_TEXEL0, CC_TEXEL1, CC_PRIM, CC_SHADE, CC_ENV, CC_PRIM_LOD, CC_ZERO };

static void decode_combiner(GState *s)
{
    u32 w0 = g.cc0, w1 = g.cc1;
    GCycle *c0 = &s->cyc[0], *c1 = &s->cyc[1];
    int i, uses = 0;

    c0->c[0] = mapA[(w0 >> 20) & 0xf]; c0->c[1] = mapB[(w1 >> 28) & 0xf];
    c0->c[2] = mapC[(w0 >> 15) & 0x1f]; c0->c[3] = mapD[(w1 >> 15) & 7];
    c0->a[0] = mapAA[(w0 >> 12) & 7]; c0->a[1] = mapAA[(w1 >> 12) & 7];
    c0->a[2] = mapAC[(w0 >> 9) & 7];  c0->a[3] = mapAA[(w1 >> 9) & 7];

    c1->c[0] = mapA[(w0 >> 5) & 0xf]; c1->c[1] = mapB[(w1 >> 24) & 0xf];
    c1->c[2] = mapC[w0 & 0x1f];       c1->c[3] = mapD[(w1 >> 6) & 7];
    c1->a[0] = mapAA[(w1 >> 21) & 7]; c1->a[1] = mapAA[(w1 >> 3) & 7];
    c1->a[2] = mapAC[(w1 >> 18) & 7]; c1->a[3] = mapAA[w1 & 7];

    s->ncycles = ((g.omh >> G_MDSFT_CYCLETYPE) & 3) == 1 ? 2 : 1;
    for (i = 0; i < 4; i++) {
        if (c0->c[i] == CC_TEXEL0 || c0->c[i] == CC_TEXEL0_A || c0->a[i] == CC_TEXEL0) uses = 1;
    }
    s->use_tex = (u8)uses;
}

static void decode_rdp_modes(GState *s)
{
    u32 rm = g.oml;
    int two = ((g.omh >> G_MDSFT_CYCLETYPE) & 3) == 1;
    int m1a, m1b, m2a, m2b;
    float ref = 0.0f;

    /* surface blender: cycle 0 bits in 1-cycle mode, cycle 1 bits in 2-cycle mode */
    if (two) { m1a = (rm >> 28) & 3; m1b = (rm >> 24) & 3; m2a = (rm >> 20) & 3; m2b = (rm >> 16) & 3; }
    else     { m1a = (rm >> 30) & 3; m1b = (rm >> 26) & 3; m2a = (rm >> 22) & 3; m2b = (rm >> 18) & 3; }
    (void)m1a; (void)m2b;
    s->blend = (u8)((m2a == G_BL_CLR_MEM) && (rm & FORCE_BL) && (m1b == G_BL_A_IN));

    /* fog: 2-cycle with cycle-0 blender = (FOG, SHADE_A, IN, 1-A) */
    s->fog = (u8)(two && (((rm >> 30) & 3) == G_BL_CLR_FOG) && (((rm >> 26) & 3) == G_BL_A_SHADE));

    if (rm & CVG_X_ALPHA) ref = 0.5f;
    if ((g.oml & 3) == 1) {   /* G_AC_THRESHOLD against blend colour alpha */
        float ba = (float)(g.blendc & 0xff) * (1.0f / 255.0f);
        if (ba > ref) ref = ba;
        if (ref <= 0.0f) ref = 0.0f;
    }
    s->alpha_ref = ref;
    s->tex_filter = (u8)((((g.omh >> G_MDSFT_TEXTFILT) & 3) != 0) ? 1 : 0);
}

static void build_state(int tile)
{
    GState *s = &g.st;
    memset(s, 0, sizeof(*s));
    decode_combiner(s);
    decode_rdp_modes(s);
    unpack_rgba(s->prim, g.prim);
    unpack_rgba(s->env, g.env);
    unpack_rgba(s->fogc, g.fogc);
    s->prim_lod = g.prim_lod * (1.0f / 255.0f);
    memcpy(s->scissor, g.sc, sizeof(g.sc));
    g.tex_w = g.tex_h = 1;
    if (s->use_tex) {
        GTexInfo ti;
        if (gtex_bind(tile, g.omh, &ti)) {
            s->tex = ti.handle;
            g.tex_w = ti.w; g.tex_h = ti.h;
            g.tex_shift_s = ti.shift_s; g.tex_shift_t = ti.shift_t;
            g.tex_uls = ti.uls; g.tex_ult = ti.ult;
        } else {
            s->use_tex = 0;
        }
    }
    g.tex_bilerp = s->tex_filter;
}

/* fog statistics for the periodic log (gbi_fog_stats): fogged draws, and the factor range they used */
static int fs_draws, fs_fogged;
static float fs_min = 2.0f, fs_max = -1.0f;

void gbi_fog_stats(int *draws, int *fogged, float *fmin, float *fmax, u32 *fogc, int *fm, int *fo)
{
    *draws = fs_draws; *fogged = fs_fogged; *fmin = fs_min; *fmax = fs_max;
    *fogc = g.fogc; *fm = g.fog_m; *fo = g.fog_o;
    fs_draws = fs_fogged = 0; fs_min = 2.0f; fs_max = -1.0f;
}

static void flush(void)
{
    if (g.nbatch) {
        int i;
        fs_draws++;
        if (g.batch_st.fog) {
            fs_fogged++;
            for (i = 0; i < g.nbatch; i++) {
                if (g.batch[i].fog < fs_min) fs_min = g.batch[i].fog;
                if (g.batch[i].fog > fs_max) fs_max = g.batch[i].fog;
            }
        }
        gfxb_draw_tris(&g.batch_st, g.batch, g.nbatch);
        g.nbatch = 0;
        g.ndraws++;
    }
}

static GVtx *alloc_tris(int nverts)
{
    if (memcmp(&g.batch_st, &g.st, sizeof(GState)) != 0) {
        flush();
        g.batch_st = g.st;
    }
    if (g.nbatch + nverts > MAX_BATCH)
        flush();
    g.nbatch += nverts;
    return &g.batch[g.nbatch - nverts];
}

static float apply_shift(float c, int shift)
{
    if (shift == 0) return c;
    if (shift <= 10) return c / (float)(1 << shift);
    return c * (float)(1 << (16 - shift));
}

static void finish_vertex(GVtx *o, const XV *v)
{
    float s, t;
    o->x = v->x; o->y = v->y; o->z = 0.0f; o->w = v->w;
    o->r = v->r; o->g = v->g; o->b = v->b; o->a = v->a;
    s = apply_shift(v->s, g.tex_shift_s) - g.tex_uls;
    t = apply_shift(v->t, g.tex_shift_t) - g.tex_ult;
    if (g.tex_bilerp && !(g.in_rect && rectmode == 2)) { s += 0.5f; t += 0.5f; }
    o->u = s / (float)g.tex_w;
    o->v = t / (float)g.tex_h;
    o->fog = 0.0f;
    if ((g.geom & G_FOG) && !g.in_rect) {
        /* F3DEX fog: alpha = clamp(z/w * fm + fo, 0, 255) */
        float zw = (v->w > 0.0f) ? v->z / v->w : 1.0f;
        float f = zw * (float)g.fog_m + (float)g.fog_o;
        if (f < 0.0f) f = 0.0f;
        if (f > 255.0f) f = 255.0f;
        o->fog = f * (1.0f / 255.0f);
        o->a = o->fog;    /* G_FOG replaces shade alpha */
    }
}

static void lerp_xv(XV *o, const XV *a, const XV *b, float t)
{
    const float *pa = &a->x, *pb = &b->x;
    float *po = &o->x;
    int i;
    for (i = 0; i < (int)(sizeof(XV) / sizeof(float)); i++)
        po[i] = pa[i] + (pb[i] - pa[i]) * t;
}

/* clip planes: w >= NEAR_W, and a guard band |x|,|y| <= GUARD*w (frame NDC). The guard band keeps huge screen
   coordinates away from the NV2A rasteriser (plan risk R7) and costs nothing for geometry already inside it. */
#define GUARD 4.0f
#define NPLANES 5

static float plane_dist(const XV *v, int k)
{
    switch (k) {
    case 0: return v->w - NEAR_W;
    case 1: return GUARD * v->w - v->x;
    case 2: return GUARD * v->w + v->x;
    case 3: return GUARD * v->w - v->y;
    default: return GUARD * v->w + v->y;
    }
}

static void emit_poly(const XV *const *in, int n)
{
    XV buf[2][16];
    const XV *poly[16];
    int i, k, m = 0, cur = 0, any_out = 0, and_out = 0x1f;
    GVtx *o;

    for (i = 0; i < n; i++) {
        int code = 0;
        for (k = 0; k < NPLANES; k++) if (plane_dist(in[i], k) < 0) code |= 1 << k;
        any_out |= code;
        and_out &= code;
    }
    if (and_out) return;                 /* entirely outside one plane */
    if (!any_out) {
        for (i = 0; i < n; i++) poly[i] = in[i];
        m = n;
    } else {
        XV *src = buf[0], *dst;
        int ns = n;
        for (i = 0; i < n; i++) src[i] = *in[i];
        for (k = 0; k < NPLANES; k++) {
            int nd = 0;
            if (!(any_out & (1 << k))) continue;
            dst = buf[cur ^ 1];
            for (i = 0; i < ns && nd < 15; i++) {
                const XV *a = &src[i], *b = &src[(i + 1) % ns];
                float da = plane_dist(a, k), db = plane_dist(b, k);
                if (da >= 0) dst[nd++] = *a;
                if ((da >= 0) != (db >= 0) && nd < 15) {
                    lerp_xv(&dst[nd], a, b, da / (da - db));
                    nd++;
                }
            }
            cur ^= 1;
            src = dst;
            ns = nd;
            if (ns < 3) return;
        }
        for (i = 0; i < ns; i++) poly[i] = &src[i];
        m = ns;
    }

    o = alloc_tris((m - 2) * 3);
    for (i = 1; i + 1 < m; i++) {
        finish_vertex(o++, poly[0]);
        finish_vertex(o++, poly[i]);
        finish_vertex(o++, poly[i + 1]);
    }
    g.ntris += m - 2;
}

static void ensure_state(int tile)
{
    if (g.state_dirty) {
        build_state(tile);
        g.state_dirty = 0;
    }
}

static void draw_tri(int a, int b, int c)
{
    const XV *p[3];
    if (a >= MAX_VB || b >= MAX_VB || c >= MAX_VB) return;
    ensure_state(g.tex_tile);
    p[0] = &g.vb[a]; p[1] = &g.vb[b]; p[2] = &g.vb[c];
    g.st.pad[0] = g.wide_ctx;   /* [3DS] the 3D view: 5:3 in widescreen */
    g.st.pad[1] = (u8)g.stereo_layer;
    emit_poly(p, 3);
}

static void draw_line(int a, int b)
{
    XV va = g.vb[a], vb = g.vb[b], q[4];
    const XV *p[4];
    float ax, ay, bx, by, dx, dy, len, nx, ny;

    if (a >= MAX_VB || b >= MAX_VB) return;
    ensure_state(g.tex_tile);
    if (va.w < NEAR_W && vb.w < NEAR_W) return;
    if (va.w < NEAR_W) lerp_xv(&va, &va, &vb, (NEAR_W - va.w) / (vb.w - va.w));
    if (vb.w < NEAR_W) lerp_xv(&vb, &vb, &va, (NEAR_W - vb.w) / (va.w - vb.w));

    /* screen-space quad one N64 pixel wide */
    ax = va.x / va.w * 160.0f; ay = va.y / va.w * 120.0f;
    bx = vb.x / vb.w * 160.0f; by = vb.y / vb.w * 120.0f;
    dx = bx - ax; dy = by - ay;
    len = sqrtf(dx * dx + dy * dy);
    if (len < 0.0001f) return;
    nx = -dy / len * 0.5f; ny = dx / len * 0.5f;
    q[0] = va; q[1] = va; q[2] = vb; q[3] = vb;
    q[0].x = (ax + nx) / 160.0f; q[0].y = (ay + ny) / 120.0f;
    q[1].x = (ax - nx) / 160.0f; q[1].y = (ay - ny) / 120.0f;
    q[2].x = (bx - nx) / 160.0f; q[2].y = (by - ny) / 120.0f;
    q[3].x = (bx + nx) / 160.0f; q[3].y = (by + ny) / 120.0f;
    q[0].z = va.z / va.w; q[1].z = q[0].z; q[2].z = vb.z / vb.w; q[3].z = q[2].z;
    q[0].w = q[1].w = q[2].w = q[3].w = 1.0f;
    p[0] = &q[0]; p[1] = &q[1]; p[2] = &q[2]; p[3] = &q[3];
    g.st.pad[1] = (u8)g.stereo_layer;
    emit_poly(p, 4);
}

/* screen-space rectangle (N64 pixels), texcoords in texel units before tile shift */
static void draw_rect(float x0, float y0, float x1, float y1, float s0, float t0, float s1, float t1)
{
    XV q[4];
    const XV *p[4];
    int i;
    for (i = 0; i < 4; i++) {
        q[i].z = 0.0f; q[i].w = 1.0f;
        q[i].r = q[i].g = q[i].b = q[i].a = 0.0f;
    }
    q[0].x = x0; q[0].y = y0; q[0].s = s0; q[0].t = t0;
    q[1].x = x1; q[1].y = y0; q[1].s = s1; q[1].t = t0;
    q[2].x = x1; q[2].y = y1; q[2].s = s1; q[2].t = t1;
    q[3].x = x0; q[3].y = y1; q[3].s = s0; q[3].t = t1;
    for (i = 0; i < 4; i++) {
        q[i].x = q[i].x / 160.0f - 1.0f;
        q[i].y = 1.0f - q[i].y / 120.0f;
        p[i] = &q[i];
    }
    /* [3DS] widescreen: full-width rectangles inside the 3D view (the sky), full-width fills (the pause darkening) and
       wipe frames fill the 5:3 screen; everything else (weapon, HUD, text, 4:3 artwork) stays 4:3 */
    g.st.pad[0] = (x0 <= 0.5f && x1 >= 319.5f) && (g.wide_ctx || gbi_wide_force || !g.st.use_tex);
    g.st.pad[1] = (u8)g.stereo_layer;
    g.in_rect = 1;
    emit_poly(p, 4);
    g.in_rect = 0;
}

/* ------------------------------------------------------------------ commands */

static void cmd_vtx(u32 w0, u32 w1)
{
    int v0 = ((w0 >> 16) & 0xff) / 2;
    int n = (w0 >> 10) & 0x3f;
    const Vtx *src = (const Vtx *)w1;
    int i;
    float (*m)[4];

    if (g.mvp_dirty) {
        mtx_mul(g.mvp, g.mv[g.mvsp], g.proj);
        g.mvp_dirty = 0;
    }
    m = g.mvp;
    for (i = 0; i < n && v0 + i < MAX_VB; i++) {
        const Vtx_t *v = &src[i].v;
        XV *o = &g.vb[v0 + i];
        float x = v->ob[0], y = v->ob[1], z = v->ob[2];
        float cx = x * m[0][0] + y * m[1][0] + z * m[2][0] + m[3][0];
        float cy = x * m[0][1] + y * m[1][1] + z * m[2][1] + m[3][1];
        float cz = x * m[0][2] + y * m[1][2] + z * m[2][2] + m[3][2];
        float cw = x * m[0][3] + y * m[1][3] + z * m[2][3] + m[3][3];
        u32 col = *(const u32 *)v->cn;
        o->x = cx * g.vp_sx + cw * g.vp_tx;
        o->y = cy * g.vp_sy + cw * g.vp_ty;
        o->z = cz; o->w = cw;
        o->s = (float)v->tc[0] * g.tex_s * (1.0f / 32.0f);
        o->t = (float)v->tc[1] * g.tex_t * (1.0f / 32.0f);
        o->r = c8(col, 24); o->g = c8(col, 16); o->b = c8(col, 8); o->a = c8(col, 0);
    }
}

static void cmd_mtx(u32 w0, u32 w1)
{
    int p = (w0 >> 16) & 0xff;
    float m[4][4];
    mtx_from_n64(m, (const Mtx *)w1);
    if (p & G_MTX_PROJECTION) {
        if (p & G_MTX_LOAD) memcpy(g.proj, m, sizeof(m));
        else mtx_mul(g.proj, m, g.proj);
    } else {
        if ((p & G_MTX_PUSH) && g.mvsp < 9) {
            memcpy(g.mv[g.mvsp + 1], g.mv[g.mvsp], sizeof(m));
            g.mvsp++;
        }
        if (p & G_MTX_LOAD) memcpy(g.mv[g.mvsp], m, sizeof(m));
        else mtx_mul(g.mv[g.mvsp], m, g.mv[g.mvsp]);
    }
    g.mvp_dirty = 1;
    if (gbi_dump_next) {
        plat_log("MTX %s%s%s", (p & G_MTX_PROJECTION) ? "P" : "MV", (p & G_MTX_LOAD) ? " load" : " mul",
                 (p & G_MTX_PUSH) ? " push" : "");
        { int r; for (r = 0; r < 4; r++) plat_log("  %9.4f %9.4f %9.4f %9.4f", m[r][0], m[r][1], m[r][2], m[r][3]); }
    }
}

static void cmd_fillrect(u32 w0, u32 w1)
{
    float x0 = (float)((w1 >> 12) & 0xfff) / 4.0f, y0 = (float)(w1 & 0xfff) / 4.0f;
    float x1 = (float)((w0 >> 12) & 0xfff) / 4.0f, y1 = (float)(w0 & 0xfff) / 4.0f;
    int cyc = (g.omh >> G_MDSFT_CYCLETYPE) & 3;

    if (cyc >= 2) {   /* fill/copy: inclusive lower-right, solid fill colour */
        GState save = g.st;
        GState *s = &g.st;
        memset(s, 0, sizeof(*s));
        s->ncycles = 1;
        s->cyc[0].c[0] = CC_ZERO; s->cyc[0].c[1] = CC_ZERO; s->cyc[0].c[2] = CC_ZERO; s->cyc[0].c[3] = CC_PRIM;
        s->cyc[0].a[0] = CC_ZERO; s->cyc[0].a[1] = CC_ZERO; s->cyc[0].a[2] = CC_ZERO; s->cyc[0].a[3] = CC_ONE;
        unpack_rgba(s->prim, g.fill);
        s->prim[3] = 1.0f;
        memcpy(s->scissor, g.sc, sizeof(g.sc));
        g.tex_w = g.tex_h = 1; g.tex_shift_s = g.tex_shift_t = 0; g.tex_uls = g.tex_ult = 0; g.tex_bilerp = 0;
        draw_rect(x0, y0, x1 + 1.0f, y1 + 1.0f, 0, 0, 0, 0);
        g.st = save;
        g.state_dirty = 1;
    } else {
        g.state_dirty = 1;
        ensure_state(g.tex_tile);
        draw_rect(x0, y0, x1, y1, 0, 0, 0, 0);
    }
}

static void cmd_texrect(u32 w0, u32 w1, u32 h1, u32 h2)
{
    float xh = (float)((w0 >> 12) & 0xfff) / 4.0f, yh = (float)(w0 & 0xfff) / 4.0f;
    float xl = (float)((w1 >> 12) & 0xfff) / 4.0f, yl = (float)(w1 & 0xfff) / 4.0f;
    int tile = (w1 >> 24) & 7;
    float s = (float)(s16)(h1 >> 16) / 32.0f, t = (float)(s16)(h1 & 0xffff) / 32.0f;
    float dsdx = (float)(s16)(h2 >> 16) / 1024.0f, dtdy = (float)(s16)(h2 & 0xffff) / 1024.0f;
    int cyc = (g.omh >> G_MDSFT_CYCLETYPE) & 3;

    if (cyc == 2) { dsdx /= 4.0f; xh += 1.0f; yh += 1.0f; }   /* copy mode */
    build_state(tile);
    /* Rectangles keep the RDP's filter, but without the half-texel shift triangles need (emit: rectmode 2): with it,
       every unscaled sample fell exactly between two texels and text smeared ("ARMOR" read "ARMUR"). Measured at 1:1
       on the PC build: no shift = crisp and filtered; shift = smeared; point sampling = glyph edges off by one.
       D64_RECTFILT=point|half|none selects for tests. */
    if (rectmode < 0) { const char *e = getenv("D64_RECTFILT"); rectmode = !e ? 2 : !strcmp(e, "half") ? 1 : !strcmp(e, "point") ? 0 : 2; }
    if (rectmode == 0 && dsdx > 0.999f && dsdx < 1.001f && dtdy > 0.999f && dtdy < 1.001f)
        g.st.tex_filter = 0;
    g.state_dirty = 1;   /* triangles rebuild with their own tile */
    /* rect s,t are texel coordinates; the RDP applies the tile shift to them as to triangle coordinates */
    draw_rect(xl, yl, xh, yh, s, t, s + (xh - xl) * dsdx, t + (yh - yl) * dtdy);
}

void gbi_run(Gfx *dl)
{
    Gfx *stack[16];
    int sp = 0;
    Gfx *pc = dl;
    unsigned ops = 0;

    g.ntris = 0; g.ndraws = 0;
    g.wide_ctx = 0;
    g.stereo_layer = 0;
    g.state_dirty = 1;
    memset(&g.batch_st, 0xff, sizeof(g.batch_st));
    gtex_begin_frame();

    for (;;) {
        u32 w0 = pc->words.w0, w1 = pc->words.w1;
        u32 op = w0 >> 24;
        if (++ops > 400000) {
            /* [3DS] a display list that never ends (a branch loop, or no G_ENDDL): drop the rest of this frame */
            static int reported;
            if (reported++ < 5)
                plat_log("gbi: runaway display list, stopped: op %02x w1 %08x at %d commands from the start, depth %d",
                         (unsigned)op, (unsigned)w1, (int)(pc - dl), sp);
            break;
        }
        pc++;
        switch (op) {
        case G_NOOP:
            if (w1 == 0x57494431) g.wide_ctx = 1;        /* "WID1": the 3D view starts (game R_WIDEMARK) */
            else if (w1 == 0x57494430) g.wide_ctx = 0;   /* "WID0" */
            else if ((w1 & 0xffffff00) == 0x53544500) g.stereo_layer = (int)(w1 & 7);   /* "STE"+layer (R_STEREOMARK) */
            break;
        case G_SPNOOP:
        case G_RDPLOADSYNC: case G_RDPPIPESYNC: case G_RDPTILESYNC: case G_RDPFULLSYNC:
        case G_SETCIMG: case G_SETZIMG: case G_SETPRIMDEPTH: case G_CULLDL: case G_POPMTX:
            break;
        case G_MTX:     cmd_mtx(w0, w1); break;
        case G_MOVEMEM:
            if (((w0 >> 16) & 0xff) == G_MV_VIEWPORT) {
                const Vp *vp = (const Vp *)w1;
                memcpy(g.vscale, vp->vp.vscale, sizeof(g.vscale));
                memcpy(g.vtrans, vp->vp.vtrans, sizeof(g.vtrans));
                update_viewport();
            }
            break;
        case G_VTX:     cmd_vtx(w0, w1); break;
        case G_DL:
            if (((w0 >> 16) & 0xff) == 0) {
                if (sp < 16) stack[sp++] = pc;
            }
            pc = (Gfx *)w1;
            break;
        case G_ENDDL:
            if (sp == 0) goto done;
            pc = stack[--sp];
            break;
        case G_TRI1:
            draw_tri(((w1 >> 16) & 0xff) / 2, ((w1 >> 8) & 0xff) / 2, (w1 & 0xff) / 2);
            break;
        case G_TRI2:
            draw_tri(((w0 >> 16) & 0xff) / 2, ((w0 >> 8) & 0xff) / 2, (w0 & 0xff) / 2);
            draw_tri(((w1 >> 16) & 0xff) / 2, ((w1 >> 8) & 0xff) / 2, (w1 & 0xff) / 2);
            break;
        case G_LINE3D:
            draw_line(((w1 >> 16) & 0xff) / 2, ((w1 >> 8) & 0xff) / 2);
            break;
        case G_SETGEOMETRYMODE:   g.geom |= w1; break;
        case G_CLEARGEOMETRYMODE: g.geom &= ~w1; break;
        case G_TEXTURE:
            g.tex_s = (float)((w1 >> 16) & 0xffff) / 65536.0f;
            g.tex_t = (float)(w1 & 0xffff) / 65536.0f;
            if (((w1 >> 16) & 0xffff) == 0xffff) g.tex_s = 1.0f;
            if ((w1 & 0xffff) == 0xffff) g.tex_t = 1.0f;
            g.tex_tile = (w0 >> 8) & 7;
            g.tex_on = w0 & 0xff;
            g.state_dirty = 1;
            break;
        case G_MOVEWORD:
            switch (w0 & 0xff) {
            case G_MW_FOG:
                g.fog_m = (s16)(w1 >> 16);
                g.fog_o = (s16)(w1 & 0xffff);
                break;
            default: break;
            }
            break;
        case G_SETOTHERMODE_H: case G_SETOTHERMODE_L: {
            u32 sft = (w0 >> 8) & 0xff, len = w0 & 0xff;
            u32 mask = (len >= 32 ? 0xffffffffu : ((1u << len) - 1)) << sft;
            if (op == G_SETOTHERMODE_H) g.omh = (g.omh & ~mask) | (w1 & mask);
            else g.oml = (g.oml & ~mask) | (w1 & mask);
            g.state_dirty = 1;
            break;
        }
        case G_RDPHALF_1: case G_RDPHALF_2: break;
        case G_TEXRECT: case G_TEXRECTFLIP: {
            u32 h1 = pc[0].words.w1, h2 = pc[1].words.w1;
            pc += 2;
            cmd_texrect(w0, w1, h1, h2);
            break;
        }
        case G_SETSCISSOR:
            g.sc[0] = (float)((w0 >> 12) & 0xfff) / 4.0f; g.sc[1] = (float)(w0 & 0xfff) / 4.0f;
            g.sc[2] = (float)((w1 >> 12) & 0xfff) / 4.0f; g.sc[3] = (float)(w1 & 0xfff) / 4.0f;
            g.state_dirty = 1;
            break;
        case G_SETTILE:      gtex_set_tile(w0, w1); g.state_dirty = 1; break;
        case G_SETTILESIZE:  gtex_set_tile_size(w0, w1); g.state_dirty = 1; break;
        case G_LOADBLOCK:    gtex_load_block(w0, w1); g.state_dirty = 1; break;
        case G_LOADTILE:     gtex_load_tile(w0, w1); g.state_dirty = 1; break;
        case G_LOADTLUT:     gtex_load_tlut(w0, w1); g.state_dirty = 1; break;
        case G_SETTIMG:      gtex_set_timg(w0, w1); break;
        case G_FILLRECT:     cmd_fillrect(w0, w1); break;
        case G_SETFILLCOLOR: g.fill = w1; break;
        case G_SETFOGCOLOR:  g.fogc = w1; g.state_dirty = 1; break;
        case G_SETBLENDCOLOR: g.blendc = w1; g.state_dirty = 1; break;
        case G_SETPRIMCOLOR: g.prim = w1; g.prim_lod = w0 & 0xff; g.state_dirty = 1; break;
        case G_SETENVCOLOR:  g.env = w1; g.state_dirty = 1; break;
        case G_SETCOMBINE:   g.cc0 = w0 & 0xffffff; g.cc1 = w1; g.state_dirty = 1; break;
        default:
            break;
        }
    }
done:
    flush();
    gbi_dump_next = 0;
}

void gbi_init(void)
{
    int i, j;
    memset(&g, 0, sizeof(g));
    for (i = 0; i < 4; i++) for (j = 0; j < 4; j++) {
        g.proj[i][j] = (i == j) ? 1.0f : 0.0f;
        g.mv[0][i][j] = (i == j) ? 1.0f : 0.0f;
    }
    g.mvp_dirty = 1;
    g.vscale[0] = 640; g.vscale[1] = 480; g.vtrans[0] = 640; g.vtrans[1] = 480;
    update_viewport();
    g.sc[2] = 320; g.sc[3] = 240;
    g.tex_s = g.tex_t = 1.0f;
    gtex_init();
}

void gbi_stats(int *tris, int *draws) { *tris = g.ntris; *draws = g.ndraws; }
