/*
 * c_bottom.c - the bottom screen during play (plan 2.5, milestone T5, first part): a live automap of the local player
 * drawn by the game's own AM_Drawer into a second display list, plus status lines in the game's font.
 *
 * Runs after the top screen's display list has been interpreted (I_DrawFrame -> plat_draw_second_screen). It builds its
 * own display list in its own buffers, so the game's frame buffers are untouched, and it changes no game state that
 * survives the call: the player's automap flags are switched to "lines" only for the duration of AM_Drawer and put
 * back, so the simulation (and lockstep) never sees it. Outside a level the bottom screen shows the status lines only.
 * On Old 3DS the automap is redrawn every other frame (the previous picture stays up in between).
 */
#include <string.h>
#include "doomdef.h"
#include "p_local.h"
#include "st_main.h"
#include "../common/plat.h"
#include "../common/gfx_backend.h"
#include "../common/x_platform.h"
#include "../net/net_lockstep.h"
#include "c_ctr.h"
#include "../common/x_input_script.h"

extern Gfx *GFX1, *GFX2;
extern Vtx *VTX1, *VTX2;
extern Mtx *MTX1;
extern u32 GfxIndex, VtxIndex;
extern Vp vid_viewport;
extern Mtx R_ProjectionMatrix, R_ModelMatrix;
extern int globallump, globalcm;
extern float x_ema_game, x_ema_gbi, x_ema_present, x_ema_frame;

#define BOT_GFX 4096
#define BOT_VTX 3072
static Gfx bot_gfx[BOT_GFX];
static Vtx bot_vtx[BOT_VTX];
static Mtx bot_mtx[8];
static int frame;

int ctr_bottom_enabled = 1;

/* Touch panning, as PsyDoom 3DS's AM_Update3DSTouchPan (Doom/UI/am_main.cpp): dragging the stylus pulls the map off
   the player; walking 48 units away from where that happened snaps it back. Unlike PsyDoom, which moves the player's
   own automapx/y, the camera here is local (cam_*) and is only put into the player for the duration of AM_Drawer, so
   the simulation never sees it. Doom 64's map turns with the player, so a drag is rotated into world space. */
static int pan_on, pan_was_down, pan_lx, pan_ly;
static fixed_t cam_x, cam_y, anchor_x, anchor_y;

static void touch_pan(player_t *p)
{
    int dx, dy;
    angle_t a;
    fixed_t k, fx, fy, rx, ry;
    if (pan_on && !ctr_touch_down &&
        (abs(p->mo->x - anchor_x) > 48 * FRACUNIT || abs(p->mo->y - anchor_y) > 48 * FRACUNIT))
        pan_on = 0;
    if (!ctr_touch_down || ctr_touch_ui) { pan_was_down = 0; return; }   /* (a touch on the Menu button) */
    if (!pan_was_down) { pan_was_down = 1; pan_lx = ctr_touch_x; pan_ly = ctr_touch_y; return; }
    dx = ctr_touch_x - pan_lx; dy = ctr_touch_y - pan_ly;
    pan_lx = ctr_touch_x; pan_ly = ctr_touch_y;
    if ((!dx && !dy) || dx > 80 || dx < -80 || dy > 80 || dy < -80) return;
    if (!pan_on) { pan_on = 1; cam_x = anchor_x = p->mo->x; cam_y = anchor_y = p->mo->y; }
    /* world units per pixel: the automap is a 90-degree projection from height automapscale over 160 pixels */
    k = (fixed_t)(((long long)(p->automapscale > 0 ? p->automapscale : 1) << FRACBITS) / 160);
    a = p->mo->angle >> ANGLETOFINESHIFT;
    fx = finecosine[a]; fy = finesine[a];           /* facing (screen up)    */
    rx = fy; ry = -fx;                               /* player's right (screen right) */
    /* drag right pulls the map right: camera moves left; drag down pulls it down: camera moves forward */
    cam_x += (fixed_t)(((long long)(-dx * k) * rx + (long long)(dy * k) * fx) >> FRACBITS);
    cam_y += (fixed_t)(((long long)(-dx * k) * ry + (long long)(dy * k) * fy) >> FRACBITS);
}

static void text(int x, int y, const char *s, int color) { ST_Message(x, y, (char *)s, color); }

extern menufunc_t MenuCall;
extern int text_alpha;
extern void M_DrawOverlay(int x, int y, int w, int h, int color);

/* a touch button: a dark box with a label (8 px font, centred) */
static void button(int x0, int y0, int x1, int y1, const char *label, int lit)
{
    int w = (int)strlen(label) * 8;
    M_DrawOverlay(x0, y0, x1 - x0, y1 - y0, lit ? 40 : 140);
    text(x0 + ((x1 - x0) - w) / 2, y0 + ((y1 - y0) - 8) / 2, label, 0xffffffff);
}

/* the menu on the touch screen: the game's own menu drawer, plus markers for the rows a finger can step */
static void draw_menu(void)
{
    extern boolean gamepaused;
    extern int menuplayer;
    if (I_NetSession() && gamepaused && menuplayer != mp_localplayer) {
        /* another console's pause menu (shared, but its settings are that player's own): only who paused */
        char line[48];
        line[0] = 0;
        strncat(line, MP_PlayerName(menuplayer), 20);
        strcat(line, " is in the menu");
        ST_DrawString(-1, 96, "Paused", text_alpha | 0xc0000000);
        text((SCREEN_WD - (int)strlen(line) * 8) / 2, 124, line, 0xc0c0c0ff);
        return;
    }
    MenuCall();
}

void plat_draw_second_screen(void)
{
    Gfx *sg1 = GFX1, *sg2 = GFX2;
    Vtx *sv1 = VTX1, *sv2 = VTX2;
    Mtx *sm1 = MTX1;
    u32 sgi = GfxIndex, svi = VtxIndex;
    int sl = globallump, sc = globalcm;
    player_t *p = MP_LocalPlayer();
    int menu = MenuCall != NULL;
    /* real play only: not the title map (MAP33), demos or attract bot matches */
    int in_level = mp_inlevel && p && p->mo && p->mo != &emptymobj && !menu && !mp_attract && !demoplayback &&
                   gamemap != 33;
    char buf[64];

    frame++;
    if (!ctr_bottom_enabled) return;
    if (!ctr_is_new3ds && (frame & 1)) return;     /* Old 3DS: every other frame */

    GFX1 = GFX2 = bot_gfx;
    VTX1 = VTX2 = bot_vtx;
    MTX1 = bot_mtx;
    GfxIndex = VtxIndex = 0;

    gDPSetScissor(GFX1++, G_SC_NON_INTERLACE, 0, 0, SCREEN_WD, SCREEN_HT);
    gDPSetTextureFilter(GFX1++, G_TF_POINT);
    gSPViewport(GFX1++, &vid_viewport);
    gSPClearGeometryMode(GFX1++, -1);
    gSPSetGeometryMode(GFX1++, G_SHADE | G_SHADING_SMOOTH);
    gDPPipeSync(GFX1++);
    gDPSetCycleType(GFX1++, G_CYC_FILL);
    gDPSetRenderMode(GFX1++, G_RM_NOOP, G_RM_NOOP2);
    gDPSetFillColor(GFX1++, 0);
    gDPFillRectangle(GFX1++, 0, 0, SCREEN_WD - 1, SCREEN_HT - 1);
    gDPPipeSync(GFX1++);
    gDPSetCycleType(GFX1++, G_CYC_1CYCLE);
    globallump = -1;
    globalcm = 0;

    if (in_level) {
        int saveflags = p->automapflags;
        fixed_t sax = p->automapx, say = p->automapy;
        player_t *saveview = mp_viewplayer;
        int svx = vp_x, svy = vp_y, svw = vp_w, svh = vp_h;
        gMoveWd(GFX1++, G_MW_CLIP, G_MWO_CLIP_RNX, 1);
        gMoveWd(GFX1++, G_MW_CLIP, G_MWO_CLIP_RNY, 1);
        gMoveWd(GFX1++, G_MW_CLIP, G_MWO_CLIP_RPX, 65535);
        gMoveWd(GFX1++, G_MW_CLIP, G_MWO_CLIP_RPY, 65535);
        gSPMatrix(GFX1++, OS_K0_TO_PHYSICAL(&R_ProjectionMatrix), G_MTX_PROJECTION | G_MTX_LOAD | G_MTX_NOPUSH);
        gSPMatrix(GFX1++, OS_K0_TO_PHYSICAL(&R_ModelMatrix), G_MTX_MODELVIEW | G_MTX_LOAD | G_MTX_NOPUSH);
        vp_x = 0; vp_y = 0; vp_w = SCREEN_WD; vp_h = SCREEN_HT;
        mp_viewplayer = p;
        touch_pan(p);
        /* SELECT picks the style (c_input.c): lines, or the textured map; only while drawing */
        p->automapflags = (saveflags & ~(AF_SUBSEC | AF_FOLLOW | AF_LINES)) | (ctr_bottom_style ? AF_SUBSEC : AF_LINES);
        if (pan_on) {
            /* AM_Drawer centres on mo + R(angle+270) * (automap - mo); invert R so it centres on the camera */
            angle_t ra = (p->mo->angle + ANG270) >> ANGLETOFINESHIFT;
            int dxu = (cam_x - p->mo->x) >> FRACBITS, dyu = (cam_y - p->mo->y) >> FRACBITS;
            p->automapflags |= AF_FOLLOW;
            p->automapx = p->mo->x + dxu * finecosine[ra] + dyu * finesine[ra];
            p->automapy = p->mo->y - dxu * finesine[ra] + dyu * finecosine[ra];
        }
        ctr_where = "bottom: AM_Drawer";
        am_maponly = true;
        AM_Drawer();
        am_maponly = false;
        ctr_where = "bottom: after AM_Drawer";
        if ((VTX1 - bot_vtx) > BOT_VTX || (GFX1 - bot_gfx) > BOT_GFX - 64) {
            static int warned;
            if (!warned++) plat_log("bottom: automap overflowed its buffers (vtx %d/%d, gfx %d/%d)", (int)(VTX1 - bot_vtx), BOT_VTX,
                                    (int)(GFX1 - bot_gfx), BOT_GFX);
        }
        p->automapflags = saveflags;
        p->automapx = sax; p->automapy = say;
        mp_viewplayer = saveview;
        vp_x = svx; vp_y = svy; vp_w = svw; vp_h = svh;
    }

    if (menu)
        draw_menu();

    /* status lines */
    if (!menu) {
        if (mp_showfps) {   /* Options > Display > Show FPS */
            sprintf(buf, "%d FPS", x_ema_frame > 0.0f ? (int)(1000.0f / x_ema_frame + 0.5f) : 0);
            text(4, 212, buf, 0xc0c0c0ff);
        }

    }
#ifdef DEVTOOLS
    /* debug: screenshot and audio capture buttons (c_main.c) */
    text(4, 228, "SHOT", 0x808080ff);
    text(284, 228, "REC", 0x808080ff);
#endif

    if (ctr_notice_frames > 0) {
        /* e.g. why a network game ended */
        ctr_notice_frames--;
        text(4, 200, ctr_notice, 0xff6060ff);
    }
    {
        /* local wireless link health, as PsyDoom 3DS draws it (VideoBackend_SDL.cpp): a 10x10 square with a 1-pixel
           black border, 4 pixels from the touch screen's top right corner; green / yellow / red, blinking white and
           grey while searching. Colours are PsyDoom's RGB555 values. */
        int h = net_link_health(), col = -1;
        if (h == NET_LINK_NONE && ctr_lobby_searching()) h = NET_LINK_SEARCHING;
        switch (h) {
        case NET_LINK_GOOD:      col = GPACK_RGBA5551(2 << 3, 31 << 3, 2 << 3, 1); break;
        case NET_LINK_FAIR:      col = GPACK_RGBA5551(31 << 3, 31 << 3, 2 << 3, 1); break;
        case NET_LINK_POOR:      col = GPACK_RGBA5551(31 << 3, 2 << 3, 2 << 3, 1); break;
        case NET_LINK_SEARCHING: col = ((plat_time_us() / 500000) & 1) ? GPACK_RGBA5551(8 << 3, 8 << 3, 8 << 3, 1)
                                                                        : GPACK_RGBA5551(31 << 3, 31 << 3, 31 << 3, 1); break;
        default: break;
        }
        if (col >= 0) {
            gDPPipeSync(GFX1++);
            gDPSetCycleType(GFX1++, G_CYC_FILL);
            gDPSetRenderMode(GFX1++, G_RM_NOOP, G_RM_NOOP2);
            gDPSetFillColor(GFX1++, GPACK_RGBA5551(0, 0, 0, 1) << 16 | GPACK_RGBA5551(0, 0, 0, 1));
            gDPFillRectangle(GFX1++, SCREEN_WD - 4 - 10 - 1, 3, SCREEN_WD - 4, 3 + 11);
            gDPPipeSync(GFX1++);
            gDPSetFillColor(GFX1++, (col << 16) | col);
            gDPFillRectangle(GFX1++, SCREEN_WD - 4 - 10, 4, SCREEN_WD - 4 - 1, 4 + 9);
            gDPPipeSync(GFX1++);
            gDPSetCycleType(GFX1++, G_CYC_1CYCLE);
        }
    }
    gDPFullSync(GFX1++);
    gSPEndDisplayList(GFX1++);

    ctr_where = "bottom: gbi_run";
    ctr_gfx_bottom_begin();
    gbi_run(bot_gfx);
    ctr_gfx_bottom_end();
    ctr_where = "bottom: done";

    GFX1 = sg1; GFX2 = sg2; VTX1 = sv1; VTX2 = sv2; MTX1 = sm1;
    GfxIndex = sgi; VtxIndex = svi;
    globallump = sl; globalcm = sc;
}
