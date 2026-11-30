/*
 * c_input.c - 3DS controls: the same control schemes as PsyDoom 3DS (github.com/AgitationSkeleton/PsyDoom_3DS),
 * so both ports play alike. Where PsyDoom 3DS defines them:
 *   game/PsyDoom/ControlSchemes3DS.cpp                                            (the three schemes, default per model)
 *   .../game/Doom/Game/p_tick.cpp toggleWeaponGroup() lines ~1211-1214            (the four weapon groups)
 *   .../game/Doom/UI/am_main.cpp AM_Update3DSTouchPan()                           (touch automap panning)
 *   .../game/PsyDoom/Config/ConfigSerialization_Input.cpp                         (12.5% stick dead zone)
 *   .../third_party_libs/libsdl/sdl2/src/joystick/SDL_gamecontrollerdb.h (N3DS)   (SDL names -> 3DS buttons:
 *       a=A b=B x=X y=Y back=SELECT leftshoulder=L rightshoulder=R lefttrigger=ZL righttrigger=ZR,
 *       leftx/lefty = Circle Pad, rightx/righty = C-Stick)
 *
 * Every action becomes bits of the N64 pad word for the game's controller layout "Default 1" (m_main.c
 * DefaultConfiguration[0], the default): D-pad up/down move, left/right turn, Z attack, C-right use, C-up automap,
 * C-left run, C-down strafe modifier, L/R strafe left/right, A/B previous/next weapon; the analog stick's Y moves and
 * its X turns (or strafes while C-down is held). That word is all the game ever sees, so all of this is local input
 * generation and is lockstep-safe. A different in-game controller layout would scramble it (docs/CONTROLS.md).
 *
 * Menus: outside gameplay (title, menus, pause, intermission) the buttons drive Doom 64's menus directly: D-pad and
 * Circle Pad navigate, A/X/Y/R confirm, B and SELECT go back (START), as PsyDoom 3DS's A = confirm, B/SELECT = back.
 */
#include <string.h>
#include <math.h>
#include "doomdef.h"
#include "p_local.h"
#include "../common/plat.h"
#include "c_ctr.h"

/* libctru key bits (3ds/services/hid.h), repeated here so this file needs no libctru headers next to the game's */
#define K_A      (1u << 0)
#define K_B      (1u << 1)
#define K_SELECT (1u << 2)
#define K_START  (1u << 3)
#define K_DRIGHT (1u << 4)
#define K_DLEFT  (1u << 5)
#define K_DUP    (1u << 6)
#define K_DDOWN  (1u << 7)
#define K_R      (1u << 8)
#define K_L      (1u << 9)
#define K_X      (1u << 10)
#define K_Y      (1u << 11)
#define K_ZL     (1u << 14)
#define K_ZR     (1u << 15)

/* N64 buttons for the game's "Default 1" layout */
#define N_FORWARD   CONT_UP
#define N_BACK      CONT_DOWN
#define N_TURNL     CONT_LEFT
#define N_TURNR     CONT_RIGHT
#define N_ATTACK    CONT_G      /* Z */
#define N_USE       CONT_F      /* C-right */
#define N_MAP       CONT_E      /* C-up */
#define N_RUN       CONT_C      /* C-left */
#define N_STRAFE    CONT_D      /* C-down: strafe modifier */
#define N_STRAFEL   CONT_L
#define N_STRAFER   CONT_R
#define N_WPREV     CONT_A
#define N_WNEXT     CONT_B

enum { SCHEME_MODERN, SCHEME_PSX, SCHEME_PSXALT };
int ctr_scheme = -1;                     /* -1 = by model (PsyDoom 3DS defaultScheme()) */

/* 12.5% dead zone of the full Circle Pad / C-Stick throw (~156), as PsyDoom's GamepadDeadZone 0.125 */
#define DEAD 20

static s8 axis80(int v)
{
    int a;
    if (v > -DEAD && v < DEAD) return 0;
    a = v * 80 / 150;
    if (a > 80) a = 80;
    if (a < -80) a = -80;
    return (s8)a;
}

/* Stick drift. A worn Circle Pad (2DS XL / 3DS XL ones especially) rests some way off centre, enough to pass a small
   dead zone and slide the player. Two defences:
   - the resting position is learned: a reading that stays small (under STICK_REST_MAX) and steady (within
     STICK_STEADY) for STICK_REST_FRAMES frames becomes the stick's centre. A held tilt that small and that still
     is not deliberate movement, so nothing real is lost;
   - a round dead zone of STICK_DEAD around that centre, with the rest of the travel stretched so a full push is
     still full speed. The C-Stick gets the same, with its own centre. */
#define STICK_DEAD          24
#define STICK_FULL          150
#define STICK_REST_MAX      40
#define STICK_STEADY        3
#define STICK_REST_FRAMES   90

typedef struct { int rx, ry, lx, ly, steady; } stickcal_t;
static stickcal_t cal_circle, cal_cstick;

static void stick_filter(stickcal_t *c, int *px, int *py)
{
    int x = *px, y = *py;
    float m, k;

    if (x > -STICK_REST_MAX && x < STICK_REST_MAX && y > -STICK_REST_MAX && y < STICK_REST_MAX &&
        x - c->lx >= -STICK_STEADY && x - c->lx <= STICK_STEADY && y - c->ly >= -STICK_STEADY && y - c->ly <= STICK_STEADY) {
        if (++c->steady >= STICK_REST_FRAMES) {
            c->rx = x;
            c->ry = y;
            c->steady = STICK_REST_FRAMES;
        }
    } else
        c->steady = 0;
    c->lx = x;
    c->ly = y;

    x -= c->rx;
    y -= c->ry;
    m = sqrtf((float)(x * x + y * y));
    if (m < STICK_DEAD) {
        *px = *py = 0;
        return;
    }
    k = (m - STICK_DEAD) / m * (float)STICK_FULL / (float)(STICK_FULL - STICK_DEAD);
    *px = (int)(x * k);
    *py = (int)(y * k);
}

const char *ctr_scheme_name(void)
{
    return ctr_scheme == SCHEME_MODERN ? "Modern" : ctr_scheme == SCHEME_PSX ? "PSX" : "PSX Alt";
}

/* ------------------------------------------------------------------ weapon groups (PsyDoom p_tick.cpp) */

/* A group press is sent to the game as a direct request (PAD_WEAPONSEL with the group in the A/B bits), and the game
   picks the weapon itself (p_user.c P_WeaponGroup: the group's strongest owned weapon, or the next one in the group
   when one of it is already in hand), from the player's state on the tic that runs it, so it is exact over local
   wireless too. Game groups: 0 shotguns, 1 chaingun/pistol, 2 rocket launcher/chainsaw, 3 Unmaker/BFG/plasma.
   Each request, and the gap after it, is held until a game tic has read the pad (x_tics_read): frames run at up to
   60 fps and tics at 30, so a one-frame word could fall between two tics; the gap lets the same group twice in a
   row count twice. */
#define WQ_MAX 8
static int wq[WQ_MAX], wq_len;       /* game groups waiting to be sent */
static int wsend = -1;               /* the group being sent, or -1 */
static int wgap;                     /* the gap after it is being sent */
static int wphase_tic = -1;          /* the tic counter when the current request/gap started */

static void wq_clear(void)
{
    wq_len = 0;
    wsend = -1;
    wgap = 0;
    wphase_tic = -1;
}

static void group_pressed(int g)
{
    if (wq_len < WQ_MAX) wq[wq_len++] = g;
}

static u16 weapon_request(void)
{
    if (wsend < 0 && !wgap) {
        if (!wq_len) return 0;
        wsend = wq[0];
        memmove(wq, wq + 1, (size_t)(--wq_len) * sizeof(wq[0]));
        wphase_tic = x_tics_read;
    } else if (x_tics_read != wphase_tic) {
        /* a tic has seen this phase: the request becomes its gap, the gap ends */
        wphase_tic = x_tics_read;
        if (wsend >= 0) { wsend = -1; wgap = 1; }
        else { wgap = 0; return weapon_request(); }
    }
    if (wsend < 0) return 0;
    return (u16)((PAD_WEAPONSEL | ((wsend & 2) ? PAD_A : 0) | ((wsend & 1) ? PAD_B : 0)) >> 16);
}

/* ------------------------------------------------------------------ pad */

static void net_personal(u16 *b, s8 *turn);
static u32 prev_keys;
int ctr_bottom_style;          /* SELECT during play: the touch-screen map's style (c_bottom.c) */
int ctr_capture_req;           /* L+R+SELECT: send both screens to the log relay (c_main.c) */
int ctr_record_req;            /* L+R+Y: record 8 s of audio for the log relay (c_main.c) */

void ctr_build_pad(unsigned k, int cpx, int cpy, int csx, int csy, OSContPad *pad)
{
    u32 kd = k & ~prev_keys;
    u16 b = 0;
    int gameplay;
    player_t *p = MP_LocalPlayer();
    s8 sx = 0, sy = 0;
    int turning = 0;                 /* sx is a turn (C-Stick), not an analog strafe */

    prev_keys = k;
    stick_filter(&cal_circle, &cpx, &cpy);
    stick_filter(&cal_cstick, &csx, &csy);
    if (ctr_scheme < 0) ctr_scheme = ctr_is_new3ds ? SCHEME_MODERN : SCHEME_PSX;
    gameplay = mp_inlevel && !gamepaused && !MenuCall && p && p->mo && p->mo != &emptymobj;

#ifdef DEVTOOLS
    if ((k & K_L) && (k & K_R) && (kd & (K_SELECT | K_Y))) {
        if (kd & K_SELECT) ctr_capture_req = 1;   /* screenshot to the log relay; nothing goes to the game */
        if (kd & K_Y) ctr_record_req = 1;         /* 8 s of audio to the log relay */
        pad->button = 0;
        pad->stick_x = pad->stick_y = 0;
        return;
    }
#endif

    if (!gameplay && MenuCall && (k & (K_START | K_B | K_SELECT))) {
        /* menus: B, SELECT and START go back (PsyDoom 3DS). Sent as the touch menus' Back, which menus that know it
           treat as back (Start used to confirm the skill menu and the Multiplayer pages); the others see Start. */
        pad->button = (u16)((PAD_TOUCH | PAD_START) >> 16);
        pad->stick_x = TA_BACK;
        pad->stick_y = 0;
        wq_clear();
        return;
    }

    if (!gameplay) {
        /* menus, title, intermission: navigate with D-pad or Circle Pad, confirm, back */
        if (k & K_DUP) b |= CONT_UP;
        if (k & K_DDOWN) b |= CONT_DOWN;
        if (k & K_DLEFT) b |= CONT_LEFT;
        if (k & K_DRIGHT) b |= CONT_RIGHT;
        if (k & K_A) b |= CONT_A;
        if (k & (K_X | K_R)) b |= CONT_G;
        if (k & K_Y) b |= CONT_C;           /* C-left: delete in password entry (shown as "Y") */
        if (k & K_L) b |= CONT_L;
        if (k & (K_START | K_B | K_SELECT)) b |= CONT_START;
        pad->button = b;
        pad->stick_x = axis80(cpx);
        pad->stick_y = axis80(cpy);
        wq_clear();
        return;
    }

    if (k & K_START) b |= CONT_START;
    if (kd & K_SELECT) ctr_bottom_style ^= 1;   /* the touch-screen map's style; the top screen's automap stays off */
    if (k & K_ZL) b |= N_WPREV;
    if (k & K_ZR) b |= N_WNEXT;

    if (ctr_scheme == SCHEME_MODERN) {
        /* Circle Pad: move + strafe; C-Stick: turn; D-pad: weapon groups; A/B/L use; X/R attack; Y run */
        int sxs = axis80(cpx), tx = axis80(csx);
        sy = axis80(cpy);
        if (tx) {
            /* turning with the C-Stick takes the one analog X the N64 pad has: strafe goes digital meanwhile */
            sx = tx;
            turning = 1;
            if (sxs <= -40) b |= N_STRAFEL;
            if (sxs >= 40) b |= N_STRAFER;
        } else if (sxs) {
            sx = sxs;
            b |= N_STRAFE;                  /* analog strafe: X with the strafe modifier */
        }
        if (k & (K_A | K_B | K_L)) b |= N_USE;
        if (k & (K_X | K_R)) b |= N_ATTACK;
        if (k & K_Y) b |= N_RUN;
        if (kd & K_DUP) group_pressed(0);      /* shotguns */
        if (kd & K_DDOWN) group_pressed(2);    /* rocket launcher / chainsaw */
        if (kd & K_DRIGHT) group_pressed(1);   /* chaingun / pistol */
        if (kd & K_DLEFT) group_pressed(3);    /* Unmaker / BFG / plasma */
    } else {
        /* PSX / PSX Alt: D-pad moves and turns, L/R strafe, Circle Pad weapon groups, C-Stick turns,
           A use / B strafe modifier (Alt: swapped), X attack, Y run */
        static int stick_group = -1;
        int g = -1;
        if (k & K_DUP) b |= N_FORWARD;
        if (k & K_DDOWN) b |= N_BACK;
        if (k & K_DLEFT) b |= N_TURNL;
        if (k & K_DRIGHT) b |= N_TURNR;
        if (k & K_L) b |= N_STRAFEL;
        if (k & K_R) b |= N_STRAFER;
        if (k & K_X) b |= N_ATTACK;
        if (k & K_Y) b |= N_RUN;
        if (ctr_scheme == SCHEME_PSX) { if (k & K_A) b |= N_USE; if (k & K_B) b |= N_STRAFE; }
        else { if (k & K_B) b |= N_USE; if (k & K_A) b |= N_STRAFE; }
        sx = axis80(csx);                   /* C-Stick turns (New 3DS) */
        turning = 1;
        /* Circle Pad directions as the four weapon-group buttons (a press when the stick is pushed past half) */
        if (cpy >= 75) g = 0; else if (cpy <= -75) g = 2; else if (cpx >= 75) g = 1; else if (cpx <= -75) g = 3;
        else if (cpx > -40 && cpx < 40 && cpy > -40 && cpy < 40) stick_group = -1;
        if (g >= 0 && g != stick_group) { stick_group = g; group_pressed(g); }
    }

    /* dead: any attack/use respawns (the game takes any button) */
    if (p->playerstate == PST_DEAD && (b & N_ATTACK)) b |= N_USE;

    net_personal(&b, turning ? &sx : NULL);   /* [3DS] wireless: this console's own autorun and sensitivity */
    if (p->playerstate == PST_LIVE) {
        u16 r = weapon_request();
        if (r) b = (u16)((b & ~(N_WPREV | N_WNEXT)) | r);   /* A/B are the group on a request tic */
    } else
        wq_clear();
    pad->button = b;
    pad->stick_x = sx;
    pad->stick_y = sy;
}

/* [3DS] wireless sessions: this console's own autorun and stick sensitivity, applied to its input before it goes out
   (the game then uses neutral values for every player, p_user.c / MP_Sensitivity), so each player's settings are
   their own and never reach another console's simulation */
static void net_personal(u16 *b, s8 *turn)
{
    extern int mp_autorun[MAXPLAYERS], M_SENSITIVITY;
    if (!I_NetSession() || mp_localplayer < 0 || mp_localplayer >= MAXPLAYERS)
        return;
    if (mp_autorun[mp_localplayer])
        *b ^= N_RUN;
    if (turn && *turn) {
        int v = *turn * ((M_SENSITIVITY * 800) / 100 + 233);
        v = (v + (v >= 0 ? 516 : -516)) / 1033;     /* the game multiplies by 1033 (sensitivity 100) */
        if (v == 0) v = (*turn > 0) ? 1 : -1;
        *turn = (s8)v;
    }
}
