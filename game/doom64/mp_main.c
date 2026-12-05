/* mp_main.c -- [MP] splitscreen multiplayer: game setup, spawning, rules, map table, viewports, HUD
 *
 * Part of the Doom 64 splitscreen mod (built on DOOM64-RE by [GEC], GPL-3).
 */

#include "doomdef.h"
#include "p_local.h"
#include "r_local.h"
#include "st_main.h"

/*============================================================================ */
/* state */
/*============================================================================ */

gametype_t  netgame = gt_single;
boolean     playeringame[MAXPLAYERS] = { true, false, false, false };
boolean     playerisbot[MAXPLAYERS];
int         numhumans = 1;
int         menuplayer = 0;
int         mp_viewnum = 0;
player_t   *mp_viewplayer = NULL;
int         mp_localplayer = -1;    /* [LOCAL] see mp_main.h */

mapthing_t  deathmatchstarts[MAXDMSTARTS];
int         numdmstarts;
boolean     playerstartset[MAXPLAYERS];
int         mp_levelstarttic;
int         mp_fragwinner = -1;
int          mp_leveltic;    /* tics since the level started (mp_ctf.c uses it too) */
static int   mp_obitlock[MAXPLAYERS];   /* killfeed: mp_leveltic until which pickup messages wait (MP_Obituary) */

int vp_x = 0, vp_y = 0, vp_w = SCREEN_WD, vp_h = SCREEN_HT;
int mp_viewproj = 0;    /* the current view's projection: 0 normal, 1 wide (320x120), 2 tall (160x240) */

mpsettings_t mpsettings =
{
    gt_deathmatch,  /* mode */
    2,              /* numplayers */
    0,              /* bots: off by default */
    1,              /* botskill */
    MPRULE_DM,      /* itemrespawn: deathmatch only (PSX Doom) */
    MPRULE_BOTH,    /* weaponstay: deathmatch and co-op (PSX Doom: always in co-op) */
    false,          /* powerupsrespawn */
    MPMON_DEFAULT,  /* monsters: off DM, on coop */
    true,           /* friendlyfire (coop) */
    0,              /* fraglimit */
    0,              /* timelimit */
    sk_medium,      /* skill */
    0,              /* episode */
    1,              /* map */
#ifdef XPAD
    { MP_PRESET_XBOX, MP_PRESET_XBOX, MP_PRESET_XBOX, MP_PRESET_XBOX }, /* [Xbox] control presets: Xbox */
#else
    { 6, 6, 6, 6 }, /* control presets: Modern 2; player 1 switches to 0 (= follow Options > Control Pad) once
                       that menu changes the layout */
#endif
    0,              /* 2-player split: horizontal */
    true,           /* dmexit: deathmatch exits end the level */
    true,           /* suicidefrags: deaths not caused by another player cost a frag */
    true,           /* dmweapons: extra deathmatch weapons on the Doom 64 maps */
    true,           /* dmpowerups: extra deathmatch powerups on the Doom 64 maps */
    true,           /* dmtriggerfix: deathmatch trigger fixes on the Doom 64 maps */
    30,             /* itemrespawntime: seconds. PSX Doom: 30 (its "120 * TICRATE" counts 60 Hz vblanks) */
    true,           /* coopkeepkeys: co-op players keep their keys on respawn */
    true,           /* parallelmacros: level scripts can run side by side */
    MPRULE_BOTH,    /* playercollision: players block each other in both modes */
    false,          /* spawnfarthest: deathmatch spawns at a random start */
    0,              /* unmakerlevel: no demon artifacts in deathmatch */
    false,          /* teamplay */
    { TEAM_RED, TEAM_BLUE, TEAM_RED, TEAM_BLUE },  /* teams */
    MU_NONE,        /* mutator */
    false,          /* ctf */
    5,              /* capturelimit */
    0               /* spawnprotect: off */
};

/* [MP] per-player options (pause menu); defaults match the global Options defaults */
int mp_sensitivity[MAXPLAYERS] = { 0, 0, 0, 0 };
int mp_brightness[MAXPLAYERS] = { 0, 0, 0, 0 };
int mp_sfxvolume[MAXPLAYERS] = { 80, 80, 80, 80 };

mpmapinfo_t mpmaps[MAXMPMAPS];
mpepisode_t mpepisodes[MAXMPEPISODES];
int         nummpepisodes;

extern int  ActualConfiguration[13];
extern int  DefaultConfiguration[MP_NUMPRESETS][13];
extern int  ConfgNumb;
extern int  M_SENSITIVITY, SfxVolume, brightness, infraredFactor;
int mp_autorun[MAXPLAYERS];
int sp_autorun = 0;
boolean mp_indemo = false;
static int  mpconfigs[MAXPLAYERS][13];

extern mobj_t  *checkthing;
extern fixed_t  testx, testy;
extern int      testflags;
extern fixed_t  testradius;
extern boolean  PB_CheckPosition(void);
extern void     G_PlayerReborn(int player);
extern void     P_SpawnPlayerAt(int playernum, mapthing_t *spot);
extern Mtx      R_ProjectionMatrix;
extern Mtx      R_ProjectionMatrixWide;
extern Mtx      R_ProjectionMatrixTall;
extern Mtx      R_ProjectionMatrixWS;
extern Mtx      R_ModelMatrix;
extern Vp       vid_viewport;

static int mp_palplay3 = -2;    /* lump number of PALPLAY3 (blue), -1 if absent */

boolean mp_inlevel = false;     /* true between P_Start and P_Stop (bots only think in a level) */
int mp_showfps = false;         /* Player Setup option: frame rate counter */
int mp_dbgsnd[4];  /* test harness: camera owner, last listener owner, listener-not-player0 count, sounds */
int mp_debug[MAXPLAYERS * 4];   /* per player: x, y, health, state<<16|bot route length (test harness) */

/*============================================================================ */
/* map table (MPINFO lump) */
/*============================================================================ */

static int MP_ParseInt(char **pp)
{
    char *p = *pp;
    int v = 0, neg = 0;

    while (*p == ' ' || *p == '\t') p++;
    if (*p == '-') { neg = 1; p++; }
    while (*p >= '0' && *p <= '9') { v = v * 10 + (*p - '0'); p++; }
    *pp = p;
    return neg ? -v : v;
}

static void MP_ParseString(char **pp, char *out, int max)
{
    char *p = *pp;
    int n = 0;

    while (*p == ' ' || *p == '\t') p++;
    if (*p == '"')
    {
        p++;
        while (*p && *p != '"' && *p != '\n')
        {
            if (n < max - 1) out[n++] = *p;
            p++;
        }
        if (*p == '"') p++;
    }
    else
    {
        while (*p && *p != ' ' && *p != '\t' && *p != '\n' && *p != '\r')
        {
            if (n < max - 1) out[n++] = *p;
            p++;
        }
    }
    out[n] = 0;
    *pp = p;
}

static boolean MP_Keyword(char **pp, char *kw)
{
    char *p = *pp;
    int i;

    while (*p == ' ' || *p == '\t') p++;
    for (i = 0; kw[i]; i++)
    {
        char c = p[i];
        if (c >= 'A' && c <= 'Z') c += 32;
        if (c != kw[i]) return false;
    }
    if (p[i] != ' ' && p[i] != '\t' && p[i] != 0 && p[i] != '\r' && p[i] != '\n')
        return false;
    *pp = p + i;
    return true;
}

static void MP_AddEpisode(char *name, int first, int last, int flags)
{
    mpepisode_t *e;

    if (nummpepisodes >= MAXMPEPISODES)
        return;
    e = &mpepisodes[nummpepisodes++];
    D_strncpy(e->name, name, sizeof(e->name) - 1);
    e->name[sizeof(e->name) - 1] = 0;
    e->first = first;
    e->last = last;
    e->flags = flags;
}

void MP_InitMapInfo(void)
{
    int i, lump, size;
    char *text, *p, *end, *line;
    char buf[40];

    D_memset(mpmaps, 0, sizeof(mpmaps));
    nummpepisodes = 0;

    /* the original campaign */
    for (i = 1; i <= TOTALMAPS; i++)
    {
        D_strncpy(mpmaps[i].name, MapInfo[i].name, sizeof(mpmaps[i].name) - 1);
        mpmaps[i].music = MapInfo[i].MusicSeq;
        mpmaps[i].next = (i < TOTALMAPS) ? i + 1 : 0;
        mpmaps[i].valid = true;
    }
    MP_AddEpisode("Doom 64", 1, 28, 3);
    MP_AddEpisode("Secret Levels", 29, 32, 3);

    lump = W_CheckNumForName("MPINFO", 0x7fffffff, 0xFFFFFFFF);
    if (lump < 0)
        return;

    size = W_LumpLength(lump);
    text = Z_Malloc(size + 1, PU_STATIC, NULL);
    W_ReadLump(lump, text, dec_none);
    text[size] = 0;

    p = text;
    end = text + size;
    while (p < end)
    {
        line = p;
        while (p < end && *p != '\n') p++;
        if (p < end) *p++ = 0;

        while (*line == ' ' || *line == '\t') line++;
        if (*line == '#' || *line == 0 || *line == '\r')
            continue;

        if (MP_Keyword(&line, "episode"))
        {
            int first, last, flags;
            MP_ParseString(&line, buf, sizeof(buf));
            first = MP_ParseInt(&line);
            last = MP_ParseInt(&line);
            flags = 3;
            while (*line == ' ' || *line == '\t') line++;
            if (MP_Keyword(&line, "dm")) flags = 1;
            else if (MP_Keyword(&line, "coop")) flags = 2;
            MP_AddEpisode(buf, first, last, flags);
        }
        else if (MP_Keyword(&line, "map"))
        {
            int num = MP_ParseInt(&line);
            mpmapinfo_t *m;

            if (num <= 0 || num >= MAXMPMAPS)
                continue;

            m = &mpmaps[num];
            MP_ParseString(&line, m->name, sizeof(m->name));
            /* only maps that are in the WAD: a data build without a pack (an older or partial build) must not offer
               them, or picking one ends in W_GetNumForName's I_Error */
            {
                char ln[8];
                ln[0] = 'M'; ln[1] = 'A'; ln[2] = 'P';
                ln[3] = '0' + (char)(num / 10); ln[4] = '0' + (char)(num % 10); ln[5] = 0;
                m->valid = W_CheckNumForName(ln, 0x7fffffff, 0xFFFFFFFF) != -1;
            }
            m->next = 0;
            m->secret = 0;
            if (m->music == 0) m->music = 96;

            while (*line)
            {
                if (MP_Keyword(&line, "music")) m->music = MP_ParseInt(&line);
                else if (MP_Keyword(&line, "next")) m->next = MP_ParseInt(&line);
                else if (MP_Keyword(&line, "secret")) m->secret = MP_ParseInt(&line);
                else line++;
            }
        }
    }

    Z_Free(text);

    /* episodes whose maps are all missing are left out */
    for (i = 0; i < nummpepisodes; )
    {
        int m, any = 0;
        for (m = mpepisodes[i].first; m <= mpepisodes[i].last && m < MAXMPMAPS; m++)
            if (m > 0 && mpmaps[m].valid) { any = 1; break; }
        if (any) { i++; continue; }
        I_DebugLog("[d64ss] MPINFO: episode '%s' has none of its maps in the WAD, left out", mpepisodes[i].name);
        for (m = i; m < nummpepisodes - 1; m++)
            mpepisodes[m] = mpepisodes[m + 1];
        nummpepisodes--;
    }
}

char *MP_MapName(int map)
{
    if (map > 0 && map < MAXMPMAPS && mpmaps[map].valid)
        return mpmaps[map].name;
    return "";
}

int MP_MapMusic(int map)
{
    if (map > 0 && map < MAXMPMAPS && mpmaps[map].valid && mpmaps[map].music)
        return mpmaps[map].music;
    return 96;
}

static int MP_EpisodeOf(int map)
{
    int i;
    for (i = 0; i < nummpepisodes; i++)
    {
        if (map >= mpepisodes[i].first && map <= mpepisodes[i].last)
            return i;
    }
    return -1;
}

/* Next map after 'map' for the extended episodes and multiplayer: loops within the episode. */
int MP_NextMap(int map, boolean secret)
{
    int ep, next;

    next = 0;
    if (map > 0 && map < MAXMPMAPS && mpmaps[map].valid)
        next = secret ? mpmaps[map].secret : mpmaps[map].next;

    ep = MP_EpisodeOf(map);
    if (ep >= 0)
    {
        if (next < mpepisodes[ep].first || next > mpepisodes[ep].last || !mpmaps[next].valid)
        {
            next = map + 1;
            if (next > mpepisodes[ep].last || !mpmaps[next].valid)
                next = mpepisodes[ep].first;
        }
    }
    else if (next <= 0 || next >= MAXMPMAPS || !mpmaps[next].valid)
    {
        next = map;
    }

    return next;
}

/*============================================================================ */
/* game setup */
/*============================================================================ */

void MP_ClearGame(void)
{
    int p;

    netgame = gt_single;
    numhumans = 1;
    menuplayer = 0;
    for (p = 0; p < MAXPLAYERS; p++)
    {
        playeringame[p] = (p == 0);
        playerisbot[p] = false;
    }
    BT_DATA[0] = (buttons_t *)ActualConfiguration;
    S_SetSoundVolume(SfxVolume); /* [MP] multiplayer ran the master at full (per-player volumes) */
}

static int mp_coopartifacts;   /* co-op: the demon keys found this game (MP_CoopShare) */

void MP_SetupGame(void)
{
    int p;

    netgame = (mpsettings.mode == gt_coop) ? gt_coop : gt_deathmatch;
    mp_coopartifacts = 0;   /* a new game: no demon keys found yet */

    if (mp_attract)
    {
        /* attract-mode bot match: every slot is a bot with the default layout; no human, no saved config */
        numhumans = 0;
        menuplayer = 0;
        for (p = 0; p < MAXPLAYERS; p++)
        {
            playeringame[p] = true;
            playerisbot[p] = true;
            D_memcpy(mpconfigs[p], DefaultConfiguration[0], sizeof(mpconfigs[p]));
            BT_DATA[p] = (buttons_t *)mpconfigs[p];
            players[p].frags = 0;
        }
        return;
    }

    numhumans = mpsettings.numplayers;
    if (numhumans < 1) numhumans = 1;
    if (numhumans > MAXPLAYERS) numhumans = MAXPLAYERS;
    menuplayer = 0;

    for (p = 0; p < MAXPLAYERS; p++)
    {
        playeringame[p] = (p < numhumans) || (p < numhumans + mpsettings.bots);
        playerisbot[p] = (p >= numhumans) && playeringame[p];

        MP_ApplyPreset(p);

        players[p].frags = 0;
    }

    /* [MP] each player's own sound volume scales the sounds they hear (S_StartSound); the master stays at full */
    S_SetSoundVolume(MP_PERPLAYER() ? 100 : SfxVolume);
}

/* [MP] point player p's buttons at its preset (also used when the pause menu changes it mid-game) */
void MP_ApplyPreset(int p)
{
    int preset;

    if (p == 0 && mpsettings.preset[0] == 0)
    {
        BT_DATA[0] = (buttons_t *)ActualConfiguration;
        return;
    }
    preset = mpsettings.preset[p];
    if (preset < 0 || preset >= MP_NUMPRESETS) preset = 0;
    D_memcpy(mpconfigs[p], DefaultConfiguration[preset], sizeof(mpconfigs[p]));
    BT_DATA[p] = (buttons_t *)mpconfigs[p];
}

#ifdef TEST_RULES
#include "t_rules.c"    /* test builds only (EXTRA_DEFS=-DTEST_RULES=n) */
#endif

/* Called from P_SetupLevel before things are spawned. */
void MP_LevelStart(void)
{
    int p;

    numdmstarts = 0;
    for (p = 0; p < MAXPLAYERS; p++)
    {
        playerstartset[p] = false;
        mp_obitlock[p] = 0;
        players[p].frags = 0;   /* frags count per map (frag limit would otherwise end the next map at once) */

        /* deathmatch: everyone starts each map fresh (health, armor, weapons, ammo), like a respawn */
        if (MP_DM() && playeringame[p])
            players[p].playerstate = PST_REBORN;
    }

    mp_leveltic = 0;
    mp_fragwinner = -1;
    P_ClearDeadPlayers();
#ifdef TEST_RULES
    T_LevelSetup();
#endif
}

/*============================================================================ */
/* spawning */
/*============================================================================ */

static boolean MP_IsPowerup(int type)
{
    switch (type)
    {
    case MT_ITEM_SOULSPHERE:
    case MT_ITEM_MEGASPHERE:
    case MT_ITEM_INVULSPHERE:
    case MT_ITEM_BERSERK:
    case MT_ITEM_INVISSPHERE:
    case MT_ITEM_RADSPHERE:
    case MT_ITEM_AUTOMAP:
    case MT_ITEM_PVIS:
    case MT_ITEM_ARTIFACT1:
    case MT_ITEM_ARTIFACT2:
    case MT_ITEM_ARTIFACT3:
        return true;
    }
    return false;
}

boolean MP_SpawnThingFilter(mapthing_t *mthing, int mobjtype)
{
    boolean monsters;

    /* deathmatch-only extras the map converter adds to the original Doom 64 maps: only in deathmatch, and only
       with their DM flag on (single player and co-op never see them) */
    if (mthing->options & (MTF_DMWEAPON | MTF_DMPOWERUP))
    {
        if (!MP_ACTIVE() || !MP_DM())
            return false;
        if ((mthing->options & MTF_DMWEAPON) && !mpsettings.dmweapons)
            return false;
        if ((mthing->options & MTF_DMPOWERUP) && !mpsettings.dmpowerups)
            return false;
    }

    /* multiplayer-only things (MTF_MULTI: PC Doom's "not in single player" flag, kept by the map converter) */
    if (!MP_ACTIVE())
        return !(mthing->options & MTF_MULTI);

    if (MP_DM() && (mthing->options & MTF_NODEATHMATCH))
        return false;

    if (MP_COOP() && (mthing->options & MTF_NONETGAME))
        return false;

    /* keys are not spawned in deathmatch */
    if (MP_DM() && (mobjinfo[mobjtype].flags & MF_NOTDMATCH))
        return false;

    if (mobjinfo[mobjtype].flags & MF_COUNTKILL)
    {
        if (mpsettings.monsters == MPMON_BOTH)
            monsters = true;
        else if (mpsettings.monsters == MPMON_NONE)
            monsters = false;
        else
            monsters = MP_COOP();

        if (!monsters)
            return false;
    }

    return true;
}

static boolean MP_SpotClear(fixed_t x, fixed_t y)
{
    mobj_t tmp;

    D_memset(&tmp, 0, sizeof(tmp));
    checkthing = &tmp;
    testflags = mobjinfo[MT_PLAYER].flags;
    testradius = mobjinfo[MT_PLAYER].radius;
    testx = x;
    testy = y;
    return PB_CheckPosition();
}

static boolean MP_SpotFree(mapthing_t *spot, int ignore)
{
    int p;
    fixed_t dx, dy;

    for (p = 0; p < MAXPLAYERS; p++)
    {
        if (p == ignore || !playeringame[p] || !players[p].mo || players[p].mo == &emptymobj)
            continue;
        if (players[p].mo->health <= 0)
            continue;
        dx = players[p].mo->x - (spot->x << FRACBITS);
        dy = players[p].mo->y - (spot->y << FRACBITS);
        if (P_AproxDistance(dx, dy) < 64 * FRACUNIT)
            return false;
    }
    return true;
}

/* A player spawning at (x, y) would not overlap a wall, a solid thing or a live player (other than p). */
static boolean MP_SpotOK(int p, int x, int y)
{
    int i;
    fixed_t dx, dy, d = 2 * mobjinfo[MT_PLAYER].radius;
    mobj_t *mo;

    if (!MP_SpotClear(x << FRACBITS, y << FRACBITS))
        return false;
    /* players are also checked by distance: PB_CheckPosition only looks in the blocks the box touches */
    for (i = 0; i < MAXPLAYERS; i++)
    {
        mo = players[i].mo;
        if (i == p || !playeringame[i] || mo == NULL || mo == &emptymobj || mo->health <= 0 || mo->player == NULL)
            continue;
        dx = mo->x - (x << FRACBITS);
        dy = mo->y - (y << FRACBITS);
        if (dx > -d && dx < d && dy > -d && dy < d)
            return false;
    }
    return true;
}

/* Co-op start for player p, as PSX Doom's G_DoReborn: their own start if nobody and nothing stands on it, else
   another player's free start; then (not in PSX) a free spot in a ring around their own start (or player 1's, on
   a map with fewer starts); last resort their own start. Never stomps a teammate (MP_Telefrag skips players in
   co-op). */
static void MP_CoopSpot(int p, mapthing_t *out)
{
    static const int offs[8][2] = {
        { 48, 0 }, { -48, 0 }, { 0, 48 }, { 0, -48 },
        { 48, 48 }, { -48, 48 }, { 48, -48 }, { -48, -48 }
    };
    mapthing_t *base;
    int i, k;

    base = playerstartset[p] ? &playerstarts[p] : &playerstarts[0];
    *out = *base;
    if (playerstartset[p] && MP_SpotOK(p, base->x, base->y))
        return;

    for (i = 0; i < MAXPLAYERS; i++)
    {
        if (i != p && playerstartset[i] && MP_SpotOK(p, playerstarts[i].x, playerstarts[i].y))
        {
            *out = playerstarts[i];
            return;
        }
    }

    for (k = 1; k <= 3; k++)
    {
        for (i = 0; i < 8; i++)
        {
            int x = base->x + offs[(i + p) & 7][0] * k;
            int y = base->y + offs[(i + p) & 7][1] * k;
            if (MP_SpotOK(p, x, y))
            {
                out->x = x;
                out->y = y;
                return;
            }
        }
    }
}

static void MP_DeathmatchSpot(int p, mapthing_t *out)
{
    int i, j, start;

    if (numdmstarts == 0)
    {
        MP_CoopSpot(p, out);
        return;
    }

    /* Spawn Farthest: the free start whose nearest living opponent is farthest away */
    if (mpsettings.spawnfarthest && !MP_CTF())   /* CTF: the team's own starts (below) */
    {
        int best = -1, bestd = -1, d, q, dx, dy, near;
        mobj_t *mo;

        for (j = 0; j < numdmstarts; j++)
        {
            if (!MP_SpotFree(&deathmatchstarts[j], p))
                continue;
            near = 0x7fffffff;
            for (q = 0; q < MAXPLAYERS; q++)
            {
                if (q == p || !playeringame[q] || !(mo = players[q].mo) || mo == &emptymobj || mo->health <= 0 ||
                    MP_Teammates(p, q))
                    continue;
                dx = (mo->x >> FRACBITS) - deathmatchstarts[j].x;
                dy = (mo->y >> FRACBITS) - deathmatchstarts[j].y;
                if (dx < 0) dx = -dx;
                if (dy < 0) dy = -dy;
                d = (dx > dy) ? dx + (dy >> 1) : dy + (dx >> 1);   /* P_AproxDistance, in map units */
                if (d < near)
                    near = d;
            }
            if (near == 0x7fffffff)
                break; /* nobody alive to keep away from: random start below */
            if (near > bestd)
            {
                bestd = near;
                best = j;
            }
        }
        if (j == numdmstarts && best >= 0)
        {
            *out = deathmatchstarts[best];
            return;
        }
    }

    /* Capture the Flag: a free start of the player's own team, else any of the team's */
    if (MP_CTF())
    {
        start = P_Random() % numdmstarts;
        for (i = 0; i < numdmstarts; i++)
        {
            j = (start + i) % numdmstarts;
            if (CTF_StartTeamOk(j, p) && MP_SpotFree(&deathmatchstarts[j], p))
            {
                *out = deathmatchstarts[j];
                return;
            }
        }
        for (i = 0; i < numdmstarts; i++)
        {
            j = (start + i) % numdmstarts;
            if (CTF_StartTeamOk(j, p) && MP_SpotOK(p, deathmatchstarts[j].x, deathmatchstarts[j].y))
            {
                *out = deathmatchstarts[j];
                return;
            }
        }
    }

    /* a start nobody is near (64 units), else one nobody overlaps; last resort a random start, where the spawn
       stomp kills whoever is in the way (uncredited: see MP_Telefrag) */
    start = P_Random() % numdmstarts;
    for (i = 0; i < numdmstarts; i++)
    {
        j = (start + i) % numdmstarts;
        if (MP_SpotFree(&deathmatchstarts[j], p))
        {
            *out = deathmatchstarts[j];
            return;
        }
    }
    for (i = 0; i < numdmstarts; i++)
    {
        j = (start + i) % numdmstarts;
        if (MP_SpotOK(p, deathmatchstarts[j].x, deathmatchstarts[j].y))
        {
            *out = deathmatchstarts[j];
            return;
        }
    }
    *out = deathmatchstarts[start];
}

/* Spawn stomp: kill shootable things overlapping 'thing' (never 'thing' itself). Co-op never stomps a teammate
   (MP_CoopSpot avoids them; if every spot is taken the two overlap, as in PSX Doom). In deathmatch it is the last
   resort when every start is occupied; nobody gains or loses a frag for it (mp_spawnstomp, P_KillMobj). */
boolean mp_spawnstomp = false;

void MP_Telefrag(mobj_t *thing)
{
    mobj_t *m, *next;
    fixed_t size;

    for (m = mobjhead.next; m != &mobjhead; m = next)
    {
        next = m->next;
        if (m == thing || !(m->flags & MF_SHOOTABLE))
            continue;
        if (m->player && !MP_DM())
            continue;
        size = m->radius + thing->radius;
        if (m->x - thing->x < -size || m->x - thing->x > size)
            continue;
        if (m->y - thing->y < -size || m->y - thing->y > size)
            continue;
        mp_spawnstomp = true;
        P_DamageMobj(m, thing, thing, 10000);
        mp_spawnstomp = false;
    }
}

/* Teleport fog 20 units in front of a player who just (re)spawned, as PC/PSX Doom's G_CheckSpot does, so the player
   sees it in their own view. The sound comes from the fog (a world sound for the listener / per-player volume). */
static void MP_SpawnFog(player_t *pl)
{
    mobj_t *mo = pl->mo, *fog;
    int an;

    if (mo == NULL || mo == &emptymobj || demoplayback)
        return;
    an = mo->angle >> ANGLETOFINESHIFT;
    fog = P_SpawnMobj(mo->x + 20 * finecosine[an], mo->y + 20 * finesine[an], mo->z, MT_TELEPORTFOG);
    S_StartSound(fog, sfx_telept);
}

void MP_SpawnPlayers(void)
{
    int p;
    mapthing_t spot;

    for (p = 0; p < MAXPLAYERS; p++)
    {
        if (!playeringame[p])
            continue;

        if (MP_DM())
            MP_DeathmatchSpot(p, &spot);
        else
            MP_CoopSpot(p, &spot);

        P_SpawnPlayerAt(p, &spot);
        MP_SpawnFog(&players[p]); /* level start: every player appears in fog (attract matches too) */
    }

    cameratarget = players[0].mo;
    B_InitLevel();
}

/* [MP] Co-op: a key or demon key one player picks up is everyone's at once (PsyDoom shares keys the same way), so
   nobody has to walk back for it. Demon keys stay the whole game: a death (whatever "Keep Keys" says) or a level
   started dead (a full reset) gives them back. mp_coopartifacts holds the ones found; a new game clears it, and the
   players' own (a loaded save, a password) count too. mp_coopartifacts is defined above MP_SetupGame. */

int MP_CoopArtifacts(void)
{
    int p, a = mp_coopartifacts;
    for (p = 0; p < MAXPLAYERS; p++)
        if (playeringame[p])
            a |= players[p].artifacts;
    return a;
}

void MP_CoopShare(player_t *player, int card, int artflag, const char *what)
{
    static char msg[48];
    int p;
    if (!MP_COOP())
        return;
    mp_coopartifacts |= artflag;
    sprintf(msg, "%.12s %s.", MP_PlayerName(PLAYERNUM(player)), what);
    for (p = 0; p < MAXPLAYERS; p++)
    {
        player_t *o = &players[p];
        if (!playeringame[p] || o == player)
            continue;
        if (card >= 0 && !o->cards[card])
        {
            o->cards[card] = true;
        }
        else if (artflag && !(o->artifacts & artflag))
        {
            o->artifacts |= artflag;
        }
        else
            continue;
        o->bonuscount += 4;   /* p_inter.c BONUSADD: the pickup flash */
        if (!MP_MessageLocked(o))
        {
            o->message = msg;
            o->messagetic = MSGTICS;
        }
    }
}

void MP_CoopRestore(player_t *p)
{
    if (MP_COOP())
        p->artifacts |= MP_CoopArtifacts();
}

/* [MP] Killfeed: a player's death goes to every player's message line, in ZDoom's obituary words (%o the one who
   died, %k the killer; "%k unmade %o" for the Unmaker, which ZDoom has no line for). A CTF announcement holding the
   line takes precedence (CTF_MessageLocked), and one that follows the death in the same tic (the flag dropped)
   replaces it. Deterministic (no P_Random), so every console of a networked game shows the same. */
#define MP_OBITHOLD (TICRATE * 3)          /* a killfeed line keeps pickup messages off the line this long */

/* [MP] Spawn Protection (DM flag, seconds, 0 = off): invulnerable after every (re)spawn, in both modes, until the
   time runs out or the player fires (P_FireWeapon). It is the ordinary invulnerability power, so the holder's
   screen flashes and others see the sprite inverted (r_phase3.c); an invulnerability sphere picked up meanwhile
   takes over (P_GivePower), and firing no longer ends it. */
static boolean mp_spawnprot[MAXPLAYERS];

void MP_SpawnProtect(player_t *p)
{
    int n = PLAYERNUM(p);
    if (!MP_ACTIVE() || mpsettings.spawnprotect <= 0 || mp_attract || n < 0 || n >= MAXPLAYERS)
        return;
    p->powers[pw_invulnerability] = mpsettings.spawnprotect * TICRATE;
    mp_spawnprot[n] = true;
}

void MP_SpawnProtectEnd(player_t *p, boolean keeppower)
{
    int n = PLAYERNUM(p);
    if (n < 0 || n >= MAXPLAYERS || !mp_spawnprot[n])
        return;
    mp_spawnprot[n] = false;
    if (!keeppower)
        p->powers[pw_invulnerability] = 0;
}

boolean MP_MessageLocked(player_t *pl)
{
    int p = PLAYERNUM(pl);
    return CTF_MessageLocked(pl) || (p >= 0 && p < MAXPLAYERS && mp_obitlock[p] > mp_leveltic);
}

static const char *MP_WeaponObit(weapontype_t w)
{
    switch (w)
    {
    case wp_fist:         return "%o chewed on %k's fist.";
    case wp_chainsaw:     return "%o was mowed over by %k's chainsaw.";
    case wp_pistol:       return "%o was tickled by %k's pea shooter.";
    case wp_shotgun:      return "%o chewed on %k's boomstick.";
    case wp_supershotgun: return "%o was splattered by %k's super shotgun.";
    case wp_chaingun:     return "%o was mowed down by %k's chaingun.";
    case wp_missile:      return "%o rode %k's rocket.";
    case wp_plasma:       return "%o was melted by %k's plasma gun.";
    case wp_bfg:          return "%o couldn't hide from %k's BFG.";
    case wp_laser:        return "%k unmade %o.";
    default:              return "%o was killed by %k.";
    }
}

static const char *MP_MonsterObit(mobj_t *source, boolean melee)
{
    switch (source->type)
    {
    case MT_POSSESSED1:  return "%o was killed by a zombieman.";
    case MT_POSSESSED2:  return "%o was shot by a sergeant.";
    case MT_IMP1:        return melee ? "%o was slashed by an imp." : "%o was burned by an imp.";
    case MT_IMP2:        return melee ? "%o was slashed by a nightmare imp." : "%o was burned by a nightmare imp.";
    case MT_DEMON1:      return "%o was bit by a demon.";
    case MT_DEMON2:      return "%o was eaten by a spectre.";
    case MT_CACODEMON:   return melee ? "%o got too close to a cacodemon." : "%o was smitten by a cacodemon.";
    case MT_BRUISER1:    return melee ? "%o was ripped open by a Baron of Hell." : "%o was bruised by a Baron of Hell.";
    case MT_BRUISER2:    return melee ? "%o was gutted by a Hell Knight." : "%o was splayed by a Hell Knight.";
    case MT_SKULL:       return "%o was spooked by a lost soul.";
    case MT_BABY:        return "%o let an arachnotron get them.";
    case MT_MANCUBUS:    return "%o was squashed by a mancubus.";
    case MT_CYBORG:      return "%o was splattered by a cyberdemon.";
    case MT_RESURRECTOR: return "%o was slain by the Mother Demon.";
    default:             return "%o died.";
    }
}

static void MP_ObitFormat(char *out, int size, const char *fmt, int victim, int killer)
{
    int n = 0;
    const char *s;
    while (*fmt && n < size - 1)
    {
        if (fmt[0] == '%' && (fmt[1] == 'o' || fmt[1] == 'k'))
        {
            int who = (fmt[1] == 'o') ? victim : killer;
            s = MP_PlayerName(who);
            if (n < size - 1)
                out[n++] = (char)MSG_PLAYER(who);   /* the name in the player's (team) colour */
            while (*s && n < size - 2)
                out[n++] = *s++;
            out[n++] = MSG_WHITE;
            fmt += 2;
            continue;
        }
        out[n++] = *fmt++;
    }
    out[n] = 0;
}

/* the latest obituary and its short form for the quarter-screen views (MP_DrawHud): "Green killed Red." */
static char mp_obitmsg[80], mp_obitshort[40];

void MP_Obituary(mobj_t *target, mobj_t *inflictor, mobj_t *source, int damage)
{
    char *msg = mp_obitmsg;
    const char *fmt, *sfmt;
    int victim, killer = -1, p;
    sector_t *sec;

    if (!MP_ACTIVE() || !target->player || mp_spawnstomp)
        return;
    victim = PLAYERNUM(target->player);

    if (source && source->player)
    {
        killer = PLAYERNUM(source->player);
        if (killer == victim)
        {
            if (inflictor && inflictor->type == MT_PROP_BARREL)
                fmt = "%o went boom.";
            else if (inflictor && inflictor != source)
                fmt = "%o should have stood back.";   /* own rocket, plasma or BFG */
            else
                fmt = "%o suicides.";
        }
        else if (MP_Teammates(killer, victim))
        {
            static const char *friendly[4] = { "%k mows down a teammate.", "%k seems to need glasses.",
                                               "%k gets a frag for the other team.", "%k loses another friend." };
            fmt = MP_COOP() ? "%k loses another friend." : friendly[gametic & 3];
        }
        else if (inflictor && inflictor == source && damage >= 10000)
            fmt = "%o was telefragged by %k.";
        else if (inflictor && inflictor->type == MT_PROP_BARREL)
            fmt = "%o was killed by %k.";
        else if (inflictor && inflictor->type == MT_PROJ_ROCKET)
            fmt = "%o rode %k's rocket.";
        else if (inflictor && inflictor->type == MT_PROJ_PLASMA)
            fmt = "%o was melted by %k's plasma gun.";
        else if (inflictor && inflictor->type == MT_PROJ_BFG)
            fmt = "%o was splintered by %k's BFG.";
        else
            fmt = MP_WeaponObit(source->player->readyweapon);
    }
    else if (source)
    {
        if (inflictor && inflictor->type == MT_PROP_BARREL)
            fmt = "%o went boom.";
        else
            fmt = MP_MonsterObit(source, inflictor == source);
    }
    else
    {
        sec = target->subsector ? target->subsector->sector : NULL;
        if (sec && (sec->flags & (MS_DAMAGEX5 | MS_DAMAGEX10 | MS_DAMAGEX20)) && target->z <= target->floorz)
            fmt = "%o mutated.";
        else
            fmt = "%o was squished.";
    }

    MP_ObitFormat(msg, sizeof(mp_obitmsg), fmt, victim, killer < 0 ? victim : killer);
    if (killer >= 0 && killer != victim)
        sfmt = "%k killed %o.";
    else if (killer == victim)
        sfmt = fmt;          /* "%o suicides." and the like are short already */
    else
        sfmt = "%o died.";
    MP_ObitFormat(mp_obitshort, sizeof(mp_obitshort), sfmt, victim, killer < 0 ? victim : killer);
    for (p = 0; p < MAXPLAYERS; p++)
    {
        if (!playeringame[p] || CTF_MessageLocked(&players[p]))
            continue;
        players[p].message = msg;
        players[p].messagetic = MSGTICS;
        mp_obitlock[p] = mp_leveltic + MP_OBITHOLD;   /* pickups wait (MP_MessageLocked) */
    }
}

/* Mid-level respawn (multiplayer). Keeps frags and stats; the corpse stays behind. */
void MP_PlayerReborn(int playernum)
{
    player_t *pl;
    mapthing_t spot;
    int frags, kills, items, secrets, i, artifacts;
    boolean cards[NUMCARDS], keep;

    pl = &players[playernum];

    /* co-op: keep keys (and the demon artifacts, which are just as unique) on respawn; Doom 64's one-way doors
       and key bars could otherwise leave the team stuck (PsyDoom's CoopPreserveKeys) */
    keep = MP_COOP() && mpsettings.coopkeepkeys && pl->playerstate == PST_REBORN;
    for (i = 0; i < NUMCARDS; i++)
        cards[i] = pl->cards[i];
    artifacts = pl->artifacts;

    if (pl->mo)
        pl->mo->player = NULL; /* leave the corpse */

    frags = pl->frags;
    kills = pl->killcount;
    items = pl->itemcount;
    secrets = pl->secretcount;

    if (MP_DM())
        MP_DeathmatchSpot(playernum, &spot);
    else
        MP_CoopSpot(playernum, &spot);

    P_SpawnPlayerAt(playernum, &spot);

    pl->frags = frags;
    pl->killcount = kills;
    pl->itemcount = items;
    pl->secretcount = secrets;
    if (keep)
    {
        for (i = 0; i < NUMCARDS; i++)
            pl->cards[i] = cards[i];
        pl->artifacts = artifacts;
    }

    MP_SpawnFog(pl); /* respawn fog, in front of the player */
}

/*============================================================================ */
/* rules */
/*============================================================================ */

/* [MP] the control preset a player uses (DefaultConfiguration index; player 1 may use Options > Control Pad).
   Demo playback always reports Default 1: demos were recorded with the original controls, and the Modern presets'
   autorun and stick-run would change how the recorded buttons move the player (desync). */
int MP_Preset(int p)
{
    if (demoplayback)
        return 0;
    if (!MP_ACTIVE() || (p == 0 && mpsettings.preset[0] == 0))
        return (p == 0) ? ConfgNumb : 0;
    return mpsettings.preset[p];
}

/* [MP] player uses a Modern preset (analog stick honours run) */
boolean MP_IsModern(int p)
{
    return MP_Preset(p) >= 5;
}

/* [MP] Allow DM Exit (deathmatch flag, default on). Co-op and single player always allow exits. */
boolean MP_ExitsAllowed(void)
{
    return !MP_DM() || mpsettings.dmexit;
}

/* [MP] stick sensitivity: each splitscreen player's own (pause menu); otherwise Options > Control Stick */
int MP_Sensitivity(int p)
{
#ifdef MENU_NETLOBBY
    /* [3DS] wireless sessions: the top setting for everyone; each console scales its own player's turning by its own
       sensitivity before the input goes out (c_input.c), so no console's setting reaches another's simulation */
    if (I_NetSession())
        return 100;
#endif
    if (MP_PERPLAYER() && p >= 0 && p < MAXPLAYERS && !playerisbot[p])
        return mp_sensitivity[p];
    return M_SENSITIVITY;
}

/* [MP] sound volume a player hears (0..100) */
int MP_SfxVolume(int p)
{
    if (MP_PERPLAYER() && p >= 0 && p < MAXPLAYERS)
        return mp_sfxvolume[p];
    return SfxVolume;
}

/* seconds before a picked-up item returns (Item Respawn Time) */
int MP_ItemRespawnTime(void)
{
    int t = mpsettings.itemrespawntime;
    return (t == 10 || t == 15 || t == 60 || t == 120) ? t : 30;
}

/* an MPRULE_* setting applies in the current game mode */
boolean MP_RuleActive(int rule)
{
    if (MP_DM())
        return (rule & MPRULE_DM) != 0;
    if (MP_COOP())
        return (rule & MPRULE_COOP) != 0;
    return false;
}

boolean MP_WeaponStay(void)
{
    return MP_RuleActive(mpsettings.weaponstay);
}

#define ITEMQUESIZE     128

typedef struct
{
    fixed_t x, y;
    int     type;
    angle_t angle;
    int     time;
} itemrespawn_t;

static itemrespawn_t itemque[ITEMQUESIZE];
static int itemquehead, itemquetail;

void MP_ItemPickedUp(mobj_t *special)
{
    boolean powerup;

    if (special->flags & MF_DROPPED)
        return;

    if (!MP_RuleActive(mpsettings.itemrespawn))
        return;
    /* powerups only with Powerups Respawn, and never invulnerability or invisibility (PSX Doom's P_RemoveMobj) */
    powerup = MP_IsPowerup(special->type);
    if (powerup && (!mpsettings.powerupsrespawn ||
                    special->type == MT_ITEM_INVULSPHERE || special->type == MT_ITEM_INVISSPHERE))
        return;

    if (((itemquehead + 1) & (ITEMQUESIZE - 1)) == itemquetail)
        itemquetail = (itemquetail + 1) & (ITEMQUESIZE - 1); /* full: drop oldest */

    itemque[itemquehead].x = special->x;
    itemque[itemquehead].y = special->y;
    itemque[itemquehead].type = special->type;
    itemque[itemquehead].angle = special->angle;
    itemque[itemquehead].time = mp_leveltic + MP_ItemRespawnTime() * TICRATE;
    itemquehead = (itemquehead + 1) & (ITEMQUESIZE - 1);
}

void MP_Ticker(void)
{
    int p;
    mobj_t *mo;
    itemrespawn_t *it;
    fixed_t z;

    if (mp_leveltic == 0)
        itemquehead = itemquetail = 0;

    mp_leveltic++;
#ifdef TEST_RULES
    T_Ticker(mp_leveltic);
#endif
#ifdef TEST_EXITWARP
    if (mp_leveltic == 10)
        MP_TestExitWarp(); /* test builds only: player 1 is put in front of the map's exit switch */
    if (MP_COOP() && mp_leveltic == 20 * TICRATE && gameaction == ga_nothing)
    {
        nextmap = MP_NextMap(gamemap, false); /* co-op test: end the level after 20 s (intermission tally) */
        gameaction = ga_completed;
    }
#endif

    mp_dbgsnd[0] = (cameratarget && cameratarget->player) ? PLAYERNUM(cameratarget->player) : (cameratarget ? 9 : 8);

    for (p = 0; p < MAXPLAYERS; p++)
    {
        if (playeringame[p] && players[p].mo && players[p].mo != &emptymobj)
        {
            mp_debug[p * 4] = players[p].mo->x >> FRACBITS;
            mp_debug[p * 4 + 1] = players[p].mo->y >> FRACBITS;
            mp_debug[p * 4 + 2] = (players[p].health & 0xffff) | ((players[p].frags & 0xffff) << 16);
            mp_debug[p * 4 + 3] = (players[p].playerstate << 16) | (B_DebugRoute(p) & 0xffff);
        }
    }

    CTF_Ticker(); /* [MP] Capture the Flag */

    /* item respawns */
    while (itemquetail != itemquehead)
    {
        it = &itemque[itemquetail];
        if (it->time > mp_leveltic)
            break;

        z = (mobjinfo[it->type].flags & MF_SPAWNCEILING) ? ONCEILINGZ : ONFLOORZ;
        mo = P_SpawnMobj(it->x, it->y, z, MT_TELEPORTFOG);
        S_StartSound(mo, sfx_spawn);

        mo = P_SpawnMobj(it->x, it->y, z, MU_RespawnType(it->type)); /* the randomizers roll it again */
        mo->angle = it->angle;

        itemquetail = (itemquetail + 1) & (ITEMQUESIZE - 1);
    }

    if (gameaction != ga_nothing)
        return;

    /* frag limit */
    if (MP_DM() && (MP_CTF() ? mpsettings.capturelimit : mpsettings.fraglimit) > 0)
    {
        for (p = 0; p < MAXPLAYERS; p++)
        {
            /* Team Deathmatch: the team's frags count; Capture the Flag: its captures */
            if (playeringame[p] &&
                (MP_TEAMS() ? MP_TeamScore(MP_Team(p)) : players[p].frags) >=
                (MP_CTF() ? mpsettings.capturelimit : mpsettings.fraglimit))
            {
                mp_fragwinner = p;
                nextmap = MP_NextMap(gamemap, false);
                gameaction = ga_completed;
                return;
            }
        }
    }

    /* time limit */
    if (mpsettings.timelimit > 0 && mp_leveltic >= mpsettings.timelimit * 60 * TICRATE)
    {
        nextmap = MP_NextMap(gamemap, false);
        gameaction = ga_completed;
    }
}

mobj_t *MP_SoundListener(mobj_t *origin)
{
    int p;
    mobj_t *best, *mo;
    fixed_t d, bestd;

    mp_dbgsnd[3]++;
    if (cameratarget && cameratarget->player == NULL)
        return cameratarget; /* scripted camera */

    best = players[0].mo;
    if (mp_localplayer >= 0)
    {
        /* [LOCAL] each machine hears from its own player */
        mo = MP_LocalPlayer()->mo;
        if (mo != NULL && mo != &emptymobj)
            return mo;
    }
    if (origin == NULL)
        return best;

    bestd = MAXINT;
    for (p = 0; p < MAXPLAYERS; p++)
    {
        if (!playeringame[p] || playerisbot[p])
            continue;
        mo = players[p].mo;
        if (mo == NULL || mo == &emptymobj)
            continue;
        if (mo == origin)
            return mo;
        d = P_AproxDistance(mo->x - origin->x, mo->y - origin->y);
        if (d < bestd)
        {
            bestd = d;
            best = mo;
        }
    }
    mp_dbgsnd[1] = best && best->player ? PLAYERNUM(best->player) : 9;
    if (mp_dbgsnd[1] != 0)
        mp_dbgsnd[2]++;
    return best;
}

int MP_PaletteLump(mobj_t *thing, int baselump)
{
    if (thing->type == MT_PLAYER && thing->palette >= 3)
    {
        if (mp_palplay3 == -2)
            mp_palplay3 = W_CheckNumForName("PALPLAY3", 0x7fffffff, 0xFFFFFFFF);
        if (mp_palplay3 >= 0)
            return mp_palplay3;
        return baselump + 2; /* no blue palette in this WAD: fall back to aqua */
    }
    return baselump + thing->palette;
}

/*============================================================================ */
/* viewports */
/*============================================================================ */

static Vp mp_vp[MAXPLAYERS];

/* [LOCAL] Falls back to player 0 when the local player is not in the game (e.g. a single player game started by
   another console), so there is always someone to look at. */
player_t *MP_LocalPlayer(void)
{
    if (mp_localplayer > 0 && mp_localplayer < MAXPLAYERS && playeringame[mp_localplayer] &&
        players[mp_localplayer].mo != NULL)
        return &players[mp_localplayer];
    return &players[0];
}

int MP_NumViews(void)
{
    if (!MP_ACTIVE() || mp_localplayer >= 0)
        return 1;
    return numhumans;
}

/* proj: 0 = 4:3, 1 = wide (320x120), 2 = tall (160x240) */
static void MP_ViewRect(int view, int n, int *x, int *y, int *w, int *h, int *proj)
{
    *proj = 0;

    switch (n)
    {
    case 2:
        if (mpsettings.split2)
        {
            *y = 0; *h = SCREEN_HT;
            *x = (view == 0) ? 0 : SCREEN_WD / 2;
            *w = SCREEN_WD / 2;
            *proj = 2;
            return;
        }
        *x = 0; *w = SCREEN_WD;
        *y = (view == 0) ? 0 : SCREEN_HT / 2;
        *h = SCREEN_HT / 2;
        *proj = 1;
        return;
    case 3:
        if (view == 0)
        {
            *x = 0; *y = 0; *w = SCREEN_WD; *h = SCREEN_HT / 2;
            *proj = 1;
        }
        else
        {
            *x = (view == 1) ? 0 : SCREEN_WD / 2;
            *y = SCREEN_HT / 2;
            *w = SCREEN_WD / 2;
            *h = SCREEN_HT / 2;
        }
        return;
    case 4:
        *x = (view & 1) ? SCREEN_WD / 2 : 0;
        *y = (view & 2) ? SCREEN_HT / 2 : 0;
        *w = SCREEN_WD / 2;
        *h = SCREEN_HT / 2;
        return;
    default:
        *x = 0; *y = 0; *w = SCREEN_WD; *h = SCREEN_HT;
        return;
    }
}

void MP_GetViewRect(int view, int *x, int *y, int *w, int *h)
{
    int proj;
    MP_ViewRect(view, MP_NumViews(), x, y, w, h, &proj);
}

/*============================================================================ */
/* per-view brightness */
/*============================================================================ */

/* In a per-player game the shared light table 'lights' runs at the normal factor (100, times the level's fade-in),
   whatever anyone's brightness. A view whose player wants more (Brightness in the pause menu, light amplification
   goggles) draws from its own copy, scaled up from the shared one the way P_SetLightFactor does it (value scaled,
   hue kept, clamped at 255). A copy is rebuilt only when the shared table changes (fade-in, light morphs:
   mp_lightserial) or the factor does, so normally drawing costs nothing extra: the renderer only reads 'lights',
   which points at the view's copy while that view is drawn. */
int mp_lightserial;
static light_t *mp_lighttab[MAXPLAYERS];
static int mp_lightkey[MAXPLAYERS];
static int mp_lightfac[MAXPLAYERS];
static light_t *mp_savedlights;

void MP_ResetLightTables(void)
{
    int p;
    for (p = 0; p < MAXPLAYERS; p++)
        mp_lighttab[p] = NULL;
    mp_savedlights = NULL;
    mp_lightserial++;
}

int MP_ViewLightFactor(player_t *pl)
{
    int f, ir, pw;

    f = mp_brightness[PLAYERNUM(pl)] + 100;
    pw = pl->powers[pw_infrared];
    if (pw > 0)
    {
        /* as ST_UpdateFlash's infraredFactor: 300 while the goggles last, fading out over their last 4 seconds */
        ir = (pw >= 120) ? 300 : 300 - (120 - pw) * 4;
        if (ir > f)
            f = ir;
    }
    return f;
}

void MP_UseViewLights(player_t *pl)
{
    int p, f, k, i, r, g, b, m;
    u32 c;
    light_t *src, *dst;

    if (!MP_PERPLAYER() || lights == NULL || pl == NULL || mp_savedlights != NULL)
        return;
    p = PLAYERNUM(pl);
    if (p < 0 || p >= MAXPLAYERS)
        return;
    f = MP_ViewLightFactor(pl);
    if (f == 100)
        return;

    if (mp_lighttab[p] == NULL)
    {
        mp_lighttab[p] = (light_t *)Z_Malloc(numlights * sizeof(light_t), PU_LEVEL, NULL);
        mp_lightkey[p] = mp_lightserial - 1;
    }

    if (mp_lightkey[p] != mp_lightserial || mp_lightfac[p] != f)
    {
        mp_lightkey[p] = mp_lightserial;
        mp_lightfac[p] = f;
        k = (f << 8) / 100;
        src = lights;
        dst = mp_lighttab[p];
        for (i = 0; i < numlights; i++, src++, dst++)
        {
            c = src->rgba;
            r = ((c >> 24) * k) >> 8;
            g = (((c >> 16) & 0xff) * k) >> 8;
            b = (((c >> 8) & 0xff) * k) >> 8;
            m = (r > g) ? r : g;
            if (b > m) m = b;
            if (m > 255)
            {
                r = (r * 255) / m;
                g = (g * 255) / m;
                b = (b * 255) / m;
            }
            dst->rgba = PACKRGBA(r, g, b, c & 0xff);
            dst->tag = src->tag;
        }
    }

    mp_savedlights = lights;
    lights = mp_lighttab[p];
}

void MP_RestoreLights(void)
{
    if (mp_savedlights != NULL)
    {
        lights = mp_savedlights;
        mp_savedlights = NULL;
    }
}

void MP_SetViewport(int view)
{
    int n;
    int proj;
    Vp *vp;

    n = MP_NumViews();
    MP_ViewRect(view, n, &vp_x, &vp_y, &vp_w, &vp_h, &proj);
    mp_viewproj = proj;

    mp_viewnum = view;
    mp_viewplayer = &players[view];

    vp = &mp_vp[view];
    vp->vp.vscale[0] = vp_w * 2;
    vp->vp.vscale[1] = vp_h * 2;
    vp->vp.vscale[2] = G_MAXZ;
    vp->vp.vscale[3] = 0;
    vp->vp.vtrans[0] = (vp_x * 4) + (vp_w * 2);
    vp->vp.vtrans[1] = (vp_y * 4) + (vp_h * 2);
    vp->vp.vtrans[2] = 0;
    vp->vp.vtrans[3] = 0;

    gDPPipeSync(GFX1++);
    gDPSetScissor(GFX1++, G_SC_NON_INTERLACE, vp_x, vp_y, vp_x + vp_w, vp_y + vp_h);
    gSPViewport(GFX1++, vp);
    {
        boolean ws = false;
#ifdef WIDEVIEW
        ws = (proj == 0 && n == 1 && I_WideView());   /* [3DS] the one full-screen view, 5:3 */
#endif
        r_viewxscale = ws ? 0xCCCD : FRACUNIT;        /* 0.8: tan(51 deg) / tan(45 deg) = 10 / 8 */
        gSPMatrix(GFX1++, OS_K0_TO_PHYSICAL(ws ? &R_ProjectionMatrixWS :
                                            (proj == 1) ? &R_ProjectionMatrixWide :
                                            (proj == 2) ? &R_ProjectionMatrixTall : &R_ProjectionMatrix),
                  G_MTX_PROJECTION | G_MTX_LOAD | G_MTX_NOPUSH);
    }
    gSPMatrix(GFX1++, OS_K0_TO_PHYSICAL(&R_ModelMatrix), G_MTX_MODELVIEW | G_MTX_LOAD | G_MTX_NOPUSH);
}

void MP_ResetViewport(void)
{
    vp_x = 0; vp_y = 0; vp_w = SCREEN_WD; vp_h = SCREEN_HT; mp_viewproj = 0;
    mp_viewnum = 0;
    mp_viewplayer = NULL;

    gDPPipeSync(GFX1++);
    gDPSetScissor(GFX1++, G_SC_NON_INTERLACE, 0, 0, SCREEN_WD, SCREEN_HT);
    gSPViewport(GFX1++, &vid_viewport);
    gSPMatrix(GFX1++, OS_K0_TO_PHYSICAL(&R_ProjectionMatrix), G_MTX_PROJECTION | G_MTX_LOAD | G_MTX_NOPUSH);
    gSPMatrix(GFX1++, OS_K0_TO_PHYSICAL(&R_ModelMatrix), G_MTX_MODELVIEW | G_MTX_LOAD | G_MTX_NOPUSH);
}



void MP_DrawDividers(void)
{
    int n = MP_NumViews();
    char buf[8];

    if (mp_showfps && drawsync1 > 0 && M_MENUONTOP)   /* [3DS] the touch screen shows the real frame rate */
    {
        sprintf(buf, "%d", 60 / drawsync1);
        ST_Message(SCREEN_WD / 2 - 8, 2, buf, 0x80ff80ff);
    }

    if (n <= 1)
        return;

    gDPPipeSync(GFX1++);
    gDPSetCycleType(GFX1++, G_CYC_FILL);
    gDPSetRenderMode(GFX1++, G_RM_NOOP, G_RM_NOOP2);
    gDPSetFillColor(GFX1++, 0);

    if (n == 2 && mpsettings.split2)
    {
        gDPFillRectangle(GFX1++, SCREEN_WD / 2 - 1, 0, SCREEN_WD / 2, SCREEN_HT - 1);
    }
    else
    {
        gDPFillRectangle(GFX1++, 0, SCREEN_HT / 2 - 1, SCREEN_WD - 1, SCREEN_HT / 2);
    }
    if (n >= 3)
    {
        gDPFillRectangle(GFX1++, SCREEN_WD / 2 - 1, (n == 3) ? SCREEN_HT / 2 : 0, SCREEN_WD / 2, SCREEN_HT - 1);
    }

    gDPPipeSync(GFX1++);
    gDPSetCycleType(GFX1++, G_CYC_1CYCLE);
    globallump = -1;
}

/* Screen-space texture rectangle in 320x240 coordinates (10.2), mapped into the current view.
   mode 0 = world-anchored (sky: uniform scale by width, centred on the horizon)
   mode 1 = weapon sprite (uniform scale to fit, anchored bottom-centre) */
void MP_TexRect(int x1, int y1, int x2, int y2, int tile, int s, int t, int dsdx, int dtdy, int mode)
{
    int num, den, cx, cy, rx, ry;
    int X1, Y1, X2, Y2;
    int left, top;

    if (vp_w == SCREEN_WD && vp_h == SCREEN_HT)
    {
        gSPTextureRectangle(GFX1++, x1, y1, x2, y2, tile, s, t, dsdx, dtdy);
        return;
    }

    if (mode == 0)
    {
        num = vp_w; den = SCREEN_WD;
        cx = vp_x * 4; rx = 0;
        cy = (vp_y + vp_h / 2) * 4; ry = (SCREEN_HT / 2) * 4;
    }
    else
    {
        if (vp_w * SCREEN_HT <= vp_h * SCREEN_WD) { num = vp_w; den = SCREEN_WD; }
        else { num = vp_h; den = SCREEN_HT; }
        cx = (vp_x + vp_w / 2) * 4; rx = (SCREEN_WD / 2) * 4;
        cy = (vp_y + vp_h) * 4; ry = SCREEN_HT * 4;
    }

    X1 = cx + ((x1 - rx) * num) / den;
    X2 = cx + ((x2 - rx) * num) / den;
    dsdx = (dsdx * den) / num;
    if (mode == 0 && vp_h * SCREEN_WD > vp_w * SCREEN_HT)
    {
        /* sky in a view taller than the screen's shape (the 2-player vertical split): scaled by the width it
           would cover only half the view's height, leaving the top empty; scale it vertically by the height */
        Y1 = cy + ((y1 - ry) * vp_h) / SCREEN_HT;
        Y2 = cy + ((y2 - ry) * vp_h) / SCREEN_HT;
        dtdy = (dtdy * SCREEN_HT) / vp_h;
    }
    else
    {
        Y1 = cy + ((y1 - ry) * num) / den;
        Y2 = cy + ((y2 - ry) * num) / den;
        dtdy = (dtdy * den) / num;
    }

    left = vp_x * 4;
    top = vp_y * 4;
    if (X2 <= left || Y2 <= top)
        return;
    if (X1 < left) { s += ((left - X1) * dsdx) >> 7; X1 = left; }
    if (Y1 < top)  { t += ((top - Y1) * dtdy) >> 7; Y1 = top; }

    gSPTextureRectangle(GFX1++, X1, Y1, X2, Y2, tile, s, t, dsdx, dtdy);
}

/*============================================================================ */
/* HUD */
/*============================================================================ */

/* centre a small-font string horizontally in the current view (ST_Message advances 8 px per character) */
static void MP_CenterMessage(int y, char *text, int color)
{
    int len = 0;
    while (text[len])
        len++;
    ST_Message(vp_x + (vp_w - len * 8) / 2, y, text, color);
}

static char *keynames[NUMCARDS] = { "B", "Y", "R", "B", "Y", "R" };
static int   keycolors[NUMCARDS] = { 0x4060ffff, 0xffff40ff, 0xff4040ff, 0x4060ffff, 0xffff40ff, 0xff4040ff };

/* word-wrap 'in' to lines of at most maxchars visible characters (colour codes take no room), joined by newlines for
   ST_Message; a word longer than a line is broken */
void MP_WrapText(char *out, int outsize, const char *in, int maxchars)
{
    int len = 0, o = 0, linestart = 0, lastspace = -1, col = 0, i;
    char c;

    if (maxchars < 4)
        maxchars = 4;
    for (i = 0; in[i] && o < outsize - 2; i++)
    {
        c = in[i];
        if (c == '\n')
        {
            out[o++] = c;
            linestart = o;
            lastspace = -1;
            col = 0;
            continue;
        }
        out[o++] = c;
        if (MSG_ISCODE(c))
            continue;                       /* colour code: no width */
        if (c == ' ')
            lastspace = o - 1;
        col++;
        if (col > maxchars)
        {
            if (lastspace > linestart)
            {
                out[lastspace] = '\n';     /* break at the last space */
                linestart = lastspace + 1;
            }
            else
            {
                /* one long word: break before this character */
                out[o - 1] = '\n';
                if (o < outsize - 2)
                    out[o++] = c;
                linestart = o - 1;
            }
            lastspace = -1;
            /* count the visible characters already on the new line */
            for (col = 0, len = linestart; len < o; len++)
                if (!MSG_ISCODE(out[len]))
                    col++;
        }
    }
    out[o] = 0;
}

void MP_DrawHud(player_t *player)
{
    char buf[32];
    int ammo, x, y, i, alpha;
    int ml, mr, mt, mb, right, top;
    weapontype_t weapon;

    /* CRT overscan: keep HUD items inside the title-safe area where a view touches the screen edge */
    ml = (vp_x <= 0) ? 16 : 4;
    mr = (vp_x + vp_w >= SCREEN_WD) ? 16 : 4;
    mt = (vp_y <= 0) ? 12 : 4;
    mb = (vp_y + vp_h >= SCREEN_HT) ? 14 : 4;

    x = vp_x + ml;
    y = vp_y + vp_h - mb - 8;
    right = vp_x + vp_w - mr - 24;
    top = vp_y + mt;

    /* message */
    alpha = player->messagetic << 3;
    if (enable_messages && alpha > 0 && player->message)
    {
        char wrapped[160];
        char *text = player->message;
        if (alpha > 255) alpha = 255;
        /* narrow views (3 and 4 players): the short form of an obituary, and wrap to the view's width instead of
           running past its edge */
        if (vp_w < 200 && text == mp_obitmsg)
            text = mp_obitshort;
        MP_WrapText(wrapped, sizeof(wrapped), text, (vp_w - ml - mr) / 8);
        ST_Message(x, top, wrapped, alpha | 0xffffff00);
    }

    if (player->playerstate == PST_DEAD)
    {
        MP_CenterMessage(vp_y + vp_h / 2 + 8, "press A to respawn", 0xffffffc0);
    }

    if (!enable_statusbar)
        return; /* Options > Display > Status Bar Off hides the numbers, as in single player */

    sprintf(buf, "%d", player->health);
    ST_Message(x, y, buf, 0xff4040ff);
    sprintf(buf, "%d", player->armorpoints);
    ST_Message(x + 28, y, buf, 0x40c040ff);

    weapon = player->pendingweapon;
    if (weapon == wp_nochange)
        weapon = player->readyweapon;
    if (weaponinfo[weapon].ammo != am_noammo)
    {
        ammo = player->ammo[weaponinfo[weapon].ammo];
        if (ammo < 0) ammo = 0;
        if (weaponinfo[weapon].ammo == MU_InfiniteAmmo())
            sprintf(buf, "INF"); /* Mutator: infinite ammo */
        else
            sprintf(buf, "%d", ammo);
        ST_Message(right, y, buf, 0xffd040ff);
    }

    if (MP_DM())
    {
        /* [MP] frags above the ammo count, clear of the message line */
        /* Team Deathmatch: the team's frags, under the team's name in its colour */
        if (MP_TEAMS())
        {
            int t = MP_Team(PLAYERNUM(player));
            char *name = mp_teamshort[t];
            int len = 0;
            while (name[len])
                len++;
            /* centred where "FRAG" is (right - 8 .. right + 24) */
            ST_Message(right + 8 - len * 4, y - 20, name, MP_TeamColor(t) | 0x90);
            /* Capture the Flag: the flag this player carries, above the team name */
            ST_DrawSpriteLump(CTF_CarriedFlagLump(PLAYERNUM(player)), right + 8 - 10, y - 42, 220);
            sprintf(buf, "%d", MP_TeamScore(t));
        }
        else
        {
            ST_Message(right - 8, y - 20, "FRAG", 0x68686890);
            sprintf(buf, "%d", player->frags);
        }
        if (MP_TEAMS())
        {
            int len = 0;
            while (buf[len])
                len++;
            ST_Message(right + 8 - len * 4, y - 10, buf, 0xe0000080);   /* centred under the team name */
        }
        else
            ST_Message(right, y - 10, buf, 0xe0000080);
    }
    else
    {
        for (i = 0; i < NUMCARDS; i++)
        {
            if (player->cards[i])
                ST_Message(x + 58 + i * 8, y, keynames[i], keycolors[i]);
        }
    }
}

#ifdef TEST_EXITWARP
/* Test builds only (make EXTRA_DEFS=-DTEST_EXITWARP): put player 1 in front of the first usable exit line (exit or
   secret exit special, or a macro that ends the level), facing it, so an AutoDrive script can press use on it. */
void MP_TestExitWarp(void)
{
    int i;
    line_t *ld;
    mobj_t *mo = players[0].mo;
    angle_t an;
    fixed_t mx, my;
    int sp;

    if (mo == NULL)
        return;
    for (i = 0, ld = lines; i < numlines; i++, ld++)
    {
        sp = SPECIALMASK(ld->special);
        if (!(ld->special & MLU_USE))
            continue;
        if (!(sp == 52 || sp == 124 || (sp >= 256 && P_MacroExits(sp))))
            continue;
        mx = (ld->v1->x >> 1) + (ld->v2->x >> 1);
        my = (ld->v1->y >> 1) + (ld->v2->y >> 1);
        an = R_PointToAngle2(ld->v1->x, ld->v1->y, ld->v2->x, ld->v2->y) - ANG90;
        P_UnsetThingPosition(mo);
        mo->x = mx + FixedMul(40 * FRACUNIT, finecosine[an >> ANGLETOFINESHIFT]);
        mo->y = my + FixedMul(40 * FRACUNIT, finesine[an >> ANGLETOFINESHIFT]);
        P_SetThingPosition(mo);
        mo->z = mo->floorz = mo->subsector->sector->floorheight;
        mo->ceilingz = mo->subsector->sector->ceilingheight;
        mo->angle = an + ANG180;
        I_DebugLog("[d64ss] test: exit line %d special %d", i, sp);
        return;
    }
}
#endif
