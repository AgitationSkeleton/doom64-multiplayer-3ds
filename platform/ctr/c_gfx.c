/*
 * c_gfx.c - citro3d / PICA200 backend for the shared GBI interpreter (platform/common/gfx_backend.h).
 *
 * The interpreter hands over clipped triangles in N64 frame clip space plus decoded RDP state. Here:
 *  - positions go through gbi.v.pica with one matrix that maps the 320x240 frame onto the rotated 240x400 top
 *    render target (4:3 at 1:1 with 40-pixel bars by default, or stretched to 400 wide);
 *  - the RDP colour combiner (1 or 2 cycles of (A-B)*C+D) is compiled into PICA TexEnv stages (combine_compile);
 *    every combiner Doom 64 uses has B = 0, so each cycle is A*C+D = one MULTIPLY_ADD, MODULATE or ADD stage, or two
 *    when two different constants meet (each stage has one constant colour). Fog is one INTERPOLATE stage after it,
 *    with the fog factor in the vertex alpha (G_FOG, as on the RSP). At most 5 of the 6 stages are used;
 *  - textures arrive as RGBA8 and are padded to a power of two (>= 8), Morton-tiled into linear memory.
 * Nothing here does depth: Doom 64 draws without Z.
 *
 * Stereoscopic 3D (the 3D slider): the left eye is drawn live into `top` as the interpreter hands draws over; each
 * top-screen draw is also recorded (state + vertex range) and replayed into `right` at present, so the game, the
 * interpreter and texture work run once. Each eye shifts clip x per draw (gbi.v.pica `stereo`), by the draw's depth
 * layer (GState pad[1], from the game's R_STEREOMARK): the world as an off-axis projection converging at ST_ZC map
 * units and never in front of the screen, the sky at infinity, backdrop pictures a little behind their text, the
 * title logo a little in front, everything else (weapon, HUD, text, menus, wipes) at the screen plane. PsyDoom 3DS
 * moves parallel cameras instead: zero parallax at infinity puts the whole world in front of the screen, behind
 * the HUD and weapon drawn over it. Slider at 0: no right eye, no shift, no cost.
 */
#include <3ds.h>
#include <citro3d.h>
#include <string.h>
#include <stdlib.h>
#include "../common/gfx_backend.h"
#include "../common/plat.h"
#include "c_ctr.h"
#include "gbi_shbin.h"

#define VB_BYTES     (1024 * 1024)
#define VB_VERTS     (VB_BYTES / sizeof(CVtx))
#define DEFER_FRAMES 2   /* C3D_FrameBegin waits for the previous frame's GPU work: a texture freed before this frame is idle */
#define MAX_DEFER    16384   /* more than a whole cache flush (CACHE_SIZE 4096): past this every destroy waited for a
                                vblank (C3D_FrameSync), and a flush of a few thousand textures froze MAP01 for 11 s */

#define CLEAR_FLAGS (GX_TRANSFER_FLIP_VERT(0) | GX_TRANSFER_OUT_TILED(0) | GX_TRANSFER_RAW_COPY(0) | \
                     GX_TRANSFER_IN_FORMAT(GX_TRANSFER_FMT_RGBA8) | GX_TRANSFER_OUT_FORMAT(GX_TRANSFER_FMT_RGB8) | \
                     GX_TRANSFER_SCALING(GX_TRANSFER_SCALE_NO))

/* what the GPU reads: 28 bytes per vertex (the interpreter's GVtx is 44) */
typedef struct {
    float x, y, z, w;
    float u, v;
    u8    r, g, b, a;
} CVtx;

typedef struct {
    C3D_Tex tex;
    float   su, sv;
    int     bytes;
} CTex;

static C3D_RenderTarget *top, *bot, *right;
static int on_bottom;                 /* drawing the bottom screen (320x240, 1:1) */
static DVLB_s *dvlb;
static shaderProgram_s prog;
static int u_xform, u_texscale, u_stereo;

/* stereo (see the top of the file) */
#define ST_INF_PX   4.0f      /* world parallax at infinity, panel pixels per eye at full slider */
#define ST_ZC       40.0f     /* the world's screen plane: map units from the eye (nearer is flattened onto it) */
#define ST_BACK_PX  3.0f      /* backdrop pictures behind their text */
#define ST_LOGO_PX  -2.0f     /* the title logo in front of the screen */
#define ST_MAXREC   4096
enum { L_SCREEN, L_WORLD, L_SKY, L_WEAPON, L_BACKDROP, L_LOGO };   /* the game's RS_* */
typedef struct { GState st; int first, n; } StRec;
static StRec *st_rec;
static int st_nrec, st_recfull;
static int st_on;                     /* 3D this frame (slider up) */
static float st_slider;
static int st_set_layer = -1, st_set_eye, st_set_bottom;
static float st_set_stretch, st_set_slider;
static CVtx *vb[2];
static int vb_side, vb_used, vb_overflow;
static CTex white;
static int frame_begun, in_frame;
static int pool_full;
static int tex_bytes;
static float stretch = 1.0f;          /* the current draw's horizontal mapping (1.25: 5:3 widescreen) */
int ctr_wideview = 1;                  /* Display > Widescreen (c_main.c loads/saves it) */
static u64 st_up_ticks, st_grab_ticks, st_draw_ticks, st_wait_ticks;
static int st_uploads_n, st_draws_n;

float ctr_gfx_wait_ms;

void ctr_gfx_take_stats(float *up_ms, float *grab_ms, float *draw_ms, int *uploads, int *draws)
{
    *up_ms = (float)st_up_ticks * 1000.0f / SYSCLOCK_ARM11; *grab_ms = (float)st_grab_ticks * 1000.0f / SYSCLOCK_ARM11;
    *draw_ms = (float)st_draw_ticks * 1000.0f / SYSCLOCK_ARM11; *uploads = st_uploads_n; *draws = st_draws_n;
    *grab_ms += 0;   /* (grab) */
    ctr_gfx_wait_ms = (float)st_wait_ticks * 1000.0f / SYSCLOCK_ARM11;
    st_up_ticks = st_grab_ticks = st_draw_ticks = st_wait_ticks = 0; st_uploads_n = st_draws_n = 0;
}          /* 1.0: 4:3 1:1 with bars; 1.25: full 400 wide */

/* textures freed only after the GPU is surely done with them */
static struct { CTex *t; u32 frame; } defer[MAX_DEFER];
static int ndefer;
static u32 frame_no;

static void put_verts(CVtx *o, const GVtx *v, int n);

/* last applied state, to skip redundant GPU state */
static GState cur;
static int cur_valid;
static CTex *cur_tex;

/* ------------------------------------------------------------------ setup */

static void set_xform(void)
{
    /* target clip X' runs along the screen's 240-pixel height, Y' along its 400-pixel width (rotated panel):
       X' = Y, Y' = -0.8 * stretch * X (Mtx_OrthoTilt's orientation); z fixed inside PICA's clip range */
    C3D_FVUnifSet(GPU_VERTEX_SHADER, u_xform + 0, 0.0f, 1.0f, 0.0f, 0.0f);
    C3D_FVUnifSet(GPU_VERTEX_SHADER, u_xform + 1, on_bottom ? -1.0f : -0.8f * stretch, 0.0f, 0.0f, 0.0f);
    C3D_FVUnifSet(GPU_VERTEX_SHADER, u_xform + 2, 0.0f, 0.0f, 0.0f, -0.5f);
    C3D_FVUnifSet(GPU_VERTEX_SHADER, u_xform + 3, 0.0f, 0.0f, 0.0f, 1.0f);
}

void ctr_gfx_set_stretch(int on) { stretch = on ? 1.25f : 1.0f; }

/* the stereo shift for a draw of depth layer `layer` seen by eye e (-1 left, +1 right); 0 on the bottom screen and
   with the slider down. Parallax is in panel pixels: one unit of N64 clip x is 160 * stretch pixels. */
static void set_stereo(int layer, int e)
{
    float k, a = 0.0f, b = 0.0f, c = 0.0f, px;
    if (!st_on || on_bottom) layer = L_SCREEN;
    if (layer == st_set_layer && e == st_set_eye && on_bottom == st_set_bottom && stretch == st_set_stretch &&
        st_slider == st_set_slider)
        return;
    st_set_layer = layer; st_set_eye = e; st_set_bottom = on_bottom; st_set_stretch = stretch; st_set_slider = st_slider;
    k = st_slider / (160.0f * stretch);
    switch (layer) {
    case L_WORLD:    a = ST_INF_PX * k; b = -a * ST_ZC; c = 0.0f; break;   /* off-axis, converging at ST_ZC */
    case L_SKY:      px = ST_INF_PX;  a = c = px * k; break;               /* at infinity, whatever its w */
    case L_BACKDROP: px = ST_BACK_PX; a = c = px * k; break;
    case L_LOGO:     px = ST_LOGO_PX; a = c = px * k; break;
    default: break;                                                        /* the screen plane */
    }
    C3D_FVUnifSet(GPU_VERTEX_SHADER, u_stereo, a, b, c, (float)e);
}

int ctr_gfx_init(void)
{
    C3D_AttrInfo *ai;
    u32 px[64];
    int i;

    if (!C3D_Init(C3D_DEFAULT_CMDBUF_SIZE * 4)) return 0;   /* x4: the right eye replays every top-screen draw */
    top = C3D_RenderTargetCreate(240, 400, GPU_RB_RGBA8, GPU_RB_DEPTH16);   /* (depth test stays off) */
    if (!top) return 0;
    C3D_RenderTargetSetOutput(top, GFX_TOP, GFX_LEFT, CLEAR_FLAGS);
    bot = C3D_RenderTargetCreate(240, 320, GPU_RB_RGBA8, GPU_RB_DEPTH16);
    if (!bot) return 0;
    right = C3D_RenderTargetCreate(240, 400, GPU_RB_RGBA8, GPU_RB_DEPTH16);   /* the right eye (3D slider up) */
    if (right) C3D_RenderTargetSetOutput(right, GFX_TOP, GFX_RIGHT, CLEAR_FLAGS);

    dvlb = DVLB_ParseFile((u32 *)gbi_shbin, gbi_shbin_size);
    shaderProgramInit(&prog);
    shaderProgramSetVsh(&prog, &dvlb->DVLE[0]);
    C3D_BindProgram(&prog);
    u_xform = shaderInstanceGetUniformLocation(prog.vertexShader, "xform");
    u_texscale = shaderInstanceGetUniformLocation(prog.vertexShader, "texscale");
    u_stereo = shaderInstanceGetUniformLocation(prog.vertexShader, "stereo");

    ai = C3D_GetAttrInfo();
    AttrInfo_Init(ai);
    AttrInfo_AddLoader(ai, 0, GPU_FLOAT, 4);   /* x y z w */
    AttrInfo_AddLoader(ai, 1, GPU_FLOAT, 2);   /* u v */
    AttrInfo_AddLoader(ai, 2, GPU_UNSIGNED_BYTE, 4);   /* r g b a, 0..255 */

    for (i = 0; i < 2; i++) {
        vb[i] = (CVtx *)linearAlloc(VB_BYTES);
        if (!vb[i]) return 0;
    }

    C3D_TexInit(&white.tex, 8, 8, GPU_RGBA8);
    for (i = 0; i < 64; i++) px[i] = 0xffffffffu;
    memcpy(white.tex.data, px, sizeof(px));
    C3D_TexFlush(&white.tex);
    white.su = white.sv = 1.0f;

    C3D_DepthTest(false, GPU_ALWAYS, GPU_WRITE_COLOR);
    C3D_CullFace(GPU_CULL_NONE);
    C3D_FogGasMode(GPU_NO_FOG, GPU_PLAIN_DENSITY, false);
    C3D_LightEnvBind(NULL);
    return 1;
}

/* ------------------------------------------------------------------ frame */

static void ensure_frame(void)
{
    if (!frame_begun) {
        /* no C3D_FRAME_SYNCDRAW: that also waits for a vblank, and i_platform.c already paces frames by the clock.
           This only waits while the GPU is still busy with the previous frame (timed as "gpu wait"). */
        u64 t0 = svcGetSystemTick();
        static int bad;
        ctr_where = "gfx: C3D_FrameBegin (waiting for the GPU)";
        if (!C3D_FrameBegin(0) && bad++ < 5) plat_log("gfx: C3D_FrameBegin failed");
        ctr_where = "gfx: drawing";
        st_wait_ticks += svcGetSystemTick() - t0;
        frame_begun = 1;
    }
}

static void pool_put(CTex *t);

static void free_deferred(int all)
{
    int i = 0;
    while (i < ndefer) {
        if (all || frame_no - defer[i].frame >= DEFER_FRAMES) {
            pool_put(defer[i].t);
            defer[i] = defer[--ndefer];
        } else i++;
    }
}

void gfxb_begin_frame(void)
{
    C3D_BufInfo *bi;
    ensure_frame();
    frame_no++;
    free_deferred(0);
    {
        /* the 3D slider: on/off changes switch the panel's 3D mode (as PsyDoom 3DS does: 0.01 dead zone) */
        static int was_on;
        float sl = osGet3DSliderState();
        st_slider = (sl > 0.01f && right) ? sl : 0.0f;
        st_on = st_slider > 0.0f;
        if (st_on && !st_rec) {
            st_rec = (StRec *)malloc(sizeof(StRec) * ST_MAXREC);
            if (!st_rec) { plat_log("gfx: no memory for the right eye"); st_on = 0; st_slider = 0.0f; }
        }
        if (st_on != was_on) {
            gfxSet3D(st_on ? true : false);
            plat_log("gfx: stereo 3D %s", st_on ? "on" : "off");
            was_on = st_on;
        }
        st_nrec = 0;
        st_set_layer = -1;
    }
    C3D_RenderTargetClear(top, C3D_CLEAR_ALL, 0x000000ff, 0);
    if (st_on) C3D_RenderTargetClear(right, C3D_CLEAR_ALL, 0x000000ff, 0);
    {
        static int bad;
        if (!C3D_FrameDrawOn(top) && bad++ < 5) plat_log("gfx: C3D_FrameDrawOn failed");
    }
    stretch = 1.0f;
    in_frame = 1;
    vb_side ^= 1;
    vb_used = 0;
    vb_overflow = 0;
    bi = C3D_GetBufInfo();
    BufInfo_Init(bi);
    {
        static int logged;
        int r = BufInfo_Add(bi, vb[vb_side], sizeof(CVtx), 3, 0x210);
        if (!logged) { logged = 1; plat_log("gfx: BufInfo_Add %d, uniforms xform %d texscale %d, vb %p", r, u_xform, u_texscale, (void *)vb[vb_side]); }
    }
    C3D_BindProgram(&prog);
    set_xform();
    set_stereo(L_SCREEN, -1);
    cur_valid = 0;
    cur_tex = NULL;
}

/* the right eye: every top-screen draw of this frame again, from the same vertex buffer, into `right` */
static void draw_range(const GState *st, int first, int n, int eye);

static void stereo_replay(void)
{
    int i;
    if (!st_on || !st_nrec || !in_frame) return;
    ctr_where = "gfx: right eye";
    C3D_FrameDrawOn(right);
    on_bottom = 0;
    stretch = 1.0f;
    set_xform();
    cur_valid = 0;
    cur_tex = NULL;
    st_set_layer = -1;
    for (i = 0; i < st_nrec; i++)
        draw_range(&st_rec[i].st, st_rec[i].first, st_rec[i].n, 1);
    st_nrec = 0;
    if (st_recfull) { plat_log("gfx: right eye: more than %d draws in a frame, the rest were left out", ST_MAXREC); st_recfull = 0; }
}

void gfxb_end_frame(void) { }

/* bottom screen pass (c_bottom.c): same vertex buffer and state cache, its own target and frame mapping */
void ctr_gfx_bottom_begin(void)
{
    static int linked;
    if (!in_frame) return;
    if (!linked) {
        /* from now on citro3d owns the bottom screen (the text console is only used before the game starts). The
           console made it a single-buffered RGB565 screen; the display transfer writes RGB8, so switch the screen to
           BGR8 first. (Without this the bottom screen showed garbled colours and each transfer wrote 75 KB past the
           end of the 565 framebuffer.) The console must not print from here on. */
        ctr_bottom_owned = 1;
        gfxSetScreenFormat(GFX_BOTTOM, GSP_BGR8_OES);
        gfxSetDoubleBuffering(GFX_BOTTOM, true);
        C3D_RenderTargetSetOutput(bot, GFX_BOTTOM, GFX_LEFT, CLEAR_FLAGS);
        linked = 1;
        plat_log("gfx: bottom screen handed to citro3d (BGR8, double-buffered)");
    }
    C3D_RenderTargetClear(bot, C3D_CLEAR_ALL, 0x000000ff, 0);
    C3D_FrameDrawOn(bot);
    on_bottom = 1;
    set_xform();
    set_stereo(L_SCREEN, -1);
    cur_valid = 0;
}

void ctr_gfx_bottom_end(void)
{
    on_bottom = 0;
    cur_valid = 0;
}

/* give the bottom screen back to the text console (fatal errors, end of a net game) */
int ctr_bottom_owned;

void ctr_gfx_release_bottom(void)
{
    if (!ctr_bottom_owned) return;
    if (frame_begun) { C3D_FrameEnd(0); frame_begun = 0; in_frame = 0; }
    C3D_RenderTargetDetachOutput(bot);
    gspWaitForVBlank();
    gfxSetDoubleBuffering(GFX_BOTTOM, false);
    gfxSetScreenFormat(GFX_BOTTOM, GSP_RGB565_OES);   /* the caller runs consoleInit again */
    ctr_bottom_owned = 0;
}

/* called by c_main's plat_present */
static u8 *last_fb, *last_fb_bot;   /* screen framebuffers the last frame was transferred to */
static u8 *last_fb_right;           /* and the right eye's, when that frame was 3D (else NULL) */

void ctr_gfx_present(void)
{
    if (!frame_begun) return;
    last_fb = gfxGetFramebuffer(GFX_TOP, GFX_LEFT, NULL, NULL);
    last_fb_bot = gfxGetFramebuffer(GFX_BOTTOM, GFX_LEFT, NULL, NULL);
    last_fb_right = (st_on && st_nrec) ? gfxGetFramebuffer(GFX_TOP, GFX_RIGHT, NULL, NULL) : NULL;
    stereo_replay();
    ctr_where = "gfx: C3D_FrameEnd";
    C3D_FrameEnd(0);
    ctr_where = "gfx: presented";
    frame_begun = 0;
    in_frame = 0;
}

void gfxb_clear(float r, float g, float b)
{
    u32 c = ((u32)(r * 255) << 24) | ((u32)(g * 255) << 16) | ((u32)(b * 255) << 8) | 0xff;
    ensure_frame();
    C3D_RenderTargetClear(top, C3D_CLEAR_COLOR, c, 0);
    if (st_on) C3D_RenderTargetClear(right, C3D_CLEAR_COLOR, c, 0);
}

/* ------------------------------------------------------------------ combiner */

enum { K_ZERO, K_ONE, K_CONST, K_SRC, K_PROD };

typedef struct {
    int   kind;
    float k[3];        /* constant value (rgb, or k[0] for alpha) */
    int   src;         /* GPU_TEVSRC */
    int   op;          /* operand */
} In;

typedef struct {
    int func;
    In  in[3];
} Op;

typedef struct { Op op[6]; int n; } Chain;

static In in_zero(void) { In i; memset(&i, 0, sizeof(i)); i.kind = K_ZERO; return i; }
static In in_one(void) { In i = in_zero(); i.kind = K_ONE; i.k[0] = i.k[1] = i.k[2] = 1.0f; return i; }
static In in_const3(const float *v) { In i = in_zero(); i.kind = K_CONST; i.k[0] = v[0]; i.k[1] = v[1]; i.k[2] = v[2]; return i; }
static In in_const1(float v) { In i = in_zero(); i.kind = K_CONST; i.k[0] = i.k[1] = i.k[2] = v; return i; }
static In in_src(int src, int op) { In i = in_zero(); i.kind = K_SRC; i.src = src; i.op = op; return i; }

static In rgb_input(int sel, const GState *s)
{
    switch (sel) {
    case CC_COMBINED:   return in_src(GPU_PREVIOUS, GPU_TEVOP_RGB_SRC_COLOR);
    case CC_TEXEL0: case CC_TEXEL1: return in_src(GPU_TEXTURE0, GPU_TEVOP_RGB_SRC_COLOR);
    case CC_PRIM:       return in_const3(s->prim);
    case CC_SHADE:      return in_src(GPU_PRIMARY_COLOR, GPU_TEVOP_RGB_SRC_COLOR);
    case CC_ENV:        return in_const3(s->env);
    case CC_ONE:        return in_one();
    case CC_COMBINED_A: return in_src(GPU_PREVIOUS, GPU_TEVOP_RGB_SRC_ALPHA);
    case CC_TEXEL0_A: case CC_TEXEL1_A: return in_src(GPU_TEXTURE0, GPU_TEVOP_RGB_SRC_ALPHA);
    case CC_PRIM_A:     return in_const1(s->prim[3]);
    case CC_SHADE_A:    return in_src(GPU_PRIMARY_COLOR, GPU_TEVOP_RGB_SRC_ALPHA);
    case CC_ENV_A:      return in_const1(s->env[3]);
    case CC_PRIM_LOD:   return in_const1(s->prim_lod);
    case CC_NOISE:      return in_const1(0.5f);
    default:            return in_zero();
    }
}

static In alpha_input(int sel, const GState *s)
{
    switch (sel) {
    case CC_COMBINED:   return in_src(GPU_PREVIOUS, GPU_TEVOP_A_SRC_ALPHA);
    case CC_TEXEL0: case CC_TEXEL1: return in_src(GPU_TEXTURE0, GPU_TEVOP_A_SRC_ALPHA);
    case CC_PRIM:       return in_const1(s->prim[3]);
    case CC_SHADE:      return in_src(GPU_PRIMARY_COLOR, GPU_TEVOP_A_SRC_ALPHA);
    case CC_ENV:        return in_const1(s->env[3]);
    case CC_ONE:        return in_one();
    case CC_PRIM_LOD:   return in_const1(s->prim_lod);
    default:            return in_zero();
    }
}

static int is_const(const In *i) { return i->kind == K_CONST || i->kind == K_ONE; }

static void emit(Chain *c, int func, In a, In b, In d)
{
    Op *o;
    if (c->n >= 6) return;
    o = &c->op[c->n++];
    o->func = func;
    o->in[0] = a; o->in[1] = b; o->in[2] = d;
}

static void materialize(Chain *c, In r)
{
    if (r.kind == K_SRC && r.src == GPU_PREVIOUS && (r.op == GPU_TEVOP_RGB_SRC_COLOR || r.op == GPU_TEVOP_A_SRC_ALPHA) &&
        c->n > 0)
        return;                                            /* COMBINED passes straight through */
    if (r.kind == K_ZERO) r = in_const1(0.0f);
    emit(c, GPU_REPLACE, r, in_zero(), in_zero());
}

/* (A - B) * C + D for one channel of one cycle */
static void compile_cycle(Chain *c, In A, In B, In C, In D)
{
    In P;
    if (B.kind != K_ZERO) {
        if (memcmp(&B, &D, sizeof(In)) == 0) { emit(c, GPU_INTERPOLATE, A, B, C); return; }   /* lerp(B, A, C) */
        /* general case (unused by Doom 64): A-B clamps at 0 on PICA */
        emit(c, GPU_SUBTRACT, A, B, in_zero());
        A = in_src(GPU_PREVIOUS, (A.op == GPU_TEVOP_A_SRC_ALPHA) ? GPU_TEVOP_A_SRC_ALPHA : GPU_TEVOP_RGB_SRC_COLOR);
    }
    /* product A*C, folded */
    if (A.kind == K_ZERO || C.kind == K_ZERO) P = in_zero();
    else if (A.kind == K_ONE) P = C;
    else if (C.kind == K_ONE) P = A;
    else if (is_const(&A) && is_const(&C)) {
        float k[3] = { A.k[0] * C.k[0], A.k[1] * C.k[1], A.k[2] * C.k[2] };
        P = in_const3(k);
    } else { P = A; P.kind = K_PROD; }

    if (D.kind == K_ZERO) {
        if (P.kind == K_PROD) emit(c, GPU_MODULATE, A, C, in_zero());
        else materialize(c, P);
        return;
    }
    if (P.kind == K_ZERO) { materialize(c, D); return; }
    if (P.kind != K_PROD) {
        if (is_const(&P) && is_const(&D)) {
            float k[3];
            int i;
            for (i = 0; i < 3; i++) { k[i] = P.k[i] + D.k[i]; if (k[i] > 1.0f) k[i] = 1.0f; }
            materialize(c, in_const3(k));
        } else {
            emit(c, GPU_ADD, P, D, in_zero());
        }
        return;
    }
    /* A*C + D: one stage unless two different constants meet */
    {
        int nconst = is_const(&A) + is_const(&C) + is_const(&D);
        if (nconst <= 1) { emit(c, GPU_MULTIPLY_ADD, A, C, D); return; }
        emit(c, GPU_MODULATE, A, C, in_zero());
        emit(c, GPU_ADD, in_src(GPU_PREVIOUS, (D.op == GPU_TEVOP_A_SRC_ALPHA || D.kind != K_SRC) ? D.op : GPU_TEVOP_RGB_SRC_COLOR),
             D, in_zero());
    }
}

static void pad_to(Chain *c, int n, int alpha)
{
    while (c->n < n)
        emit(c, GPU_REPLACE, in_src(GPU_PREVIOUS, alpha ? GPU_TEVOP_A_SRC_ALPHA : GPU_TEVOP_RGB_SRC_COLOR), in_zero(), in_zero());
}

static void fix_prev_ops(Chain *c, int alpha)
{
    /* the ADD after a split MODULATE reads the previous stage with this channel's operand */
    int i, j;
    for (i = 0; i < c->n; i++)
        for (j = 0; j < 3; j++)
            if (c->op[i].in[j].kind == K_SRC && c->op[i].in[j].src == GPU_PREVIOUS && alpha)
                if (c->op[i].in[j].op != GPU_TEVOP_A_SRC_ALPHA) c->op[i].in[j].op = GPU_TEVOP_A_SRC_ALPHA;
}

static u32 pack_const(const float *rgb, float a)
{
    int r = (int)(rgb[0] * 255.0f + 0.5f), g = (int)(rgb[1] * 255.0f + 0.5f), b = (int)(rgb[2] * 255.0f + 0.5f);
    int al = (int)(a * 255.0f + 0.5f);
    if (r > 255) r = 255; if (g > 255) g = 255; if (b > 255) b = 255; if (al > 255) al = 255;
    if (r < 0) r = 0; if (g < 0) g = 0; if (b < 0) b = 0; if (al < 0) al = 0;
    return (u32)r | ((u32)g << 8) | ((u32)b << 16) | ((u32)al << 24);   /* C3D_TexEnvColor: 0xAABBGGRR */
}

static void setup_combiner(const GState *s)
{
    Chain rc, ac;
    int cyc, i, n, base;
    memset(&rc, 0, sizeof(rc));
    memset(&ac, 0, sizeof(ac));
    base = (s->ncycles == 2) ? 0 : 0;
    for (cyc = base; cyc < s->ncycles; cyc++) {
        const GCycle *g = &s->cyc[cyc];
        compile_cycle(&rc, rgb_input(g->c[0], s), rgb_input(g->c[1], s), rgb_input(g->c[2], s), rgb_input(g->c[3], s));
        compile_cycle(&ac, alpha_input(g->a[0], s), alpha_input(g->a[1], s), alpha_input(g->a[2], s), alpha_input(g->a[3], s));
        n = rc.n > ac.n ? rc.n : ac.n;
        if (n == 0) n = 1;
        pad_to(&rc, n, 0);
        pad_to(&ac, n, 1);
    }
    fix_prev_ops(&ac, 1);
    if (s->fog) {
        float fc[3] = { s->fogc[0], s->fogc[1], s->fogc[2] };
        /* rgb = fog * f + prev * (1 - f), f = vertex alpha */
        emit(&rc, GPU_INTERPOLATE, in_const3(fc), in_src(GPU_PREVIOUS, GPU_TEVOP_RGB_SRC_COLOR),
             in_src(GPU_PRIMARY_COLOR, GPU_TEVOP_RGB_SRC_ALPHA));
        pad_to(&ac, rc.n, 1);
    }
    n = rc.n > ac.n ? rc.n : ac.n;
    if (n > 6) n = 6;

    for (i = 0; i < 6; i++) {
        C3D_TexEnv *env = C3D_GetTexEnv(i);
        C3D_TexEnvInit(env);
        if (i < n) {
            const Op *r = &rc.op[i], *a = &ac.op[i];
            float kr[3] = { 0, 0, 0 }, ka = 0;
            int j;
            int rs[3], ro[3], as[3], ao[3];
            for (j = 0; j < 3; j++) {
                const In *x = &r->in[j], *y = &a->in[j];
                if (x->kind == K_SRC) { rs[j] = x->src; ro[j] = x->op; }
                else { rs[j] = GPU_CONSTANT; ro[j] = GPU_TEVOP_RGB_SRC_COLOR; if (x->kind != K_ZERO) { kr[0] = x->k[0]; kr[1] = x->k[1]; kr[2] = x->k[2]; } }
                if (y->kind == K_SRC) { as[j] = y->src; ao[j] = y->op; }
                else { as[j] = GPU_CONSTANT; ao[j] = GPU_TEVOP_A_SRC_ALPHA; if (y->kind != K_ZERO) ka = y->k[0]; }
            }
            /* a zero operand next to a non-zero constant: use 1 - (constant) only if that is zero... keep it simple:
               zero inputs are only ever the unused third operand, which the chosen functions ignore */
            C3D_TexEnvSrc(env, C3D_RGB, rs[0], rs[1], rs[2]);
            C3D_TexEnvOpRgb(env, ro[0], ro[1], ro[2]);
            C3D_TexEnvSrc(env, C3D_Alpha, as[0], as[1], as[2]);
            C3D_TexEnvOpAlpha(env, ao[0], ao[1], ao[2]);
            C3D_TexEnvFunc(env, C3D_RGB, r->func);
            C3D_TexEnvFunc(env, C3D_Alpha, a->func);
            C3D_TexEnvColor(env, pack_const(kr, ka));
        } else {
            C3D_TexEnvSrc(env, C3D_Both, GPU_PREVIOUS, 0, 0);
            C3D_TexEnvFunc(env, C3D_Both, GPU_REPLACE);
        }
    }
}

/* ------------------------------------------------------------------ draw */

/* N64 frame pixel -> render target pixel (see set_xform) */
static void n64_to_target(float x, float y, float *tx, float *ty)
{
    *tx = 240.0f - y;
    *ty = on_bottom ? 320.0f - x : 200.0f - (x - 160.0f) * stretch;
}

static void apply_scissor(const float *sc)
{
    float x0, y0, x1, y1;
    int l, t, r, b;
    /* always clip to the N64 frame: a full-screen scissor used to switch clipping off, and the 3D view (which the
       game only builds for its own 90-degree frame) spilled into the 4:3 bars as half-culled walls */
    n64_to_target(sc[0] < 0 ? 0 : sc[0], sc[1] < 0 ? 0 : sc[1], &x0, &y0);
    n64_to_target(sc[2] > 320 ? 320 : sc[2], sc[3] > 240 ? 240 : sc[3], &x1, &y1);
    l = (int)(x1 < x0 ? x1 : x0); r = (int)(x1 < x0 ? x0 : x1);
    t = (int)(y1 < y0 ? y1 : y0); b = (int)(y1 < y0 ? y0 : y1);
    if (l < 0) l = 0; if (t < 0) t = 0; if (r > 240) r = 240; if (b > (on_bottom ? 320 : 400)) b = on_bottom ? 320 : 400;
    C3D_SetScissor(GPU_SCISSOR_NORMAL, l, t, r, b);
}

static int wrapmode(int w) { return w == 0 ? GPU_REPEAT : w == 1 ? GPU_MIRRORED_REPEAT : GPU_CLAMP_TO_EDGE; }

void gfxb_draw_tris(const GState *st, const GVtx *v, int n)
{
    u64 t0 = svcGetSystemTick();
    if (n <= 0 || !in_frame) return;
    if (vb_used + n > (int)VB_VERTS) {
        if (!vb_overflow) plat_log("gfx: vertex buffer full (%d)", vb_used);
        vb_overflow = 1;
        return;
    }
    put_verts(&vb[vb_side][vb_used], v, n);
    if (st_on && !on_bottom) {
        if (st_nrec < ST_MAXREC) { st_rec[st_nrec].st = *st; st_rec[st_nrec].first = vb_used; st_rec[st_nrec].n = n; st_nrec++; }
        else st_recfull = 1;
    }
    draw_range(st, vb_used, n, -1);
    vb_used += n;
    st_draw_ticks += svcGetSystemTick() - t0;
    st_draws_n++;
}

static void draw_range(const GState *st, int first, int n, int eye)
{
    CTex *t;
    {
        /* widescreen: draws the interpreter marked wide (the 3D view, the sky, full-width fills, wipe frames) map the
           N64 frame onto the whole 400 pixels; the rest stays 4:3 in the middle */
        float want = (!on_bottom && st->pad[0] && ctr_wideview) ? 1.25f : 1.0f;
        if (want != stretch) {
            stretch = want;
            set_xform();
            cur_valid = 0;               /* the scissor is mapped with it */
        }
    }
    set_stereo(st->pad[1], eye);
    t = (st->use_tex && st->tex) ? (CTex *)st->tex : &white;
    if (!cur_valid || t != cur_tex || st->tex_filter != cur.tex_filter) {
        C3D_TexSetFilter(&t->tex, st->tex_filter ? GPU_LINEAR : GPU_NEAREST, st->tex_filter ? GPU_LINEAR : GPU_NEAREST);
        C3D_TexBind(0, &t->tex);
        C3D_FVUnifSet(GPU_VERTEX_SHADER, u_texscale, t->su, t->sv, 0.0f, 0.0f);
        cur_tex = t;
    }
    if (!cur_valid || memcmp(&cur.cyc, &st->cyc, sizeof(st->cyc)) || cur.ncycles != st->ncycles ||
        cur.fog != st->fog || memcmp(cur.prim, st->prim, sizeof(float) * 4) || memcmp(cur.env, st->env, sizeof(float) * 4) ||
        memcmp(cur.fogc, st->fogc, sizeof(float) * 4) || cur.prim_lod != st->prim_lod)
        setup_combiner(st);
    if (!cur_valid || cur.blend != st->blend) {
        if (st->blend) C3D_AlphaBlend(GPU_BLEND_ADD, GPU_BLEND_ADD, GPU_SRC_ALPHA, GPU_ONE_MINUS_SRC_ALPHA, GPU_SRC_ALPHA, GPU_ONE_MINUS_SRC_ALPHA);
        else C3D_AlphaBlend(GPU_BLEND_ADD, GPU_BLEND_ADD, GPU_ONE, GPU_ZERO, GPU_ONE, GPU_ZERO);
    }
    if (!cur_valid || cur.alpha_ref != st->alpha_ref) {
        int ref = (int)(st->alpha_ref * 255.0f + 0.5f);
        C3D_AlphaTest(st->alpha_ref > 0.0f, GPU_GEQUAL, ref);
    }
    if (!cur_valid || memcmp(cur.scissor, st->scissor, sizeof(st->scissor)))
        apply_scissor(st->scissor);
    cur = *st;
    cur_valid = 1;

    C3D_DrawArrays(GPU_TRIANGLES, first, n);
}

static u8 c255(float f) { int v = (int)(f * 255.0f + 0.5f); return (u8)(v < 0 ? 0 : v > 255 ? 255 : v); }

static void put_verts(CVtx *o, const GVtx *v, int n)
{
    int i;
    for (i = 0; i < n; i++, o++, v++) {
        o->x = v->x; o->y = v->y; o->z = v->z; o->w = v->w;
        o->u = v->u; o->v = v->v;
        o->r = c255(v->r); o->g = c255(v->g); o->b = c255(v->b); o->a = c255(v->a);
    }
}

/* self test: one triangle with the simplest possible TexEnv (primary colour), bypassing the combiner compiler */
void ctr_gfx_selftest_raw(const GVtx *v, int n)
{
    C3D_TexEnv *env;
    int i;
    put_verts(&vb[vb_side][vb_used], v, n);
    env = C3D_GetTexEnv(0);
    C3D_TexEnvInit(env);
    C3D_TexEnvSrc(env, C3D_Both, GPU_CONSTANT, GPU_PRIMARY_COLOR, GPU_PRIMARY_COLOR);
    C3D_TexEnvFunc(env, C3D_Both, GPU_REPLACE);
    C3D_TexEnvColor(env, 0xff00ff00);
    for (i = 1; i < 6; i++) { env = C3D_GetTexEnv(i); C3D_TexEnvInit(env); }
    C3D_AlphaBlend(GPU_BLEND_ADD, GPU_BLEND_ADD, GPU_ONE, GPU_ZERO, GPU_ONE, GPU_ZERO);
    C3D_DepthTest(true, GPU_ALWAYS, GPU_WRITE_ALL);
    C3D_AlphaTest(false, GPU_ALWAYS, 0);
    C3D_StencilTest(false, GPU_ALWAYS, 0, 0, 0);
    C3D_SetScissor(GPU_SCISSOR_DISABLE, 0, 0, 0, 0);
    C3D_CullFace(GPU_CULL_NONE);
    /* immediate mode: bypasses the vertex buffer path */
    C3D_ImmDrawBegin(GPU_TRIANGLES);
    for (i = 0; i < n; i++) {
        C3D_ImmSendAttrib(v[i].x, v[i].y, v[i].z, v[i].w);
        C3D_ImmSendAttrib(v[i].u, v[i].v, 0, 0);
        C3D_ImmSendAttrib(0, 255, 0, 255);
    }
    C3D_ImmDrawEnd();
    cur_valid = 0;
}

/* ------------------------------------------------------------------ textures */

static int pow2(int v) { int p = 8; while (p < v) p <<= 1; return p; }

static u32 morton(int x, int y)
{
    return (x & 1) | ((y & 1) << 1) | ((x & 2) << 1) | ((y & 2) << 2) | ((x & 4) << 2) | ((y & 4) << 3);
}

/* texture objects are recycled by size and format: palette-animated and procedural textures (fire sky, lights,
   wipes) are re-made every frame, and linear-heap churn is slow */
#define POOL_MAX 96
static CTex *pool[POOL_MAX];
static int npool, pool_bytes;
extern int gfxb_tex_hint;      /* gbi_tex.c: 1 = texels are exact RGBA5551 */

/* Out of texture memory: delete (not pool) every deferred texture freed before this frame, and the spare pool. The
   wipes upload ~160 new textures a frame (their source changes every frame) and used to exhaust linear memory: the
   draws fell back to the white texture and the emergency cache flush made the following frames flicker. */
static int reclaim(void)
{
    int i = 0, n = 0;
    while (i < ndefer) {
        if (defer[i].frame != frame_no) {
            CTex *t = defer[i].t;
            C3D_TexDelete(&t->tex);
            free(t);
            defer[i] = defer[--ndefer];
            n++;
        } else i++;
    }
    for (i = 0; i < npool; i++) { C3D_TexDelete(&pool[i]->tex); free(pool[i]); n++; }
    npool = 0;
    pool_bytes = 0;
    return n;
}

static CTex *pool_take(int W, int H, GPU_TEXCOLOR fmt)
{
    int i;
    for (i = 0; i < npool; i++) {
        CTex *t = pool[i];
        if (t->tex.width == W && t->tex.height == H && t->tex.fmt == fmt) {
            pool[i] = pool[--npool];
            pool_bytes -= t->bytes;
            return t;
        }
    }
    return NULL;
}

static void pool_put(CTex *t)
{
    if (npool < POOL_MAX && pool_bytes + t->bytes <= 2 * 1024 * 1024) {
        pool[npool++] = t;
        pool_bytes += t->bytes;
        return;
    }
    C3D_TexDelete(&t->tex);
    free(t);
}

static u8 mort_x[64], mort_y[64];
static int colmap[1024], rowmap[1024];

void *gfxb_tex_create(int w, int h, const u32 *rgba, int wrap_s, int wrap_t)
{
    CTex *t;
    u64 t0 = svcGetSystemTick();
    int W = pow2(w), H = pow2(h), x, y, tx, ty, k, half;
    GPU_TEXCOLOR fmt;
    if (W > 1024) W = 1024;
    if (H > 1024) H = 1024;
    if (w > W) w = W;
    if (h > H) h = H;
    half = gfxb_tex_hint == 1;
    fmt = half ? GPU_RGBA5551 : GPU_RGBA8;
    if (!mort_x[63]) for (k = 0; k < 64; k++) {
        for (x = 0; x < 8; x++) for (y = 0; y < 8; y++) if ((int)morton(x, y) == k) { mort_x[k] = (u8)x; mort_y[k] = (u8)y; }
    }
    t = pool_take(W, H, fmt);
    if (!t) {
        t = (CTex *)calloc(1, sizeof(CTex));
        if (!t) { pool_full = 1; return NULL; }
        if (!C3D_TexInit(&t->tex, W, H, fmt)) {
            int freed = reclaim();
            if (!freed || !C3D_TexInit(&t->tex, W, H, fmt)) {
                static int logged;
                if (logged++ < 5) plat_log("gfx: texture memory full (%d reclaimed, linear free %d KB)", freed, (int)(linearSpaceFree() / 1024));
                free(t);
                pool_full = 1;
                return NULL;
            }
        }
        t->bytes = W * H * (half ? 2 : 4);
    }
    /* PICA samples t = 0 from the LAST row in memory (textures are stored bottom-up): memory row y holds image row
       H-1-y, so t = v * h/H reaches image rows 0..h-1 exactly. Rows/columns past the image clamp or wrap. */
    for (x = 0; x < W; x++) colmap[x] = (x < w) ? x : (wrap_s == 2 ? w - 1 : x % w);
    for (y = 0; y < H; y++) {
        int iy = H - 1 - y;
        rowmap[y] = ((iy < h) ? iy : (wrap_t == 2 ? h - 1 : iy % h)) * w;
    }
    if (half) {
        u16 *dst = (u16 *)t->tex.data;
        for (ty = 0; ty < H; ty += 8)
            for (tx = 0; tx < W; tx += 8, dst += 64)
                for (k = 0; k < 64; k++) {
                    u32 p = rgba[rowmap[ty + mort_y[k]] + colmap[tx + mort_x[k]]];   /* bytes R,G,B,A */
                    dst[k] = (u16)(((p & 0xf8) << 8) | ((p >> 5) & 0x7c0) | ((p >> 18) & 0x3e) | ((p >> 31) & 1));
                }
    } else {
        u32 *dst = (u32 *)t->tex.data;
        for (ty = 0; ty < H; ty += 8)
            for (tx = 0; tx < W; tx += 8, dst += 64)
                for (k = 0; k < 64; k++)
                    dst[k] = __builtin_bswap32(rgba[rowmap[ty + mort_y[k]] + colmap[tx + mort_x[k]]]);
    }
    C3D_TexFlush(&t->tex);
    C3D_TexSetWrap(&t->tex, wrapmode(wrap_s), wrapmode(wrap_t));
    t->su = (float)w / (float)W;
    t->sv = (float)h / (float)H;
    tex_bytes += t->bytes;
    st_up_ticks += svcGetSystemTick() - t0;
    st_uploads_n++;
    return t;
}

void gfxb_tex_destroy(void *p)
{
    CTex *t = (CTex *)p;
    if (!t) return;
    tex_bytes -= t->bytes;
    if (t == cur_tex) { cur_tex = NULL; cur_valid = 0; }
    if (ndefer < MAX_DEFER) { defer[ndefer].t = t; defer[ndefer].frame = frame_no; ndefer++; }
    else {
        static int warned;
        if (!warned++) plat_log("gfx: deferred texture list full (%d)", MAX_DEFER);
        C3D_FrameSync();
        pool_put(t);
    }
}

int  gfxb_tex_pool_full(void) { int f = pool_full; return f; }
void gfxb_tex_pool_reset(void) { pool_full = 0; }
int  ctr_gfx_tex_bytes(void) { return tex_bytes; }

/* ------------------------------------------------------------------ grab (wipes, screenshots) */

/* The bottom screen as displayed (320x240 RGB) */
void ctr_gfx_grab_bottom(u8 *rgb)
{
    int x, y;
    ensure_frame();
    if (!last_fb_bot) return;
    GSPGPU_FlushDataCache(last_fb_bot, 320 * 240 * 3);
    GSPGPU_InvalidateDataCache(last_fb_bot, 320 * 240 * 3);
    for (y = 0; y < 240; y++)
        for (x = 0; x < 320; x++) {
            const u8 *p = last_fb_bot + (x * 240 + (239 - y)) * 3;
            rgb[(y * 320 + x) * 3 + 0] = p[2];
            rgb[(y * 320 + x) * 3 + 1] = p[1];
            rgb[(y * 320 + x) * 3 + 2] = p[0];
        }
}

/* The top screen as displayed (400x240 RGB, row-major, top-left first): ground truth for screenshots */
void ctr_gfx_grab_screen(u8 *rgb)
{
    int x, y;
    ensure_frame();              /* the previous frame's display transfer is complete */
    if (!last_fb) return;
    /* GPU-written memory: flush then invalidate. On hardware the flush is a no-op here and the invalidate drops stale
       cache lines; Citra's hardware renderer needs the flush to write its surfaces back to emulated memory. */
    GSPGPU_FlushDataCache(last_fb, 400 * 240 * 3);
    GSPGPU_InvalidateDataCache(last_fb, 400 * 240 * 3);
    /* the panel is stored rotated: column-major, 240 pixels per column, bottom pixel first, BGR */
    for (y = 0; y < 240; y++)
        for (x = 0; x < 400; x++) {
            const u8 *p = last_fb + (x * 240 + (239 - y)) * 3;
            rgb[(y * 400 + x) * 3 + 0] = p[2];
            rgb[(y * 400 + x) * 3 + 1] = p[1];
            rgb[(y * 400 + x) * 3 + 2] = p[0];
        }
}

/* The right eye as displayed, as ctr_gfx_grab_screen (screenshots of 3D frames) */
int ctr_gfx_grab_right(u8 *rgb)
{
    int x, y;
    ensure_frame();
    if (!last_fb_right) return 0;
    GSPGPU_FlushDataCache(last_fb_right, 400 * 240 * 3);
    GSPGPU_InvalidateDataCache(last_fb_right, 400 * 240 * 3);
    for (y = 0; y < 240; y++)
        for (x = 0; x < 400; x++) {
            const u8 *p = last_fb_right + (x * 240 + (239 - y)) * 3;
            rgb[(y * 400 + x) * 3 + 0] = p[2];
            rgb[(y * 400 + x) * 3 + 1] = p[1];
            rgb[(y * 400 + x) * 3 + 2] = p[0];
        }
    return 1;
}

/* The last presented frame, 320x240 RGBA (wipes). Read from the displayed framebuffer (linear memory, after the
   previous frame's display transfer has finished) through a precomputed pixel map: reading the tiled render target in
   VRAM pixel by pixel with float mapping was slow on hardware and came out white. */
void gfxb_grab_320x240(u8 *out)
{
    static u32 *map;
    static float map_stretch = -1.0f;
    float keep = stretch;
    const u8 *fb;
    int i;
    u64 t0 = svcGetSystemTick();
    ensure_frame();              /* waits for the GPU (and the last display transfer) to finish */
    if (!map) map = (u32 *)malloc(320 * 240 * sizeof(u32));
    if (!map || !last_fb) { memset(out, 0, 320 * 240 * 4); return; }
    stretch = ctr_wideview ? 1.25f : 1.0f;   /* the frame as the wipe draws it back: full width in widescreen */
    if (map_stretch != stretch) {
        int x, y;
        for (y = 0; y < 240; y++)
            for (x = 0; x < 320; x++) {
                float fx, fy;
                int tx, ty;
                n64_to_target(x + 0.5f, y + 0.5f, &fx, &fy);
                tx = (int)fx; ty = (int)fy;
                if (tx < 0) tx = 0; if (tx > 239) tx = 239; if (ty < 0) ty = 0; if (ty > 399) ty = 399;
                map[y * 320 + x] = (u32)(((399 - ty) * 240 + tx) * 3);   /* screen framebuffer: 240 px per column, BGR */
            }
        map_stretch = stretch;
    }
    stretch = keep;
    fb = last_fb;
    GSPGPU_InvalidateDataCache((void *)fb, 400 * 240 * 3);
    for (i = 0; i < 320 * 240; i++) {
        const u8 *p = fb + map[i];
        out[i * 4 + 0] = p[2];
        out[i * 4 + 1] = p[1];
        out[i * 4 + 2] = p[0];
        out[i * 4 + 3] = 255;
    }
    st_grab_ticks += svcGetSystemTick() - t0;
}

/* a frame begun but not presented (soft restart from inside the game loop): finish it */
void ctr_gfx_end_open_frame(void)
{
    if (frame_begun) { C3D_FrameEnd(0); frame_begun = 0; in_frame = 0; }
}

/* ------------------------------------------------------------------ native wipes */

static CTex fbct;                      /* the last presented frame, 320x240 in a 512x256 texture (allocated once) */
static int fbct_ok;

int gfxb_fbtex_supported(void) { return 1; }

void gfxb_fbtex_capture(void)
{
    static u8 rgba[320 * 240 * 4];
    const u32 *src = (const u32 *)rgba;
    u32 *dst;
    int tx, ty, k;
    if (!fbct_ok) {
        if (!C3D_TexInit(&fbct.tex, 512, 256, GPU_RGBA8)) { plat_log("gfx: no memory for the wipe frame texture"); return; }
        C3D_TexSetFilter(&fbct.tex, GPU_LINEAR, GPU_LINEAR);
        C3D_TexSetWrap(&fbct.tex, GPU_CLAMP_TO_EDGE, GPU_CLAMP_TO_EDGE);
        fbct.su = 320.0f / 512.0f;
        fbct.sv = 240.0f / 256.0f;
        fbct_ok = 1;
        if (!mort_x[63]) for (k = 0; k < 64; k++) {
            int x, y;
            for (x = 0; x < 8; x++) for (y = 0; y < 8; y++) if ((int)morton(x, y) == k) { mort_x[k] = (u8)x; mort_y[k] = (u8)y; }
        }
    }
    gfxb_grab_320x240(rgba);                     /* bytes R,G,B,A */
    /* swizzle as gfxb_tex_create does: memory row y holds image row H-1-y (H = 256), clamped past the image */
    dst = (u32 *)fbct.tex.data;
    for (ty = 0; ty < 256; ty += 8)
        for (tx = 0; tx < 512; tx += 8, dst += 64)
            for (k = 0; k < 64; k++) {
                int x = tx + mort_x[k], iy = 255 - (ty + mort_y[k]);
                if (x > 319) x = 319;
                if (iy > 239) iy = 239;
                dst[k] = __builtin_bswap32(src[iy * 320 + x]);
            }
    C3D_TexFlush(&fbct.tex);
}

void gfxb_fbtex_draw(float y0, float y1, float v0, float v1, const float *k, float a, int mode)
{
    GState st;
    GVtx v[6];
    float yc0 = 1.0f - y0 / 120.0f, yc1 = 1.0f - y1 / 120.0f, t0 = v0 / 240.0f, t1 = v1 / 240.0f;
    float q[6][4] = { {-1, yc0, 0, t0}, {1, yc0, 1, t0}, {1, yc1, 1, t1}, {-1, yc0, 0, t0}, {1, yc1, 1, t1}, {-1, yc1, 0, t1} };
    int i;
    if (!fbct_ok) return;
    memset(&st, 0, sizeof(st));
    st.ncycles = 1;
    st.use_tex = 1;
    st.tex = &fbct;
    st.tex_filter = 1;
    st.pad[0] = 1;                              /* full width in widescreen, as the frame was grabbed */
    st.scissor[2] = 320; st.scissor[3] = 240;
    st.prim[0] = k[0]; st.prim[1] = k[1]; st.prim[2] = k[2]; st.prim[3] = a;
    if (mode == 0) {
        /* G_CC_D64COMB06: TEXEL0 * PRIM, opaque */
        st.cyc[0].c[0] = CC_TEXEL0; st.cyc[0].c[1] = CC_ZERO; st.cyc[0].c[2] = CC_PRIM; st.cyc[0].c[3] = CC_ZERO;
        st.cyc[0].a[0] = CC_ZERO; st.cyc[0].a[1] = CC_ZERO; st.cyc[0].a[2] = CC_ZERO; st.cyc[0].a[3] = CC_ONE;
    } else {
        /* G_CC_D64COMB19: (1 - 0) * TEXEL0 + PRIM, alpha PRIM, G_RM_XLU_SURF */
        st.cyc[0].c[0] = CC_ONE; st.cyc[0].c[1] = CC_ZERO; st.cyc[0].c[2] = CC_TEXEL0; st.cyc[0].c[3] = CC_PRIM;
        st.cyc[0].a[0] = CC_ZERO; st.cyc[0].a[1] = CC_ZERO; st.cyc[0].a[2] = CC_ZERO; st.cyc[0].a[3] = CC_PRIM;
        st.blend = 1;
    }
    for (i = 0; i < 6; i++) {
        memset(&v[i], 0, sizeof(GVtx));
        v[i].x = q[i][0]; v[i].y = q[i][1]; v[i].z = 0.0f; v[i].w = 1.0f;
        v[i].u = q[i][2]; v[i].v = q[i][3];
        v[i].r = v[i].g = v[i].b = v[i].a = 1.0f;
    }
    gfxb_draw_tris(&st, v, 6);
}
