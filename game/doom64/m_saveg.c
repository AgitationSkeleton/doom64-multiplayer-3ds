/* m_saveg.c -- [3DS] the Save Game / Load Game slot screen (SAVEGAMES ports)
 *
 * Eight slots, each showing the map, skill and level time of its save (or Empty). A or a tap picks a slot, B, START
 * or the touch Back button returns; saving over a used slot asks first. Opened from the title menu (Load Game) and
 * the single player pause menu (Save Game, Load Game). The game state itself is written and read in p_saveg.c.
 */
#include "doomdef.h"
#include "st_main.h"

#ifdef SAVEGAMES

extern void M_FadeInStart(void);
extern void M_FadeOutStart(int exitmode);
extern void M_MenuGameDrawer(void);
extern int  M_ButtonResponder(int buttons);
extern void M_SaveMenuData(void);
extern void M_RestoreMenuData(boolean alpha_in);
extern int  M_MenuTicker(void);
extern void M_MenuTitleDrawer(void);
extern char *MenuText[];
extern menuitem_t Menu_Overwrite[2];

#define SL_Y0       42          /* first slot row */
#define SL_H        19          /* slot row height (two lines of small text) */
#define SL_RETURN   SAVESLOTS   /* row id of Return */
#define SL_RETURNY  200

static int          sl_save;            /* 1 saving, 0 loading */
static int          sl_cursor;
static int          sl_last;            /* the slot used last (the cursor starts there) */
static saveinfo_t   sl_info[SAVESLOTS];
static char         *sl_note;           /* a short note under the slots (a save that failed) */

static void M_SlotsRead(void)
{
    int i;

    for (i = 0; i < SAVESLOTS; i++)
        P_ReadSaveInfo(i, &sl_info[i]);
}

static void M_SlotsStart(void)
{
    M_SlotsRead();
    sl_cursor = sl_last;
    sl_note = NULL;
    M_FadeInStart();
}

static void M_SlotsStop(int exit)
{
    /* back to the menu: fade out; into the game (saved, or loading): no fade, the game takes over */
    if (exit == ga_exit)
        M_FadeOutStart(8);
}

/* saving over a used slot: Yes / No (Menu_Quit style). 1 = yes */
static int M_ConfirmOverwrite(void)
{
    int exit;

    M_SaveMenuData();
    MenuItem = Menu_Overwrite;
    itemlines = 2;
    MenuCall = M_MenuTitleDrawer;
    cursorpos = 1;      /* No */
    exit = MiniLoop(M_FadeInStart, M_FadeOutStart, M_MenuTicker, M_MenuGameDrawer);
    M_RestoreMenuData(true);
    return exit == 5;   /* Yes (M_MenuTicker case 20) */
}

static int M_SlotsActivate(int row)
{
    saveinfo_t *in;

    if (row == SL_RETURN)
    {
        S_StartSound(NULL, sfx_pistol);
        return ga_exit;
    }
    if (row < 0 || row >= SAVESLOTS)
        return ga_nothing;
    in = &sl_info[row];

    if (sl_save)
    {
        if (in->used != 0)
        {
            S_StartSound(NULL, sfx_pistol);
            if (!M_ConfirmOverwrite())
                return ga_nothing;
        }
        if (!P_SaveGame(row))
        {
            S_StartSound(NULL, sfx_oof);
            sl_note = (saveg_lasterror == 1) ? "This game cannot be saved here." : "The save could not be written.";
            return ga_nothing;
        }
        sl_last = row;
        S_StartSound(NULL, sfx_pistol);
        players[0].message = "Game Saved.";
        players[0].messagetic = MSGTICS;
        return ga_completed;
    }

    if (in->used != 1 || !G_LoadGame(row))
    {
        S_StartSound(NULL, sfx_oof);
        if (in->used == -1)
            sl_note = "This save cannot be read.";
        return ga_nothing;
    }
    sl_last = row;
    S_StartSound(NULL, sfx_pistol);
    return ga_warped;
}

static int M_SlotsTicker(void)
{
    unsigned int buttons, oldbuttons;

    if ((gamevbls < gametic) && ((gametic & 3) == 0))
        MenuAnimationTic = (MenuAnimationTic + 1) & 7;

    buttons = M_ButtonResponder(ticbuttons[menuplayer]);
    oldbuttons = oldticbuttons[menuplayer] & 0xffff0000;

#ifdef MENU_TOUCH
    {
        int tidx, tact = M_TouchAction(&tidx);
        if (tact)
        {
            if (tact == TA_BACK)
                return M_SlotsActivate(SL_RETURN);
            if (tact > 0 && tidx >= 0 && tidx <= SL_RETURN)
            {
                sl_cursor = tidx;
                if (tact == TA_SELECT)
                {
                    S_StartSound(NULL, sfx_switch1);
                    return ga_nothing;
                }
                return M_SlotsActivate(tidx);
            }
            return ga_nothing;
        }
    }
#endif

    if (((buttons & PAD_B) && !(oldbuttons & PAD_B)) ||
        ((buttons & PAD_START) && !(oldticbuttons[menuplayer] & PAD_START)))
        return M_SlotsActivate(SL_RETURN);

    if (!(buttons & ALL_JPAD))
        m_vframe1 = 0;
    else
    {
        m_vframe1 -= vblsinframe[0];
        if (m_vframe1 <= 0)
        {
            m_vframe1 = 0xf;
            if (buttons & PAD_DOWN)
            {
                sl_cursor = (sl_cursor >= SL_RETURN) ? 0 : sl_cursor + 1;
                S_StartSound(NULL, sfx_switch1);
            }
            else if (buttons & PAD_UP)
            {
                sl_cursor = (sl_cursor <= 0) ? SL_RETURN : sl_cursor - 1;
                S_StartSound(NULL, sfx_switch1);
            }
        }
    }

    if ((buttons & (ALL_BUTTONS & ~PAD_B)) && ((buttons ^ oldbuttons) & (ALL_BUTTONS & ~PAD_B)))
        return M_SlotsActivate(sl_cursor);

    return ga_nothing;
}

static void M_SlotsDrawer(void)
{
    char buf[48];
    saveinfo_t *in;
    int i, y, secs, color;

    ST_DrawString(-1, 20, sl_save ? "Save Game" : "Load Game", text_alpha | 0xc0000000);

    for (i = 0; i < SAVESLOTS; i++)
    {
        in = &sl_info[i];
        y = SL_Y0 + i * SL_H;
        color = (i == sl_cursor) ? 0xffffff00 : 0xc0c0c000;

        sprintf(buf, "%d", i + 1);
        ST_Message(40, y, buf, text_alpha | 0xc0000000);

        if (in->used == 1)
        {
            D_strncpy(buf, in->name[0] ? in->name : "Unknown map", 26);
            buf[26] = 0;
            ST_Message(56, y, buf, text_alpha | color);

            secs = in->tics / TICRATE;
            if (secs >= 100 * 60 * 60)
                secs = 100 * 60 * 60 - 1;
            if (secs >= 60 * 60)
                sprintf(buf, "%d:%2.2d:%2.2d", secs / 3600, (secs / 60) % 60, secs % 60);
            else
                sprintf(buf, "%2.2d:%2.2d", secs / 60, secs % 60);
            ST_Message(304 - D_strlen(buf) * 8, y, buf, text_alpha | color);

            if (in->skill >= 0 && in->skill <= 4)
                sprintf(buf, "%s  Health %d%%", MenuText[15 + in->skill], in->health);
            else
                sprintf(buf, "Health %d%%", in->health);
            ST_Message(56, y + 9, buf, text_alpha | 0x80808000);
        }
        else
            ST_Message(56, y, (in->used < 0) ? "Unreadable" : "Empty", text_alpha | 0x60606000);

        M_TOUCHRECT(i, 0, y - 2, SCREEN_WD, y + SL_H - 2, TK_BUTTON);

        if (i == sl_cursor)
            ST_DrawSymbol(24, y - 1, 78, text_alpha | 0xffffff00);
    }

    if (sl_note)
        ST_Message(160 - D_strlen(sl_note) * 4, SL_Y0 + SAVESLOTS * SL_H + 1, sl_note, text_alpha | 0xff404000);

    ST_DrawString(-1, SL_RETURNY, MenuText[6], text_alpha | 0xc0000000);
    M_TOUCHRECT(SL_RETURN, 0, SL_RETURNY - 3, SCREEN_WD, SL_RETURNY + 17, TK_BUTTON);
    if (sl_cursor == SL_RETURN)
        ST_DrawSymbol(83, SL_RETURNY - 9, MenuAnimationTic + 70, text_alpha | 0xffffff00);
}

/* the slot screen. ga_exit: back; ga_completed: saved; ga_warped: a save is ready to load (G_LoadPending) */
int M_SaveSlotsMenu(int save)
{
    int exit;

    sl_save = save;
    M_SaveMenuData();

    MenuItem = NULL;
    itemlines = 0;
    MenuCall = M_SlotsDrawer;
    cursorpos = 0;

    exit = MiniLoop(M_SlotsStart, M_SlotsStop, M_SlotsTicker, M_MenuGameDrawer);

    M_RestoreMenuData(exit == ga_exit);
    return exit;
}

#endif /* SAVEGAMES */
