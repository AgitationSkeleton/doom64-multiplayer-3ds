/* m_lobby.c -- [3DS] Host Game / Join Game screens for the networked ports (MENU_NETLOBBY)
 *
 * The platform runs the network (I_Lobby*); this file only shows it and takes the player's choices, from the pad or
 * the touch screen. When the session starts, the platform restarts the game on every console, so nothing here has to
 * hand state over: the game comes back at the Multiplayer menu (I_NetFreshSession, m_main.c).
 */
#include "doomdef.h"
#include "st_main.h"

#ifdef MENU_NETLOBBY

extern void M_FadeInStart(void);
extern void M_FadeOutStart(int exitmode);
extern void M_MenuGameDrawer(void);
extern int  M_ButtonResponder(int buttons);
extern void M_SaveMenuData(void);
extern void M_RestoreMenuData(boolean alpha_in);

static int lb_host;             /* 1 hosting, 0 joining */
static int lb_cursor;
static lobbyinfo_t lb;

#define ROW_Y0   56
#define ROW_H    16
#define ROW_START 100           /* row ids past the list */
#define ROW_CANCEL 101

/* the rows on screen, top to bottom: list entries (ids 0..), then the actions */
static int M_LobbyRows(int *ids)
{
    int n = 0, i;

    if (lb.state == LOBBY_SEARCHING)
        for (i = 0; i < lb.count; i++) ids[n++] = i;
    if (lb.state == LOBBY_HOSTING)
        ids[n++] = ROW_START;
    ids[n++] = ROW_CANCEL;
    return n;
}

static int M_LobbyRowY(int row, int nlist)
{
    /* list rows from ROW_Y0; the action rows below the slot list (4 rows) or the host list */
    if (row < nlist)
        return ROW_Y0 + row * ROW_H;
    return 140 + (row - nlist) * 20;
}

static void M_LobbyStartTicker(void)
{
    lb_cursor = 0;
    D_memset(&lb, 0, sizeof(lb));
    if (!I_LobbyOpen(lb_host))
        lb.state = LOBBY_FAILED;
    M_FadeInStart();
}

static void M_LobbyStop(int exit)
{
    M_FadeOutStart(8);
}

static int M_LobbyActivate(int id)
{
    if (id == ROW_CANCEL)
    {
        S_StartSound(NULL, sfx_pistol);
        I_LobbyClose();
        return ga_exit;
    }
    if (id == ROW_START)
    {
        if (lb.count < 2)
        {
            S_StartSound(NULL, sfx_oof);
            return ga_nothing;
        }
        S_StartSound(NULL, sfx_pistol);
        I_LobbyStart();                 /* restarts the game on every console; does not return */
        return ga_nothing;
    }
    if (lb.state == LOBBY_SEARCHING && id < lb.count)
    {
        if (!lb.usable[id])
        {
            S_StartSound(NULL, sfx_oof);
            return ga_nothing;
        }
        S_StartSound(NULL, sfx_pistol);
        I_LobbyJoin(id);
    }
    return ga_nothing;
}

static int M_LobbyTicker(void)
{
    unsigned int buttons, oldbuttons;
    int ids[LOBBY_MAX + 2], n, nlist;

    if ((gamevbls < gametic) && ((gametic & 3) == 0))
        MenuAnimationTic = (MenuAnimationTic + 1) & 7;

    if (lb.state != LOBBY_FAILED)
        I_LobbyPoll(&lb);           /* a guest whose host starts never comes back from here */

    n = M_LobbyRows(ids);
    nlist = (lb.state == LOBBY_SEARCHING) ? lb.count : 0;
    if (lb_cursor >= n)
        lb_cursor = n - 1;

    buttons = M_ButtonResponder(ticbuttons[menuplayer]);
    oldbuttons = oldticbuttons[menuplayer] & 0xffff0000;

#ifdef MENU_TOUCH
    {
        int tidx, tact = M_TouchAction(&tidx);
        if (tact)
        {
            if (tact == TA_BACK)
                return M_LobbyActivate(ROW_CANCEL);
            if (tact > 0)
            {
                int r;
                for (r = 0; r < n; r++)
                    if (ids[r] == tidx)
                    {
                        lb_cursor = r;
                        return M_LobbyActivate(tidx);
                    }
            }
            return ga_nothing;
        }
    }
#endif

    if (((buttons & PAD_B) && !(oldbuttons & PAD_B)) || ((buttons & PAD_START) && !(oldticbuttons[menuplayer] & PAD_START) && lb.state != LOBBY_HOSTING))
        return M_LobbyActivate(ROW_CANCEL);

    if (!(buttons & ALL_JPAD))
        m_vframe1 = 0;
    else
    {
        m_vframe1 -= vblsinframe[0];
        if (m_vframe1 <= 0)
        {
            m_vframe1 = 0xf;
            if ((buttons & PAD_DOWN) && lb_cursor < n - 1) { lb_cursor++; S_StartSound(NULL, sfx_switch1); }
            else if ((buttons & PAD_UP) && lb_cursor > 0) { lb_cursor--; S_StartSound(NULL, sfx_switch1); }
        }
    }

    if ((buttons & PAD_A) && !(oldbuttons & PAD_A))
        return M_LobbyActivate(ids[lb_cursor]);
    if (lb.state == LOBBY_HOSTING && (buttons & PAD_START) && !(oldticbuttons[menuplayer] & PAD_START))
        return M_LobbyActivate(ROW_START);

    (void)nlist;
    return ga_nothing;
}

static void M_LobbyDrawer(void)
{
    int ids[LOBBY_MAX + 2], n, nlist, r, y, i, color;
    char buf[48];

    ST_DrawString(-1, 20, lb_host ? "Host Game" : "Join Game", text_alpha | 0xc0000000);

    n = M_LobbyRows(ids);
    nlist = (lb.state == LOBBY_SEARCHING) ? lb.count : 0;

    switch (lb.state)
    {
    case LOBBY_HOSTING:
    case LOBBY_JOINED:
        for (i = 0; i < 4; i++)
        {
            y = ROW_Y0 + i * ROW_H;
            if (i < lb.count)
            {
                sprintf(buf, "%d  %s%s", i + 1, lb.name[i], (i == lb.you) ? "  (you)" : "");
                ST_Message(60, y, buf, text_alpha | 0xffffff00);
            }
            else
            {
                sprintf(buf, "%d  -", i + 1);
                ST_Message(60, y, buf, text_alpha | 0x60606000);
            }
        }
        if (lb.state == LOBBY_JOINED)
            ST_Message(60, 124, "Waiting for the host to start", text_alpha | 0x80808000);
        else
            ST_Message(60, 124, lb.count < 2 ? "Waiting for players to join" : "Bots can fill the empty slots",
                       text_alpha | 0x80808000);
        break;
    case LOBBY_SEARCHING:
        if (!lb.count)
            ST_Message(60, ROW_Y0, "Searching for games...", text_alpha | 0x80808000);
        for (i = 0; i < lb.count; i++)
        {
            y = ROW_Y0 + i * ROW_H;
            sprintf(buf, "%-12s %d/4%s", lb.name[i], lb.players[i], lb.usable[i] ? "" : "  unavailable");
            ST_Message(60, y, buf, lb.usable[i] ? (text_alpha | 0xffffff00) : (text_alpha | 0x60606000));
        }
        break;
    case LOBBY_JOINING:
        ST_Message(60, ROW_Y0, "Joining...", text_alpha | 0x80808000);
        break;
    case LOBBY_OFF:
        break;                          /* (the first frame, before the first poll) */
    case LOBBY_FAILED:
    default:
        ST_Message(60, ROW_Y0, lb.message[0] ? lb.message : "Local wireless is not available", text_alpha | 0xff404000);
        break;
    }

    for (r = 0; r < n; r++)
    {
        y = M_LobbyRowY(r, nlist);
        if (ids[r] == ROW_START)
        {
            color = (lb.count >= 2) ? (text_alpha | 0xc0000000) : (text_alpha | 0x40404000);
            ST_DrawString(-1, y, "Start Game", color);
            M_TOUCHRECT(ROW_START, 0, y - 3, SCREEN_WD, y + 17, TK_BUTTON);
        }
        else if (ids[r] == ROW_CANCEL)
        {
            ST_DrawString(-1, y, (lb.state == LOBBY_JOINED) ? "Leave" : (lb.state == LOBBY_FAILED) ? "Return" : "Cancel",
                          text_alpha | 0xc0000000);
            M_TOUCHRECT(ROW_CANCEL, 0, y - 3, SCREEN_WD, y + 17, TK_BUTTON);
        }
        else
            M_TOUCHRECT(ids[r], 0, y - 3, SCREEN_WD, y + 13, TK_BUTTON);

        if (r == lb_cursor)
        {
            if (ids[r] >= ROW_START)
                ST_DrawSymbol(60, y - 9, MenuAnimationTic + 70, text_alpha | 0xffffff00);
            else
                ST_DrawSymbol(48, y - 1, 78, text_alpha | 0xffffff00);
        }
    }
}

int M_LobbyMenu(int host)
{
    int exit;

    lb_host = host;
    M_SaveMenuData();

    MenuItem = NULL;
    itemlines = 0;
    MenuCall = M_LobbyDrawer;
    cursorpos = 0;

    exit = MiniLoop(M_LobbyStartTicker, M_LobbyStop, M_LobbyTicker, M_MenuGameDrawer);

    M_RestoreMenuData(true);
    return ga_nothing;
}

#endif /* MENU_NETLOBBY */
