/* m_multi.c -- [MP] Multiplayer setup menu (Doom 64 splitscreen mod) */

#include "doomdef.h"
#include "r_local.h"
#include "st_main.h"

extern int  cursorpos, m_vframe1, text_alpha, MenuAnimationTic, itemlines;
extern int  MusVolume;
extern menufunc_t MenuCall;
extern menuitem_t *MenuItem;
extern u8   gamepad_bit_pattern;
extern u32  osMemSize;

extern void M_FadeInStart(void);
extern void M_FadeOutStart(int exitmode);
extern void M_MenuGameDrawer(void);
extern int  M_ButtonResponder(int buttons);
extern void M_SaveMenuData(void);
extern void M_RestoreMenuData(boolean alpha_in);

boolean mp_startgame = false;   /* set when Start Game is chosen; read by M_RunTitle */

enum
{
    MI_MODE, MI_PLAYERS, MI_SPLIT, MI_DMFLAGS, MI_SKILL, MI_BOTS, MI_BOTSKILL,
    MI_EPISODE, MI_MAP, MI_FRAGLIMIT, MI_TIMELIMIT, MI_SETUP, MI_START,
    MI_NUM
};

enum
{
    DF_ITEMRESPAWN, DF_RESPAWNTIME, DF_POWERUPS, DF_WEAPONSTAY, DF_MONSTERS,
    DF_MUTATOR, DF_COLLISION, DF_PARALLEL, DF_SPAWNPROTECT, /* both modes */
    DF_FRIENDLYFIRE, DF_KEEPKEYS,                   /* co-op only (hidden in deathmatch) */
    DF_DMEXIT, DF_SUICIDES, DF_SPAWNFARTHEST, DF_UNMAKER, /* deathmatch only (hidden in co-op) */
    DF_DMWEAPONS, DF_DMPOWERUPS, DF_DMTRIGGERFIX,   /* deathmatch, group "Doom 64 maps" */
    DF_RETURN,
    DF_NUM
};

enum
{
    PS_P1, PS_P2, PS_P3, PS_P4, PS_T1, PS_T2, PS_T3, PS_T4, PS_FPS, PS_RETURN,
    PS_NUM
};

static char *mi_labels[MI_NUM] =
{
    "Game Mode", "Players", "2P Split", "DM Flags", "Difficulty", "Bots", "Bot Skill",
    "Episode", "Map", "Frag Limit", "Time Limit", "Player Setup", "Start Game"
};

static char *df_labels[DF_NUM] =
{
    "Item Respawn", "Item Respawn Time", "Powerups Respawn", "Weapons Stay", "Monsters",
    "Mutator", "Player Collision", "Parallel Scripts", "Spawn Protection",
    "Friendly Fire", "Coop Keep Keys",
    "Allow DM Exit", "Suicides Subtract Frags", "Spawn Farthest", "Unmaker Upgrades",
    "DM Weapons", "DM Powerups", "DM Trigger Fixes", "Return"
};

static char *skillnames[] = { "Be Gentle!", "Bring it on!", "I own Doom!", "Watch me die!", "Nightmare!" };
static char *botskillnames[] = { "Easy", "Normal", "Hard", "Nightmare" };
static char *monsternames[] = { "Off DM, On Coop", "On Both", "Off Both" };
static char *rulenames[] = { "Off", "Deathmatch", "Co-op", "Both" };   /* MPRULE_* */
static int   respawntimes[] = { 10, 15, 30, 60, 120 };
#define NUMRESPAWNTIMES (sizeof(respawntimes)/sizeof(respawntimes[0]))
static int   fraglimits[] = { 0, 5, 10, 15, 20, 30, 50, 100 };
static int   timelimits[] = { 0, 5, 10, 15, 20, 30, 60 };
#define NUMFRAGLIMITS (sizeof(fraglimits)/sizeof(fraglimits[0]))
#define NUMTIMELIMITS (sizeof(timelimits)/sizeof(timelimits[0]))

static int  mm_page;        /* 0 main, 1 dm flags, 2 player setup */
static int  mm_cursor[3];
static char *mm_warning;
static int  mm_warntics;
static int  mm_result;

/*--------------------------------------------------------------------------- */

static boolean M_EpisodeAllowed(int ep)
{
    int need = (mpsettings.mode == gt_deathmatch) ? 1 : 2;
    if (ep < 0 || ep >= nummpepisodes)
        return false;
    return (mpepisodes[ep].flags & need) != 0;
}

static void M_FixEpisodeAndMap(void)
{
    int i;
    mpepisode_t *e;

    if (!M_EpisodeAllowed(mpsettings.episode))
    {
        for (i = 0; i < nummpepisodes; i++)
        {
            if (M_EpisodeAllowed(i)) { mpsettings.episode = i; break; }
        }
    }

    e = &mpepisodes[mpsettings.episode];
    if (mpsettings.map < e->first || mpsettings.map > e->last || !mpmaps[mpsettings.map].valid)
        mpsettings.map = e->first;
}

static void M_CycleEpisode(int dir)
{
    int i, ep = mpsettings.episode;

    for (i = 0; i < nummpepisodes; i++)
    {
        ep += dir;
        if (ep < 0) ep = nummpepisodes - 1;
        if (ep >= nummpepisodes) ep = 0;
        if (M_EpisodeAllowed(ep)) break;
    }
    mpsettings.episode = ep;
    mpsettings.map = mpepisodes[ep].first;
    M_FixEpisodeAndMap();
}

static void M_CycleMap(int dir)
{
    mpepisode_t *e = &mpepisodes[mpsettings.episode];
    int i, m = mpsettings.map;

    for (i = e->first; i <= e->last; i++)
    {
        m += dir;
        if (m < e->first) m = e->last;
        if (m > e->last) m = e->first;
        if (mpmaps[m].valid) break;
    }
    mpsettings.map = m;
}

static int M_IndexOf(int *list, int n, int value)
{
    int i;
    for (i = 0; i < n; i++)
        if (list[i] == value) return i;
    return 0;
}

static int M_Wrap(int v, int lo, int hi)
{
    if (v < lo) return hi;
    if (v > hi) return lo;
    return v;
}

/* DM flags page: rules for the other game mode are not shown (co-op always has exits; friendly fire and keys
   are co-op only). Item Respawn and Weapons Stay apply to both modes, so they show their four-way value. */
static boolean M_FlagHidden(int item)
{
    if (item == DF_FRIENDLYFIRE)
        return mpsettings.mode == gt_deathmatch && !mpsettings.teamplay;   /* co-op and Team Deathmatch */
    if (item == DF_KEEPKEYS)
        return mpsettings.mode == gt_deathmatch;
    if (item == DF_DMEXIT || item == DF_SUICIDES || item == DF_SPAWNFARTHEST || item == DF_UNMAKER || item == DF_DMWEAPONS || item == DF_DMPOWERUPS ||
        item == DF_DMTRIGGERFIX)
        return mpsettings.mode != gt_deathmatch;
    return false;
}

/* [3DS] networked ports (MENU_NETLOBBY): one player per console, each with their own screen and controls. Players is
   the number of consoles in the session (1 = you against bots), there is no split, and Player Setup only has the
   teams (shown in team modes as "Teams"). Hidden rows take no space. */
static boolean M_RowHidden(int page, int item)
{
#ifdef MENU_NETLOBBY
    if (page == 0)
        return item == MI_SPLIT || item == MI_PLAYERS ||    /* the players are the consoles in the session */
               (item == MI_SETUP && !(mpsettings.mode == gt_deathmatch && mpsettings.teamplay));
    if (page == 2)
        return (item >= PS_P1 && item <= PS_P4) || item == PS_FPS;
#endif
    return false;
}

static boolean M_ItemDisabled(int page, int item)
{
    if (M_RowHidden(page, item))
        return true;
#ifdef MENU_NETLOBBY
    if (page == 0 && item == MI_PLAYERS)
        return true;                    /* set by the session */
#endif
    if (page == 0)
    {
        if (item == MI_BOTSKILL) return mpsettings.bots == 0;
        if (item == MI_SPLIT) return mpsettings.numplayers != 2;
        if (item == MI_FRAGLIMIT) return mpsettings.mode != gt_deathmatch;
    }
    else if (page == 2)
    {
        if (item >= PS_T1 && item <= PS_T4)
            return !(mpsettings.mode == gt_deathmatch && mpsettings.teamplay);
    }
    else if (page == 1)
    {
        if (M_FlagHidden(item))
            return true;
        /* respawn time and powerups only matter where items respawn */
        if (item == DF_RESPAWNTIME || item == DF_POWERUPS)
            return mpsettings.itemrespawn == MPRULE_OFF;
        /* Instagib: everyone has the plain Unmaker */
        if (item == DF_UNMAKER)
            return mpsettings.mutator == MU_INSTAGIB;
        /* Capture the Flag: captures score, not frags, and players spawn at their own team's starts */
        if (item == DF_SPAWNFARTHEST || item == DF_SUICIDES)
            return mpsettings.mode == gt_deathmatch && mpsettings.teamplay && mpsettings.ctf;
    }
    return false;
}

static int M_NumItems(int page)
{
    if (page == 1) return DF_NUM;
    if (page == 2) return PS_NUM;
    return MI_NUM;
}

static void M_Warn(char *text)
{
    mm_warning = text;
    mm_warntics = 90;
}

static boolean M_CanStart(void)
{
    int p;
    static char buf[40];

    if (osMemSize < 0x800000)
    {
        M_Warn("Expansion Pak required");
        return false;
    }

    for (p = 0; p < mpsettings.numplayers; p++)
    {
        if (!(gamepad_bit_pattern & (1 << p)))
        {
            sprintf(buf, "Connect controller %d", p + 1);
            M_Warn(buf);
            return false;
        }
    }
    return true;
}

/*--------------------------------------------------------------------------- */

static void M_ChangeValue(int dir, boolean activate)
{
    int item = mm_cursor[mm_page];

    if (mm_page == 0)
    {
        switch (item)
        {
        case MI_MODE:
        {
            /* Deathmatch, Cooperative, Team Deathmatch (a deathmatch with mpsettings.teamplay), Capture the Flag
               (Team Deathmatch with mpsettings.ctf) */
            int m = mpsettings.ctf && mpsettings.teamplay ? 3 : mpsettings.teamplay ? 2 :
                    (mpsettings.mode == gt_coop) ? 1 : 0;
            m = M_Wrap(m + dir, 0, 3);
            mpsettings.mode = (m == 1) ? gt_coop : gt_deathmatch;
            mpsettings.teamplay = (m >= 2);
            mpsettings.ctf = (m == 3);
            M_FixEpisodeAndMap();
            break;
        }
        case MI_PLAYERS:
#ifdef MENU_NETLOBBY
            return;
#endif
            mpsettings.numplayers = M_Wrap(mpsettings.numplayers + dir, 1, 4); /* 1 = skirmish vs bots */
            if (mpsettings.bots > MAXPLAYERS - mpsettings.numplayers)
                mpsettings.bots = MAXPLAYERS - mpsettings.numplayers;
            break;
        case MI_SPLIT:
            mpsettings.split2 ^= 1;
            break;
        case MI_SKILL:
            mpsettings.skill = M_Wrap(mpsettings.skill + dir, sk_baby, sk_nightmare);
            break;
        case MI_BOTS:
            mpsettings.bots = M_Wrap(mpsettings.bots + dir, 0, MAXPLAYERS - mpsettings.numplayers);
            break;
        case MI_BOTSKILL:
            mpsettings.botskill = M_Wrap(mpsettings.botskill + dir, 0, 3);
            break;
        case MI_EPISODE:
            M_CycleEpisode(dir);
            break;
        case MI_MAP:
            M_CycleMap(dir);
            break;
        case MI_FRAGLIMIT:
            if (mpsettings.mode == gt_deathmatch && mpsettings.teamplay && mpsettings.ctf)
                mpsettings.capturelimit = M_Wrap(mpsettings.capturelimit + dir, 0, 100);  /* Capture Limit */
            else
                mpsettings.fraglimit = fraglimits[M_Wrap(M_IndexOf(fraglimits, NUMFRAGLIMITS, mpsettings.fraglimit) + dir, 0, NUMFRAGLIMITS - 1)];
            break;
        case MI_TIMELIMIT:
            mpsettings.timelimit = timelimits[M_Wrap(M_IndexOf(timelimits, NUMTIMELIMITS, mpsettings.timelimit) + dir, 0, NUMTIMELIMITS - 1)];
            break;
        case MI_DMFLAGS:
            if (activate) { mm_page = 1; mm_cursor[1] = 0; S_StartSound(NULL, sfx_pistol); }
            return;
        case MI_SETUP:
            if (activate)
            {
                mm_page = 2;
                mm_cursor[2] = 0;
                while (M_RowHidden(2, mm_cursor[2])) mm_cursor[2]++;
                S_StartSound(NULL, sfx_pistol);
            }
            return;
        case MI_START:
            if (activate)
            {
                if (M_CanStart())
                {
                    S_StartSound(NULL, sfx_pistol);
                    mm_result = ga_exit;
                    mp_startgame = true;
                }
                else
                    S_StartSound(NULL, sfx_oof);
            }
            return;
        }
    }
    else if (mm_page == 1)
    {
        switch (item)
        {
        case DF_ITEMRESPAWN:  mpsettings.itemrespawn = M_Wrap(mpsettings.itemrespawn + dir, MPRULE_OFF, MPRULE_BOTH); break;
        case DF_RESPAWNTIME:
            mpsettings.itemrespawntime = respawntimes[M_Wrap(M_IndexOf(respawntimes, NUMRESPAWNTIMES, mpsettings.itemrespawntime) + dir, 0, NUMRESPAWNTIMES - 1)];
            break;
        case DF_WEAPONSTAY:   mpsettings.weaponstay = M_Wrap(mpsettings.weaponstay + dir, MPRULE_OFF, MPRULE_BOTH); break;
        case DF_KEEPKEYS:     mpsettings.coopkeepkeys ^= 1; break;
        case DF_POWERUPS:     mpsettings.powerupsrespawn ^= 1; break;
        case DF_MONSTERS:     mpsettings.monsters = M_Wrap(mpsettings.monsters + dir, 0, 2); break;
        case DF_DMEXIT:       mpsettings.dmexit ^= 1; break;
        case DF_SUICIDES:     mpsettings.suicidefrags ^= 1; break;
        case DF_DMWEAPONS:    mpsettings.dmweapons ^= 1; break;
        case DF_DMPOWERUPS:   mpsettings.dmpowerups ^= 1; break;
        case DF_DMTRIGGERFIX: mpsettings.dmtriggerfix ^= 1; break;
        case DF_FRIENDLYFIRE: mpsettings.friendlyfire ^= 1; break;
        case DF_MUTATOR:      mpsettings.mutator = M_Wrap(mpsettings.mutator + dir, 0, NUMMUTATORS - 1); break;
        case DF_COLLISION:    mpsettings.playercollision = M_Wrap(mpsettings.playercollision + dir, MPRULE_OFF, MPRULE_BOTH); break;
        case DF_PARALLEL:     mpsettings.parallelmacros ^= 1; break;
        case DF_SPAWNPROTECT: mpsettings.spawnprotect = M_Wrap(mpsettings.spawnprotect + dir, 0, 10); break;
        case DF_SPAWNFARTHEST: mpsettings.spawnfarthest ^= 1; break;
        case DF_UNMAKER:      mpsettings.unmakerlevel = M_Wrap(mpsettings.unmakerlevel + dir, 0, 3); break;
        case DF_RETURN:
            if (activate) { mm_page = 0; S_StartSound(NULL, sfx_pistol); }
            return;
        }
    }
    else
    {
        if (item == PS_RETURN)
        {
            if (activate) { mm_page = 0; S_StartSound(NULL, sfx_pistol); }
            return;
        }
        if (item == PS_FPS)
            mp_showfps ^= 1;
        else if (item >= PS_T1 && item <= PS_T4)
            mpsettings.team[item - PS_T1] = M_Wrap((mpsettings.team[item - PS_T1] & (mpsettings.ctf ? 1 : 3)) + dir, 0,
                                                   mpsettings.ctf ? 1 : NUMTEAMS - 1);   /* CTF: red and blue only */
        else
            mpsettings.preset[item] = M_Wrap(mpsettings.preset[item] + dir, 0, MP_NUMPRESETS - 1);
    }

    S_StartSound(NULL, sfx_switch2);
}

static int M_MultiTicker(void)
{
    unsigned int buttons, oldbuttons;
    int n;

    if ((gamevbls < gametic) && ((gametic & 3) == 0))
        MenuAnimationTic = (MenuAnimationTic + 1) & 7;

    if (mm_warntics > 0)
        mm_warntics--;

    buttons = M_ButtonResponder(ticbuttons[menuplayer]);
    oldbuttons = oldticbuttons[menuplayer] & 0xffff0000;
    n = M_NumItems(mm_page);

    if (mm_result != ga_nothing)
        return mm_result;

#ifdef MENU_TOUCH
    {
        /* [3DS] a touched row: select it; values step back (left third) or forward, the rest activate */
        int tidx, tact = M_TouchAction(&tidx);
        if (tact)
        {
            if (tact == TA_BACK)
            {
                S_StartSound(NULL, sfx_pistol);
                if (mm_page != 0) { mm_page = 0; return ga_nothing; }
                return ga_exit;
            }
            if (tact > 0 && tidx < n && !M_ItemDisabled(mm_page, tidx))
            {
                if (mm_cursor[mm_page] != tidx && tact == TA_SELECT)
                    S_StartSound(NULL, sfx_switch1);
                mm_cursor[mm_page] = tidx;
                if (tact == TA_ACTIVATE)
                    M_ChangeValue(1, true);
                else if (tact == TA_LEFT)
                    M_ChangeValue(-1, false);
                else if (tact == TA_RIGHT)
                    M_ChangeValue(1, false);
            }
            return mm_result;
        }
    }
#endif

    /* back */
#ifdef XPAD
    /* [XPAD] PsyDoomX pad: Back (N64 C-up) also goes back; B already does */
    if (((ticxpad[menuplayer] & XP_ACTIVE) && (buttons & PAD_UP_C) && !(oldbuttons & PAD_UP_C)) ||
        ((buttons & PAD_B) && !(oldbuttons & PAD_B)) ||
#else
    if (((buttons & PAD_B) && !(oldbuttons & PAD_B)) ||
#endif
        ((buttons & PAD_START) && !(oldbuttons & PAD_START) && (mm_page == 0)))
    {
        S_StartSound(NULL, sfx_pistol);
        if (mm_page != 0) { mm_page = 0; return ga_nothing; }
        return ga_exit;
    }

    if (!(buttons & ALL_JPAD))
    {
        m_vframe1 = 0;
    }
    else
    {
        m_vframe1 -= vblsinframe[0];
        if (m_vframe1 <= 0)
        {
            m_vframe1 = 0xf;

            if (buttons & PAD_DOWN)
            {
                do { mm_cursor[mm_page] = M_Wrap(mm_cursor[mm_page] + 1, 0, n - 1); }
                while (M_ItemDisabled(mm_page, mm_cursor[mm_page]));
                S_StartSound(NULL, sfx_switch1);
            }
            else if (buttons & PAD_UP)
            {
                do { mm_cursor[mm_page] = M_Wrap(mm_cursor[mm_page] - 1, 0, n - 1); }
                while (M_ItemDisabled(mm_page, mm_cursor[mm_page]));
                S_StartSound(NULL, sfx_switch1);
            }
            else if (buttons & PAD_RIGHT)
                M_ChangeValue(1, false);
            else if (buttons & PAD_LEFT)
                M_ChangeValue(-1, false);
        }
    }

#ifdef XPAD
    /* [XPAD] PsyDoomX pad: A (N64 C-right) and the right trigger (Z) confirm; N64 A is Y/White there */
    if ((ticxpad[menuplayer] & XP_ACTIVE) ?
        (((buttons & (PAD_RIGHT_C|PAD_Z_TRIG)) && !(oldbuttons & (PAD_RIGHT_C|PAD_Z_TRIG))) ||
         ((buttons & PAD_START) && !(oldbuttons & PAD_START))) :
        (((buttons & PAD_A) && !(oldbuttons & PAD_A)) ||
         ((buttons & PAD_START) && !(oldbuttons & PAD_START))))
#else
    if (((buttons & PAD_A) && !(oldbuttons & PAD_A)) ||
        ((buttons & PAD_START) && !(oldbuttons & PAD_START)))
#endif
    {
        M_ChangeValue(1, true);
    }

    return mm_result;
}

static void M_DrawRow(int y, char *label, char *value, boolean disabled, boolean selected)
{
    int color = disabled ? (text_alpha | 0x60606000) : (text_alpha | 0xffffff00);
    int vcolor = disabled ? (text_alpha | 0x60606000) : (text_alpha | 0xffc04000);

    ST_Message(40, y, label, color);
    if (value && mm_page == 1)
        M_MessageRight(296, y, value, vcolor); /* DM flags: long labels, values right-aligned */
    else if (value)
        ST_Message(170, y, value, vcolor);
    if (selected)
        ST_DrawSymbol(28, y - 1, 78, text_alpha | 0xffffff00);
}

static char *M_OnOff(int v) { return v ? "On" : "Off"; }

static void M_MultiDrawer(void)
{
    char buf[MI_NUM][40];
    char *value;
    int i, y, row, rows, rowh = 10;

    if (mm_page == 0)
    {
#ifdef MENU_NETLOBBY
        ST_DrawString(-1, 20, I_NetSession() ? "Multiplayer" : "Bot Match", text_alpha | 0xc0000000);
#else
        ST_DrawString(-1, 20, "Multiplayer", text_alpha | 0xc0000000);
#endif

        for (i = 0, row = 0; i < MI_NUM; i++)
        {
            if (M_RowHidden(0, i))
                continue;
            value = buf[i];
            buf[i][0] = 0;
            switch (i)
            {
            case MI_MODE:      value = (mpsettings.mode == gt_coop) ? "Cooperative" :
                                       !mpsettings.teamplay ? "Deathmatch" :
                                       mpsettings.ctf ? "Capture the Flag" : "Team Deathmatch"; break;
#ifdef MENU_NETLOBBY
            case MI_PLAYERS:   if (mpsettings.numplayers > 1) sprintf(buf[i], "%d consoles", mpsettings.numplayers);
                               else value = "1 (you vs bots)";
                               break;
#else
            case MI_PLAYERS:   sprintf(buf[i], "%d", mpsettings.numplayers); break;
#endif
            case MI_SPLIT:     value = mpsettings.split2 ? "Vertical" : "Horizontal"; break;
            case MI_DMFLAGS:   value = ">"; break;
            case MI_SKILL:     value = skillnames[mpsettings.skill]; break;
            case MI_BOTS:      if (mpsettings.bots) sprintf(buf[i], "%d", mpsettings.bots); else value = "Off"; break;
            case MI_BOTSKILL:  value = botskillnames[mpsettings.botskill]; break;
            case MI_EPISODE:   value = mpepisodes[mpsettings.episode].name; break;
            case MI_MAP:       sprintf(buf[i], "%d %s", mpsettings.map, MP_MapName(mpsettings.map)); break;
            case MI_FRAGLIMIT:
                if (mpsettings.mode == gt_deathmatch && mpsettings.teamplay && mpsettings.ctf)
                {
                    if (mpsettings.capturelimit) sprintf(buf[i], "%d", mpsettings.capturelimit); else value = "None";
                }
                else if (mpsettings.fraglimit) sprintf(buf[i], "%d", mpsettings.fraglimit); else value = "None";
                break;
            case MI_TIMELIMIT: if (mpsettings.timelimit) sprintf(buf[i], "%d min", mpsettings.timelimit); else value = "None"; break;
            case MI_SETUP:     value = ">"; break;
            case MI_START:     value = NULL; break;
            }
            y = 40 + row * 13 + ((i == MI_START) ? 6 : 0);
            row++;
            M_TOUCHRECT(i, 0, y - 2, SCREEN_WD, y + 11, value && i != MI_DMFLAGS && i != MI_SETUP ? TK_CYCLE : TK_BUTTON);
            M_DrawRow(y, (i == MI_FRAGLIMIT && mpsettings.mode == gt_deathmatch && mpsettings.teamplay &&
                          mpsettings.ctf) ? "Capture Limit" :
#ifdef MENU_NETLOBBY
                          (i == MI_SETUP) ? "Teams" :
#endif
                          mi_labels[i], value, M_ItemDisabled(0, i) && !(i == MI_PLAYERS), mm_cursor[0] == i);
        }
    }
    else if (mm_page == 1)
    {
        ST_DrawString(-1, 16, "DM Flags", text_alpha | 0xc0000000);

        /* rows: 10 px in deathmatch, 9 when the page is that long (team modes: 18 rows), so the last row still
           ends by 212 (CRT overscan) */
        for (i = 0, rows = 0; i < DF_NUM; i++)
            rows += !M_FlagHidden(i);
        rowh = (rows > 17) ? 9 : 10;
        for (i = 0, row = 0; i < DF_NUM; i++)
        {
            if (M_FlagHidden(i))
                continue;
            switch (i)
            {
            case DF_ITEMRESPAWN:  value = rulenames[mpsettings.itemrespawn & 3]; break;
            case DF_RESPAWNTIME:  sprintf(buf[0], "%d s", MP_ItemRespawnTime()); value = buf[0]; break;
            case DF_WEAPONSTAY:   value = rulenames[mpsettings.weaponstay & 3]; break;
            case DF_KEEPKEYS:     value = M_OnOff(mpsettings.coopkeepkeys); break;
            case DF_POWERUPS:     value = M_OnOff(mpsettings.powerupsrespawn); break;
            case DF_MONSTERS:     value = monsternames[mpsettings.monsters]; break;
            case DF_DMEXIT:       value = M_OnOff(mpsettings.dmexit); break;
            case DF_SUICIDES:     value = M_OnOff(mpsettings.suicidefrags); break;
            case DF_DMWEAPONS:    value = M_OnOff(mpsettings.dmweapons); break;
            case DF_DMPOWERUPS:   value = M_OnOff(mpsettings.dmpowerups); break;
            case DF_DMTRIGGERFIX: value = M_OnOff(mpsettings.dmtriggerfix); break;
            case DF_FRIENDLYFIRE: value = M_OnOff(mpsettings.friendlyfire); break;
            case DF_MUTATOR:      value = mu_names[(mpsettings.mutator >= 0 && mpsettings.mutator < NUMMUTATORS) ? mpsettings.mutator : 0]; break;
            case DF_COLLISION:    value = rulenames[mpsettings.playercollision & 3]; break;
            case DF_PARALLEL:     value = M_OnOff(mpsettings.parallelmacros); break;
            case DF_SPAWNPROTECT: if (mpsettings.spawnprotect) sprintf(buf[0], "%d s", mpsettings.spawnprotect);
                                  else sprintf(buf[0], "Off");
                                  value = buf[0]; break;
            case DF_SPAWNFARTHEST: value = M_OnOff(mpsettings.spawnfarthest); break;
            case DF_UNMAKER:      if (mpsettings.unmakerlevel) sprintf(buf[0], "%d", mpsettings.unmakerlevel);
                                  else sprintf(buf[0], "None");
                                  value = buf[0]; break;
            default:              value = NULL; break;
            }
            /* 15 px rows (10 in deathmatch, which has more); the Doom 64 map flags (deathmatch) under their own
               heading */
            if (mpsettings.mode == gt_deathmatch)
                y = 34 + row * rowh + ((i >= DF_DMWEAPONS) ? 10 : 0);
            else
                y = 48 + row * ((rows > 11) ? 13 : 15);   /* co-op: 12 rows end by 212 too */
            row++;
            if (i == DF_DMWEAPONS)
                ST_Message(40, y - 10, "Doom 64 maps", text_alpha | 0xc0000000);
            M_TOUCHRECT(i, 0, y - 1, SCREEN_WD, y + (mpsettings.mode == gt_deathmatch ? rowh - 1 : 13), value ? TK_CYCLE : TK_BUTTON);
            M_DrawRow(y, df_labels[i], value, M_ItemDisabled(1, i), mm_cursor[1] == i);
        }
    }
    else
    {
#ifdef MENU_NETLOBBY
        ST_DrawString(-1, 20, "Teams", text_alpha | 0xc0000000);
#else
        ST_DrawString(-1, 20, "Player Setup", text_alpha | 0xc0000000);
#endif

        for (i = 0, row = 0; i < PS_NUM; i++)
        {
            char label[16];
            /* 15 px rows, a gap before the team rows and before Show FPS */
            int y = 46 + row * 15 + ((i >= PS_T1) ? 5 : 0) + ((i >= PS_FPS) ? 5 : 0);

            if (M_RowHidden(2, i))
                continue;
            row++;

            M_TOUCHRECT(i, 0, y - 2, SCREEN_WD, y + 12, i == PS_RETURN ? TK_BUTTON : TK_CYCLE);
            if (i == PS_RETURN)
            {
                M_DrawRow(y, "Return", NULL, false, mm_cursor[2] == i);
                continue;
            }
            if (i == PS_FPS)
            {
                M_DrawRow(y, "Show FPS", M_OnOff(mp_showfps), false, mm_cursor[2] == i);
                continue;
            }
            if (i >= PS_T1 && i <= PS_T4)
            {
                /* Team Deathmatch: each slot's team (bots play in the slots humans leave free) */
                sprintf(label, "Player %d Team", i - PS_T1 + 1);
                M_DrawRow(y, label, mp_teamshort[MP_Team(i - PS_T1)], M_ItemDisabled(2, i),
                          mm_cursor[2] == i);
                continue;
            }

            sprintf(label, "Player %d", i + 1);
            if (i == 0 && mpsettings.preset[0] == 0)
                sprintf(buf[i], "Options controls");
#ifdef XPAD
            else if (mpsettings.preset[i] == MP_PRESET_XBOX)
                sprintf(buf[i], "Xbox");
#endif
            else if (mpsettings.preset[i] >= 5)
                sprintf(buf[i], "Modern %d", mpsettings.preset[i] - 4);
            else
                sprintf(buf[i], "Preset %d", mpsettings.preset[i] + 1);
            M_DrawRow(y, label, buf[i], false, mm_cursor[2] == i);
        }

        if (mpsettings.mode == gt_deathmatch && mpsettings.teamplay)
            ST_Message(40, 206, "Players wear their team's colour", text_alpha | 0x80808000);
        else
            ST_Message(40, 206, "Colours: green, red, aqua, blue", text_alpha | 0x80808000);
    }

    if (mm_warntics > 0 && mm_warning)
        ST_Message(80, 214, mm_warning, 0xff4040ff);
}

int M_MultiplayerMenu(void)
{
    int exit;

    mp_startgame = false;
    mm_page = 0;
    mm_result = ga_nothing;
    mm_warntics = 0;
    M_FixEpisodeAndMap();
#ifdef MENU_NETLOBBY
    /* one player per console: the session decides how many */
    mpsettings.numplayers = I_NetSession() ? I_NetConsoles() : 1;
    if (mpsettings.bots > MAXPLAYERS - mpsettings.numplayers)
        mpsettings.bots = MAXPLAYERS - mpsettings.numplayers;
    if (M_RowHidden(2, mm_cursor[2]))
        mm_cursor[2] = PS_T1;
#endif

    M_SaveMenuData();

    MenuItem = NULL;
    itemlines = 0;
    MenuCall = M_MultiDrawer;
    cursorpos = 0;

    exit = MiniLoop(M_FadeInStart, M_FadeOutStart, M_MultiTicker, M_MenuGameDrawer);

    if (mp_startgame)
        return ga_exit;

    M_RestoreMenuData(true);
    return ga_nothing;
}

/*=========================================================================== */
/* [MP] per-player pause menu
 *
 * In a splitscreen game (and one human vs bots) Start pauses everyone, as before, but the menu opens inside the
 * pausing player's view and only that player's pad drives it. Every view shows the scores on its left; the other
 * views say who paused. The settings here belong to the pausing player (music volume is shared by everyone) and
 * are saved to EEPROM when the menu closes. Single player, demos and the networked ports' single view keep the
 * original pause menu (see MP_PERPLAYER).
 */
/*=========================================================================== */

boolean mp_pausemenu = false;

enum
{
    PM_RESUME, PM_AUTORUN, PM_CONTROL, PM_STICK, PM_BRIGHT, PM_SOUND, PM_MUSIC, PM_RESTART, PM_QUIT,
    PM_NUM
};

/* at most 7 characters: a quarter-screen view has room for 7 + a 4-character value beside the scores */
static char *pm_labels[PM_NUM] =
{
    "Resume", "Autorun", "Preset", "Stick", "Bright", "Sound", "Music", "Restart", "Quit"
};

char *mp_colornames[MAXPLAYERS] = { "Green", "Red", "Aqua", "Blue" };
int   mp_textcolors[MAXPLAYERS] = { 0x40e04000, 0xff505000, 0x40e0e000, 0x7090ff00 };  /* | alpha */

/* [MP] Team Deathmatch. Players take their team's colour (palette and text); in the scores they are "Player n". */
char *mp_teamnames[NUMTEAMS] = { "Red Team", "Blue Team", "Green Team", "Aqua Team" };
char *mp_teamshort[NUMTEAMS] = { "Red", "Blue", "Green", "Aqua" };
static const int mp_teampal[NUMTEAMS] = { 1, 3, 0, 2 };    /* PALPLAY0..3 are green, red, aqua, blue */

int MP_Team(int p)              { return mpsettings.team[p] & (mpsettings.ctf ? 1 : 3); }   /* CTF: green -> red, aqua -> blue */
int MP_TeamPalette(int team)    { return mp_teampal[team & 3]; }
int MP_TeamColor(int team)      { return mp_textcolors[mp_teampal[team & 3]]; }

int MP_TeamScore(int team)
{
    int p, s = 0;

    for (p = 0; p < MAXPLAYERS; p++)
        if (playeringame[p] && MP_Team(p) == team)
            s += MP_CTF() ? mp_captures[p] : players[p].frags;  /* CTF: captures */
    return s;
}

boolean MP_TeamInGame(int team)
{
    int p;

    for (p = 0; p < MAXPLAYERS; p++)
        if (playeringame[p] && MP_Team(p) == team)
            return true;
    return false;
}

boolean MP_Teammates(int a, int b)
{
    if (a == b)
        return false;
    if (MP_COOP())
        return true;
    return MP_TEAMS() && MP_Team(a) == MP_Team(b);
}

char *MP_PlayerName(int p)
{
    static char names[MAXPLAYERS][12];
#ifdef MENU_NETLOBBY
    /* [3DS] a human player's console profile name (the platform knows each console's in a wireless session) */
    if (p >= 0 && p < MAXPLAYERS && !playerisbot[p])
    {
        const char *n = I_PlayerName(p);
        if (n && n[0])
            return (char *)n;
    }
#endif

    if (!MP_TEAMS())
        return mp_colornames[p];
    sprintf(names[p], "Player %d", p + 1);
    return names[p];
}

int MP_PlayerColor(int p)
{
    return MP_TEAMS() ? MP_TeamColor(MP_Team(p)) : mp_textcolors[p];
}

/* Every splitscreen player has the pause menu in their own view, with their own cursor, at the same time: each
   changes their own settings from their own pad. Resume, Restart and Quit act for everyone. */
static int  pm_cursor[MAXPLAYERS];      /* menu row */
static int  pm_confirm[MAXPLAYERS];     /* row waiting for a second A (Restart / Quit), or -1 */
static int  pm_dirty;                   /* a saved setting changed: write the EEPROM when the menu closes */
static int  pm_vframe[MAXPLAYERS];      /* key repeat */

void M_MPPauseStart(int p)
{
    int i;
    mp_pausemenu = true;
    for (i = 0; i < MAXPLAYERS; i++)
    {
        pm_cursor[i] = PM_RESUME;
        pm_confirm[i] = -1;
        pm_vframe[i] = 0;
    }
    pm_dirty = false;

    MenuItem = NULL;
    itemlines = 0;
    MenuCall = M_MPPauseDrawer;
    cursorpos = 0;
    text_alpha = 255;
    MenuAnimationTic = 0;
}

static int M_MPPauseClose(int exit)
{
    if (pm_dirty)
        I_SaveSettings();
    pm_dirty = false;
    return exit;
}

/* slider: one step per tic while held, like the original Volume / Brightness menus */
static boolean M_MPSlide(int *value, int dir)
{
    int v = *value + dir;
    if (v < 0) v = 0;
    if (v > 100) v = 100;
    if (v == *value)
        return false;
    *value = v;
    pm_dirty = true;
    return true;
}

static void M_MPChange(int p, int item, int dir)
{
    switch (item)
    {
    case PM_AUTORUN:
        mp_autorun[p] ^= 1;
        pm_dirty = true;
        break;
    case PM_CONTROL:
        /* player 1's 0 is 'Options controls' (follows Options > Control Pad), as in Player Setup */
        mpsettings.preset[p] = M_Wrap(mpsettings.preset[p] + dir, 0, MP_NUMPRESETS - 1);
        MP_ApplyPreset(p);
        pm_dirty = true;
        break;
    default:
        return;
    }
    S_StartSound(NULL, sfx_switch2);
}

static int M_MPPausePlayer(int p)
{
    unsigned int buttons, oldbuttons, pressed;
    boolean back, ok;
    int dir;

    buttons = M_ButtonResponder(ticbuttons[p]);
    oldbuttons = M_ButtonResponder(oldticbuttons[p]);
    pressed = buttons & ~oldbuttons;

#ifdef XPAD
    if (ticxpad[p] & XP_ACTIVE)
    {
        /* [XPAD] PsyDoomX pad: B and Back (N64 C-up) go back, A (C-right) and the right trigger (Z) confirm */
        back = (pressed & (PAD_START | PAD_B | PAD_UP_C)) != 0;
        ok = (pressed & (PAD_RIGHT_C | PAD_Z_TRIG)) != 0;
    }
    else
#endif
    {
        back = (pressed & (PAD_START | PAD_B)) != 0;
        ok = (pressed & PAD_A) != 0;
    }

    if (back)
    {
        S_StartSound(NULL, sfx_pistol);
        if (pm_confirm[p] >= 0)
        {
            pm_confirm[p] = -1;
            return ga_nothing;
        }
        return M_MPPauseClose(ga_exit);
    }

    /* sliders: continuous while held left / right */
    dir = (buttons & PAD_RIGHT) ? 1 : (buttons & PAD_LEFT) ? -1 : 0;
    if (dir && !(buttons & (PAD_UP | PAD_DOWN)))
    {
        int *v = NULL;

        switch (pm_cursor[p])
        {
        case PM_STICK:  v = &mp_sensitivity[p]; break;
        case PM_BRIGHT: v = &mp_brightness[p]; break;   /* the view redraws with it at once (MP_UseViewLights) */
        case PM_SOUND:  v = &mp_sfxvolume[p]; break;
        case PM_MUSIC:  v = &MusVolume; break;          /* shared by everyone and by single player */
        }
        if (v)
        {
            if (M_MPSlide(v, dir))
            {
                if (pm_cursor[p] == PM_MUSIC)
                    S_SetMusicVolume(MusVolume);
                if (*v & 1)
                    S_StartSound(NULL, sfx_secmove); /* heard at this player's (new) sound volume */
            }
            return ga_nothing;
        }
    }

    /* cursor and toggles, with key repeat */
    if (!(buttons & ALL_JPAD))
        pm_vframe[p] = 0;
    else
    {
        pm_vframe[p] -= vblsinframe[0];
        if (pm_vframe[p] <= 0)
        {
            pm_vframe[p] = 0xf;
            if (buttons & PAD_DOWN)
            {
                pm_cursor[p] = M_Wrap(pm_cursor[p] + 1, 0, PM_NUM - 1);
                pm_confirm[p] = -1;
                S_StartSound(NULL, sfx_switch1);
            }
            else if (buttons & PAD_UP)
            {
                pm_cursor[p] = M_Wrap(pm_cursor[p] - 1, 0, PM_NUM - 1);
                pm_confirm[p] = -1;
                S_StartSound(NULL, sfx_switch1);
            }
            else if (dir)
                M_MPChange(p, pm_cursor[p], dir);
        }
    }

    if (!ok)
        return ga_nothing;

    switch (pm_cursor[p])
    {
    case PM_RESUME:
        S_StartSound(NULL, sfx_pistol);
        return M_MPPauseClose(ga_exit);
    case PM_AUTORUN:
    case PM_CONTROL:
        M_MPChange(p, pm_cursor[p], 1);
        break;
    case PM_RESTART:
    case PM_QUIT:
        S_StartSound(NULL, sfx_pistol);
        if (pm_confirm[p] != pm_cursor[p])
        {
            pm_confirm[p] = pm_cursor[p]; /* "Restart?" / "Quit?": A again does it, anything else cancels */
            break;
        }
        pm_confirm[p] = -1;
#ifdef MENU_NETLOBBY
        /* [3DS] Quit in a wireless session ends it: the quit runs on the same tic on every console (it is game
           state in the lockstep), so they all go back to local play together, as when the host leaves. Going to
           the title with the session still open left its menus waiting on the session's input. */
        if (pm_cursor[p] == PM_QUIT && I_NetSession())
            I_NetLeave();   /* restarts the game; does not return */
#endif
        return M_MPPauseClose((pm_cursor[p] == PM_RESTART) ? ga_restart : ga_exitdemo);
    }
    return ga_nothing;
}

int M_MPPauseTicker(void)
{
    int p, exit;

    if ((gamevbls < gametic) && ((gametic & 3) == 0))
        MenuAnimationTic = (MenuAnimationTic + 1) & 7;

    for (p = 0; p < MAXPLAYERS; p++)
    {
        if (!playeringame[p] || playerisbot[p])
            continue;
        exit = M_MPPausePlayer(p);
        if (exit != ga_nothing)
            return exit;
    }
    return ga_nothing;
}

/* small-font text right-aligned at x */
void M_MessageRight(int x, int y, char *text, int color)
{
    int len = 0;
    while (text[len])
        len++;
    ST_Message(x - len * 8, y, text, color);
}

/* big-font text centred between x1 and x2 */
static void M_StringCentered(int x1, int x2, int y, char *text, int color)
{
    int w = SCREEN_WD - 2 * ST_GetCenterTextX((byte *)text);
    ST_DrawString(x1 + ((x2 - x1) - w) / 2, y, text, color);
}

/* players in score order: deathmatch by frags (leader first), co-op in player order */
int MP_ScoreOrder(int *order)
{
    int n = 0, i, j, t;

    for (i = 0; i < MAXPLAYERS; i++)
        if (playeringame[i])
            order[n++] = i;
    if (MP_DM())
    {
        for (i = 0; i < n; i++)
            for (j = i + 1; j < n; j++)
                if (players[order[j]].frags > players[order[i]].frags)
                {
                    t = order[i]; order[i] = order[j]; order[j] = t;
                }
    }
    return n;
}

/* Team Deathmatch: the teams that have players, best score first */
int MP_TeamOrder(int *teams)
{
    int n = 0, i, j, t;

    for (i = 0; i < NUMTEAMS; i++)
        if (MP_TeamInGame(i))
            teams[n++] = i;
    for (i = 0; i < n; i++)
        for (j = i + 1; j < n; j++)
            if (MP_TeamScore(teams[j]) > MP_TeamScore(teams[i]))
            {
                t = teams[i]; teams[i] = teams[j]; teams[j] = t;
            }
    return n;
}

/* Team Deathmatch scores: each team ("Red Team" and its frags), then its players ("Player 1" and theirs) */
static int M_MPDrawTeamScores(int x, int y, boolean wide)
{
    int order[MAXPLAYERS], teams[NUMTEAMS], n, nt, i, k, p, t, yy, members;
    int grey = text_alpha | 0x90909000;
    int white = text_alpha | 0xffffff00;
    char buf[16];

    n = MP_ScoreOrder(order);
    nt = MP_TeamOrder(teams);

    if (wide)
    {
        M_MessageRight(x + 112, y, MP_CTF() ? "Caps" : "Frags", grey);
        yy = y + 12;
        for (k = 0; k < nt; k++)
        {
            t = teams[k];
            ST_Message(x, yy, mp_teamnames[t], text_alpha | MP_TeamColor(t));
            sprintf(buf, "%d", MP_TeamScore(t));
            M_MessageRight(x + 112, yy, buf, white);
            yy += 10;
            for (i = 0; i < n; i++)
            {
                p = order[i];
                if (MP_Team(p) != t)
                    continue;
                ST_Message(x + 8, yy, MP_PlayerName(p), grey);
                sprintf(buf, "%d", MP_CTF() ? mp_captures[p] : players[p].frags);
                M_MessageRight(x + 112, yy, buf, grey);
                yy += 10;
            }
            yy += 2;
        }
        return 112;
    }

    /* narrow view: team and its score under it, then "P1 5" per player (left out for a one-player team) */
    ST_Message(x, y, MP_CTF() ? "Caps" : "Frags", grey);
    yy = y + 11;
    for (k = 0; k < nt; k++)
    {
        t = teams[k];
        ST_Message(x, yy, mp_teamshort[t], text_alpha | MP_TeamColor(t));
        sprintf(buf, "%d", MP_TeamScore(t));
        ST_Message(x + 8, yy + 9, buf, white);
        yy += 19;
        for (members = 0, i = 0; i < n; i++)
            members += (MP_Team(order[i]) == t);
        if (members < 2)
            continue;
        for (i = 0; i < n; i++)
        {
            p = order[i];
            if (MP_Team(p) != t)
                continue;
            sprintf(buf, "P%d %d", p + 1, MP_CTF() ? mp_captures[p] : players[p].frags);
            ST_Message(x, yy, buf, grey);
            yy += 9;
        }
        yy += 2;
    }
    return 40;
}

/* co-op wide scores: how far a long (console profile) name pushes the K/I/S columns right. Names are 8 px a
   letter; the colour names (5 letters at most) fit as the columns stand. */
static int M_MPNameShift(void)
{
    int p, len, sh = 0;
    for (p = 0; p < MAXPLAYERS; p++)
    {
        if (!playeringame[p])
            continue;
        for (len = 0; MP_PlayerName(p)[len]; len++) ;
        if (len * 8 - 36 > sh)
            sh = len * 8 - 36;
    }
    return sh;
}

/* the scores, top-left of a view; returns the column width. Deathmatch: frags. Co-op: kills (and items and
   secrets when the view is wide enough). Names in each player's colour. */
static int M_MPDrawScores(int x, int y, boolean wide)
{
    int order[MAXPLAYERS], n, i, p, yy;
    int grey = text_alpha | 0x90909000;
    int white = text_alpha | 0xffffff00;
    boolean dm = MP_DM();
    char buf[16];

    if (MP_TEAMS())
        return M_MPDrawTeamScores(x, y, wide);

    n = MP_ScoreOrder(order);

    if (wide)
    {
        /* one line per player: name, BOT, then the numbers. Co-op: the K/I/S columns move right for a long
           (console profile) name; deathmatch has room for one up to the frag column. */
        int sh = dm ? 0 : M_MPNameShift();
        if (dm)
            M_MessageRight(x + 112, y, "Frags", grey);
        else
        {
            M_MessageRight(x + sh + 64, y, "K", grey);
            M_MessageRight(x + sh + 88, y, "I", grey);
            M_MessageRight(x + sh + 112, y, "S", grey);
        }
        yy = y + 12;
        for (i = 0; i < n; i++, yy += 10)
        {
            p = order[i];
            ST_Message(x, yy, MP_PlayerName(p), text_alpha | mp_textcolors[p]);
            if (playerisbot[p] && dm)
                ST_Message(x + 44, yy, "BOT", grey);
            if (dm)
            {
                sprintf(buf, "%d", players[p].frags);
                M_MessageRight(x + 112, yy, buf, white);
            }
            else
            {
                sprintf(buf, "%d", players[p].killcount);
                M_MessageRight(x + sh + 64, yy, buf, white);
                sprintf(buf, "%d", players[p].itemcount);
                M_MessageRight(x + sh + 88, yy, buf, white);
                sprintf(buf, "%d", players[p].secretcount);
                M_MessageRight(x + sh + 112, yy, buf, white);
            }
        }
        return 112 + sh;
    }

    /* narrow view: the name, and the number under it */
    ST_Message(x, y, dm ? "Frags" : "Kills", grey);
    yy = y + 11;
    for (i = 0; i < n; i++, yy += 19)
    {
        p = order[i];
        ST_Message(x, yy, MP_PlayerName(p), text_alpha | mp_textcolors[p]);
        sprintf(buf, "%d", dm ? players[p].frags : players[p].killcount);
        ST_Message(x + 8, yy + 9, buf, white);
    }
    return 40;
}

static void M_MPPauseView(int view, int x, int y, int w, int h)
{
    int ml, mr, mt, mb, left, top, right, bottom;
    int colw, mx, mw, rowh, i, ry, color, preset, p, len;
    boolean wide;
    char buf[8], *value, *label;

    /* CRT overscan: as the HUD, keep clear of the screen edges */
    ml = (x <= 0) ? 16 : 4;
    mr = (x + w >= SCREEN_WD) ? 16 : 4;
    mt = (y <= 0) ? 12 : 4;
    mb = (y + h >= SCREEN_HT) ? 14 : 4;
    left = x + ml;
    top = y + mt;
    right = x + w - mr;
    bottom = y + h - mb;
    wide = (w >= 240);

    /* one view (a player with bots): the status bar's message line (y 20, pickups and the killfeed, wrapped to
       the screen) stays up while paused, so the scores and the menu start below it: room for two lines, more
       when the message is longer. Split views hide their messages while paused. */
    if (MP_NumViews() == 1)
    {
        int lines = 2;
        player_t *pl = MP_LocalPlayer();
        if (enable_messages && pl->message && pl->messagetic > 0)
        {
            char wrapped[160];
            int n = 1;
            MP_WrapText(wrapped, sizeof(wrapped), pl->message, (SCREEN_WD - 40) / 8);
            for (i = 0; wrapped[i]; i++)
                if (wrapped[i] == '\n')
                    n++;
            if (n > lines)
                lines = n;
        }
        if (top < 20 + lines * 9 + 6)
            top = 20 + lines * 9 + 6;
    }

    colw = M_MPDrawScores(left, top, wide);
    mx = left + colw + 12;      /* the menu cursor goes in the gap */
    p = view;   /* each view's player has their own menu */
    (void)len;

    /* the view's player's menu, right of the scores: a block about 100 px wide, centred in wide views */
    mw = right - mx;
    if (mw > 104)
    {
        mx += (mw - 104) / 2;
        mw = 104;
    }
    rowh = (h >= 200) ? 14 : 9;

    M_StringCentered(mx, mx + mw, top, "Pause", text_alpha | 0xc0000000);

    for (i = 0; i < PM_NUM; i++)
    {
        ry = top + 20 + i * rowh;
        value = NULL;
        label = pm_labels[i];
        color = text_alpha | 0xffffff00;

        switch (i)
        {
        case PM_AUTORUN:
            value = mp_autorun[p] ? "On" : "Off";
            break;
        case PM_CONTROL:
            preset = mpsettings.preset[p];
            if (p == 0 && preset == 0)
                value = "Opt";
            else
            {
#ifdef XPAD
                if (preset == MP_PRESET_XBOX)
                    sprintf(buf, "Xbox");
                else
#endif
                if (preset >= 5)
                    sprintf(buf, "Mod%d", preset - 4);
                else
                    sprintf(buf, "Def%d", preset + 1);
                value = buf;
            }
            break;
        case PM_STICK:  value = buf; sprintf(buf, "%d", mp_sensitivity[p]); break;
        case PM_BRIGHT: value = buf; sprintf(buf, "%d", mp_brightness[p]); break;
        case PM_SOUND:  value = buf; sprintf(buf, "%d", mp_sfxvolume[p]); break;
        case PM_MUSIC:  value = buf; sprintf(buf, "%d", MusVolume); break;
        case PM_RESTART:
        case PM_QUIT:
            if (pm_confirm[p] == i)
            {
                label = (i == PM_RESTART) ? "Restart?" : "Quit?";
                color = text_alpha | 0xff404000;
            }
            break;
        }

        ST_Message(mx, ry, label, color);
        if (value)
            M_MessageRight(mx + mw, ry, value, text_alpha | 0xffc04000);
        if (i == pm_cursor[p])
            ST_DrawSymbol(mx - 10, ry - 1, 78, text_alpha | 0xffffff00);
    }
}

void M_MPPauseDrawer(void)
{
    int v, n, x, y, w, h;

    n = MP_NumViews();
    for (v = 0; v < n; v++)
    {
        MP_GetViewRect(v, &x, &y, &w, &h);
        M_MPPauseView(v, x, y, w, h);
    }
}

#ifdef MENU_TOUCH
/* [3DS] paused in multiplayer: the scores fill the top screen (the pause menu is on the touch screen) */
void M_MPScoreboard(void)
{
    int w = 112 + ((MP_DM() || MP_TEAMS()) ? 0 : M_MPNameShift());   /* the wide score block's width */
    ST_DrawString(-1, 20, "Paused", text_alpha | 0xc0000000);
    M_MPDrawScores((SCREEN_WD - w) / 2, 50, true);
}
#endif
