#ifndef X_INPUT_SCRIPT_H
#define X_INPUT_SCRIPT_H
#include <ultra64.h>
int  xis_load(const char *text);                                 /* returns number of lines */
int  xis_active(void);
void xis_apply(int frame, OSContPad pads[4], u8 *present);       /* OR scripted buttons into pads */
int  xis_touch(int frame, int *x, int *y);                       /* scripted stylus (TOUCH=x,y) this frame */

/* x_touch.c (MENU_TOUCH) */
void x_touch_frame_end(void);
int  x_touch_pad(int down, int x, int y);
void x_touch_apply(OSContPad *pad, int w);
int  x_touch_rects(int *out, int max);
int  x_touch_menu_up(void);
int  x_touch_back_shown(void);
int  x_touch_menu_button_shown(void);
#endif
