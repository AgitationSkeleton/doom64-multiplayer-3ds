/* d_attract.c -- [MP] attract mode: live bot deathmatches instead of the recorded demos.
 *
 * Each attract step that used to play DEMO1LMP..DEMO3LMP runs a 4-bot deathmatch on a random map from the
 * attract pool, seen through one bot's eyes. When the followed bot is fragged, the camera moves to whoever
 * fragged it. No HUD is drawn, as in the stock demos. There is no frag limit: each match lasts as long as
 * the stock demo it replaces (read from that demo lump: MAP03 ~66.7 s, MAP09 ~42.1 s, MAP17 ~69.6 s). Any
 * button on any pad goes to the menu, as a demo did.
 *
 * Settings isolation: the match runs on a temporary copy of mpsettings (restored afterwards), never saves
 * settings (mp_indemo), and never reads or writes the player's key layout or autorun.
 * Without the Expansion Pak (bots and multiplayer need it) the stock demos play instead.
 * See docs/ATTRACT_BOTMATCH_PLAN.md.
 */

#include "doomdef.h"

extern u32 osMemSize;
extern int rndindex, prndindex;

boolean mp_attract = false;

/* Episodes (MPINFO titles) the attract matches draw their maps from. Add "Brutal Doom 64 DM" here to include
   those maps when the patched ROM has them; episodes missing from MPINFO are skipped. */
static char *attract_episodes[] =
{
    "LIMEWAR",
    NULL
};

#define ATTRACT_DEFTIME     (60 * TICRATE)  /* if the demo lump can't be measured */
#define ATTRACT_SWITCH      (TICRATE)       /* show the death for a second before following the killer */

static u32 at_seed;
static int at_tics, at_length, at_switchtic, at_follow;

static int A_Rand(int n)
{
    at_seed = at_seed * 1103515245u + 12345u;
    return (int)((at_seed >> 16) % (u32)n);
}

/* case-insensitive full-string compare (D_strncasecmp is case-sensitive despite its name) */
static boolean A_SameName(char *a, char *b)
{
    int ca, cb;
    do
    {
        ca = *a++; cb = *b++;
        if (ca >= 'a' && ca <= 'z') ca -= 32;
        if (cb >= 'a' && cb <= 'z') cb -= 32;
        if (ca != cb)
            return false;
    } while (ca);
    return true;
}

static int A_PickMap(void)
{
    int pool[MAXMPMAPS];
    int count = 0, e, m;
    char **name;

    for (name = attract_episodes; *name; name++)
    {
        for (e = 0; e < nummpepisodes; e++)
        {
            if (!A_SameName(mpepisodes[e].name, *name))
                continue;
            if (!(mpepisodes[e].flags & 1)) /* deathmatch episodes only */
                continue;
            for (m = mpepisodes[e].first; m <= mpepisodes[e].last && m < MAXMPMAPS; m++)
                if (m > 0 && mpmaps[m].valid && count < MAXMPMAPS)
                    pool[count++] = m;
        }
    }

    if (count == 0)
        return -1;
    return pool[A_Rand(count)];
}

static void A_Start(void)
{
    P_Start();
    /* P_Start clears the random indexes (demo determinism); a live match should differ every time */
    prndindex = A_Rand(256);
    rndindex = A_Rand(256);
}

static void A_Stop(int exit)
{
    P_Stop(exit);
}

static int A_Ticker(void)
{
    player_t *pl;
    int p, exit;

    /* any button on any pad: to the menu, like a demo */
    for (p = 0; p < MAXPLAYERS; p++)
    {
        if (I_GetPadData(p) & (ALL_JPAD | ALL_BUTTONS))
            return ga_exit;
    }

    exit = P_Ticker();
    at_tics++;

    if (at_tics >= at_length)
        return ga_exitdemo;

    /* follow whoever fragged the bot we are watching */
    pl = &players[at_follow];
    if (pl->playerstate == PST_DEAD)
    {
        if (at_switchtic == 0)
            at_switchtic = at_tics + ATTRACT_SWITCH;
        else if (at_tics >= at_switchtic)
        {
            if (pl->attacker && pl->attacker->player && pl->attacker->player != pl &&
                playeringame[PLAYERNUM(pl->attacker->player)])
            {
                at_follow = PLAYERNUM(pl->attacker->player);
                mp_localplayer = at_follow;
            }
            at_switchtic = 0;
        }
    }
    else
        at_switchtic = 0;

    return ga_nothing;
}

static void A_Drawer(void)
{
    P_Drawer();
}

/* Length in tics of a stock demo: words up to the one that presses START (which ends a demo), minus the
   2 words the original reads on its first two zero-vblank frames without running a tic. */
static int A_DemoLength(char *demoname)
{
    int *buf, words, i, len = ATTRACT_DEFTIME;
    int lump = W_CheckNumForName(demoname, 0x7fffffff, 0xFFFFFFFF);

    if (lump < 0)
        return len;
    buf = Z_Alloc(16000, PU_STATIC, NULL);
    W_ReadLump(lump, buf, dec_d64);
    words = (16000 / 4) - 14;
    for (i = 0; i < words; i++)
    {
        if (buf[14 + i] & PAD_START)
        {
            len = i - 2;
            break;
        }
    }
    Z_Free(buf);
    return (len > TICRATE) ? len : ATTRACT_DEFTIME;
}

/* One attract step: a bot match, or the stock demo without the Expansion Pak (or with no map in the pool). */
int D_RunBotMatch(char *demoname, int demomap)
{
    mpsettings_t saved;
    int savedlocal, map, exit;

    at_seed ^= osGetCount();

    if (osMemSize < 0x800000)
        return D_RunDemo(demoname, sk_medium, demomap);
    map = A_PickMap();
    if (map < 0)
        return D_RunDemo(demoname, sk_medium, demomap);

    at_length = A_DemoLength(demoname);
    saved = mpsettings;
    savedlocal = mp_localplayer;

    mpsettings.mode = gt_deathmatch;
    mpsettings.numplayers = 0;
    mpsettings.bots = MAXPLAYERS;
    mpsettings.botskill = A_Rand(4);
    mpsettings.itemrespawn = MPRULE_DM;
    mpsettings.weaponstay = MPRULE_DM;
    mpsettings.powerupsrespawn = false;
    mpsettings.itemrespawntime = 30;
    mpsettings.monsters = MPMON_DEFAULT;
    mpsettings.fraglimit = 0;
    mpsettings.dmexit = false;        /* exits never end a match early (MiniLoop ignores them anyway; this also
                                         keeps exit switches from animating) */
    mpsettings.suicidefrags = true;
    mpsettings.dmweapons = true;      /* the Doom 64 map flags at their defaults */
    mpsettings.dmpowerups = true;
    mpsettings.dmtriggerfix = true;
    mpsettings.parallelmacros = true;   /* the v7 flags at their defaults too */
    mpsettings.playercollision = MPRULE_BOTH;
    mpsettings.spawnfarthest = false;
    mpsettings.unmakerlevel = 0;
    mpsettings.teamplay = false;
    mpsettings.mutator = MU_NONE;       /* attract matches are always plain deathmatch */
    mpsettings.ctf = false;
    mpsettings.timelimit = 0;
    mpsettings.skill = sk_medium;
    mpsettings.map = map;

    mp_attract = true;
    mp_indemo = true;

    G_InitNew(sk_medium, map, gt_deathmatch);
    G_DoLoadLevel();

    at_tics = at_switchtic = 0;
    at_follow = A_Rand(MAXPLAYERS);
    mp_localplayer = at_follow;
    I_DebugLog("[d64ss] attract: map %d botskill %d following %d for %d tics", map, mpsettings.botskill, at_follow, at_length);

    exit = MiniLoop(A_Start, A_Stop, A_Ticker, A_Drawer);

    mp_localplayer = savedlocal;
    mp_attract = false;
    mp_indemo = false;
    mpsettings = saved;
    MP_ClearGame();

    /* free all tags except the PU_STATIC tag */
    Z_FreeTags(mainzone, ~PU_STATIC);

    return exit;
}
