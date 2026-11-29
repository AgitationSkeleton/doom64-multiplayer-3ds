/*
 * x_input_script.c - scripted pad input for automated tests (host --input FILE, Xbox D:\input.txt).
 * Lines: "FROM TO PAD BUTTONS..." (presented-frame numbers, inclusive). Buttons: A B Z L R START CU CD CL CR DU DD
 * DL DR SX=n SY=n TOUCH=x,y (stylus on the touch screen, MENU_TOUCH ports). A script also keeps pad 0 "connected" so the game passes its controller check.
 */
#include <string.h>
#include <stdlib.h>
#include <stdio.h>
#include "x_input_script.h"

typedef struct { int from, to, pad; u16 buttons; s8 sx, sy; short tx, ty; } InputLine;
static InputLine lines[1024];
static int nlines;

int xis_active(void) { return nlines > 0; }

int xis_load(const char *text)
{
    char line[512];
    const char *p = text;
    nlines = 0;
    while (*p && nlines < 1024) {
        int len = 0, n = 0;
        InputLine *l = &lines[nlines];
        char *tok;
        while (p[len] && p[len] != '\n') len++;
        if (len > 510) len = 510;
        memcpy(line, p, len);
        line[len] = 0;
        p += len;
        if (*p == '\n') p++;
        if (line[0] == '#' || line[0] == 0 || line[0] == '\r') continue;
        memset(l, 0, sizeof(*l));
        if (sscanf(line, "%d %d %d %n", &l->from, &l->to, &l->pad, &n) < 3) continue;
        for (tok = strtok(line + n, " \t\r"); tok; tok = strtok(NULL, " \t\r")) {
            if (!strcmp(tok, "A")) l->buttons |= CONT_A;
            else if (!strcmp(tok, "B")) l->buttons |= CONT_B;
            else if (!strcmp(tok, "Z")) l->buttons |= CONT_G;
            else if (!strcmp(tok, "L")) l->buttons |= CONT_L;
            else if (!strcmp(tok, "R")) l->buttons |= CONT_R;
            else if (!strcmp(tok, "START")) l->buttons |= CONT_START;
            else if (!strcmp(tok, "CU")) l->buttons |= CONT_E;
            else if (!strcmp(tok, "CD")) l->buttons |= CONT_D;
            else if (!strcmp(tok, "CL")) l->buttons |= CONT_C;
            else if (!strcmp(tok, "CR")) l->buttons |= CONT_F;
            else if (!strcmp(tok, "DU")) l->buttons |= CONT_UP;
            else if (!strcmp(tok, "DD")) l->buttons |= CONT_DOWN;
            else if (!strcmp(tok, "DL")) l->buttons |= CONT_LEFT;
            else if (!strcmp(tok, "DR")) l->buttons |= CONT_RIGHT;
            else if (!strncmp(tok, "SX=", 3)) l->sx = (s8)atoi(tok + 3);
            else if (!strncmp(tok, "SY=", 3)) l->sy = (s8)atoi(tok + 3);
            else if (!strncmp(tok, "TOUCH=", 6)) {
                char *c = strchr(tok, ',');
                l->tx = (short)(atoi(tok + 6) + 1);   /* stored +1: 0 means no touch */
                l->ty = (short)(c ? atoi(c + 1) : 0);
            }
        }
        nlines++;
    }
    return nlines;
}

void xis_apply(int frame, OSContPad pads[4], u8 *present)
{
    int i;
    if (!nlines) return;
    *present |= 1;
    for (i = 0; i < nlines; i++) {
        InputLine *l = &lines[i];
        if (frame >= l->from && frame <= l->to && l->pad >= 0 && l->pad < 4) {
            *present |= 1 << l->pad;
            pads[l->pad].button |= l->buttons;
            if (l->sx) pads[l->pad].stick_x = l->sx;
            if (l->sy) pads[l->pad].stick_y = l->sy;
        }
    }
}

/* the scripted stylus for this frame, if any */
int xis_touch(int frame, int *x, int *y)
{
    int i;
    for (i = 0; i < nlines; i++) {
        InputLine *l = &lines[i];
        if (frame >= l->from && frame <= l->to && l->tx) { *x = l->tx - 1; *y = l->ty; return 1; }
    }
    return 0;
}
