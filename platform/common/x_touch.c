/*
 * x_touch.c - touch-screen menus (MENU_TOUCH): turns a stylus position into the game's touch pad word.
 *
 * The menu drawers register the rows a finger can hit (I_TouchRect, called while they draw). The menus are drawn in
 * the same 320x240 coordinates on the top screen and on the 3DS bottom screen, so the rows registered while a frame
 * is drawn are the ones on screen. At the end of the frame they become the hit list for the next touch.
 *
 * A touch is decided when the stylus goes down: the row (and for value rows the action, by where on the row it
 * landed) is fixed until it is lifted, so a tap that opens another menu does not also hit a row of the new one.
 * Sliders take their direction from the stylus while it is held. The game acts on taps once (M_TouchAction).
 *
 * There are no on-screen Back or Menu buttons: B, Select and Start are Back in menus and Start pauses.
 */
#include <string.h>
#include "doomdef.h"
#include "plat.h"
#include "x_platform.h"

#define MAXRECTS 64

typedef struct { short idx, x0, y0, x1, y1, kind; } TRect;

static TRect cur[MAXRECTS], hit[MAXRECTS];
static int ncur, nhit;
static int was_down;
static int held_word;           /* the touch word while the stylus stays down (0: none) */
static int held_kind = -1;      /* the row's kind (sliders follow the stylus) */
static int held_button;         /* Back / Menu: a pad button held while the stylus stays down */

extern menufunc_t MenuCall;
extern menuitem_t *MenuItem;
extern menuitem_t Menu_Title[];
extern void M_MenuTitleDrawer(void);

void I_TouchRect(int idx, int x0, int y0, int x1, int y1, int kind)
{
    int i;
    for (i = 0; i < ncur; i++)
        if (cur[i].idx == idx) return;          /* drawn twice in a frame (top and bottom screen) */
    if (ncur >= MAXRECTS) return;
    cur[ncur].idx = (short)idx;
    cur[ncur].x0 = (short)x0; cur[ncur].y0 = (short)y0;
    cur[ncur].x1 = (short)x1; cur[ncur].y1 = (short)y1;
    cur[ncur].kind = (short)kind;
    ncur++;
}

/* once per presented frame, after drawing */
void x_touch_frame_end(void)
{
    /* a frame that drew no menu rows keeps the last ones while a menu is up (the 3DS draws its touch screen every
       other frame on Old 3DS, and the menus are drawn there only) */
    if (ncur || !MenuCall) {
        memcpy(hit, cur, sizeof(TRect) * ncur);
        nhit = ncur;
    }
    ncur = 0;
}

int x_touch_rects(int *out, int max)    /* for the bottom-screen overlay: x0 y0 x1 y1 kind per row */
{
    int i;
    for (i = 0; i < nhit && i < max; i++) {
        out[i * 5 + 0] = hit[i].x0; out[i * 5 + 1] = hit[i].y0;
        out[i * 5 + 2] = hit[i].x1; out[i * 5 + 3] = hit[i].y1; out[i * 5 + 4] = hit[i].kind;
    }
    return i;
}

int x_touch_menu_up(void) { return MenuCall != NULL; }

/* a menu below the title menu is up: the Back button is shown */
int x_touch_back_shown(void)
{
    if (!MenuCall) return 0;
    return !(MenuCall == M_MenuTitleDrawer && MenuItem == Menu_Title);
}

/* during play (no menu): the Menu button */
int x_touch_menu_button_shown(void) { return !MenuCall && mp_inlevel && !mp_attract && !demoplayback && gamemap != 33; }

int x_touch_in_back(int x, int y)   { return x < 88 && y >= 210; }
int x_touch_in_menu(int x, int y)   { return x >= 244 && y < 26; }

static int word(int idx, int act) { return (int)(PAD_TOUCH | ((unsigned)act << 8) | (unsigned)(idx & 0xff)); }

/* Per frame: the stylus state -> what the local pad should carry. Returns 0, a touch word (PAD_TOUCH set), or pad
   button bits (PAD_START) to OR in. */
int x_touch_pad(int down, int x, int y)
{
    int i;
    if (!down) {
        was_down = 0;
        held_word = 0;
        held_kind = -1;
        held_button = 0;
        return 0;
    }
    if (!was_down) {
        was_down = 1;
        held_word = 0;
        held_kind = -1;
        held_button = 0;
        {   /* (no Back or Menu buttons: B/Select/Start are Back, Start pauses) */
            for (i = nhit - 1; i >= 0; i--) {   /* last registered wins (drawn on top) */
                TRect *r = &hit[i];
                int w = r->x1 - r->x0, act;
                if (x < r->x0 || x >= r->x1 || y < r->y0 || y >= r->y1) continue;
                switch (r->kind) {
                case TK_CYCLE:  act = (x < r->x0 + w / 3) ? TA_LEFT : TA_RIGHT; break;
                case TK_CYCLE3: act = (x < r->x0 + w / 3) ? TA_LEFT : (x >= r->x1 - w / 3) ? TA_RIGHT : TA_ACTIVATE; break;
                case TK_SELECT: act = TA_SELECT; break;
                case TK_SLIDER: act = TA_SLIDE_L; break;
                default:        act = TA_ACTIVATE; break;
                }
                held_word = word(r->idx, act);
                held_kind = r->kind;
                break;
            }
        }
    }
    if (held_kind == TK_SLIDER)
        held_word = word(held_word & 0xff, x < SCREEN_WD / 2 ? TA_SLIDE_L : TA_SLIDE_R);
    if (held_word) return held_word;
    return held_button;
}

/* put x_touch_pad's result into pad 0 */
void x_touch_apply(OSContPad *pad, int w)
{
    if (!w) return;
    if (w & PAD_TOUCH) {
        pad->button = (u16)(PAD_TOUCH >> 16);
        pad->stick_x = (s8)((w >> 8) & 0xff);
        pad->stick_y = (s8)(w & 0xff);
    } else {
        pad->button |= (u16)((unsigned)w >> 16);
    }
}
