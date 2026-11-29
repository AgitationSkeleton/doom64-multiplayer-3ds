/*
 * c_selfcheck.c - a one-frame rendering check at start-up, logged as expected vs actual pixels.
 *
 * Two paths that looked right on the PC build but not on the 3DS:
 *   1. the wipe: an RGBA32 copy of the frame, loaded 3 rows at a time and drawn as texture rectangles with
 *      combiner TEXEL0 * PRIM (I_WIPE_FadeOutScreen). Run through the real GBI interpreter (gbi_run), so the TMEM
 *      emulation, the texture cache and the backend are all exercised.
 *   2. fog: the walls' two-cycle combiner (G_CC_D64COMB07/08 with G_RM_FOG_SHADE_A) drawn straight through the backend
 *      with a known fog factor and colour.
 * The frame is read back with the screenshot path (ctr_gfx_grab_screen, proven on hardware) and every probe is
 * logged as "selfcheck: <what> expect r,g,b got r,g,b ok/BAD".
 */
#include <string.h>
#include <stdlib.h>
#include "doomdef.h"
#include "../common/plat.h"
#include "../common/gfx_backend.h"
#include "c_ctr.h"

extern void gbi_run(Gfx *dl);

static u32 fb[SCREEN_WD * 24];            /* the wipe source: 24 rows are enough */
static Gfx dl[1024];
static u8 scr[400 * 240 * 3];

static int probe(const char *what, int x, int y, int er, int eg, int eb)
{
    const u8 *p = &scr[(y * 400 + (x + 40)) * 3];     /* N64 frame at 1:1 with 40-pixel bars */
    int ok = abs(p[0] - er) <= 24 && abs(p[1] - eg) <= 24 && abs(p[2] - eb) <= 24;
    plat_log("selfcheck: %-34s expect %3d,%3d,%3d got %3d,%3d,%3d %s", what, er, eg, eb, p[0], p[1], p[2], ok ? "ok" : "BAD");
    return ok;
}

void ctr_selfcheck(void)
{
    Gfx *g = dl;
    int y, i, fails = 0;
    u8 *b = (u8 *)fb;

    /* wipe source: left half red, right half blue (bytes R,G,B,A as the frame grab writes them) */
    for (y = 0; y < 24; y++)
        for (i = 0; i < SCREEN_WD; i++) {
            u8 *q = b + (y * SCREEN_WD + i) * 4;
            q[0] = i < 160 ? 255 : 0; q[1] = 0; q[2] = i < 160 ? 0 : 255; q[3] = 255;
        }

    gDPSetScissor(g++, G_SC_NON_INTERLACE, 0, 0, SCREEN_WD, SCREEN_HT);
    gDPPipeSync(g++);
    gDPSetCycleType(g++, G_CYC_FILL);
    gDPSetRenderMode(g++, G_RM_NOOP, G_RM_NOOP2);
    gDPSetFillColor(g++, 0);
    gDPFillRectangle(g++, 0, 0, SCREEN_WD - 1, SCREEN_HT - 1);
    gDPPipeSync(g++);
    /* exactly I_WIPE_FadeOutScreen's draw, prim 128 */
    gDPSetCycleType(g++, G_CYC_1CYCLE);
    gDPSetTextureLUT(g++, G_TT_NONE);
    gDPSetTexturePersp(g++, G_TP_NONE);
    gDPSetAlphaCompare(g++, G_AC_NONE);
    gDPSetCombineMode(g++, G_CC_D64COMB06, G_CC_D64COMB06);
    gDPSetRenderMode(g++, G_RM_OPA_SURF, G_RM_OPA_SURF2);
    gDPSetPrimColor(g++, 0, 0, 128, 128, 128, 0);
    for (y = 0; y < 24; y += 3) {
        gDPSetTextureImage(g++, G_IM_FMT_RGBA, G_IM_SIZ_32b, SCREEN_WD, fb);
        gDPSetTile(g++, G_IM_FMT_RGBA, G_IM_SIZ_32b, (SCREEN_WD >> 2), 0, G_TX_LOADTILE, 0, 0, 0, 0, 0, 0, 0);
        gDPLoadSync(g++);
        gDPLoadTile(g++, G_TX_LOADTILE, 0, (y << 2), ((SCREEN_WD - 1) << 2), (((y + 3) - 1) << 2));
        gDPPipeSync(g++);
        gDPSetTile(g++, G_IM_FMT_RGBA, G_IM_SIZ_32b, (SCREEN_WD >> 2), 0, G_TX_RENDERTILE, 0, 0, 0, 0, 0, 0, 0);
        gDPSetTileSize(g++, G_TX_RENDERTILE, 0, (y << 2), ((SCREEN_WD - 1) << 2), (((y + 3) - 1) << 2));
        gSPTextureRectangle(g++, 0, (y << 2), (SCREEN_WD << 2), ((y + 3) << 2), G_TX_RENDERTILE, 0, (y << 5), (1 << 10), (1 << 10));
    }
    gDPPipeSync(g++);
    gDPFullSync(g++);
    gSPEndDisplayList(g++);

    gfxb_begin_frame();
    gbi_run(dl);
    {
        /* fog: the walls' combiner, a white texture, fog colour (255,0,128) at factor 0.5 and 1.0 */
        static u32 white[64];
        static void *tex;
        GState st;
        GVtx v[12];
        float f[2] = { 0.5f, 1.0f };
        int q, k;
        for (k = 0; k < 64; k++) white[k] = 0xffffffffu;
        if (!tex) tex = gfxb_tex_create(8, 8, white, 0, 0);
        memset(&st, 0, sizeof(st));
        st.ncycles = 2;
        /* cycle 0: (1 - 0) * PRIM_LOD + TEXEL0; alpha (TEXEL0 - 0) * PRIM */
        st.cyc[0].c[0] = CC_ONE; st.cyc[0].c[1] = CC_ZERO; st.cyc[0].c[2] = CC_PRIM_LOD; st.cyc[0].c[3] = CC_TEXEL0;
        st.cyc[0].a[0] = CC_TEXEL0; st.cyc[0].a[1] = CC_ZERO; st.cyc[0].a[2] = CC_PRIM; st.cyc[0].a[3] = CC_ZERO;
        /* cycle 1: (COMBINED - 0) * SHADE + ENV; alpha COMBINED */
        st.cyc[1].c[0] = CC_COMBINED; st.cyc[1].c[1] = CC_ZERO; st.cyc[1].c[2] = CC_SHADE; st.cyc[1].c[3] = CC_ENV;
        st.cyc[1].a[0] = CC_ZERO; st.cyc[1].a[1] = CC_ZERO; st.cyc[1].a[2] = CC_ZERO; st.cyc[1].a[3] = CC_COMBINED;
        st.use_tex = 1; st.tex = tex; st.fog = 1;
        st.prim[3] = 1.0f; st.prim_lod = 0.0f;
        st.fogc[0] = 1.0f; st.fogc[1] = 0.0f; st.fogc[2] = 0.5f; st.fogc[3] = 1.0f;
        st.scissor[2] = SCREEN_WD; st.scissor[3] = SCREEN_HT;
        for (q = 0; q < 2; q++) {
            /* a quad at N64 x 40..120 (q 0) / 200..280 (q 1), y 120..200, shade grey 0.5, fog f[q] */
            float x0 = (q ? 200.0f : 40.0f) / 160.0f - 1.0f, x1 = (q ? 280.0f : 120.0f) / 160.0f - 1.0f;
            float y0 = 1.0f - 120.0f / 120.0f, y1 = 1.0f - 200.0f / 120.0f;
            float c[6][2] = { {x0, y0}, {x1, y0}, {x1, y1}, {x0, y0}, {x1, y1}, {x0, y1} };
            for (k = 0; k < 6; k++) {
                GVtx *o = &v[q * 6 + k];
                memset(o, 0, sizeof(*o));
                o->x = c[k][0]; o->y = c[k][1]; o->z = 0.0f; o->w = 1.0f;
                o->u = (k == 1 || k == 2 || k == 4) ? 1.0f : 0.0f; o->v = (k >= 2 && k != 3) ? 1.0f : 0.0f;
                o->r = o->g = o->b = 0.5f;
                o->a = f[q]; o->fog = f[q];
            }
        }
        gfxb_draw_tris(&st, v, 12);
    }
    gfxb_end_frame();
    ctr_gfx_present();
    ctr_gfx_grab_screen(scr);

    fails += !probe("wipe path, red half x0.5", 80, 10, 128, 0, 0);
    fails += !probe("wipe path, blue half x0.5", 240, 10, 0, 0, 128);
    fails += !probe("fog 0.5: grey 0.5 -> (255,0,128) half", 80, 160, 191, 64, 128);
    fails += !probe("fog 1.0: all fog colour", 240, 160, 255, 0, 128);
    fails += !probe("background untouched", 160, 100, 0, 0, 0);
    plat_log("selfcheck: %s", fails ? "FAILED (see above)" : "all ok");
}
