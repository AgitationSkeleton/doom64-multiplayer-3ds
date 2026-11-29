/* p_dmfix.c -- [MP] deathmatch map fixes (Doom 64 splitscreen mod)
 *
 * 1. Keys. In deathmatch every player, human or bot, carries all six keys (blue/yellow/red key cards and skull
 *    keys) from every spawn and respawn, so every key-locked door, line and macro opens for everyone. Keys are not
 *    spawned in deathmatch (MF_NOTDMATCH), so this is the only way to get them. Single player and coop unchanged.
 *
 * 2. One-way triggers (deathmatch with DM Trigger Fixes on). The original maps are built for one player going
 *    forward: doors that shut and stay shut behind you, bars and floors that rise for good, lifts that go up and
 *    stay, ceilings that come down to seal a passage, macros that do all of these. In deathmatch someone sets one
 *    off and part of the map is gone for the rest of the match. tools/dmfix/dmseal.py lists them per map
 *    (docs/DM_TRIGGERS.md). The rule here is general, so it covers every map, macro and special:
 *
 *    - A sector is watched when it is moved only by one-shot triggers (non-repeatable lines, or macros started
 *      by non-repeatable lines / thing triggers). Sectors moved by a repeatable trigger are reversible by design
 *      (lifts, raise doors, repeatable macros) and are left alone, so their own sequences are never disturbed.
 *    - Each watched sector remembers its most open resting state (lowest floor, highest ceiling while no mover
 *      is running on it), starting with its map-start heights. When it comes to rest more closed than that (a
 *      door shut for good, a floor raised, a ceiling lowered), it moves back after DMF_DELAY: ceiling up and/or
 *      floor down, never into anything, so nobody is crushed. A floor is not lowered while a player stands on it,
 *      and nothing is moved while a running macro is still working on the sector's tag.
 *    - When the sector is back, the one-shot triggers that act on its tag are re-armed (line special restored,
 *      switch texture flipped back, macro re-enabled), so a raised bridge or a lift-up-and-stay can be used again
 *      and a door that shuts behind you shuts again next time, then reopens.
 *    - Triggers that can never fire in deathmatch: things deathmatch does not spawn (monsters with the default
 *      Monsters setting, keys, MTF_NODEATHMATCH things) whose death or pickup would fire a line tag (MTF_ONDEATH /
 *      MTF_ONTOUCH). Their tags are fired once, one at a time, shortly after the level starts, as if the monsters
 *      had been killed, so the doors and lifts they open are open. Tags whose action would end the level, teleport
 *      or freeze the activator, fire a trap at it, need the demon keys or loop (246, boss waves) are skipped, and
 *      a macro fired this way that still runs after DMF_ORPHANMAX is stopped, so it never holds the macro slot.
 *    - Two-sided lines that a macro turns into walls (218 Modify Line Flags adding ML_BLOCKING) are opened
 *      again after the same delay.
 *    - A small per-map override table (dm_overrides) covers floors that sink into pits with no way out, which the
 *      rule keeps because lowering is normally how maps open up.
 *    - Exit and secret exit specials (and macros with them) are never re-armed or fired here; Allow DM Exit
 *      decides about exits.
 *
 *    Bots: b_bot.c floods its route graph with the live sector heights and line specials every time it plans, so
 *    reverted sectors and re-armed doors are used as soon as they happen; the graph itself (leaf polygons,
 *    ML_BLOCKING, teleporter lines) is not changed by anything here. DM_LevelSetup runs before MP_SpawnPlayers,
 *    which builds the graph.
 *
 *    Cost: one thinker; every DMF_PERIOD tics it looks at the watched sectors only (a few dozen per map).
 *
 * Ports (Xbox, 3DS): add p_dmfix.c to the build next to mp_main.c/b_bot.c.
 */

#include "doomdef.h"
#include "p_local.h"
#include "r_local.h"
#include "p_dmfix.h"

extern int          tempMacroIndex;     /* p_macros.c: the running macro */
extern mapthing_t   *spawnlist;         /* p_setup.c: MTF_SPAWN things waiting to be spawned */
extern int          spawncount;

#define DMF_DELAY       (TICRATE * 5)   /* rest this long more closed than the best state before moving back */
#define DMF_PERIOD      4               /* tics between checks */
#define DMF_SPEED       (VDOORSPEED * 2)
#define MAXSKIPTIDS     48
#define MAXORPHANS      16

#define MK_ONESHOT      1
#define MK_REPEAT       2

typedef struct
{
    sector_t    *sec;
    fixed_t     wmfloor, wmceil;    /* most open resting state so far */
    short       timer;              /* tics at rest more closed than that */
    char        reverting;
    char        keepfloor;          /* per-map override: the floor goes back to its map-start height, up or down */
} dmsec_t;

/* Per-map overrides, for what the general rule cannot decide (found with tools/dmfix/dmseal.py, see
   docs/DM_TRIGGERS.md). The rule keeps lowered floors, because lowering is how the maps open things; these floors
   sink into pits nobody can climb out of. */
typedef struct
{
    short map;
    short tag;      /* sectors with this tag: floor back to the map-start height */
} dmoverride_t;

static const dmoverride_t dm_overrides[] =
{
    /* MAP21: macro 257 (use line 1404) drops sectors 34, 35 and 56 from -128 to -536 while it raises the rest of
       the room into steps. The pit has no way back up in deathmatch (dmseal.py: 86 sectors cut off). */
    { 21, 27 },
};

typedef struct
{
    short   line;
    short   macro;      /* macro index, -1 for a plain line special */
    short   special;    /* original line special */
    short   swtex;      /* original switch texture, -1 = no switch */
} dmarm_t;

typedef struct
{
    line_t      *line;
    short       timer;
} dmline_t;

static boolean  dm_on;
static dmline_t *dm_lines;              /* two-sided lines a macro may make blocking (218), open at map start */
static int      dm_numlines;
static dmsec_t  *dm_secs;
static int      dm_numsecs;
static dmarm_t  *dm_arms;
static int      dm_numarms;
static int      *dm_macroid;            /* original first id of each macro */
static int      dm_tick;
static int      dm_leveltics;           /* tics since the level started (gametic restarts after setup) */

static short    skiptids[MAXSKIPTIDS];
static int      numskiptids;
static short    orphans[MAXORPHANS];
static int      numorphans, nextorphan, orphantic;
static int      orphanmacro, orphanstart;   /* macro started by an orphan tag, and when */

#define DMF_ORPHANMAX   (TICRATE * 60)  /* an orphan macro still running after this is stopped (it holds the one
                                           macro slot every other macro in the map needs) */

/* gates: one-shot triggers that move sectors, fired once when the level starts (see DM_FindOpeners) */
static short    *openers;               /* line numbers */
int             numopeners, nextopener; /* global for AutoDrive watches */
static int      openertic;
#define MAXOPRUN        4               /* gate macros at a time with Parallel Scripts (1 without) */
static int      opmacro[MAXOPRUN], opstart[MAXOPRUN], numopruns;
#define DMF_OPENERSTART (TICRATE / 2)
#define DMF_OPENERMAX   (TICRATE * 30)  /* a gate macro still running after this is stopped (they run without
                                           their delays, so this only catches one waiting on something stuck) */

/* does any running macro move sectors tagged 'tag' / make lines tagged 'tag' blocking? */
static boolean DM_MacroTouches(int m, int tag);
static boolean DM_MacroTouchesLine(int m, int tag);

static boolean DM_RunningTouches(int tag, boolean (*touches)(int, int))
{
    int run[8], n, k;

    n = P_RunningMacros(run);
    for (k = 0; k < n; k++)
        if (touches(run[k], tag))
            return true;
    return false;
}

/* macro index (0-based) behind tag 'tag' as P_ActivateLineByTag would run it, or -1 */
static int DM_TagMacro(int tag)
{
    int k, sp;

    for (k = 0; k < numlines; k++)
    {
        if (lines[k].tag != tag)
            continue;
        sp = SPECIALMASK(lines[k].special);
        return (sp >= 256) ? sp - 256 : -1;
    }
    return -1;
}

/*============================================================================ */
/* keys */
/*============================================================================ */

void DM_GiveKeys(player_t *p)
{
    int i;

    if (!MP_DM())
        return;
    for (i = 0; i < NUMCARDS; i++)
        p->cards[i] = true;
    /* Unmaker Upgrades: the demon artifacts (deathmatch never spawns them) */
    p->artifacts = (1 << mpsettings.unmakerlevel) - 1;
}

/*============================================================================ */
/* specials */
/*============================================================================ */

/* line specials that move the floor/ceiling of the sectors tagged like the line */
static boolean DM_MovesSectors(int sp)
{
    switch (sp)
    {
    case 2: case 3: case 4: case 5: case 6: case 8: case 10: case 16: case 19: case 22: case 25: case 30:
    case 36: case 37: case 38: case 43: case 44: case 53: case 56: case 58: case 59: case 66: case 67:
    case 100: case 108: case 109: case 110: case 119: case 121: case 122: case 123: case 141:
    case 210: case 212: case 214: case 226: case 227: case 228: case 229: case 232: case 236: case 237:
    case 238: case 239: case 241: case 244: case 245: case 247: case 252:
        return true;
    }
    return false;
}

/* would firing this special on its own end the level, or act on the thing that fired it? */
static boolean DM_Unsafe(int sp)
{
    switch (sp)
    {
    case 52: case 124:              /* exit, secret exit */
    case 39: case 125: case 249:    /* teleports move the activator */
    case 233:                       /* freeze the activator */
    case 202: case 231:             /* trap missiles aimed at the activator */
    case 90: case 91: case 92:      /* artifact switches: the activator would need the demon keys */
    case 246:                       /* macro restart: long boss-wave loops would hold the macro slot */
        return true;
    }
    return false;
}

static boolean DM_IsExit(int sp)
{
    return sp == 52 || sp == 124;
}

static boolean DM_MacroHas(int m, boolean (*test)(int))
{
    macro_t *mac;

    if (m < 0 || m >= nummacros)
        return false;
    for (mac = macros[m]; mac->id != 0; mac++)
        if (test(SPECIALMASK(mac->special)))
            return true;
    return false;
}

/* does macro m move sectors tagged 'tag'? */
static boolean DM_MacroTouches(int m, int tag)
{
    macro_t *mac;

    if (m < 0 || m >= nummacros || tag == 0)
        return false;
    mac = macros[m];
    if (mac->id == 0)
        return false;
    for (; mac->id != 0; mac++)
        if (mac->tag == tag && DM_MovesSectors(SPECIALMASK(mac->special)))
            return true;
    return false;
}

static boolean DM_MacroTouchesLine(int m, int tag)
{
    macro_t *mac;

    if (m < 0 || m >= nummacros)
        return false;
    for (mac = macros[m]; mac->id != 0; mac++)
        if (SPECIALMASK(mac->special) == 218 && mac->tag == tag)
            return true;
    return false;
}

/*============================================================================ */
/* level setup */
/*============================================================================ */

void DM_SkippedThing(mapthing_t *mt)
{
    if (mt->tid && (mt->options & (MTF_ONTOUCH | MTF_ONDEATH)) && numskiptids < MAXSKIPTIDS)
        skiptids[numskiptids++] = mt->tid;
}

/* sectors EV_BuildStairs raises after the tagged one (same floor texture, through lines it faces) */
static void DM_MarkStairs(unsigned char *mark, int secnum, int bit)
{
    sector_t *sec = &sectors[secnum];
    int texture = sec->floorpic;
    int i, n, next, guard;

    for (guard = 0; guard < numsectors; guard++)
    {
        next = -1;
        for (i = 0; i < sec->linecount; i++)
        {
            line_t *ld = sec->lines[i];
            if (!(ld->flags & ML_TWOSIDED) || ld->frontsector != sec || !ld->backsector)
                continue;
            if (ld->backsector->floorpic != texture)
                continue;
            n = ld->backsector - sectors;
            if (mark[n] & bit)
                continue;
            next = n;
            break;
        }
        if (next < 0)
            return;
        mark[next] |= bit;
        sec = &sectors[next];
    }
}

static void DM_MarkTag(unsigned char *mark, int tag, int bit, boolean stairs)
{
    int s;

    if (tag == 0)
        return;
    for (s = 0; s < numsectors; s++)
    {
        if (sectors[s].tag != tag)
            continue;
        mark[s] |= bit;
        if (stairs)
            DM_MarkStairs(mark, s, bit);
    }
}

static void DM_FindOrphans(void)
{
    int i, j, k, tid, sp;
    mobj_t *mo;
    line_t *ld;

    numorphans = nextorphan = 0;
    orphantic = TICRATE * 2;
    orphanmacro = -1;

    for (i = 0; i < numskiptids; i++)
    {
        tid = skiptids[i];
        for (j = 0; j < i; j++)
            if (skiptids[j] == tid)
                break;
        if (j < i)
            continue; /* already seen */

        /* something with this tid is still in the level: it fires the tag itself */
        for (mo = mobjhead.next; mo != &mobjhead; mo = mo->next)
            if (mo->tid == tid && (mo->flags & (MF_TRIGDEATH | MF_TRIGTOUCH)))
                break;
        if (mo != &mobjhead)
            continue;
        for (k = 0; k < spawncount; k++)
            if (spawnlist[k].tid == tid && (spawnlist[k].options & (MTF_ONTOUCH | MTF_ONDEATH)))
                break;
        if (k < spawncount)
            continue;

        /* P_ActivateLineByTag uses the first line with the tag */
        for (k = 0, ld = lines; k < numlines; k++, ld++)
            if (ld->tag == tid)
                break;
        if (k == numlines || !ld->special)
            continue;
        sp = SPECIALMASK(ld->special);
        if (sp >= 256 ? DM_MacroHas(sp - 256, DM_Unsafe) : DM_Unsafe(sp))
            continue;
        if (numorphans < MAXORPHANS)
            orphans[numorphans++] = tid;
    }
}

/* Gates. The original maps are played from the start, so bars, doors and walls that a switch or walk line opens
   are closed when the level begins, often with the switch on the far side. Deathmatch starts (the map's own and
   the ones tools/mapconv adds, placed as if every opening were open) can be past them, so a player can spawn
   behind bars nobody can open. With DM Trigger Fixes every one-shot trigger that moves sectors is fired once when
   the level starts, so the map starts out in its played-through state: plain line specials all at once, macros
   side by side where they move different sectors (each stopped after DMF_OPENERMAX). Whatever that closes again
   (a door shutting behind you) is reopened by the watch below, the same as when a player sets it off.
   Gate macros run sanitised (DM_GateStepSkipped, called from P_UseSpecialLine): their trap, freeze, teleport,
   camera, quake, crusher and delay steps do nothing, so a set piece (a floor that sinks while revenant missiles
   fly and the screen shakes) just opens, at once. Never fired: exits and looping macros, and among plain line
   specials the ones listed in DM_OpenerSkip and lines no player can trigger (tag triggers). One-shot plain closing
   lines (3, 43, 110: a door that shuts behind you) are disarmed instead. */
static boolean DM_OpenerSkip(int sp)
{
    switch (sp)
    {
    case 6: case 25: case 44: case 56: case 141: case 232:  /* crushers */
    case 53: case 54: case 57:                              /* perpetual lift, lift / crusher stop */
    case 200: case 201: case 243:                           /* cameras (they take over the activator's view) */
    case 225: case 240: case 253: case 254:                 /* quake, random trigger, cheat menu, logo */
        return true;
    }
    return DM_Unsafe(sp);
}

/* macro steps a gate macro skips */
static boolean DM_GateMute(int sp)
{
    switch (sp)
    {
    case 203:                                               /* delays: run straight through */
    case 3: case 16: case 43: case 110:                     /* closing doors / ceilings: gates only open */
    case 6: case 25: case 44: case 56: case 141: case 232:  /* crushers */
    case 53: case 54: case 57:
    case 200: case 201: case 243:                           /* cameras */
    case 225: case 240: case 253: case 254:
    case 39: case 125: case 249:                            /* teleports */
    case 202: case 231: case 233:                           /* traps, freeze */
    case 90: case 91: case 92:
        return true;
    }
    return false;
}

/* gate macros are never: exits, loops */
static boolean DM_GateNever(int sp)
{
    return sp == 52 || sp == 124 || sp == 246;
}

/* p_spec.c P_UseSpecialLine, for each macro step: skip it? */
boolean DM_GateStepSkipped(int macroindex, int sp)
{
    int i;

    if (!dm_on || !DM_GateMute(sp))
        return false;
    for (i = 0; i < numopruns; i++)
        if (opmacro[i] == macroindex)
            return true;
    return false;
}

static void DM_FindOpeners(void)
{
    int i, n, sp, pass;
    line_t *ld;

    numopeners = nextopener = 0;
    numopruns = 0;
    openertic = DMF_OPENERSTART;
    openers = NULL;

    for (pass = 0; pass < 2; pass++)
    {
        for (i = n = 0, ld = lines; i < numlines; i++, ld++)
        {
            sp = SPECIALMASK(ld->special);
            if (!sp || !(ld->special & (MLU_USE | MLU_CROSS | MLU_SHOOT)))
                continue;
            if ((ld->special & MLU_REPEAT) && sp != 31 && sp != 118)
                continue;   /* repeatable: except open-and-stay doors, usable from one side only */
            if (sp >= 256)
            {
                if (sp - 256 >= nummacros || macros[sp - 256]->id <= 0 ||
                    DM_MacroHas(sp - 256, DM_GateNever) || !DM_MacroHas(sp - 256, DM_MovesSectors))
                    continue;
            }
            else if ((sp == 31 || sp == 118) ? !ld->backsector :
                     (DM_OpenerSkip(sp) || !DM_MovesSectors(sp)))
                continue;   /* open-and-stay doors (31, 118) count: their line may face the other way */
            if (pass)
                openers[n] = i;
            n++;
        }
        if (!n)
            return;
        if (!pass)
            openers = Z_Malloc(n * sizeof(short), PU_LEVEL, NULL);
    }
    numopeners = n;
}

static void DM_T_Watch(thinker_t *t);

/* tags that 218 (Modify Line Flags) steps in the map's macros act on */
#define MAXFLAGTAGS 32
static short    flagtags[MAXFLAGTAGS];
static int      numflagtags;

static void DM_FindFlagTags(void)
{
    int m, k;
    macro_t *mac;

    numflagtags = 0;
    for (m = 0; m < nummacros; m++)
        for (mac = macros[m]; mac->id != 0; mac++)
        {
            if (SPECIALMASK(mac->special) != 218 || mac->tag == 0)
                continue;
            for (k = 0; k < numflagtags; k++)
                if (flagtags[k] == mac->tag)
                    break;
            if (k == numflagtags && numflagtags < MAXFLAGTAGS)
                flagtags[numflagtags++] = mac->tag;
        }
}

static boolean DM_FlagTarget(int tag)
{
    int k;

    if (tag == 0)
        return false;
    for (k = 0; k < numflagtags; k++)
        if (flagtags[k] == tag)
            return true;
    return false;
}

#ifdef DMFIX_TEST
static void DM_TestSetup(void);
#endif

void DM_LevelSetup(void)
{
    unsigned char *mark;
    int i, j, n, sp, bit;
    line_t *ld;
    macro_t *mac;
    thinker_t *th;

    dm_on = false;
    dm_secs = NULL;
    dm_arms = NULL;
    dm_macroid = NULL;
    dm_numsecs = dm_numarms = 0;
    dm_lines = NULL;
    dm_numlines = 0;
    numorphans = nextorphan = 0;
    orphanmacro = -1;
    numopeners = nextopener = 0;
    numopruns = 0;

#ifdef DMFIX_TEST
    DM_TestSetup();
#endif

    if (!DMFIX_ON() || numsectors <= 0)
    {
        numskiptids = 0;
        return;
    }

    /* which sectors are moved by one-shot triggers, and which by repeatable ones */
    mark = Z_Malloc(numsectors, PU_STATIC, NULL);
    D_memset(mark, 0, numsectors);
    n = 0;
    for (i = 0, ld = lines; i < numlines; i++, ld++)
    {
        sp = SPECIALMASK(ld->special);
        if (!sp)
            continue;
        bit = (ld->special & MLU_REPEAT) ? MK_REPEAT : MK_ONESHOT;
        if (sp >= 256)
        {
            if (sp - 256 >= nummacros)
                continue;
            for (mac = macros[sp - 256]; mac->id != 0; mac++)
            {
                int msp = SPECIALMASK(mac->special);
                if (DM_MovesSectors(msp))
                    DM_MarkTag(mark, mac->tag, bit, msp == 8 || msp == 100);
            }
        }
        else if (sp == 1 || sp == 31 || sp == 117 || sp == 118)
        {
            if (ld->backsector)
                mark[ld->backsector - sectors] |= (sp == 31 || sp == 118) ? MK_ONESHOT : MK_REPEAT;
        }
        else if (DM_MovesSectors(sp))
            DM_MarkTag(mark, ld->tag, bit, sp == 8 || sp == 100);
        else
            continue;
        if (bit == MK_ONESHOT && !DM_IsExit(sp) && !(sp >= 256 && DM_MacroHas(sp - 256, DM_IsExit)))
            n++;
    }

    for (i = 0; i < numsectors; i++)
        if (mark[i] == MK_ONESHOT)
            dm_numsecs++;

    if (dm_numsecs)
    {
        dm_secs = Z_Malloc(dm_numsecs * sizeof(dmsec_t), PU_LEVEL, NULL);
        dm_numsecs = 0;
        for (i = 0; i < numsectors; i++)
        {
            if (mark[i] != MK_ONESHOT)
                continue;
            dm_secs[dm_numsecs].sec = &sectors[i];
            dm_secs[dm_numsecs].wmfloor = sectors[i].floorheight;
            dm_secs[dm_numsecs].wmceil = sectors[i].ceilingheight;
            dm_secs[dm_numsecs].timer = 0;
            dm_secs[dm_numsecs].reverting = false;
            dm_secs[dm_numsecs].keepfloor = false;
            for (j = 0; j < (int)(sizeof(dm_overrides) / sizeof(dm_overrides[0])); j++)
                if (dm_overrides[j].map == gamemap && dm_overrides[j].tag == sectors[i].tag)
                    dm_secs[dm_numsecs].keepfloor = true;
            dm_numsecs++;
        }
    }
    Z_Free(mark);

    /* one-shot triggers that can be re-armed */
    if (n)
    {
        dm_arms = Z_Malloc(n * sizeof(dmarm_t), PU_LEVEL, NULL);
        for (i = 0, ld = lines; i < numlines && dm_numarms < n; i++, ld++)
        {
            dmarm_t *a;
            side_t *sd;

            sp = SPECIALMASK(ld->special);
            if (!sp || (ld->special & MLU_REPEAT) || DM_IsExit(sp))
                continue;
            if (sp >= 256)
            {
                if (sp - 256 >= nummacros || DM_MacroHas(sp - 256, DM_IsExit))
                    continue;
            }
            else if (!DM_MovesSectors(sp) && sp != 31 && sp != 118)
                continue;
            if ((sp == 31 || sp == 118) && !ld->backsector)
                continue;

            a = &dm_arms[dm_numarms++];
            a->line = i;
            a->macro = (sp >= 256) ? sp - 256 : -1;
            a->special = ld->special;
            a->swtex = -1;
            sd = &sides[ld->sidenum[0]];
            switch (SWITCHMASK(ld->flags))
            {
            case ML_SWITCHX02 | ML_SWITCHX04: a->swtex = sd->midtexture; break;
            case ML_SWITCHX02: a->swtex = sd->toptexture; break;
            case ML_SWITCHX04: a->swtex = sd->bottomtexture; break;
            }
        }
    }

    if (nummacros > 0)
    {
        dm_macroid = Z_Malloc(nummacros * sizeof(int), PU_LEVEL, NULL);
        for (i = 0; i < nummacros; i++)
            dm_macroid[i] = macros[i]->id;
    }

    /* lines that macros can turn into walls (218 Modify Line Flags): watched like the sectors */
    DM_FindFlagTags();
    for (n = 0, i = 0, ld = lines; i < numlines; i++, ld++)
        if (ld->backsector && !(ld->flags & ML_BLOCKING) && DM_FlagTarget(ld->tag))
            n++;
    if (n)
    {
        dm_lines = Z_Malloc(n * sizeof(dmline_t), PU_LEVEL, NULL);
        for (i = 0, ld = lines; i < numlines && dm_numlines < n; i++, ld++)
        {
            if (ld->backsector && !(ld->flags & ML_BLOCKING) && DM_FlagTarget(ld->tag))
            {
                dm_lines[dm_numlines].line = ld;
                dm_lines[dm_numlines].timer = 0;
                dm_numlines++;
            }
        }
    }

    DM_FindOrphans();
    DM_FindOpeners();
    numskiptids = 0;

    th = Z_Malloc(sizeof(*th), PU_LEVSPEC, NULL);
    P_AddThinker(th);
    th->function = (think_t)DM_T_Watch;
    dm_tick = 0;
    dm_leveltics = 0;
    dm_on = true;

    I_DebugLog("[dmfix] watched sectors %d, lines %d, re-armable triggers %d, orphan tags %d, gates %d", dm_numsecs,
               dm_numlines, dm_numarms, numorphans, numopeners);
}

/*============================================================================ */
/* running */
/*============================================================================ */

/* the triggers acting on sectors tagged 'tag' can be used again */
static void DM_Rearm(int tag)
{
    int i;
    dmarm_t *a;
    line_t *ld;
    side_t *sd;

    if (tag == 0)
        return;
    for (i = 0, a = dm_arms; i < dm_numarms; i++, a++)
    {
        ld = &lines[a->line];
        if (a->macro >= 0)
        {
            if (P_MacroRunning(a->macro))
                continue;
            if (!DM_MacroTouches(a->macro, tag))
            {
                /* a used-up macro has id 0: look at its original steps */
                macro_t *mac = macros[a->macro];
                int id = mac->id;
                boolean touches;
                if (id != 0)
                    continue;
                mac->id = dm_macroid[a->macro];
                touches = DM_MacroTouches(a->macro, tag);
                mac->id = id;
                if (!touches)
                    continue;
            }
            if (macros[a->macro]->id == 0)
                macros[a->macro]->id = dm_macroid[a->macro];
        }
        else
        {
            if (SPECIALMASK(a->special) == 31 || SPECIALMASK(a->special) == 118)
            {
                if (ld->backsector->tag != tag)
                    continue;
            }
            else if (ld->tag != tag)
                continue;
        }

        if (ld->special != 0)
            continue; /* not used up (or changed by a macro since): leave it */
        ld->special = a->special;
#ifdef DMFIX_TEST
        { extern int dmtest[]; dmtest[7]++; }
#endif
        if (a->swtex >= 0)
        {
            sd = &sides[ld->sidenum[0]];
            switch (SWITCHMASK(ld->flags))
            {
            case ML_SWITCHX02 | ML_SWITCHX04: sd->midtexture = a->swtex; break;
            case ML_SWITCHX02: sd->toptexture = a->swtex; break;
            case ML_SWITCHX04: sd->bottomtexture = a->swtex; break;
            }
        }
    }
}

/* the mover: an "open and stay" door taking the sector back to its most open state (ceiling up, floor down) */
static void DM_T_Revert(vldoor_t *door)
{
    door->direction = 1; /* a manual door line on the sector must not turn it round */
    T_VerticalDoor(door);
}

static void DM_StartRevert(dmsec_t *d)
{
    sector_t *sec = d->sec;
    vldoor_t *door;

    if (sec->floorheight < d->wmfloor)
    {
        /* override: raise a sunken floor back (lifts anyone standing in it) */
        floormove_t *fl = Z_Malloc(sizeof(*fl), PU_LEVSPEC, NULL);
        P_AddThinker(&fl->thinker);
        sec->specialdata = fl;
        fl->thinker.function = (think_t)T_MoveFloor;
        fl->type = customFloor;
        fl->crush = false;
        fl->sector = sec;
        fl->direction = 1;
        fl->newspecial = sec->special;
        fl->texture = sec->floorpic;
        fl->floordestheight = d->wmfloor;
        fl->speed = FLOORSPEED * 2;
        fl->instant = false;
        d->reverting = true;
        return;
    }

    door = Z_Malloc(sizeof(*door), PU_LEVSPEC, NULL);
    P_AddThinker(&door->thinker);
    sec->specialdata = door;
    door->thinker.function = (think_t)DM_T_Revert;
    door->type = DoorOpen;
    door->sector = sec;
    door->direction = 1;
    door->topheight = d->wmceil;
    door->bottomheight = d->wmfloor;
    door->initceiling = sec->floorheight;
    door->speed = DMF_SPEED;
    door->topwait = VDOORWAIT;
    door->topcountdown = 0;
    S_StartSound((mobj_t *)&sec->soundorg, 17/*sfx_doropn*/);
    d->reverting = true;
}

static boolean DM_Occupied(sector_t *sec)
{
    int p;
    mobj_t *mo;

    for (p = 0; p < MAXPLAYERS; p++)
    {
        if (!playeringame[p])
            continue;
        mo = players[p].mo;
        if (mo && mo->subsector && mo->subsector->sector == sec && mo->health > 0)
            return true;
    }
    return false;
}

/* a live player to fire triggers with (all keys in deathmatch) */
static mobj_t *DM_Activator(void)
{
    int p;

    for (p = 0; p < MAXPLAYERS; p++)
        if (playeringame[p] && players[p].mo && players[p].mo->health > 0)
            return players[p].mo;
    return NULL;
}

/* would macro m move sectors that a running macro is moving? */
static boolean DM_MacroConflicts(int m)
{
    macro_t *mac;

    for (mac = macros[m]; mac->id != 0; mac++)
        if (DM_MovesSectors(SPECIALMASK(mac->special)) && DM_RunningTouches(mac->tag, DM_MacroTouches))
            return true;
    return false;
}

/* gates (DM_FindOpeners): plain specials all at once; macros several side by side with Parallel
   Scripts as long as they move different sectors (some take long: waits, slow floors), else one at a time */
static void DM_RunOpeners(void)
{
    mobj_t *who;
    line_t *ld;
    int sp, m, i;

    for (i = 0; i < numopruns; )
    {
        if (P_MacroRunning(opmacro[i]) && dm_leveltics - opstart[i] > DMF_OPENERMAX)
        {
            I_DebugLog("[dmfix] stopping gate macro %d", opmacro[i] + 256);
            P_StopMacro(opmacro[i]);
        }
        if (!P_MacroRunning(opmacro[i]))
        {
            numopruns--;
            opmacro[i] = opmacro[numopruns];
            opstart[i] = opstart[numopruns];
            continue;
        }
        i++;
    }
    if (nextopener >= numopeners || dm_leveltics < openertic || !(who = DM_Activator()))
        return;

    /* any gate not held up by a running macro (fired ones are marked -1; nextopener counts them) */
    for (i = 0; i < numopeners; i++)
    {
        if (openers[i] < 0)
            continue;
        ld = &lines[openers[i]];
        sp = SPECIALMASK(ld->special);
        if (!sp || ((ld->special & MLU_REPEAT) && sp != 31 && sp != 118))
        {
            openers[i] = -1;    /* used (or changed by a macro) since the level started */
            nextopener++;
            continue;
        }
        if (sp >= 256)
        {
            m = sp - 256;
            if (numopruns >= (mpsettings.parallelmacros ? MAXOPRUN : 1) ||
                (!mpsettings.parallelmacros && P_AnyMacroActive()))
                return;         /* no slot: later */
            if (P_MacroRunning(m) || DM_MacroConflicts(m))
                continue;       /* its sectors are busy: later */
            s_muted = true;
            P_UseSpecialLine(ld, who);
            s_muted = false;
            if (P_MacroRunning(m))
            {
                I_DebugLog("[dmfix] gate macro %d (line %d)", sp, openers[i]);
                opmacro[numopruns] = m;
                opstart[numopruns++] = dm_leveltics;
            }
            openers[i] = -1;
            nextopener++;
            continue;
        }
        if (sp == 3 || sp == 43 || sp == 110)
            ld->special = 0;    /* one-shot "shut behind you" lines are disarmed, not fired: they only cut players
                                   off (and a door also moved by a repeatable trigger is not reopened by the watch) */
        else
        {
            s_muted = true;
            P_UseSpecialLine(ld, who);
            s_muted = false;
        }
        openers[i] = -1;
        nextopener++;
    }
}

static void DM_T_Watch(thinker_t *t)
{
    int i, p;
    dmsec_t *d;
    sector_t *sec;

    /* triggers deathmatch cannot fire: one at a time, while no macro runs (or, with Parallel Scripts, while
       the previous one is done) */
    dm_leveltics++;
    if (nextorphan < numorphans && dm_leveltics >= orphantic && orphanmacro < 0 &&
        (mpsettings.parallelmacros || !P_AnyMacroActive()))
    {
        mobj_t *who = DM_Activator();
        if (who)
        {
            int m = DM_TagMacro(orphans[nextorphan]);
            I_DebugLog("[dmfix] firing tag %d", orphans[nextorphan]);
            P_ActivateLineByTag(orphans[nextorphan++], who);
            orphantic = dm_leveltics + TICRATE / 2;
            if (m >= 0 && P_MacroRunning(m))
            {
                orphanmacro = m;
                orphanstart = dm_leveltics;
            }
        }
    }

    if (orphanmacro >= 0)
    {
        if (!P_MacroRunning(orphanmacro))
            orphanmacro = -1;
        else if (dm_leveltics - orphanstart > DMF_ORPHANMAX)
        {
            I_DebugLog("[dmfix] stopping macro %d", orphanmacro + 256);
            P_StopMacro(orphanmacro);
            orphanmacro = -1;
        }
    }

    DM_RunOpeners();

    if (++dm_tick < DMF_PERIOD)
        return;
    dm_tick = 0;

    for (i = 0, d = dm_secs; i < dm_numsecs; i++, d++)
    {
        sec = d->sec;
        if (sec->specialdata)
        {
            d->timer = 0;
            continue; /* moving (or a stopped crusher/lift holding the sector) */
        }
        if (d->reverting)
        {
            d->reverting = false;
            DM_Rearm(sec->tag);
        }

        if (sec->floorheight < d->wmfloor && !d->keepfloor)
            d->wmfloor = sec->floorheight;
        if (sec->ceilingheight > d->wmceil)
            d->wmceil = sec->ceilingheight;

        if (sec->floorheight == d->wmfloor && sec->ceilingheight >= d->wmceil)
        {
            d->timer = 0;
            continue; /* as open as it has been */
        }

        if (DM_RunningTouches(sec->tag, DM_MacroTouches))
        {
            d->timer = 0;
            continue; /* the macro is not done with it */
        }

        d->timer += DMF_PERIOD;
        if (d->timer < DMF_DELAY)
            continue;
        if (sec->floorheight > d->wmfloor && DM_Occupied(sec))
            continue; /* don't drop the floor from under someone */

        d->timer = 0;
        I_DebugLog("[dmfix] revert sector %d", (int)(sec - sectors));
        DM_StartRevert(d);
    }

    /* lines a macro made blocking: open again after the same delay */
    for (i = 0; i < dm_numlines; i++)
    {
        dmline_t *l = &dm_lines[i];
        if (!(l->line->flags & ML_BLOCKING) || DM_RunningTouches(l->line->tag, DM_MacroTouchesLine))
        {
            l->timer = 0;
            continue;
        }
        l->timer += DMF_PERIOD;
        if (l->timer >= DMF_DELAY)
        {
            l->timer = 0;
            l->line->flags &= ~ML_BLOCKING;
        }
    }
}

/*============================================================================ */
/* test harness (make ... EXTRA_CFLAGS=-DDMFIX_TEST): on the maps below, player 1 is moved in front of a sealing
   sector and the trigger is fired; dmtest[] mirrors the sector and line for AutoDrive watches. Runs in every game
   mode so single player can be compared. */
/*============================================================================ */
#ifdef DMFIX_TEST
typedef struct { short map, line, sec, camx, camy, camang; } dmtest_t;
static const dmtest_t dmtests[] =
{
    {  1, 1169, 141, -1240, -1408, 180 },   /* macro 256: blazing door close, sector 141 */
    {  3,  444,  65,  1432,  -168, 270 },   /* macro 263: floor to height, sector 65 */
    {  9,  204,   7,   192,  -512,  90 },   /* macro 256: floor down then +136, sector 7 */
    { 20, 1003,  36,   137,   829, 198 },   /* macro 259: floor up to the ceiling, sector 36 */
    { 28,    4,   4,   904,     0,   0 },   /* macro 256: floor +368, sector 4 */
    { 21, 1404,  34,     0,     0,   0 },   /* macro 257: pit override (dm_overrides), sector 34 */
    {  5,   -1, 138,     0,     0,   0 },   /* red key pickup trigger (macro 257) opens sector 138 */
    { 29,   -1,  31,     0,     0,   0 },   /* monster/key triggers: macros 265/286 open sector 31 */
};
int dmtest[14];     /* tic, floor, ceil, line special, orphans fired, orphans, watched sectors, rearm count,
                       player x, player y, map, mode, player 1 keys (bits), player 2 keys (bits) */
static const dmtest_t *dmt;
static int dmt_tic;
static int dmtest_fired;
static void DM_T_Test(thinker_t *t);

static void DM_TestSetup(void)
{
    int i;
    thinker_t *th;

    dmt = NULL;
    for (i = 0; i < (int)(sizeof(dmtests) / sizeof(dmtests[0])); i++)
        if (dmtests[i].map == gamemap)
            dmt = &dmtests[i];
    D_memset(dmtest, 0, sizeof(dmtest));
    dmtest[10] = gamemap;
    dmtest[11] = netgame;
    dmt_tic = 0;
    dmtest_fired = 0;
    th = Z_Malloc(sizeof(*th), PU_LEVSPEC, NULL);
    P_AddThinker(th);
    th->function = (think_t)DM_T_Test;
}

static void DM_T_Test(thinker_t *t)
{
    mobj_t *mo = players[0].mo;

    dmt_tic++;
    dmtest[0] = dmt_tic;
    dmtest[4] = nextorphan;
    dmtest[5] = numorphans;
    dmtest[6] = dm_numsecs;
    {
        int k, p;
        for (p = 0; p < 2; p++)
            for (dmtest[12 + p] = 0, k = 0; k < NUMCARDS; k++)
                dmtest[12 + p] |= players[p].cards[k] << k;
    }
    if (mo)
    {
        dmtest[8] = mo->x >> FRACBITS;
        dmtest[9] = mo->y >> FRACBITS;
    }
    if (!dmt || dmt->sec < 0)
        return;
    dmtest[1] = sectors[dmt->sec].floorheight >> FRACBITS;
    dmtest[2] = sectors[dmt->sec].ceilingheight >> FRACBITS;
    if (dmt->line < 0)
        return;
    dmtest[3] = lines[dmt->line].special;
    if (dmt_tic == 60 && mo && (dmt->camx || dmt->camy))
    {
        P_UnsetThingPosition(mo);
        mo->x = dmt->camx << FRACBITS;
        mo->y = dmt->camy << FRACBITS;
        P_SetThingPosition(mo);
        mo->z = mo->floorz = mo->subsector->sector->floorheight;
        mo->ceilingz = mo->subsector->sector->ceilingheight;
        mo->angle = (angle_t)dmt->camang * (ANG45 / 45);
        mo->momx = mo->momy = 0;
    }
    if (dmt_tic >= 90 && !dmtest_fired && mo && !P_AnyMacroActive() && nextorphan >= numorphans &&
        nextopener >= numopeners && numopruns == 0)
    {
        dmtest_fired = dmt_tic;
        if (lines[dmt->line].special)
            P_UseSpecialLine(&lines[dmt->line], mo);
    }
}
#endif
