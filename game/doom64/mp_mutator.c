/* mp_mutator.c -- [MP] Mutators (Doom 64 splitscreen mod)
 *
 * One DM flag, "Mutator" (mpsettings.mutator), in deathmatch, Team Deathmatch and co-op alike:
 *
 *   None             the game as it is
 *   Item Randomizer  every pickup (weapons, ammo, health, armour, powerups) becomes a random pickup; one that
 *                    respawns is rolled again
 *   Full Randomizer  everything a map placed (monsters, pickups, decorations, barrels) can become anything else
 *                    placeable, after PsyDoomX's Randomizer (PsyDoom/Randomizer.cpp): weighted draws (monsters 24,
 *                    weapons 16, ammo/health/armour 8, powerups 5, scenery 3) without replacement until one fits;
 *                    nothing that never blocked the way may become a solid decoration, and a solid one only a
 *                    smaller one; a thing whose death or pickup a map waits on (MF_TRIGDEATH / MF_TRIGTOUCH) stays
 *                    killable / collectable. Monsters are only drawn where the Monsters flag allows them. Keys, demon
 *                    artifacts, teleport destinations and markers are never touched. Every spawn hands the player
 *                    a random weapon and a big pack of its ammo (PsyDoomX's grantStartingWeapon).
 *   Instagib         no weapons or ammo (they become health bonuses); everyone has the fist and a plain Unmaker
 *                    (no demon artifacts) with infinite ammo ("INF"); any hit from a player kills and gibs
 *   Rocket Arena     weapons become health bonuses, ammo armour bonuses; everyone has the fist and a rocket
 *                    launcher with infinite rockets
 *   Super Shotguns   all ammo becomes shells, weapons become shells; everyone has the fist and a super shotgun
 *   Slappers Only    weapons become berserk packs, ammo becomes health bonuses; everyone has only the fist
 *
 * Pickup swaps happen as each map thing spawns (P_SpawnMapThing), so things spawned later by a macro and items
 * that respawn follow the mutator too. Nothing is taken out, only swapped, so a pickup a map waits on
 * (MTF_ONTOUCH) is still there to fire its trigger. Map things of type 0 are MT_CAMERA (scripted camera spots).
 *
 * Randomness: a generator of its own, so the game's P_Random sequence is untouched. Seeded per level from the map,
 * a level counter and (local games only) the clock at game start; a networked port (mp_localplayer >= 0) leaves the
 * clock out so every console rolls the same level.
 *
 * Ports: add mp_mutator.c to the build next to mp_main.c.
 */

#include "doomdef.h"
#include "p_local.h"
#include "r_local.h"

extern int clipammo[NUMAMMO];   /* p_inter.c */

extern mobj_t   *checkthing;
extern int      testflags;
extern fixed_t  testradius, testx, testy;
boolean PB_CheckPosition(void);

static unsigned int mu_rng = 1;
static unsigned int mu_sessionseed;
static int          mu_levelcount;

char *mu_names[NUMMUTATORS] =
{
    "None", "Item Randomizer", "Full Randomizer", "Instagib", "Rocket Arena", "Super Shotguns", "Slappers Only"
};

int MU_Mutator(void)
{
    if (!MP_ACTIVE())
        return MU_NONE;
    return (mpsettings.mutator >= 0 && mpsettings.mutator < NUMMUTATORS) ? mpsettings.mutator : MU_NONE;
}

static unsigned int MU_Random(void)
{
    mu_rng ^= mu_rng << 13;
    mu_rng ^= mu_rng >> 17;
    mu_rng ^= mu_rng << 5;
    return mu_rng;
}

static int MU_RandomBelow(int n)
{
    return (n > 0) ? (int)(MU_Random() % (unsigned int)n) : 0;
}

/* a new game: local games take the clock, networked ones stay deterministic */
void MU_NewGame(void)
{
    mu_sessionseed = (mp_localplayer < 0) ? (unsigned int)osGetCount() : 0;
    mu_levelcount = 0;
}

static void MU_SeedLevel(void)
{
    mu_levelcount++;
    mu_rng = mu_sessionseed ^ ((unsigned int)gamemap * 7919u) ^ ((unsigned int)mu_levelcount * 104729u) ^ 0x9e3779b9u;
    if (mu_rng == 0)
        mu_rng = 1;
}

/*------------------------------------------------------------------------------------------------------------ */
/* what things are */

static boolean MU_IsWeapon(int dn)
{
    switch (dn)
    {
    case 2001: case 82: case 2002: case 2003: case 2004: case 2005: case 2006: case 84:
        return true;
    }
    return false;
}

static int MU_AmmoSize(int dn)  /* 1 small, 2 big, 0 not ammo */
{
    switch (dn)
    {
    case 2007: case 2008: case 2010: case 2047:
        return 1;
    case 2048: case 2049: case 2046: case 17: case 8:
        return 2;
    }
    return 0;
}

static boolean MU_IsSupply(int dn)  /* health and armour */
{
    switch (dn)
    {
    case 2011: case 2012: case 2014: case 2015: case 2018: case 2019:
        return true;
    }
    return false;
}

static boolean MU_IsPowerup(int dn)
{
    switch (dn)
    {
    case 2013: case 2022: case 2023: case 2024: case 2025: case 2026: case 2045: case 83:
        return true;
    }
    return false;
}

static boolean MU_IsPickup(int dn)
{
    return MU_IsWeapon(dn) || MU_AmmoSize(dn) || MU_IsSupply(dn) || MU_IsPowerup(dn);
}

#define W_MONSTER   24
#define W_WEAPON    16
#define W_SUPPLY    8
#define W_POWERUP   5
#define W_SCENERY   3

static int MU_Weight(int type)
{
    int dn = mobjinfo[type].doomednum;

    if (mobjinfo[type].flags & MF_COUNTKILL)
        return W_MONSTER;
    if (MU_IsWeapon(dn))
        return W_WEAPON;
    if (MU_AmmoSize(dn) || MU_IsSupply(dn))
        return W_SUPPLY;
    if (MU_IsPowerup(dn))
        return W_POWERUP;
    return W_SCENERY;
}

/* may this type be placed by the randomizers? */
static boolean MU_Placeable(int type)
{
    int dn = mobjinfo[type].doomednum;

    if (dn <= 0)
        return false;
    switch (type)
    {
    case MT_PLAYERBOT1: case MT_PLAYERBOT2: case MT_PLAYERBOT3:     /* the intro's marine dummies */
    case MT_CYBORG_TITLE:
    case MT_RESURRECTOR:                                            /* the last boss */
    case MT_DEST_TELEPORT: case MT_DEST_PROJECTILE:
    case MT_FAKEITEM: case MT_LASERMARKER:
    case MT_ITEM_BLUECARDKEY: case MT_ITEM_REDCARDKEY: case MT_ITEM_YELLOWCARDKEY:
    case MT_ITEM_YELLOWSKULLKEY: case MT_ITEM_REDSKULLKEY: case MT_ITEM_BLUESKULLKEY:
    case MT_ITEM_ARTIFACT1: case MT_ITEM_ARTIFACT2: case MT_ITEM_ARTIFACT3:
    case MT_GIB_CRUSHED:
        return false;
    }
    return true;
}

static boolean MU_MonstersAllowed(void)
{
    if (mpsettings.monsters == MPMON_BOTH)
        return true;
    if (mpsettings.monsters == MPMON_NONE)
        return false;
    return MP_COOP();
}

/* a weighted random type from those 'ok' accepts (draws without replacement until accepted) */
#define MAXCAND 128
static int mu_cand[MAXCAND], mu_weight[MAXCAND], mu_ncand;

static void MU_BuildCandidates(boolean pickupsonly)
{
    int i;
    boolean monsters = MU_MonstersAllowed();

    mu_ncand = 0;
    for (i = 0; i < NUMMOBJTYPES && mu_ncand < MAXCAND; i++)
    {
        if (!MU_Placeable(i))
            continue;
        if (pickupsonly && !MU_IsPickup(mobjinfo[i].doomednum))
            continue;
        if ((mobjinfo[i].flags & MF_COUNTKILL) && !monsters)
            continue;
        mu_cand[mu_ncand] = i;
        mu_weight[mu_ncand] = MU_Weight(i);
        mu_ncand++;
    }
}

/*------------------------------------------------------------------------------------------------------------ */
/* map things (P_SpawnMapThing): the doomednum to spawn instead, or -1 for nothing (0 is MT_CAMERA's doomednum) */

static int MU_RandomPickup(void)
{
    int i, total = 0, roll;
    int cand[48], weight[48], n = 0;

    for (i = 0; i < NUMMOBJTYPES && n < 48; i++)
    {
        int dn = mobjinfo[i].doomednum;
        if (dn > 0 && MU_Placeable(i) && MU_IsPickup(dn))
        {
            cand[n] = dn;
            weight[n] = MU_Weight(i);
            total += weight[n];
            n++;
        }
    }
    roll = MU_RandomBelow(total);
    for (i = 0; i < n; i++)
    {
        roll -= weight[i];
        if (roll < 0)
            return cand[i];
    }
    return n ? cand[n - 1] : 2014;
}

int MU_MapThingType(mapthing_t *mthing)
{
    int dn = mthing->type;
    int m = MU_Mutator();

    if (m == MU_NONE || m == MU_FULLRANDOM)
        return dn;      /* the full randomizer works on the spawned things (MU_LevelSetup) */

    if (m == MU_ITEMRANDOM)
        return MU_IsPickup(dn) ? MU_RandomPickup() : dn;

    if (MU_IsWeapon(dn))
    {
        switch (m)
        {
        case MU_INSTAGIB:   return 2014;                    /* health bonus */
        case MU_ROCKETS:    return 2014;                    /* health bonus */
        case MU_SSG:        return 2008;                    /* shells */
        case MU_SLAPPERS:   return 2023;                    /* berserk */
        }
    }
    switch (MU_AmmoSize(dn))
    {
    case 1:
    case 2:
        switch (m)
        {
        case MU_INSTAGIB:   return 2014;
        case MU_ROCKETS:    return 2015;                    /* armour bonus */
        case MU_SSG:        return (MU_AmmoSize(dn) == 2) ? 2049 : 2008;
        case MU_SLAPPERS:   return 2014;
        }
    }
    return dn;
}

/* an item coming back (mp_main.c item respawn queue): the randomizers roll it again */
int MU_RespawnType(int type)
{
    int m = MU_Mutator(), dn, i;

    if (m != MU_ITEMRANDOM && m != MU_FULLRANDOM)
        return type;
    if (!MU_IsPickup(mobjinfo[type].doomednum))
        return type;
    dn = MU_RandomPickup();
    for (i = 0; i < NUMMOBJTYPES; i++)
        if (mobjinfo[i].doomednum == dn)
            return i;
    return type;
}

/*------------------------------------------------------------------------------------------------------------ */
/* Full Randomizer: turn the spawned things into other things (P_SpawnPlayer, before the players and bots) */

static boolean MU_PermanentBlocker(int type)
{
    return (mobjinfo[type].flags & MF_SOLID) && !(mobjinfo[type].flags & MF_SHOOTABLE);
}

static boolean MU_Fits(mobj_t *mo, int type)
{
    mobjinfo_t *info = &mobjinfo[type];
    sector_t *sec;

    if (MU_PermanentBlocker(type))
    {
        if (!MU_PermanentBlocker(mo->type) || info->radius > mobjinfo[mo->type].radius)
            return false;   /* never add a blockage the map did not have */
    }
    if (!(info->flags & MF_SOLID))
        return true;

    sec = mo->subsector->sector;
    if (sec->ceilingheight - sec->floorheight < info->height)
        return false;

    checkthing = mo;        /* PB_CheckThing skips the thing itself */
    testflags = info->flags;
    testradius = info->radius;
    testx = mo->x;
    testy = mo->y;
    return PB_CheckPosition();
}

static void MU_Morph(mobj_t *mo, int type)
{
    mobjinfo_t *info = &mobjinfo[type];
    state_t *st;
    int kept = mo->flags & (MF_AMBUSH | MF_TRIGTOUCH | MF_TRIGDEATH | MF_COUNTSECRET | MF_NOINFIGHTING);

    P_UnsetThingPosition(mo);
    mo->type = type;
    mo->info = info;
    mo->radius = info->radius;
    mo->height = info->height;
    mo->health = info->spawnhealth;
    mo->reactiontime = info->reactiontime;
    mo->alpha = info->alpha;
    mo->palette = info->palette;
    mo->flags = info->flags | kept;
    P_SetThingPosition(mo);

    mo->floorz = mo->subsector->sector->floorheight;
    mo->ceilingz = mo->subsector->sector->ceilingheight;
    mo->z = (info->flags & MF_SPAWNCEILING) ? mo->ceilingz - info->height : mo->floorz;

    /* by hand, as P_SpawnMobj: the spawn state's action must not run before the players exist */
    st = &states[info->spawnstate];
    mo->state = st;
    mo->tics = st->tics;
    mo->sprite = st->sprite;
    mo->frame = st->frame;
    if (mo->tics > 0)
        mo->tics = 1 + MU_RandomBelow(mo->tics);
}

void MU_LevelSetup(void)
{
    mobj_t *mo;
    int rem[MAXCAND], remw[MAXCAND], nrem, total, roll, k, cand;
    boolean mustkill, musttouch;

    MU_SeedLevel();
    if (MU_Mutator() != MU_FULLRANDOM)
        return;

    MU_BuildCandidates(false);
    if (!mu_ncand)
        return;

    for (mo = mobjhead.next; mo != &mobjhead; mo = mo->next)
    {
        if (mo->player || !MU_Placeable(mo->type))
            continue;

        mustkill = (mo->flags & MF_TRIGDEATH) != 0;
        musttouch = (mo->flags & MF_TRIGTOUCH) != 0;

        for (k = 0; k < mu_ncand; k++)
        {
            rem[k] = mu_cand[k];
            remw[k] = mu_weight[k];
        }
        nrem = mu_ncand;

        while (nrem > 0)
        {
            for (total = 0, k = 0; k < nrem; k++)
                total += remw[k];
            roll = MU_RandomBelow(total);
            for (k = 0; k < nrem - 1; k++)
            {
                roll -= remw[k];
                if (roll < 0)
                    break;
            }
            cand = rem[k];
            rem[k] = rem[nrem - 1];
            remw[k] = remw[nrem - 1];
            nrem--;

            if (cand == mo->type)
                break;      /* rolled itself: left as it is */
            if (mustkill && !(mobjinfo[cand].flags & MF_COUNTKILL))
                continue;
            if (musttouch && !(mobjinfo[cand].flags & MF_SPECIAL))
                continue;
            if (!MU_Fits(mo, cand))
                continue;
            MU_Morph(mo, cand);
            break;
        }
    }

    /* the intermission counts what is in the level now */
    totalkills = totalitems = 0;
    for (mo = mobjhead.next; mo != &mobjhead; mo = mo->next)
    {
        if (mo->flags & MF_COUNTKILL)
            totalkills++;
        if (mo->flags & MF_COUNTITEM)
            totalitems++;
    }
}

/*------------------------------------------------------------------------------------------------------------ */
/* players */

/* Full Randomizer: a random weapon (not the fist or pistol) and what two pickups and a box of its ammo hold, as
   PsyDoomX's grantStartingWeapon: a rolled level can put a crowd in front of a player holding a pistol */
static void MU_GrantRandomWeapon(player_t *p)
{
    static const int weapons[] = { wp_chainsaw, wp_shotgun, wp_supershotgun, wp_chaingun, wp_missile, wp_plasma, wp_bfg };
    int w = weapons[MU_RandomBelow(sizeof(weapons) / sizeof(weapons[0]))];
    int a = weaponinfo[w].ammo;

    p->weaponowned[w] = true;
    if (a != am_noammo)
    {
        p->ammo[a] += 7 * clipammo[a];
        if (p->ammo[a] > p->maxammo[a])
            p->ammo[a] = p->maxammo[a];
    }
    p->readyweapon = p->pendingweapon = w;
}

/* on every spawn (P_SpawnPlayerAt, before the weapon psprite is set up): the mutator's weapons only */
void MU_PlayerLoadout(player_t *p)
{
    int m = MU_Mutator(), w, weapon;

    if (m == MU_FULLRANDOM)
        MU_GrantRandomWeapon(p);
    if (m < MU_INSTAGIB)
        return;

    for (w = 0; w < NUMWEAPONS; w++)
        p->weaponowned[w] = false;
    for (w = 0; w < NUMAMMO; w++)
        p->ammo[w] = 0;
    p->weaponowned[wp_fist] = true;

    switch (m)
    {
    case MU_INSTAGIB:
        weapon = wp_laser;
        p->artifacts = 0;   /* the plain Unmaker */
        p->ammo[am_cell] = p->maxammo[am_cell];
        break;
    case MU_ROCKETS:
        weapon = wp_missile;
        p->ammo[am_misl] = p->maxammo[am_misl];
        break;
    case MU_SSG:
        weapon = wp_supershotgun;
        p->ammo[am_shell] = 20;
        break;
    default:
        weapon = wp_fist;
        break;
    }
    p->weaponowned[weapon] = true;
    p->readyweapon = p->pendingweapon = weapon;
}

/* the ammo the mutator never runs out of, or -1 */
int MU_InfiniteAmmo(void)
{
    switch (MU_Mutator())
    {
    case MU_INSTAGIB:   return am_cell;
    case MU_ROCKETS:    return am_misl;
    }
    return -1;
}

/* every tic (P_PlayerThink) */
void MU_PlayerThink(player_t *p)
{
    int a = MU_InfiniteAmmo();

    if (a >= 0)
        p->ammo[a] = p->maxammo[a];
}

/* P_DamageMobj: Instagib makes any hit from a player a kill that gibs */
int MU_Damage(mobj_t *target, mobj_t *source, int damage)
{
    if (MU_Mutator() != MU_INSTAGIB || !source || !source->player || target == source)
        return damage;
    return (damage < 1000) ? 1000 : damage;
}
