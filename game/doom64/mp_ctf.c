/* mp_ctf.c -- [MP] Capture the Flag (Doom 64 splitscreen mod)
 *
 * The Game Mode menu's fourth choice: Team Deathmatch (red and blue only) played for flags. Works on any map with no
 * map editing:
 *
 *  - Bases. When the level starts, the two deathmatch starts farthest apart (the player starts if a map has fewer
 *    than two deathmatch starts) become the red and the blue base, and every other start joins the team of the base
 *    it is nearer to. Players (re)spawn at their own team's starts.
 *  - Flags are the demon keys: the red artifact (MT_ITEM_ARTIFACT1) for red, the blue one (MT_ITEM_ARTIFACT2) for
 *    blue, standing on the base start. They are not demon keys any more: touching one never gives an artifact.
 *  - Touching the other team's flag (at its base or dropped) takes it, with the Cyberdemon's sight sound where it was
 *    taken. A see-through copy of the flag marks its empty base, and another floats above the carrier.
 *  - A carrier who dies drops the flag where they fell (the Cyberdemon's death sound). A dropped flag goes home
 *    after CTF_RETURNTIME, or at once when someone of its own team touches it.
 *  - Touching your own flag at its base while carrying the other team's scores a capture (the Arachnotron death
 *    sound where it happened); that flag goes home.
 *  - Scores are captures (per player, a team's is the sum: MP_TeamScore), and the Capture Limit ends the level.
 *  - Every pickup, drop, capture and return is announced to every player, over pickup messages, with the names in
 *    their team colours ("Player 1 has the Blue flag!", "The Red flag has returned!").
 *
 * Ports: add mp_ctf.c to the build next to mp_main.c.
 */

#include "doomdef.h"
#include "p_local.h"
#include "r_local.h"

#define CTF_RETURNTIME  (TICRATE * 10)
#define CTF_MSGTICS     (TICRATE * 5)
#define CTF_GHOSTALPHA  96

typedef struct
{
    mobj_t  *flag;          /* the pickup: at the base or dropped; NULL while carried */
    mobj_t  *ghost;         /* see-through copy at the base while the flag is away */
    mobj_t  *above;         /* see-through copy above the carrier */
    int     carrier;        /* player carrying it, or -1 */
    boolean home;
    fixed_t homex, homey;
    int     returntic;      /* dropped: mp_leveltic when it goes home */
} ctfflag_t;

static ctfflag_t ctf[2];
static boolean   ctf_on;
int     mp_captures[MAXPLAYERS];
static signed char ctf_startteam[MAXDMSTARTS + MAXPLAYERS];   /* team of each deathmatch start (-1 none) */
static int       ctf_msglock[MAXPLAYERS];   /* mp_leveltic until which a CTF message holds the message line */
static char      ctf_msg[96];

extern int  mp_leveltic;

static const int flagtype[2] = { MT_ITEM_ARTIFACT1, MT_ITEM_ARTIFACT2 };
static char *teamword[2] = { "Red", "Blue" };

/*------------------------------------------------------------------------------------------------------------ */

boolean CTF_StartTeamOk(int start, int p)
{
    if (!MP_CTF() || start < 0 || start >= numdmstarts || ctf_startteam[start] < 0)
        return true;
    return ctf_startteam[start] == MP_Team(p);
}

boolean CTF_IsFlag(mobj_t *mo)
{
    return MP_CTF() && mo && (mo == ctf[0].flag || mo == ctf[1].flag);
}

static int CTF_FlagTeam(mobj_t *mo)
{
    return (mo == ctf[0].flag) ? 0 : (mo == ctf[1].flag) ? 1 : -1;
}

/* would touching this flag do nothing (P_UselessSpecial)? Only their own flag at its base, not carrying the other */
boolean CTF_Useless(mobj_t *special, mobj_t *toucher)
{
    int t = CTF_FlagTeam(special), p;

    if (!ctf_on || t < 0 || !toucher->player)
        return false;
    if (toucher->health <= 0)
        return true;
    p = PLAYERNUM(toucher->player);
    return t == MP_Team(p) && ctf[t].home && CTF_Carrying(p) != (t ^ 1);
}

/* the flag player p carries, or -1 */
int CTF_Carrying(int p)
{
    if (!MP_CTF())
        return -1;
    if (ctf[0].carrier == p) return 0;
    if (ctf[1].carrier == p) return 1;
    return -1;
}

/* is the message line held by a CTF announcement (item pickups don't overwrite it then)? */
boolean CTF_MessageLocked(player_t *pl)
{
    return MP_CTF() && mp_leveltic < ctf_msglock[PLAYERNUM(pl)];
}

/* text for every player, with colour codes (MSG_RED, MSG_BLUE, MSG_WHITE: ST_Message) */
static void CTF_Announce(void)
{
    int p;

    for (p = 0; p < MAXPLAYERS; p++)
    {
        if (!playeringame[p])
            continue;
        players[p].message = ctf_msg;
        players[p].messagetic = CTF_MSGTICS;
        ctf_msglock[p] = mp_leveltic + CTF_MSGTICS;
    }
}

static void CTF_PlayerText(char *buf, int p)
{
    /* [3DS] MP_PlayerName: a human's console profile name; otherwise "Player 1"... as before */
    sprintf(buf, "%c%.12s%c", (MP_Team(p) == 0) ? MSG_RED : MSG_BLUE, MP_PlayerName(p), MSG_WHITE);
}

static void CTF_FlagText(char *buf, int t)
{
    sprintf(buf, "%c%s%c", t ? MSG_BLUE : MSG_RED, teamword[t], MSG_WHITE);
}

static void CTF_Message(int p, char *verb, int t)
{
    char pn[24], fl[16];

    CTF_PlayerText(pn, p);
    CTF_FlagText(fl, t);
    sprintf(ctf_msg, "%s %s the %s flag!", pn, verb, fl);
    CTF_Announce();
}

/*------------------------------------------------------------------------------------------------------------ */
/* things */

static mobj_t *CTF_SpawnFlag(int t, fixed_t x, fixed_t y)
{
    mobj_t *mo = P_SpawnMobj(x, y, ONFLOORZ, flagtype[t]);
    mo->flags &= ~MF_COUNTITEM;
    return mo;
}

/* a see-through copy that can't be picked up or bumped into */
static mobj_t *CTF_SpawnGhost(int t, fixed_t x, fixed_t y, fixed_t z)
{
    mobj_t *mo = P_SpawnMobj(x, y, z, flagtype[t]);
    mo->flags &= ~(MF_SPECIAL | MF_COUNTITEM | MF_SOLID | MF_SHOOTABLE | MF_GRAVITY);
    mo->alpha = CTF_GHOSTALPHA;
    return mo;
}

static void CTF_Remove(mobj_t **mo)
{
    if (*mo)
    {
        P_RemoveMobj(*mo);
        *mo = NULL;
    }
}

static void CTF_ReturnHome(int t)
{
    ctfflag_t *f = &ctf[t];

    CTF_Remove(&f->flag);
    CTF_Remove(&f->ghost);
    CTF_Remove(&f->above);
    f->carrier = -1;
    f->home = true;
    f->returntic = 0;
    f->flag = CTF_SpawnFlag(t, f->homex, f->homey);
}

/*------------------------------------------------------------------------------------------------------------ */
/* Per-map CTF overrides (LIMEWAR maps built for deathmatch). Bases: the automatic choice puts red where the map's
   own colours say blue, so the two are swapped. Items: Dwayne Go's berserk becomes a second Unmaker, matching the
   one the converter made from its twin, and the exit rooms' items go (Dwayne Go: the chaingun, its clips and the
   stimpack; Too Far: the shotgun, backpack, berserk and armor bonuses), since only one base can reach each. */
typedef struct
{
    short map;
    short x1, y1, x2, y2;   /* map units: items inside are removed (x1 > x2: none) */
    short bx, by;           /* an item here becomes an Unmaker (bx == 0 && by == 0: none) */
    boolean swapbases;
} ctfoverride_t;

static const ctfoverride_t ctf_overrides[] =
{
    { 42, -600, 1230, -400, 1350, -768, 768, true },    /* Dwayne Go: exit room (sectors 54, 55) */
    { 44,  480, 1030,  640, 1160,    0,   0, true },    /* Too Far: exit room (sector 102) */
};

static const ctfoverride_t *CTF_Override(void)
{
    int i;
    for (i = 0; i < (int)(sizeof(ctf_overrides) / sizeof(ctf_overrides[0])); i++)
        if (ctf_overrides[i].map == gamemap)
            return &ctf_overrides[i];
    return NULL;
}

/* P_SpawnPlayer, before the Full Randomizer (it then works on the CTF layout) */
void CTF_MapOverrides(void)
{
    const ctfoverride_t *o;
    mobj_t *mo, *next, *u;
    int x, y;

    if (!MP_CTF() || !(o = CTF_Override()))
        return;
    for (mo = mobjhead.next; mo != &mobjhead; mo = next)
    {
        next = mo->next;
        if (!(mo->flags & MF_SPECIAL))
            continue;
        x = mo->x >> FRACBITS;
        y = mo->y >> FRACBITS;
        if (x >= o->x1 && x <= o->x2 && y >= o->y1 && y <= o->y2)
        {
            P_RemoveMobj(mo);
            continue;
        }
        if ((o->bx || o->by) && x == o->bx && y == o->by && mo->type != MT_WEAP_LCARBINE)
        {
            u = P_SpawnMobj(mo->x, mo->y, ONFLOORZ, MT_WEAP_LCARBINE);
            u->angle = mo->angle;
            P_RemoveMobj(mo);
        }
    }
}

/*------------------------------------------------------------------------------------------------------------ */
/* Items on a base are moved aside. Bases are deathmatch starts, and maps put starts on weapons (LIMEWAR's
   Twelve-Gauge Terrace, Slime Time and Disco Palace have both on super shotguns or shotguns): Doom 64 picks up one
   item per move, so the flag lay hidden under the weapon and could not be taken. */

#define CTF_BASECLEAR   40      /* map units: items whose centre is this near the base's are moved */
#define CTF_BASEMOVE    64      /* ...to this far from it */

/* is the floor at (x, y) the base's floor (same height, room to stand)? */
static boolean CTF_FloorLike(fixed_t x, fixed_t y, sector_t *base)
{
    sector_t *s = R_PointInSubsector(x, y)->sector;

    return s->floorheight == base->floorheight && s->ceilingheight - s->floorheight >= 56 * FRACUNIT;
}

/* a spot CTF_BASEMOVE from the base in direction 'an', reached over the same floor all the way */
static boolean CTF_AsideSpot(fixed_t hx, fixed_t hy, angle_t an, sector_t *base, fixed_t r, fixed_t *ox, fixed_t *oy)
{
    fixed_t c = finecosine[an >> ANGLETOFINESHIFT], s = finesine[an >> ANGLETOFINESHIFT];
    fixed_t x, y;
    int d;

    for (d = 8; d <= CTF_BASEMOVE; d += 8)
    {
        x = hx + c * d;
        y = hy + s * d;
        if (!CTF_FloorLike(x, y, base))
            return false;
    }
    /* and the item's own corners */
    if (!CTF_FloorLike(x - r, y - r, base) || !CTF_FloorLike(x + r, y - r, base) ||
        !CTF_FloorLike(x - r, y + r, base) || !CTF_FloorLike(x + r, y + r, base))
        return false;
    *ox = x;
    *oy = y;
    return true;
}

static void CTF_ClearBase(int t)
{
    fixed_t hx = ctf[t].homex, hy = ctf[t].homey, nx, ny;
    sector_t *base = R_PointInSubsector(hx, hy)->sector;
    mobj_t *mo, *next;
    angle_t an;
    int i;

    for (mo = mobjhead.next; mo != &mobjhead; mo = next)
    {
        next = mo->next;
        if (!(mo->flags & MF_SPECIAL) || CTF_IsFlag(mo))
            continue;
        if (abs(mo->x - hx) >= CTF_BASECLEAR * FRACUNIT || abs(mo->y - hy) >= CTF_BASECLEAR * FRACUNIT)
            continue;

        /* straight away from the base if it is off centre, else the way it faces; then round in eighths */
        an = (mo->x != hx || mo->y != hy) ? R_PointToAngle2(hx, hy, mo->x, mo->y) : mo->angle;
        for (i = 0; i < 8; i++, an += ANG45)
        {
            if (CTF_AsideSpot(hx, hy, an, base, mo->radius, &nx, &ny))
            {
                P_UnsetThingPosition(mo);
                mo->x = nx;
                mo->y = ny;
                P_SetThingPosition(mo);
                mo->floorz = mo->z = base->floorheight;
                break;
            }
        }
    }
}

/*------------------------------------------------------------------------------------------------------------ */
/* level setup (P_SpawnPlayer, before the players): bases, start teams, flags */

void CTF_LevelSetup(void)
{
    int i, j, a = -1, b = -1, n;
    fixed_t best = -1, d, da, db;
    mapthing_t *s;

    ctf_on = false;
    D_memset(ctf, 0, sizeof(ctf));
    ctf[0].carrier = ctf[1].carrier = -1;
    for (i = 0; i < MAXPLAYERS; i++)
    {
        mp_captures[i] = 0;
        ctf_msglock[i] = 0;
    }
    for (i = 0; i < MAXDMSTARTS + MAXPLAYERS; i++)
        ctf_startteam[i] = -1;
    if (!MP_CTF())
        return;

    /* a map with fewer than two deathmatch starts: the player starts become them */
    if (numdmstarts < 2)
    {
        for (i = 0; i < MAXPLAYERS && numdmstarts < MAXDMSTARTS; i++)
            if (playerstartset[i])
                deathmatchstarts[numdmstarts++] = playerstarts[i];
    }
    n = numdmstarts;
    if (n < 2)
        return;

    /* the two starts farthest apart (in map units, so the squares fit) */
    for (i = 0; i < n; i++)
        for (j = i + 1; j < n; j++)
        {
            int dx = deathmatchstarts[i].x - deathmatchstarts[j].x;
            int dy = deathmatchstarts[i].y - deathmatchstarts[j].y;
            d = (fixed_t)(dx < 0 ? -dx : dx) + (dy < 0 ? -dy : dy);
            if (d > best)
            {
                best = d;
                a = i;
                b = j;
            }
        }

    if (CTF_Override() && CTF_Override()->swapbases)
    {
        i = a;
        a = b;
        b = i;
    }

    /* every start joins the nearer base */
    for (i = 0; i < n; i++)
    {
        s = &deathmatchstarts[i];
        da = P_AproxDistance((s->x - deathmatchstarts[a].x) << FRACBITS, (s->y - deathmatchstarts[a].y) << FRACBITS);
        db = P_AproxDistance((s->x - deathmatchstarts[b].x) << FRACBITS, (s->y - deathmatchstarts[b].y) << FRACBITS);
        ctf_startteam[i] = (da <= db) ? 0 : 1;
    }
    ctf_startteam[a] = 0;
    ctf_startteam[b] = 1;

    ctf[0].homex = deathmatchstarts[a].x << FRACBITS;
    ctf[0].homey = deathmatchstarts[a].y << FRACBITS;
    ctf[1].homex = deathmatchstarts[b].x << FRACBITS;
    ctf[1].homey = deathmatchstarts[b].y << FRACBITS;
    CTF_ClearBase(0);
    CTF_ClearBase(1);
    CTF_ReturnHome(0);
    CTF_ReturnHome(1);
    ctf_on = true;
}

/*------------------------------------------------------------------------------------------------------------ */
/* touching a flag (P_TouchSpecialThing): true if 'special' is a flag, whatever happened */

boolean CTF_Touch(mobj_t *special, mobj_t *toucher)
{
    int t = CTF_FlagTeam(special), p, mine;
    ctfflag_t *f;

    if (!ctf_on || t < 0)
        return false;
    if (!toucher->player || toucher->health <= 0)
        return true;
    p = PLAYERNUM(toucher->player);
    mine = MP_Team(p);
    f = &ctf[t];

    if (t == mine)
    {
        if (!f->home)
        {
            /* own flag lying somewhere: back home */
            CTF_ReturnHome(t);
            sprintf(ctf_msg, "The %c%s%c flag has returned!", t ? MSG_BLUE : MSG_RED, teamword[t], MSG_WHITE);
            CTF_Announce();
            S_StartSound(NULL, sfx_itemup);
            return true;
        }
        if (CTF_Carrying(p) == (t ^ 1))
        {
            /* own flag at home and carrying theirs: capture */
            mp_captures[p]++;
            CTF_Message(p, "captured", t ^ 1);
            CTF_ReturnHome(t ^ 1);
            S_StartSound(toucher, sfx_bspidie);  /* the Arachnotron death sound, where the capture happened */
        }
        return true;
    }

    /* the other team's flag: take it */
    S_StartSound(toucher, sfx_cybsit);
    if (f->home)
        f->ghost = CTF_SpawnGhost(t, f->homex, f->homey, ONFLOORZ);
    CTF_Remove(&f->flag);
    f->home = false;
    f->carrier = p;
    f->returntic = 0;
    f->above = CTF_SpawnGhost(t, toucher->x, toucher->y, toucher->z + toucher->height + 8 * FRACUNIT);
    CTF_Message(p, "has", t);
    return true;
}

/* a player died (P_KillMobj) or left: drop what they carry */
void CTF_PlayerDied(player_t *pl)
{
    int t = CTF_Carrying(PLAYERNUM(pl));
    ctfflag_t *f;
    mobj_t *mo = pl->mo;

    if (!ctf_on || t < 0 || !mo)
        return;
    f = &ctf[t];
    CTF_Remove(&f->above);
    f->carrier = -1;
    f->flag = CTF_SpawnFlag(t, mo->x, mo->y);
    f->returntic = mp_leveltic + CTF_RETURNTIME;
    S_StartSound(f->flag, sfx_cybdth);
    CTF_Message(PLAYERNUM(pl), "dropped", t);
}

/* every tic (MP_Ticker): the copy above each carrier follows them; dropped flags go home in time */
void CTF_Ticker(void)
{
    int t;
    ctfflag_t *f;
    mobj_t *mo;

    if (!ctf_on)
        return;
#ifdef CTF_TEST
    /* test builds only (make EXTRA_DEFS=-DCTF_TEST): player 1 takes the blue flag after 2 s, dies 5 s later */
    if (mp_leveltic == TICRATE * 2 && players[0].mo && ctf[1].flag && MP_Team(0) == 0)
    {
        mo = players[0].mo;
        P_UnsetThingPosition(mo);
        mo->x = ctf[1].homex + 48 * FRACUNIT;
        mo->y = ctf[1].homey;
        P_SetThingPosition(mo);
        mo->z = mo->floorz = mo->subsector->sector->floorheight;
        CTF_Touch(ctf[1].flag, mo);
    }
    if (mp_leveltic == TICRATE * 7 && players[0].mo && CTF_Carrying(0) == 1)
        P_DamageMobj(players[0].mo, NULL, NULL, 10000);
#endif
    for (t = 0; t < 2; t++)
    {
        f = &ctf[t];
        if (f->carrier >= 0 && f->above)
        {
            mo = players[f->carrier].mo;
            if (!mo || mo->health <= 0)
                continue;
            P_UnsetThingPosition(f->above);
            f->above->x = mo->x;
            f->above->y = mo->y;
            P_SetThingPosition(f->above);
            f->above->z = mo->z + mo->height + 8 * FRACUNIT;
            f->above->floorz = f->above->subsector->sector->floorheight;
            f->above->ceilingz = f->above->subsector->sector->ceilingheight;
        }
        if (!f->home && f->carrier < 0 && f->returntic && mp_leveltic >= f->returntic)
        {
            CTF_ReturnHome(t);
            sprintf(ctf_msg, "The %c%s%c flag has returned!", t ? MSG_BLUE : MSG_RED, teamword[t], MSG_WHITE);
            CTF_Announce();
            S_StartSound(NULL, sfx_itemup);
        }
    }
}

/*------------------------------------------------------------------------------------------------------------ */
/* bots (b_bot.c B_ItemValue): how much a flag is worth to player p, 0 = not a goal */

int CTF_FlagValue(int p, mobj_t *mo)
{
    int t = CTF_FlagTeam(mo), mine = MP_Team(p);

    if (t < 0)
        return 0;
    if (t != mine)
        return 600;                                 /* theirs: take it */
    if (!ctf[t].home)
        return 400;                                 /* ours, dropped: bring it back */
    return (CTF_Carrying(p) == (mine ^ 1)) ? 2000 : 0;  /* ours at home: capture there */
}

/* the demon key lump for the HUD (the flag player p carries), or -1 */
int CTF_CarriedFlagLump(int p)
{
    int t = CTF_Carrying(p);
    state_t *st;

    if (t < 0)
        return -1;
    st = &states[mobjinfo[flagtype[t]].spawnstate];
    return sprites[st->sprite].spriteframes[st->frame & FF_FRAMEMASK].lump[0];
}
