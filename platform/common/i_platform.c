/*
 * i_platform.c - replaces the N64-only doom64/i_main.c on the Xbox and host builds.
 *
 * Same public functions and globals as i_main.c (DOOM64-RE, GPL), minus the libultra thread/VI/RSP plumbing:
 * one game thread draws a display list, the GBI interpreter turns it into GPU work at I_DrawFrame, and frame
 * pacing comes from the single platform clock (plat_time_us) instead of VI retrace messages.
 * The wipe effects are the original code; N64 framebuffer persistence is emulated by grabbing each presented
 * frame into cfb[] while a wipe runs and redrawing it at the start of the next frame.
 */
#include <string.h>
#include <setjmp.h>
#include "doomdef.h"
#include "st_main.h"
#include "plat.h"
#include "x_platform.h"
#include "gfx_backend.h"
#include "../net/net_game.h"

u32 cfb[2][SCREEN_WD * SCREEN_HT];

/* [3DS] where the game thread is and how far it got, for the 3DS watchdog (a frozen picture with the sound playing) */
const char *volatile x_where = "start";
volatile int x_tics_read, x_dmas, x_decodes;

Vp vid_viewport = {
    { { SCREEN_WD * 2, SCREEN_HT * 2, G_MAXZ, 0 },
      { SCREEN_WD * 2, SCREEN_HT * 2, 0, 0 } }
};

OSMesgQueue romcopy_msgque;
OSContStatus gamepad_status[MAXCONTROLLERS];
static OSContPad pads[MAXCONTROLLERS];
OSContPad *gamepad_data = pads;

static OSTask vid_rsptask[2];
OSTask *vid_task = &vid_rsptask[0];
u32 vid_side;

u32 GfxIndex;
u32 VtxIndex;
u8 gamepad_bit_pattern;

OSPfsState FileState[16];
s32 File_Num;
s32 Pak_Size;
u8 *Pak_Data;
s32 Pak_Memory;

char Pak_Table[256] = {
    '\0',
    ' ', ' ', ' ', ' ', ' ',
    ' ', ' ', ' ', ' ', ' ', ' ', ' ', ' ', ' ', ' ',
    '0', '1', '2', '3', '4', '5', '6', '7', '8', '9',
    'a', 'b', 'c', 'd', 'e', 'f', 'g', 'h', 'i', 'j',
    'k', 'l', 'm', 'n', 'o', 'p', 'q', 'r', 's', 't',
    'u', 'v', 'w', 'x', 'y', 'z', '!', '"', '#', '\'',
    '*', '+', ',', '-', '.', '/', ':', '=', '?', '@',
    /* the rest are spaces */
};

char Game_Name[16] = {
    0x1D, 0x28, 0x28, 0x26, 0x0F, 0x16, 0x14, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00
};

boolean disabledrawing = false;
s32 vsync = 0;
s32 drawsync2 = 0;
s32 drawsync1 = 0;
u32 NextFrameIdx = 0;
s32 ControllerPakStatus = 1;
s32 gamepad_system_busy = 0;
s32 FilesUsed = -1;
u32 SystemTickerStatus = 0;

Gfx Gfx_base[2][MAX_GFX];
Mtx Mtx_base[2][MAX_MTX];
Vtx Vtx_base[2][MAX_VTX];

Gfx *GFX1, *GFX2;
Vtx *VTX1, *VTX2;
Mtx *MTX1, *MTX2;

Gfx *GfxBlocks[8] = { 0, 0, 0, 0, 0, 0, 0, 0 };
Vtx *VtxBlocks[8] = { 0, 0, 0, 0, 0, 0, 0, 0 };

extern int globallump;
extern int globalcm;

/* frame pacing: minimum 60 Hz vblanks per presented frame (2 = 30 fps, the simulation rate) */
int x_min_vbls = 2;
/* frame mode: 0 = 30 fps lock, 1 = 60 fps, 2 = auto (60 while the last frames cost under ~15 ms, else 30; plan 4.2).
   60 fps draws a frame between simulation tics with the shared R_INTERP interpolation. */
int x_frame_mode = 2;
int x_perf_every = 300;       /* [3DS] frames per perf log line */
static double cost_avg;          /* exponential average of game + GBI time per frame, ms */
static void (*x_frame_extra)(void);   /* [3DS] drawn after the frame's display list (native wipes) */
static int nw_yscroll, nw_outcnt;
int x_wipe_frames;
int x_in_melt;                    /* [3DS] I_WIPE_MeltScreen is running (diagnostics) */                /* [3DS] frames into the current wipe (0 outside one), for the diagnostics */                  /* [3DS] draws left to log in the first frames of a wipe (white wipes on hardware) */
static int in_wipe;              /* wipes are timed in frames: always 30 */
#ifdef R_INTERP
extern int r_interp;
#endif
int x_fixed_step;              /* tests: every frame is exactly 2 vblanks, no waiting (deterministic) */
static u64 clock_base;
static int wipe_grab;          /* grab each presented frame into cfb[] (wipes) */
static int frame_count;

/* per-frame timing (ms): game+display-list build, GBI interpret+submit, GPU/present wait. Logged every 300 frames. */
static u64 t_frame_start;
static double acc_game, acc_gbi, acc_present, max_game, max_gbi, max_total;
static int acc_n;
/* [3DS] smoothed per-frame costs (ms) for an on-screen overlay: game+DL build, GBI, present wait, frame time */
float x_ema_game, x_ema_gbi, x_ema_present, x_ema_frame;

static void perf_report(void)
{
    /* integer tenths of a millisecond: nxdk's printf has no %f */
#define T10(x) (int)((x) * 10.0 + 0.5) / 10, (int)((x) * 10.0 + 0.5) % 10
    if (acc_n == 0) return;
#if defined(PLATFORM_3DS) && !defined(DEVTOOLS)
    if (0)   /* 3DS release builds: no periodic statistics in the log */
#endif
    plat_log("perf %d frames: game %d.%d ms (max %d.%d), gbi %d.%d (max %d.%d), present %d.%d, worst frame %d.%d",
             acc_n, T10(acc_game / acc_n), T10(max_game), T10(acc_gbi / acc_n), T10(max_gbi), T10(acc_present / acc_n),
             T10(max_total));
#undef T10
    acc_game = acc_gbi = acc_present = max_game = max_gbi = max_total = 0;
    acc_n = 0;
}

static s32 now_vbl(void) { return (s32)((plat_time_us() - clock_base) * 60 / 1000000); }

/* ------------------------------------------------------------------ init / error */

void I_Init(void)
{
    int i;
    clock_base = plat_time_us();
    vid_side = 1;
    for (i = 0; i < MAXCONTROLLERS; i++) pads[i].errno_ = 0;
    plat_read_pads(pads, &gamepad_bit_pattern);
    if (net_game_active()) gamepad_bit_pattern = (u8)net_present_mask();   /* [3DS] */
    x_pak_init();
    S_Init();   /* WESS always runs; plat_audio_enabled() only decides whether a device plays it */
    plat_log("I_Init done (pads 0x%x)", gamepad_bit_pattern);
}

void I_Error(char *error, ...)
{
    char buffer[256];
    va_list args;
    va_start(args, error);
#ifdef __arm__
    D_vsprintf(buffer, error, (int *)args.__ap);   /* [3DS] ARM EABI va_list is a struct */
#else
    D_vsprintf(buffer, error, (int *)args);
#endif
    va_end(args);

    plat_log("I_Error: %s", buffer);
    while (true) {
        I_ClearFrame();
        gDPPipeSync(GFX1++);
        gDPSetCycleType(GFX1++, G_CYC_FILL);
        gDPSetRenderMode(GFX1++, G_RM_NOOP, G_RM_NOOP2);
        gDPSetColorImage(GFX1++, G_IM_FMT_RGBA, G_IM_SIZ_32b, SCREEN_WD, OS_K0_TO_PHYSICAL(cfb[vid_side]));
        gDPSetFillColor(GFX1++, GPACK_RGBA5551(0, 0, 0, 0) << 16 | GPACK_RGBA5551(0, 0, 0, 0));
        gDPFillRectangle(GFX1++, 0, 0, SCREEN_WD - 1, SCREEN_HT - 1);
        ST_Message(err_text_x, err_text_y, buffer, 0xffffffff);
        I_DrawFrame();
    }
}

/* ------------------------------------------------------------------ debug log */

/* [MP] The game's debug log (mp_main.h). On N64 it goes over the flashcart's USB port (i_debuglog.c, built with
   DEBUG_USB=1, not compiled here); the port builds define USB_DEBUG so the same lines (settings, attract matches)
   go to this port's own log. */
int vsnprintf(char *, unsigned int, const char *, va_list);
void I_DebugInit(void) { }
void I_DebugFrame(int vbls, int tics) { }
void I_DebugLog(const char *fmt, ...)
{
    char buf[256];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    plat_log("%s", buf);
}

/* ------------------------------------------------------------------ pads */

/* [SAVEGAMES test] read the pads again now (the PC test harness moved the input script's clock) */
void x_reread_pads(void)
{
    if (!net_game_active()) plat_read_pads(pads, &gamepad_bit_pattern);
}

int I_GetPadData(int pad)
{
    OSContPad *cp;
    if (pad == 0) { extern void x_hashlog_tic(void); x_tics_read++; x_where = "game logic (tic)"; x_hashlog_tic(); }
    if (net_game_active()) return net_pad(pad);   /* [3DS] lockstep: the agreed input of this tic */
    if (pad < 0 || pad >= MAXCONTROLLERS) return 0;
    if (!(gamepad_bit_pattern & (1 << pad))) return 0;
    cp = &pads[pad];
    if (cp->errno_ != 0) return 0;
    return ((u32)cp->button << 16) | ((u32)(u8)cp->stick_x << 8) | (u32)(u8)cp->stick_y;
}

int I_GetControllerData(void)
{
    /* i_main.c read the first word of OSContPad (big-endian button/stick packing); build it explicitly */
    OSContPad *cp = &pads[0];
    if (net_game_active()) return 0;   /* [3DS] read outside the tic loop: must not differ between consoles */
    return ((u32)cp->button << 16) | ((u32)(u8)cp->stick_x << 8) | (u32)(u8)cp->stick_y;
}

/* ------------------------------------------------------------------ display lists */

void I_CheckGFX(void)
{
    memblock_t *block;
    Gfx **Gfx_Blocks;
    Vtx **Vtx_Blocks;
    int i, index, block_idx;

    index = (int)((int)GFX1 - (int)GFX2) / sizeof(Gfx);
    if (index > MAX_GFX)
        I_Error("I_CheckGFX: GFX Overflow by %d\n", index);

    if ((index < (MAX_GFX - 1024)) == 0) {
        Gfx_Blocks = GfxBlocks;
        block_idx = -1;
        for (i = 0; i < 8; i++) {
            block = (memblock_t *)((byte *)*Gfx_Blocks - sizeof(memblock_t));
            if (*Gfx_Blocks) {
                if (((u32)block->lockframe < NextFrameIdx - 1) == 0) { Gfx_Blocks++; continue; }
                block->lockframe = NextFrameIdx;
                GFX2 = (Gfx *)*Gfx_Blocks;
                goto move_gfx;
            }
            block_idx = i;
        }
        if (block_idx < 0)
            I_Error("I_CheckGFX: GFX Cache overflow");
        GFX2 = (Gfx *)Z_Malloc(MAX_GFX * sizeof(Gfx), PU_CACHE, &GfxBlocks[block_idx]);
    move_gfx:
        gSPBranchList(GFX1, GFX2);
        GFX1 = GFX2;
        GfxIndex += index;
    }

    index = (int)((int)VTX1 - (int)VTX2) / sizeof(Vtx);
    if (index > MAX_VTX)
        I_Error("I_CheckVTX: VTX Overflow by %d\n", index);

    if ((index < (MAX_VTX - 615)) == 0) {
        Vtx_Blocks = VtxBlocks;
        block_idx = -1;
        for (i = 0; i < 8; i++) {
            block = (memblock_t *)((byte *)*Vtx_Blocks - sizeof(memblock_t));
            if (*Vtx_Blocks) {
                if (((u32)block->lockframe < NextFrameIdx - 1) == 0) { Vtx_Blocks++; continue; }
                block->lockframe = NextFrameIdx;
                VTX2 = (Vtx *)*Vtx_Blocks;
                goto move_vtx;
            }
            block_idx = i;
        }
        if (block_idx < 0)
            I_Error("I_CheckGFX: VTX Cache overflow");
        VTX2 = (Vtx *)Z_Malloc(MAX_VTX * sizeof(Vtx), PU_CACHE, &VtxBlocks[block_idx]);
    move_vtx:
        VTX1 = VTX2;
        VtxIndex += index;
    }
}

static void draw_cfb_background(void)
{
    /* restore the N64 framebuffer contents (cfb[vid_side], grabbed when it was presented) under this frame */
    u32 *fb = cfb[vid_side];
    int y;
    gDPPipeSync(GFX1++);
    gDPSetCycleType(GFX1++, G_CYC_1CYCLE);
    gDPSetTextureLUT(GFX1++, G_TT_NONE);
    gDPSetTexturePersp(GFX1++, G_TP_NONE);
    gDPSetAlphaCompare(GFX1++, G_AC_NONE);
    gDPSetCombineMode(GFX1++, G_CC_D64COMB06, G_CC_D64COMB06);
    gDPSetRenderMode(GFX1++, G_RM_OPA_SURF, G_RM_OPA_SURF2);
    gDPSetPrimColor(GFX1++, 0, 0, 255, 255, 255, 255);
    for (y = 0; y < SCREEN_HT; y += 3) {
        gDPSetTextureImage(GFX1++, G_IM_FMT_RGBA, G_IM_SIZ_32b, SCREEN_WD, fb);
        gDPSetTile(GFX1++, G_IM_FMT_RGBA, G_IM_SIZ_32b, (SCREEN_WD >> 2), 0, G_TX_LOADTILE, 0, 0, 0, 0, 0, 0, 0);
        gDPLoadSync(GFX1++);
        gDPLoadTile(GFX1++, G_TX_LOADTILE, 0, (y << 2), ((SCREEN_WD - 1) << 2), (((y + 3) - 1) << 2));
        gDPPipeSync(GFX1++);
        gDPSetTile(GFX1++, G_IM_FMT_RGBA, G_IM_SIZ_32b, (SCREEN_WD >> 2), 0, G_TX_RENDERTILE, 0, 0, 0, 0, 0, 0, 0);
        gDPSetTileSize(GFX1++, G_TX_RENDERTILE, 0, (y << 2), ((SCREEN_WD - 1) << 2), (((y + 3) - 1) << 2));
        gSPTextureRectangle(GFX1++, 0, (y << 2), (SCREEN_WD << 2), ((y + 3) << 2), G_TX_RENDERTILE,
                            0, (y << 5), (1 << 10), (1 << 10));
    }
    gDPPipeSync(GFX1++);
}

void I_ClearFrame(void)
{
    x_where = "game: drawing the frame";
    NextFrameIdx += 1;

    GFX1 = Gfx_base[vid_side];
    GFX2 = GFX1;
    GfxIndex = 0;

    VTX1 = Vtx_base[vid_side];
    VTX2 = VTX1;
    VtxIndex = 0;

    MTX1 = Mtx_base[vid_side];

    vid_task = &vid_rsptask[vid_side];

    gMoveWd(GFX1++, G_MW_SEGMENT, G_MWO_SEGMENT_0, 0);
    gDPSetColorImage(GFX1++, G_IM_FMT_RGBA, G_IM_SIZ_32b, SCREEN_WD, OS_K0_TO_PHYSICAL(cfb[vid_side]));
    gDPSetScissor(GFX1++, G_SC_NON_INTERLACE, 0, 0, SCREEN_WD, SCREEN_HT);

    if (players[0].cheats & CF_FILTER)
        gDPSetTextureFilter(GFX1++, G_TF_POINT);
    else
        gDPSetTextureFilter(GFX1++, G_TF_BILERP);

    gSPViewport(GFX1++, &vid_viewport);
    gSPClearGeometryMode(GFX1++, -1);
    gSPSetGeometryMode(GFX1++, G_SHADE | G_SHADING_SMOOTH | G_FOG);

    if (wipe_grab)
        draw_cfb_background();

    globallump = -1;
    globalcm = 0;
}

void I_DrawFrame(void)
{
    int index;
    s32 target;

    gDPFullSync(GFX1++);
    gSPEndDisplayList(GFX1++);

    index = (int)((int)GFX1 - (int)GFX2) / sizeof(Gfx);
    if (index > MAX_GFX)
        I_Error("I_DrawFrame: GFX Overflow by %d\n\n", index);
    index = (int)((int)VTX1 - (int)VTX2) / sizeof(Vtx);
    if (index > MAX_VTX)
        I_Error("I_DrawFrame: VTX Overflow by %d\n", index);

    {
        u64 t0 = plat_time_us(), t1;
        double g = t_frame_start ? (t0 - t_frame_start) / 1000.0 : 0;
        gfxb_begin_frame();
        gbi_run(Gfx_base[vid_side]);
        if (x_frame_extra) x_frame_extra();   /* [3DS] native wipe draws, over this frame's (cleared) list */
        plat_draw_second_screen();   /* [3DS] bottom screen */
        gfxb_end_frame();
        t1 = plat_time_us();
        acc_game += g; if (g > max_game) max_game = g;
        cost_avg += ((g + (t1 - t0) / 1000.0) - cost_avg) * (1.0 / 16.0);
        acc_gbi += (t1 - t0) / 1000.0; if ((t1 - t0) / 1000.0 > max_gbi) max_gbi = (t1 - t0) / 1000.0;
        x_ema_game += ((float)g - x_ema_game) * 0.1f;
        x_ema_gbi += ((float)((t1 - t0) / 1000.0) - x_ema_gbi) * 0.1f;
    }

    /* frame rate for this frame and whether the next ones interpolate */
    if (in_wipe || demoplayback || demorecording || x_frame_mode == 0) x_min_vbls = 2;
    else if (x_frame_mode == 1) x_min_vbls = 1;
    else if (x_min_vbls == 1 && cost_avg > 15.0) x_min_vbls = 2;
    else if (x_min_vbls == 2 && cost_avg < 11.0) x_min_vbls = 1;
#ifdef R_INTERP
    r_interp = (x_min_vbls == 1);
#else
    x_min_vbls = 2;
#endif

    x_wipe_frames = in_wipe ? x_wipe_frames + 1 : 0;

    /* pace to the frame rate before showing it */
    target = drawsync2 + x_min_vbls;
    x_where = "frame: pacing";
    while (!x_fixed_step && now_vbl() < target) {
        s32 left = target - now_vbl();
        plat_sleep_us(left > 1 ? 4000 : 1000);
    }

    {
        u64 t2 = plat_time_us(), t3;
        plat_present();
        t3 = plat_time_us();
        acc_present += (t3 - t2) / 1000.0;
        x_ema_present += ((float)((t3 - t2) / 1000.0) - x_ema_present) * 0.1f;
        if (t_frame_start) x_ema_frame += ((float)((t3 - t_frame_start) / 1000.0) - x_ema_frame) * 0.1f;
        if (t_frame_start && (t3 - t_frame_start) / 1000.0 > max_total) max_total = (t3 - t_frame_start) / 1000.0;
        t_frame_start = t3;
        if (++acc_n >= x_perf_every) perf_report();
    }
    if (wipe_grab)
        gfxb_grab_320x240((u8 *)cfb[vid_side]);

    vsync = now_vbl();
    if (demoplayback || demorecording)
        vsync = drawsync2 + 2;
    else if (x_fixed_step)
        vsync = drawsync2 + x_min_vbls;
    if (vsync - drawsync2 > 30) {
        /* long hitch (load, lid closed, HOME menu): don't count it. Move the clock base forward too, or every
           later frame is still behind the clock: none of them waits, each runs 4 tics, and the game races until
           it has made the lost time up. */
        clock_base += (u64)(vsync - drawsync2 - 30) * 1000000 / 60;
        vsync = drawsync2 + 30;
    }
    drawsync1 = vsync - drawsync2;
    drawsync2 = vsync;

    x_where = "frame: eeprom flush";
    x_eeprom_flush();   /* a settings save during this frame (i_settings.c) */
    x_where = "frame: read pads";
    plat_read_pads(pads, &gamepad_bit_pattern);
    if (net_game_active())   /* [3DS] this console's pad goes to the session; the game sees the session's pads */
        net_game_frame(((u32)pads[0].button << 16) | ((u32)(u8)pads[0].stick_x << 8) | (u32)(u8)pads[0].stick_y);
    frame_count++;
    vid_side ^= 1;
    x_where = "game logic (after I_DrawFrame)";
}

void I_GetScreenGrab(void) { }
void I_MoveDisplay(int x, int y) { }

/* ------------------------------------------------------------------ wipes (original logic) */

/* [3DS] native wipes (gfxb_fbtex_*): the same pictures as the GBI code below, from one persistent copy of the last
   presented frame. The GBI versions upload a full-screen image as ~160 new textures every frame, which exhausted the
   3DS's texture memory (white strips, then corrupted frames). */
static void nw_melt_draw(void)
{
    static const float white[3] = { 1, 1, 1 }, tint[3] = { 15.0f / 255.0f, 0, 0 };
    float ys = (float)nw_yscroll / 4.0f;
    int y1, height = SCREEN_HT - (nw_yscroll >> 2);
    gfxb_fbtex_draw(0, SCREEN_HT, 0, SCREEN_HT, white, 1.0f, 0);              /* the frame so far */
    for (y1 = 0; y1 < height; y1 += 2)                                       /* strips: 3 rows every 2, slid down */
        gfxb_fbtex_draw(y1 + ys, y1 + 3 + ys, (float)y1, (float)(y1 + 3), tint, 22.0f / 255.0f, 1);
}

static void nw_fade_draw(void)
{
    float k[3];
    k[0] = k[1] = k[2] = (float)nw_outcnt / 255.0f;
    gfxb_fbtex_draw(0, SCREEN_HT, 0, SCREEN_HT, k, 1.0f, 0);
}

static void nw_fade(void)
{
    int was_wipe = in_wipe;
    in_wipe = 1;
    gfxb_fbtex_capture();
    for (nw_outcnt = 248; nw_outcnt >= 0; nw_outcnt -= 8) {
        I_ClearFrame();
        x_frame_extra = nw_fade_draw;
        I_DrawFrame();
        x_frame_extra = NULL;
    }
    in_wipe = was_wipe;
}

static void nw_melt(void)
{
    extern int x_in_melt;
    x_in_melt = 1;
    in_wipe = 1;
    gfxb_fbtex_capture();
    for (nw_yscroll = 1; nw_yscroll < 160; nw_yscroll += 2) {
        I_ClearFrame();
        x_frame_extra = nw_melt_draw;
        I_DrawFrame();
        x_frame_extra = NULL;
        gfxb_fbtex_capture();               /* the melt feeds on its own last frame, as the N64 framebuffer did */
    }
    x_in_melt = 0;
    nw_fade();
    in_wipe = 0;
}

void I_WIPE_MeltScreen(void)
{
    if (gfxb_fbtex_supported()) { nw_melt(); return; }   /* [3DS] native */
    x_in_melt = 1;
    extern int gbi_wide_force;
    int was_force = gbi_wide_force;
    gbi_wide_force = 1;   /* [3DS] the frame copy fills the widescreen */

    u32 *fb;
    int y1, tpos, yscroll, height;

    fb = Z_Malloc((SCREEN_WD * SCREEN_HT) * sizeof(u32), PU_STATIC, NULL);

    /* the last presented frame is cfb[vid_side ^ 1] */
    gfxb_grab_320x240((u8 *)cfb[vid_side ^ 1]);
    D_memcpy(&cfb[vid_side][0], &cfb[vid_side ^ 1][0], (SCREEN_WD * SCREEN_HT) * sizeof(u32));
    wipe_grab = 1;
    in_wipe = 1;

    yscroll = 1;
    while (true) {
        y1 = 0;
        D_memcpy(fb, &cfb[vid_side ^ 1][0], (SCREEN_WD * SCREEN_HT) * sizeof(u32));

        I_ClearFrame();

        gDPSetCycleType(GFX1++, G_CYC_1CYCLE);
        gDPSetTextureLUT(GFX1++, G_TT_NONE);
        gDPSetTexturePersp(GFX1++, G_TP_NONE);
        gDPSetAlphaCompare(GFX1++, G_AC_THRESHOLD);
        gDPSetBlendColor(GFX1++, 0, 0, 0, 0);
        gDPSetCombineMode(GFX1++, G_CC_D64COMB19, G_CC_D64COMB19);
        gDPSetRenderMode(GFX1++, G_RM_XLU_SURF, G_RM_XLU_SURF2);
        gDPSetPrimColor(GFX1++, 0, 0, 15, 0, 0, 22);

        height = SCREEN_HT - (yscroll >> 2);
        tpos = 0;
        if (height > 0) {
            do {
                gDPSetTextureImage(GFX1++, G_IM_FMT_RGBA, G_IM_SIZ_32b, SCREEN_WD, fb);
                gDPSetTile(GFX1++, G_IM_FMT_RGBA, G_IM_SIZ_32b, (SCREEN_WD >> 2), 0, G_TX_LOADTILE, 0, 0, 0, 0, 0, 0, 0);
                gDPLoadSync(GFX1++);
                gDPLoadTile(GFX1++, G_TX_LOADTILE, (0 << 2), (tpos << 2), ((SCREEN_WD - 1) << 2), (((tpos + 3) - 1) << 2));
                gDPPipeSync(GFX1++);
                gDPSetTile(GFX1++, G_IM_FMT_RGBA, G_IM_SIZ_32b, (SCREEN_WD >> 2), 0, G_TX_RENDERTILE, 0, 0, 0, 0, 0, 0, 0);
                gDPSetTileSize(GFX1++, G_TX_RENDERTILE, (0 << 2), (tpos << 2), ((SCREEN_WD - 1) << 2), (((tpos + 3) - 1) << 2));
                gSPTextureRectangle(GFX1++, (0 << 2), (y1 << 2) + yscroll, (SCREEN_WD << 2), ((y1 + 3) << 2) + yscroll,
                                    G_TX_RENDERTILE, (0 << 5), (tpos << 5), (1 << 10), (1 << 10));
                y1 += 2;
                tpos += 2;
            } while (y1 < height);
        }

        yscroll += 2;
        if (yscroll >= 160) break;
        I_DrawFrame();
    }

    wipe_grab = 0;
    Z_Free(fb);
    I_WIPE_FadeOutScreen();
    in_wipe = 0;
    gbi_wide_force = was_force;
}

void I_WIPE_FadeOutScreen(void)
{
    if (gfxb_fbtex_supported()) { nw_fade(); return; }   /* [3DS] native */
    extern int gbi_wide_force;
    int was_force = gbi_wide_force;
    gbi_wide_force = 1;   /* [3DS] the frame copy fills the widescreen */

    u32 *fb;
    int y1, tpos, outcnt;

    int was_wipe = in_wipe;
    fb = Z_Malloc((SCREEN_WD * SCREEN_HT) * sizeof(u32), PU_STATIC, NULL);
    gfxb_grab_320x240((u8 *)fb);
    in_wipe = 1;

    outcnt = 248;
    do {
        I_ClearFrame();

        gDPSetCycleType(GFX1++, G_CYC_1CYCLE);
        gDPSetTextureLUT(GFX1++, G_TT_NONE);
        gDPSetTexturePersp(GFX1++, G_TP_NONE);
        gDPSetAlphaCompare(GFX1++, G_AC_NONE);
        gDPSetCombineMode(GFX1++, G_CC_D64COMB06, G_CC_D64COMB06);
        gDPSetRenderMode(GFX1++, G_RM_OPA_SURF, G_RM_OPA_SURF2);
        gDPSetPrimColor(GFX1++, 0, 0, outcnt, outcnt, outcnt, 0);

        tpos = 0;
        y1 = 0;
        do {
            gDPSetTextureImage(GFX1++, G_IM_FMT_RGBA, G_IM_SIZ_32b, SCREEN_WD, fb);
            gDPSetTile(GFX1++, G_IM_FMT_RGBA, G_IM_SIZ_32b, (SCREEN_WD >> 2), 0, G_TX_LOADTILE, 0, 0, 0, 0, 0, 0, 0);
            gDPLoadSync(GFX1++);
            gDPLoadTile(GFX1++, G_TX_LOADTILE, (0 << 2), (tpos << 2), ((SCREEN_WD - 1) << 2), (((tpos + 3) - 1) << 2));
            gDPPipeSync(GFX1++);
            gDPSetTile(GFX1++, G_IM_FMT_RGBA, G_IM_SIZ_32b, (SCREEN_WD >> 2), 0, G_TX_RENDERTILE, 0, 0, 0, 0, 0, 0, 0);
            gDPSetTileSize(GFX1++, G_TX_RENDERTILE, (0 << 2), (tpos << 2), ((SCREEN_WD - 1) << 2), (((tpos + 3) - 1) << 2));
            gSPTextureRectangle(GFX1++, (0 << 2), (y1 << 2), (SCREEN_WD << 2), ((y1 + 3) << 2),
                                G_TX_RENDERTILE, (0 << 5), (tpos << 5), (1 << 10), (1 << 10));
            tpos += 3;
            y1 += 3;
        } while (y1 != SCREEN_HT);

        I_DrawFrame();
        outcnt -= 8;
    } while (outcnt >= 0);

    in_wipe = was_wipe;
    Z_Free(fb);
    gbi_wide_force = was_force;
}

/* ------------------------------------------------------------------ entry */

extern void D_DoomMain(void);

/* [3DS] split so a target can run a network lobby between loading the data (identity hashes) and starting */
int plat_main_load(void)
{
    x_reset_snapshot();          /* before any game code runs: the boot state a soft restart returns to */
    if (!x_load_data())
        return 0;
    gbi_init();
    return 1;
    x_in_melt = 0;
}

/* [3DS] soft restart: back to boot state and into D_DoomMain again (a network game started from the main menu).
   Called from deep inside the game loop; nothing there needs unwinding. */
static jmp_buf restart_jb;
static int restart_armed;

void x_soft_restart(void)
{
    if (!restart_armed) plat_fatal("soft restart before the game started");
    longjmp(restart_jb, 1);
}

void plat_main_run(void)
{
    if (setjmp(restart_jb)) {
        if (!x_reset_restore()) plat_fatal("soft restart: no start-up snapshot");
        plat_on_restart();
    }
    restart_armed = 1;
    if (net_state() == NET_RUNNING)
        net_game_begin();
    D_DoomMain();
}

void plat_main(void)
{
    if (plat_main_load())
        plat_main_run();
}

/* [3DS] soft reset (x_reset.c): the game-facing variables that live in this file, back to their start-up values */
void x_platform_reset(void)
{
    GfxIndex = VtxIndex = 0;
    vid_side = 0;
    Pak_Data = NULL;
    Pak_Size = 0;
    Pak_Memory = 0;
    File_Num = 0;
    FilesUsed = -1;
    ControllerPakStatus = 1;
    gamepad_system_busy = 0;
    SystemTickerStatus = 0;
    disabledrawing = false;
    vsync = drawsync1 = drawsync2 = 0;
    NextFrameIdx = 0;
    in_wipe = 0;
    wipe_grab = 0;
    memset(GfxBlocks, 0, sizeof(GfxBlocks));
    memset(VtxBlocks, 0, sizeof(VtxBlocks));
    memset(FileState, 0, sizeof(FileState));
    memset(cfb, 0, sizeof(cfb));
}

#if defined(WIDEVIEW) && defined(PLATFORM_HOST)
/* host test builds with XFLAGS=-DWIDEVIEW (the game's WIDEVIEW code, e.g. the occlusion columns): 4:3 only */
int I_WideView(void) { return 0; }
void I_WideViewToggle(void) { }
#endif
