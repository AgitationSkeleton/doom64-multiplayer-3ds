/* b_bot.c -- [MP] simple deathmatch/coop bots (Doom 64 splitscreen mod)
 *
 * Bots occupy unused player slots and produce the same packed pad word a human controller does,
 * so every game rule (pickups, damage, weapon changes, doors) runs through the normal player code.
 * They turn by steering their own angle at a skill-limited rate.
 *
 * Behaviour: pick the nearest visible enemy (other players in deathmatch, monsters in coop),
 * face it with skill-scaled error, fire when lined up, strafe and keep a working distance (chasing a far
 * one along a route). Without an enemy, head for the most useful item the route graph can reach, otherwise
 * wander to random reachable spots. Routes are followed by steering straight at the farthest opening ahead
 * that can be walked to; a bot that stops getting closer backs off and routes around the opening it was
 * stuck at.
 */

#include "doomdef.h"
#include "p_local.h"
#include "r_local.h"

/*============================================================================ */
/* navigation graph: subsectors connected through passable two-sided segs */
/*============================================================================ */

#define MAXPATH     48

typedef struct
{
    short   to;     /* neighbouring subsector */
    short   seg;    /* >= 0 seg crossed; -1 open BSP boundary; <= -2 teleporter line (-2 - line) */
    short   ax, ay; /* middle of the opening (map units) */
    short   lf;     /* leaf (subsector polygon edge) of the opening: its ends; -1 for a teleporter */
} navedge_t;

static short     *nav_first;    /* [numsubsectors+1] edge ranges */
static navedge_t *nav_edges;
static short     *nav_parent;   /* flood scratch: subsector we came from ... */
static short     *nav_pedge;    /* ... through this edge */
static int       *nav_len;      /* ... after walking about this far */
static short     *nav_queue;
static int        nav_floodfrom, nav_reached;
static int        nav_ready;
static int        nav_plannedtic;
int nav_dbg[4];   /* test harness: subsectors, edges, last BFS visited, last from/to */
int bot_dbg[MAXPLAYERS * 4]; /* test harness, per player: steer target x<<16|y, goal x<<16|y,
                                pathpos<<24|stuckcount<<16|unsticktics<<8|forward, z<<16|angle (degrees) */

static int B_SubsectorNum(fixed_t x, fixed_t y)
{
    return (int)(R_PointInSubsector(x, y) - subsectors);
}

/* point just across a seg, on its back side */
static void B_SegCross(seg_t *sg, fixed_t dist, fixed_t *x, fixed_t *y)
{
    fixed_t mx = (sg->v1->x >> 1) + (sg->v2->x >> 1);
    fixed_t my = (sg->v1->y >> 1) + (sg->v2->y >> 1);
    angle_t an = R_PointToAngle2(sg->v1->x, sg->v1->y, sg->v2->x, sg->v2->y) + ANG90;
    *x = mx + FixedMul(dist, finecosine[an >> ANGLETOFINESHIFT]);
    *y = my + FixedMul(dist, finesine[an >> ANGLETOFINESHIFT]);
}

/* point just in front of a line (its front side), used to find the subsector a teleporter is entered from */
static void B_LineFront(line_t *ld, fixed_t dist, fixed_t *x, fixed_t *y)
{
    fixed_t mx = (ld->v1->x >> 1) + (ld->v2->x >> 1);
    fixed_t my = (ld->v1->y >> 1) + (ld->v2->y >> 1);
    angle_t an = R_PointToAngle2(ld->v1->x, ld->v1->y, ld->v2->x, ld->v2->y) - ANG90;
    *x = mx + FixedMul(dist, finecosine[an >> ANGLETOFINESHIFT]);
    *y = my + FixedMul(dist, finesine[an >> ANGLETOFINESHIFT]);
}

static boolean B_IsTeleport(line_t *ld)
{
    int sp = SPECIALMASK(ld->special);
    return (sp == 39) || (sp == 249);
}

static void B_BuildNav(void)
{
    int i, j, n, total, from;
    subsector_t *ss;
    seg_t *sg;
    line_t *ld;
    mobj_t *m;
    fixed_t x, y;
    short *efrom;
    navedge_t *tmp;
    short *fill;

    nav_ready = false;
    if (numsubsectors <= 0 || numsubsectors > 0x7fff || numlines > 0x7fff || numleafs > 0x7fff)
        return;

    /* upper bound: every leaf polygon edge + one per teleporter line */
    total = numleafs;
    for (i = 0; i < numlines; i++)
        if (B_IsTeleport(&lines[i]))
            total++;

    nav_first = Z_Malloc((numsubsectors + 1) * sizeof(short), PU_LEVEL, NULL);
    nav_parent = Z_Malloc(numsubsectors * sizeof(short), PU_LEVEL, NULL);
    nav_queue = Z_Malloc(numsubsectors * sizeof(short), PU_LEVEL, NULL);
    nav_pedge = Z_Malloc(numsubsectors * sizeof(short), PU_LEVEL, NULL);
    nav_len = Z_Malloc(numsubsectors * sizeof(int), PU_LEVEL, NULL);
    nav_edges = Z_Malloc((total + 1) * sizeof(navedge_t), PU_LEVEL, NULL);
    tmp = Z_Malloc((total + 1) * sizeof(navedge_t), PU_STATIC, NULL);
    efrom = Z_Malloc((total + 1) * sizeof(short), PU_STATIC, NULL);
    fill = Z_Malloc((numsubsectors + 1) * sizeof(short), PU_STATIC, NULL);

    /* gather edges from each subsector's floor polygon: real two-sided segs and open BSP boundaries */
    n = 0;
    for (i = 0; i < numsubsectors; i++)
    {
        leaf_t *lf;
        int nv;

        ss = &subsectors[i];
        lf = &leafs[ss->leaf];
        nv = ss->numverts;

        for (j = 0; j < nv; j++)
        {
            vertex_t *a1 = lf[j].vertex;
            vertex_t *a2 = lf[(j + 1) % nv].vertex;
            fixed_t mx, my, ex, ey, len;
            angle_t an;
            int to;

            sg = lf[j].seg;
            if (sg && (!sg->backsector || !sg->linedef))
                continue; /* wall. ML_BLOCKING lines stay in the graph: macros (218) and the deathmatch trigger
                             fixes (p_dmfix.c) change it during play, so B_Passable checks it live */

            mx = (a1->x >> 1) + (a2->x >> 1);
            my = (a1->y >> 1) + (a2->y >> 1);
            len = P_AproxDistance(a2->x - a1->x, a2->y - a1->y);
            if (len < 8 * FRACUNIT)
                continue; /* sliver */

            /* probe both sides of the edge; the neighbour is the side that isn't us */
            an = R_PointToAngle2(a1->x, a1->y, a2->x, a2->y) + ANG90;
            ex = FixedMul(4 * FRACUNIT, finecosine[an >> ANGLETOFINESHIFT]);
            ey = FixedMul(4 * FRACUNIT, finesine[an >> ANGLETOFINESHIFT]);
            to = B_SubsectorNum(mx + ex, my + ey);
            if (to == i)
                to = B_SubsectorNum(mx - ex, my - ey);
            if (to == i)
                continue;

            tmp[n].to = to;
            tmp[n].seg = sg ? (short)(sg - segs) : -1;
            tmp[n].ax = mx >> FRACBITS;
            tmp[n].ay = my >> FRACBITS;
            tmp[n].lf = (short)(ss->leaf + j);
            efrom[n] = i;
            n++;
        }
    }

    for (i = 0; i < numlines; i++)
    {
        ld = &lines[i];
        if (!B_IsTeleport(ld))
            continue;
        for (m = mobjhead.next; m != &mobjhead; m = m->next)
        {
            if (m->type == MT_DEST_TELEPORT && m->tid == ld->tag)
                break;
        }
        if (m == &mobjhead)
            continue;
        B_LineFront(ld, 8 * FRACUNIT, &x, &y);
        from = B_SubsectorNum(x, y);
        tmp[n].to = B_SubsectorNum(m->x, m->y);
        tmp[n].seg = (short)(-2 - i);
        tmp[n].ax = ((ld->v1->x >> 1) + (ld->v2->x >> 1)) >> FRACBITS;
        tmp[n].ay = ((ld->v1->y >> 1) + (ld->v2->y >> 1)) >> FRACBITS;
        tmp[n].lf = -1;
        efrom[n] = from;
        if (tmp[n].to != from)
            n++;
    }

    /* counting sort by source subsector */
    D_memset(nav_first, 0, (numsubsectors + 1) * sizeof(short));
    for (i = 0; i < n; i++)
        nav_first[efrom[i] + 1]++;
    for (i = 0; i < numsubsectors; i++)
        nav_first[i + 1] += nav_first[i];
    D_memcpy(fill, nav_first, (numsubsectors + 1) * sizeof(short));
    for (i = 0; i < n; i++)
        nav_edges[fill[efrom[i]]++] = tmp[i];

    Z_Free(fill);
    Z_Free(efrom);
    Z_Free(tmp);

    nav_ready = true;
    nav_dbg[0] = numsubsectors;
    nav_dbg[1] = n;
}

/* is this sector a lift that is running (lowered and waiting, or on its way)? It will come back up. */
static boolean B_LiftActive(sector_t *sec)
{
    return sec->specialdata && ((thinker_t *)sec->specialdata)->function == (think_t)T_PlatRaise;
}

/* can a player take this edge right now? *needuse = a door/switch must be used first */
static boolean B_Passable(navedge_t *ed, boolean *needuse)
{
    seg_t *sg;
    sector_t *f, *b;
    fixed_t floor, ceil;

    *needuse = false;
    if (ed->seg < 0)
        return true; /* open BSP boundary or teleporter */

    sg = &segs[ed->seg];
    if (sg->linedef->flags & ML_BLOCKING)
        return false;
    f = sg->frontsector;
    b = sg->backsector;
    floor = (f->floorheight > b->floorheight) ? f->floorheight : b->floorheight;
    ceil = (f->ceilingheight < b->ceilingheight) ? f->ceilingheight : b->ceilingheight;

    /* a player is 64 units tall (mobjinfo[MT_PLAYER].height); P_TryMove refuses any smaller opening */
    if (ceil - floor < mobjinfo[MT_PLAYER].height)
    {
        if (sg->linedef->special)
        {
            *needuse = true; /* closed door: try opening it */
            return true;
        }
        return false;
    }

    if (b->floorheight - f->floorheight > 24 * FRACUNIT)
    {
        if (B_LiftActive(f))
            return true; /* standing on a lift that is moving (or waiting to go back up): ride it */
        if (sg->linedef->special == 0)
            return false;
        *needuse = true; /* lift: use it to bring it down (walking into it may never trigger it) */
        return true;
    }

    return true;
}

/* the subsector an edge leaves from (edges are sorted by source) */
static int B_EdgeFrom(int e)
{
    int lo = 0, hi = numsubsectors - 1;

    while (lo < hi)
    {
        int mid = (lo + hi + 1) >> 1;
        if (nav_first[mid] <= e)
            lo = mid;
        else
            hi = mid - 1;
    }
    return lo;
}

#define MAXBANS 4

typedef struct
{
    short   edge[MAXBANS];  /* edges this bot failed to get through ... */
    int     until[MAXBANS]; /* ... left out of its routes until then */
    int     next;
} navbans_t;

static boolean B_Banned(navbans_t *bans, int e)
{
    int i;

    if (!bans)
        return false;
    for (i = 0; i < MAXBANS; i++)
        if (bans->edge[i] == e && gametic < bans->until[i])
            return true;
    return false;
}

/* Breadth-first flood over every subsector reachable from (x,y): nav_parent/nav_pedge give the route back,
   nav_len an estimate of the walking distance (map units) along it. Returns the number reached; nav_queue
   holds them in order of distance in steps. */
static int B_Flood(fixed_t x, fixed_t y, navbans_t *bans)
{
    int head, tail, cur, e, nb, from;
    boolean use;

    from = B_SubsectorNum(x, y);
    D_memset(nav_parent, 0xff, numsubsectors * sizeof(short));
    head = tail = 0;
    nav_queue[tail++] = from;
    nav_parent[from] = from;
    nav_pedge[from] = -1;
    nav_len[from] = 0;
    nav_floodfrom = from;

    while (head < tail)
    {
        int cx, cy;

        cur = nav_queue[head++];
        if (nav_pedge[cur] >= 0)
        {
            cx = nav_edges[nav_pedge[cur]].ax;
            cy = nav_edges[nav_pedge[cur]].ay;
        }
        else
        {
            cx = x >> FRACBITS;
            cy = y >> FRACBITS;
        }
        for (e = nav_first[cur]; e < nav_first[cur + 1]; e++)
        {
            nb = nav_edges[e].to;
            if (nav_parent[nb] != -1)
                continue;
            if (!B_Passable(&nav_edges[e], &use) || B_Banned(bans, e))
                continue;
            nav_parent[nb] = cur;
            nav_pedge[nb] = e;
            nav_len[nb] = nav_len[cur] + (P_AproxDistance((nav_edges[e].ax - cx) << FRACBITS,
                                                          (nav_edges[e].ay - cy) << FRACBITS) >> FRACBITS);
            nav_queue[tail++] = nb;
        }
    }

    nav_dbg[2] = tail;
    nav_reached = tail;
    return tail;
}

/* route from the last flood's start to 'to': up to MAXPATH edge indices, nearest first. Returns length (0 = none). */
static int B_ExtractPath(int to, short *path)
{
    int k, len, e, cur;
    short rev[MAXPATH];

    if (to < 0 || nav_parent[to] == -1 || to == nav_floodfrom)
        return 0;

    /* walk back from the goal; a ring keeps the MAXPATH steps nearest the bot */
    k = 0;
    for (cur = to; cur != nav_floodfrom; cur = nav_parent[cur])
    {
        rev[k % MAXPATH] = nav_pedge[cur];
        k++;
    }

    len = (k < MAXPATH) ? k : MAXPATH;
    for (e = 0; e < len; e++)
        path[e] = rev[(k - 1 - e) % MAXPATH];
    return len;
}

/* what a bot's route leads to */
#define ROUTE_NONE   0
#define ROUTE_GOAL   1  /* the goal item */
#define ROUTE_ENEMY  2  /* chasing an enemy */
#define ROUTE_WANDER 3  /* a random reachable spot */
#define ROUTE_SWITCH 4  /* an unused one-shot switch it has seen */

#define MAXBADGOALS  4
#define PULLAHEAD    5  /* openings looked ahead for a straight-line shortcut */

typedef struct
{
    mobj_t  *enemy;
    mobj_t  *goal;
    int     stucktics;
    fixed_t lastx, lasty;
    int     strafedir;
    int     strafetics;
    angle_t wanderangle;
    int     reaction;
    short   path[MAXPATH];  /* edges to take, nearest first */
    int     pathlen, pathpos;
    int     pathfor;        /* ROUTE_*: what the path leads to */
    int     pullk;          /* path index of the opening being steered at (>= pathpos) */
    int     offpath;        /* tics spent off the route */
    fixed_t wx, wy;         /* wander destination */
    int     replantic;
    int     unsticktics;    /* > 0: backing away from an obstacle ... */
    angle_t unstickangle;   /* ... in this direction */
    int     aimerr;         /* current aim error (degrees), re-rolled every so often */
    int     aimtics;
    int     bursttics;      /* > 0 firing, < 0 pausing */
    boolean strafing;
    int     stuckcount;     /* stuck episodes on the current goal */
    mobj_t *badgoal[MAXBADGOALS]; /* goals given up on ... */
    int     badgoaltic[MAXBADGOALS]; /* ... until then */
    int     badnext;
    int     goaltic;        /* when the current goal was chosen */
    int     usetic;         /* next tic a door/lift on the route may be used again */
    int     nogoaltic;      /* next tic an empty goal search is repeated */
    int     wandertic;      /* next tic a new wander destination may be picked */
    int     nochasetic;     /* no route to the enemy: don't chase it before then */
    int     progresstic;    /* last time the bot got closer to where it is going */
    int     bestremain;     /* fewest route steps left so far */
    int     progkey;        /* opening the distance below is measured to */
    fixed_t bestdist;       /* nearest it got to that opening */
    navbans_t bans;         /* openings it could not get through */
    int     swline;         /* switch it is going to press: line number + 1 (0 = none) */
    int     swtic;          /* when it picked it */
    fixed_t swx, swy;       /* where to stand: in front of the switch */
    int     swbad[4];       /* switches given up on (line + 1) ... */
    int     swbadtic[4];    /* ... until then */
    int     swbadnext;
} bot_t;

static bot_t bots[MAXPLAYERS];

/* per skill: max turn per tic, aim error (angle units >> 16), reaction tics, fire cone */
/* per skill (Easy, Normal, Hard, Nightmare) */
#define BANG(d)  ((angle_t)((d) * (ANG45 / 45)))
static const angle_t bot_turn[4]   = { BANG(3), BANG(5), BANG(8), BANG(12) };  /* max turn per tic */
static const int   bot_aimerr[4]   = { 22, 12, 6, 2 };     /* +- degrees of slowly drifting aim error */
static const int   bot_reaction[4] = { 27, 16, 9, 4 };     /* tics before the first shot at a new target */
static const angle_t bot_cone[4]   = { BANG(6), BANG(5), BANG(4), BANG(3) }; /* fire when this close */
static const int   bot_burston[4]  = { 9, 14, 30, 60 };    /* fire burst length (tics) ... */
static const int   bot_burstoff[4] = { 24, 14, 6, 0 };     /* ... then pause (tics) */
static const int   bot_strafe[4]   = { 64, 128, 200, 256 };/* chance /256 to strafe while fighting */
static const int   bot_range[4]    = { 1024, 1536, 2048, 2048 }; /* engagement range (map units) */
static const int   bot_damage[4]   = { 40, 70, 100, 100 }; /* % of player damage dealt */

int B_DamagePercent(mobj_t *source)
{
    if (source && source->player && playerisbot[PLAYERNUM(source->player)])
        return bot_damage[mpsettings.botskill & 3];
    return 100;
}

int B_DebugRoute(int p)
{
    return (bots[p].enemy ? 0x8000 : 0) | (bots[p].goal ? 0x4000 : 0) | (nav_ready ? 0x2000 : 0) |
           ((bots[p].pathlen & 0x3f) << 7) | (bots[p].stucktics & 0x7f);
}

/*--------------------------------------------------------------------------- */
/* One-shot switches. Bots press the unused ones they see (no enemy in sight): a switch that opens bars or lowers
   a wall is how the map opens up, and in deathmatch nobody else may ever press it. Left alone: repeatable
   switches (doors and lifts on routes are used by the route code), exits, teleports, artifact switches (they
   need the demon keys) and lines without a switch texture. */
#define MAXBOTSWITCHES  64
static short    bot_switches[MAXBOTSWITCHES];
int             numbotswitches;
int             bot_swpressed;      /* AutoDrive watch: switch presses by bots */

static boolean B_SwitchCandidate(line_t *ld)
{
    int sp = SPECIALMASK(ld->special);

    if (!sp || !(ld->special & MLU_USE) || (ld->special & MLU_REPEAT) || !SWITCHMASK(ld->flags))
        return false;
    if (sp == 52 || sp == 124 || sp == 39 || sp == 249 || (sp >= 90 && sp <= 92))
        return false;
    if (sp >= 256 && P_MacroExits(sp))
        return false;
    return true;
}

static void B_FindSwitches(void)
{
    int i;

    numbotswitches = 0;
    for (i = 0; i < numlines && numbotswitches < MAXBOTSWITCHES; i++)
        if (B_SwitchCandidate(&lines[i]))
            bot_switches[numbotswitches++] = i;
}

/* the line's middle (mx, my) and the spot 32 units in front of it (x, y) */
static void B_SwitchSpot(line_t *ld, fixed_t *x, fixed_t *y, fixed_t *mx, fixed_t *my)
{
    fixed_t dx = ld->v2->x - ld->v1->x, dy = ld->v2->y - ld->v1->y;
    fixed_t len = P_AproxDistance(dx, dy);

    *mx = ld->v1->x + dx / 2;
    *my = ld->v1->y + dy / 2;
    if (len < FRACUNIT)
        len = FRACUNIT;
    /* the front side is on the right of v1 -> v2 */
    *x = *mx + FixedMul(FixedDiv(dy, len), 32 * FRACUNIT);
    *y = *my - FixedMul(FixedDiv(dx, len), 32 * FRACUNIT);
}

static boolean B_SwitchBad(bot_t *b, int line1)
{
    int i;

    for (i = 0; i < 4; i++)
        if (b->swbad[i] == line1 && gametic < b->swbadtic[i])
            return true;
    return false;
}

static void B_GiveUpSwitch(bot_t *b)
{
    b->swbad[b->swbadnext] = b->swline;
    b->swbadtic[b->swbadnext] = gametic + 60 * TICRATE;
    b->swbadnext = (b->swbadnext + 1) & 3;
    b->swline = 0;
    b->pathfor = ROUTE_NONE;
}

/* nearest unused switch in sight, within 1024 units */
static void B_LookForSwitch(int p)
{
    bot_t *b = &bots[p];
    mobj_t *self = players[p].mo;
    mobj_t spot;
    line_t *ld;
    fixed_t x, y, mx, my, d, bestd = 1024 * FRACUNIT;
    int i, best = -1;

    for (i = 0; i < numbotswitches; i++)
    {
        ld = &lines[bot_switches[i]];
        if (!B_SwitchCandidate(ld) || B_SwitchBad(b, bot_switches[i] + 1))
            continue;
        B_SwitchSpot(ld, &x, &y, &mx, &my);
        d = P_AproxDistance(x - self->x, y - self->y);
        if (d >= bestd)
            continue;
        D_memset(&spot, 0, sizeof(spot));
        spot.x = x;
        spot.y = y;
        spot.subsector = R_PointInSubsector(x, y);
        spot.z = spot.subsector->sector->floorheight;
        spot.height = 56 * FRACUNIT;
        if (!P_CheckSight(self, &spot))
            continue;
        bestd = d;
        best = i;
    }
    if (best < 0)
        return;
    b->swline = bot_switches[best] + 1;
    b->swtic = gametic;
    B_SwitchSpot(&lines[bot_switches[best]], &b->swx, &b->swy, &mx, &my);
}

void B_InitLevel(void)
{
    int p;

    D_memset(bots, 0, sizeof(bots));
    for (p = 0; p < MAXPLAYERS; p++)
    {
        bots[p].strafedir = (p & 1) ? 1 : -1;
        bots[p].wanderangle = (angle_t)P_Random() << 24;
        bots[p].bestremain = MAXINT;
        bots[p].bestdist = MAXINT;
    }

    nav_plannedtic = -1;
    B_BuildNav();
    B_FindSwitches();
}

/* new destination: the progress watchdog starts over */
static void B_ResetProgress(bot_t *b)
{
    b->progresstic = gametic;
    b->bestremain = MAXINT;
    b->bestdist = MAXINT;
    b->progkey = -1;
}

/* Has the bot got any closer? 'remain' = route steps left, 'key' identifies the point it steers at and
   'dist' its distance to it. Sliding along a wall moves the bot without bringing it closer, so the plain
   "did it move" test never notices; this one does. */
static void B_Progress(bot_t *b, int remain, int key, fixed_t dist)
{
    if (remain < b->bestremain || (key == b->progkey && dist < b->bestdist - 16 * FRACUNIT))
    {
        b->bestremain = remain;
        b->progkey = key;
        b->bestdist = dist;
        b->progresstic = gametic;
    }
    else if (key != b->progkey)
    {
        b->progkey = key;
        b->bestdist = dist;
    }
}

/* take the route to subsector 'to' from the last flood */
static void B_SetPath(bot_t *b, int to, int kind)
{
    b->pathlen = B_ExtractPath(to, b->path);
    b->pathpos = 0;
    b->pullk = 0;
    b->offpath = 0;
    if (kind != b->pathfor)
        B_ResetProgress(b);
    b->pathfor = kind;
    b->replantic = gametic + 60;
}

/* Plan a route to (x,y); at most one bot plans per tic to spread the cost. Returns false if it didn't plan
   this tic, or if (x,y) can't be reached from here. */
static boolean B_Plan(int p, fixed_t x, fixed_t y, int kind)
{
    bot_t *b = &bots[p];
    mobj_t *self = players[p].mo;
    int to;

    if (!nav_ready || nav_plannedtic == gametic)
        return false;
    nav_plannedtic = gametic;

    B_Flood(self->x, self->y, &b->bans);
    to = B_SubsectorNum(x, y);
    B_SetPath(b, to, kind);
    return nav_parent[to] != -1;
}

/* nothing to do: head for a random spot the bot can actually get to, preferably a far one */
static void B_Wander(int p)
{
    bot_t *b = &bots[p];
    mobj_t *self = players[p].mo;
    int n, ss;

    if (!nav_ready || nav_plannedtic == gametic)
        return;
    nav_plannedtic = gametic;

    n = B_Flood(self->x, self->y, &b->bans);
    if (n < 2)
    {
        b->pathlen = 0;
        b->pathfor = ROUTE_WANDER;
        b->replantic = gametic + TICRATE;
        return;
    }
    ss = nav_queue[n / 2 + ((P_Random() * (n - n / 2)) >> 8)];
    b->wx = nav_edges[nav_pedge[ss]].ax << FRACBITS;
    b->wy = nav_edges[nav_pedge[ss]].ay << FRACBITS;
    b->pathfor = ROUTE_NONE; /* new destination */
    B_SetPath(b, ss, ROUTE_WANDER);
}

/*---------------------------------------------------------------------------- */
/* straight-line walk test: can the bot walk from where it stands to (x2,y2) without hitting a wall, a step it */
/* can't climb or an opening too low for it? Checked along its centre line and both sides of its body. */
/*---------------------------------------------------------------------------- */

static fixed_t bw_floor;

static boolean PTR_BotWalk(intercept_t *in)
{
    line_t *li;
    sector_t *front, *back, *far;
    fixed_t top, bottom;

    if (!in->isaline)
        return true;
    li = in->d.line;
    if (!li->backsector || (li->flags & ML_BLOCKING) || B_IsTeleport(li))
        return false; /* wall; and never cut across a teleporter by accident */

    front = li->frontsector;
    back = li->backsector;
    far = P_PointOnLineSide(trace.x, trace.y, li) ? front : back;
    top = (front->ceilingheight < back->ceilingheight) ? front->ceilingheight : back->ceilingheight;
    bottom = (front->floorheight > back->floorheight) ? front->floorheight : back->floorheight;
    if (top - bottom < mobjinfo[MT_PLAYER].height)
        return false;
    if (far->floorheight - bw_floor > 24 * FRACUNIT)
        return false;
    bw_floor = far->floorheight;
    return true;
}

static boolean B_Walkable(mobj_t *self, fixed_t x2, fixed_t y2)
{
    angle_t an;
    fixed_t ox, oy;
    int i;

    if (P_AproxDistance(x2 - self->x, y2 - self->y) > 1024 * FRACUNIT)
        return false; /* keep the trace short */

    an = (R_PointToAngle2(self->x, self->y, x2, y2) + ANG90) >> ANGLETOFINESHIFT;
    ox = FixedMul(18 * FRACUNIT, finecosine[an]);
    oy = FixedMul(18 * FRACUNIT, finesine[an]);
    for (i = -1; i <= 1; i++)
    {
        bw_floor = self->floorz;
        if (!P_PathTraverse(self->x + i * ox, self->y + i * oy, x2 + i * ox, y2 + i * oy, PT_ADDLINES, PTR_BotWalk))
            return false;
    }
    return true;
}

/* an opening the bot can steer past without doing anything there (no door to open, no lift, no teleporter) */
static boolean B_PlainEdge(navedge_t *ed)
{
    boolean use;
    seg_t *sg;

    if (ed->seg < -1)
        return false;
    if (!B_Passable(ed, &use) || use)
        return false;
    if (ed->seg >= 0)
    {
        sg = &segs[ed->seg];
        if (sg->backsector->floorheight - sg->frontsector->floorheight > 24 * FRACUNIT)
            return false; /* lift ride */
    }
    return true;
}

/* Where to steer to get through the opening of edge e: the nearest point of the opening, kept clear of its ends
   by more than the player's radius, and a little way past it. The middle of the opening, approached at an angle,
   drags the bot's body over the corner at the near end (a rock, a pillar, a door frame), where it catches. */
static void B_EdgeAim(mobj_t *self, int e, fixed_t *tx, fixed_t *ty)
{
    navedge_t *ed = &nav_edges[e];
    subsector_t *ss;
    vertex_t *a1, *a2;
    int dx, dy, bx, by, len, j, side;
    long long l2, t;
    fixed_t px, py, nx, ny;
    const int margin = (mobjinfo[MT_PLAYER].radius >> FRACBITS) + 10;

    if (ed->lf < 0)
    {
        /* teleporter line: through its middle */
        fixed_t ax = ed->ax << FRACBITS, ay = ed->ay << FRACBITS;
        angle_t an = R_PointToAngle2(self->x, self->y, ax, ay);
        *tx = ax + FixedMul(24 * FRACUNIT, finecosine[an >> ANGLETOFINESHIFT]);
        *ty = ay + FixedMul(24 * FRACUNIT, finesine[an >> ANGLETOFINESHIFT]);
        return;
    }

    ss = &subsectors[B_EdgeFrom(e)];
    j = ed->lf - ss->leaf;
    a1 = leafs[ed->lf].vertex;
    a2 = leafs[ss->leaf + (j + 1) % ss->numverts].vertex;
    dx = (a2->x - a1->x) >> FRACBITS;
    dy = (a2->y - a1->y) >> FRACBITS;
    bx = (self->x - a1->x) >> FRACBITS;
    by = (self->y - a1->y) >> FRACBITS;
    len = P_AproxDistance(dx << FRACBITS, dy << FRACBITS) >> FRACBITS;
    l2 = (long long)dx * dx + (long long)dy * dy;

    if (len <= 2 * margin || l2 == 0)
        t = 0x8000; /* narrow: the middle */
    else
    {
        t = (((long long)bx * dx + (long long)by * dy) << 16) / l2;
        if (t < ((long long)margin << 16) / len)
            t = ((long long)margin << 16) / len;
        if (t > 0x10000 - ((long long)margin << 16) / len)
            t = 0x10000 - ((long long)margin << 16) / len;
    }
    px = a1->x + (fixed_t)(((long long)(a2->x - a1->x) * t) >> 16);
    py = a1->y + (fixed_t)(((long long)(a2->y - a1->y) * t) >> 16);

    /* step past the opening, away from the side the bot is on */
    side = (int)(((long long)dx * by - (long long)dy * bx) > 0); /* bot left of a1->a2 */
    if (len > 0)
    {
        nx = (fixed_t)(((long long)-dy << 16) * 32 / len); /* left normal, 32 units */
        ny = (fixed_t)(((long long)dx << 16) * 32 / len);
        if (side)
        {
            nx = -nx;
            ny = -ny;
        }
        px += nx;
        py += ny;
    }
    *tx = px;
    *ty = py;
}

/* next point to steer to along the planned route; false if there is none */
static boolean B_FollowPath(int p, fixed_t *tx, fixed_t *ty, boolean *use, boolean *wait)
{
    bot_t *b = &bots[p];
    mobj_t *self = players[p].mo;
    navedge_t *ed;
    int here, k, last, lim;

    *use = *wait = false;
    if (b->pathpos >= b->pathlen)
        return false;

    here = B_SubsectorNum(self->x, self->y);

    /* advance past edges we have already taken. Look a few steps ahead: cutting corners, and subsectors too
       thin for the bot's centre to ever stand in (a strip along a wall), skip steps of the route. */
    last = -1;
    for (k = b->pathpos; k < b->pathlen && k < b->pathpos + 8; k++)
        if (nav_edges[b->path[k]].to == here)
            last = k;
    if (last >= 0)
    {
        b->pathpos = last + 1;
        b->offpath = 0;
    }
    else if (B_EdgeFrom(b->path[b->pathpos]) != here)
    {
        /* pushed off the route (or cut across a subsector that isn't on it): replan soon */
        if (++b->offpath > TICRATE)
        {
            b->offpath = 0;
            b->replantic = gametic;
        }
    }
    else
        b->offpath = 0;

    if (b->pathpos >= b->pathlen)
        return false;

    ed = &nav_edges[b->path[b->pathpos]];
    if (ed->seg >= 0)
    {
        /* riding a lift up to the next step: stay on it until it gets there */
        seg_t *sg = &segs[ed->seg];
        if (B_LiftActive(sg->frontsector) && self->subsector->sector == sg->frontsector &&
            sg->backsector->floorheight - sg->frontsector->floorheight > 24 * FRACUNIT)
            *wait = true;
    }
    B_Passable(ed, use);
    if (!*use && b->pathpos + 1 < b->pathlen)
    {
        /* a door just past a BSP split: the bot is up against it while still crossing the split */
        navedge_t *next = &nav_edges[b->path[b->pathpos + 1]];
        boolean nextuse;
        B_Passable(next, &nextuse);
        if (nextuse && P_AproxDistance((next->ax << FRACBITS) - self->x, (next->ay << FRACBITS) - self->y) < 64 * FRACUNIT)
            *use = true;
    }

    /* String pulling, every few tics: steer straight at the farthest opening a little way along the route that
       can be walked to in a straight line. Steering at each opening's midpoint in turn zig-zags across big
       rooms and drags the bot along walls and into corners next to the openings. Never past an opening where
       something has to be done (door, lift, teleporter). */
    if (*use || *wait)
        b->pullk = b->pathpos;
    else if (((gametic + p) & 3) == 0 || b->pullk < b->pathpos)
    {
        lim = b->pathpos;
        while (lim + 1 < b->pathlen && lim + 1 <= b->pathpos + PULLAHEAD && B_PlainEdge(&nav_edges[b->path[lim]]))
            lim++;
        b->pullk = b->pathpos;
        for (k = lim; k > b->pathpos; k--)
        {
            navedge_t *pe = &nav_edges[b->path[k]];
            if (B_Walkable(self, pe->ax << FRACBITS, pe->ay << FRACBITS))
            {
                b->pullk = k;
                break;
            }
        }
    }

    if (b->pullk > b->pathpos)
    {
        ed = &nav_edges[b->path[b->pullk]];
        *tx = ed->ax << FRACBITS;
        *ty = ed->ay << FRACBITS;
    }
    else
        B_EdgeAim(self, b->path[b->pathpos], tx, ty);
    return true;
}

/* progress bookkeeping for the point the route is steering at */
static void B_RouteProgress(bot_t *b, boolean onpath, fixed_t dist)
{
    if (onpath)
    {
        int k = (b->pullk > b->pathpos) ? b->pullk : b->pathpos;
        B_Progress(b, b->pathlen - k, b->path[k], dist);
    }
    else
        B_Progress(b, 0, -2, dist);
}

static boolean B_IsEnemy(int p, mobj_t *mo)
{
    if (mo == players[p].mo || mo->health <= 0 || !(mo->flags & MF_SHOOTABLE))
        return false;

    if (mo->player)
        return MP_DM() && !MP_Teammates(p, PLAYERNUM(mo->player));

    return (mo->flags & MF_COUNTKILL) != 0;
}

static mobj_t *B_FindEnemy(int p)
{
    mobj_t *self = players[p].mo;
    mobj_t *mo, *best = NULL;
    fixed_t d, bestd = bot_range[mpsettings.botskill & 3] * FRACUNIT;
    int i;

    /* players first (cheap) */
    for (i = 0; i < MAXPLAYERS; i++)
    {
        if (!playeringame[i] || i == p || !players[i].mo)
            continue;
        mo = players[i].mo;
        if (!B_IsEnemy(p, mo))
            continue;
        d = P_AproxDistance(mo->x - self->x, mo->y - self->y);
        if (d < bestd && P_CheckSight(self, mo))
        {
            bestd = d;
            best = mo;
        }
    }

    if (best || MP_DM())
        return best;

    for (mo = mobjhead.next; mo != &mobjhead; mo = mo->next)
    {
        if (!(mo->flags & MF_COUNTKILL) || !B_IsEnemy(p, mo))
            continue;
        d = P_AproxDistance(mo->x - self->x, mo->y - self->y);
        if (d < bestd && P_CheckSight(self, mo))
        {
            bestd = d;
            best = mo;
        }
    }
    return best;
}

static int B_ItemValue(player_t *pl, mobj_t *mo)
{
    if (CTF_IsFlag(mo))
        return CTF_FlagValue(PLAYERNUM(pl), mo); /* [MP] Capture the Flag */
    switch (mo->type)
    {
    case MT_WEAP_SHOTGUN:   return pl->weaponowned[wp_shotgun] ? 0 : 60;
    case MT_WEAP_SSHOTGUN:  return pl->weaponowned[wp_supershotgun] ? 0 : 80;
    case MT_WEAP_CHAINGUN:  return pl->weaponowned[wp_chaingun] ? 0 : 70;
    case MT_WEAP_LAUNCHER:  return pl->weaponowned[wp_missile] ? 0 : 85;
    case MT_WEAP_PLASMA:    return pl->weaponowned[wp_plasma] ? 0 : 90;
    case MT_WEAP_BFG:       return pl->weaponowned[wp_bfg] ? 0 : 95;
    case MT_WEAP_LCARBINE:  return pl->weaponowned[wp_laser] ? 0 : 95;
    case MT_WEAP_CHAINSAW:  return pl->weaponowned[wp_chainsaw] ? 0 : 20;
    case MT_ITEM_MEDKIT:    return (pl->health < 100) ? 120 - pl->health : 0;
    case MT_ITEM_STIMPACK:  return (pl->health < 100) ? 100 - pl->health : 0;
    case MT_ITEM_SOULSPHERE:
    case MT_ITEM_MEGASPHERE: return 100;
    case MT_ITEM_ARMOR1:    return (pl->armorpoints < 100) ? 50 : 0;
    case MT_ITEM_ARMOR2:    return (pl->armorpoints < 200) ? 70 : 0;
    case MT_ITEM_BERSERK:
    case MT_ITEM_INVULSPHERE:
    case MT_ITEM_INVISSPHERE: return 60;
    /* full ammo can't be picked up: the item would stay put and the bot would circle it */
    case MT_AMMO_CLIP:
    case MT_AMMO_CLIPBOX:   return (pl->ammo[am_clip] < pl->maxammo[am_clip]) ? 15 : 0;
    case MT_AMMO_SHELL:
    case MT_AMMO_SHELLBOX:  return (pl->ammo[am_shell] < pl->maxammo[am_shell]) ? 15 : 0;
    case MT_AMMO_ROCKET:
    case MT_AMMO_ROCKETBOX: return (pl->ammo[am_misl] < pl->maxammo[am_misl]) ? 15 : 0;
    case MT_AMMO_CELL:
    case MT_AMMO_CELLPACK:  return (pl->ammo[am_cell] < pl->maxammo[am_cell]) ? 15 : 0;
    case MT_AMMO_BACKPACK:  return 15;
    case MT_ITEM_BONUSHEALTH:
    case MT_ITEM_BONUSARMOR: return 8;
    }
    return 0;
}

/* only fist / pistol / chainsaw: weapons are worth fighting your way to */
static boolean B_UnderArmed(player_t *pl)
{
    return !(pl->weaponowned[wp_shotgun] || pl->weaponowned[wp_supershotgun] || pl->weaponowned[wp_chaingun] ||
             pl->weaponowned[wp_missile] || pl->weaponowned[wp_plasma] || pl->weaponowned[wp_bfg] ||
             pl->weaponowned[wp_laser]);
}

static boolean B_IsWeaponType(int type)
{
    return type == MT_WEAP_SHOTGUN || type == MT_WEAP_SSHOTGUN || type == MT_WEAP_CHAINGUN ||
           type == MT_WEAP_LAUNCHER || type == MT_WEAP_PLASMA || type == MT_WEAP_BFG || type == MT_WEAP_LCARBINE;
}

static boolean B_BadGoal(bot_t *b, mobj_t *mo)
{
    int i;

    for (i = 0; i < MAXBADGOALS; i++)
        if (b->badgoal[i] == mo && gametic < b->badgoaltic[i])
            return true;
    return false;
}

/* give up on the current goal for a while */
static void B_DropGoal(bot_t *b, int tics)
{
    if (b->goal)
    {
        b->badgoal[b->badnext] = b->goal;
        b->badgoaltic[b->badnext] = gametic + tics;
        b->badnext = (b->badnext + 1) % MAXBADGOALS;
    }
    b->goal = NULL;
    b->pathlen = 0;
}

/* Pick the most worthwhile item. With the route graph, only items the bot can actually walk to count, and the
   distance is the walking distance: an item behind a wall or up on a ledge with no way up is close in a straight
   line but out of reach, and heading for it only ever rams the wall. */
static mobj_t *B_FindGoal(int p)
{
    player_t *pl = &players[p];
    mobj_t *self = pl->mo;
    bot_t *b = &bots[p];
    mobj_t *mo, *best = NULL;
    int v, score, bestscore = 0;
    fixed_t d;

    if (nav_ready)
    {
        B_Flood(self->x, self->y, &b->bans);
        nav_plannedtic = gametic;
    }

    for (mo = mobjhead.next; mo != &mobjhead; mo = mo->next)
    {
        if (!(mo->flags & MF_SPECIAL))
            continue;
        v = B_ItemValue(pl, mo);
        if (v <= 0)
            continue;
        if (B_UnderArmed(pl))
            v = B_IsWeaponType(mo->type) ? v * 4 : v / 2; /* weapons first when under-armed */
        if (nav_ready)
        {
            int ss = mo->subsector - subsectors;
            int e = nav_pedge[ss];
            if (nav_parent[ss] == -1)
                continue; /* no way there */
            /* walking distance to the subsector, then on to the item */
            d = nav_len[ss] + (P_AproxDistance(mo->x - ((e >= 0) ? nav_edges[e].ax << FRACBITS : self->x),
                                               mo->y - ((e >= 0) ? nav_edges[e].ay << FRACBITS : self->y)) >> FRACBITS);
            if (d > 4096)
                continue;
        }
        else
        {
            d = P_AproxDistance(mo->x - self->x, mo->y - self->y) >> FRACBITS;
            if (d > 3072 || !P_CheckSight(self, mo))
                continue; /* without a route graph only chase what we can see */
        }
        if (B_BadGoal(b, mo))
            continue; /* recently failed to reach it */
        score = (v * 1024) / (d + 64);
        if (mo == b->goal)
            score += score / 2; /* stick with the current goal: picking by distance otherwise flips between
                                   two items as the route winds, and neither is reached */
        if (score > bestscore)
        {
            bestscore = score;
            best = mo;
        }
    }
    return best;
}

static boolean B_StillValid(mobj_t *mo)
{
    mobj_t *it;

    /* removed mobjs are freed; make sure it is still in the list */
    for (it = mobjhead.next; it != &mobjhead; it = it->next)
    {
        if (it == mo)
            return true;
    }
    return false;
}

static void B_TurnTo(mobj_t *self, angle_t want, int maxturn)
{
    int delta = (int)(want - self->angle);

    if (delta > maxturn)
        delta = maxturn;
    else if (delta < -maxturn)
        delta = -maxturn;

    self->angle += delta;
}

/* Use only acts on a fresh press, so holding it works once; but using a door again while it opens sends it
   back down. Tap it, then leave it alone long enough for a door to open or a lift to come down. */
static boolean B_RouteUse(bot_t *b)
{
    if (gametic < b->usetic)
        return false;
    b->usetic = gametic + 2 * TICRATE;
    return true;
}

/* would a step in this direction drop us off a ledge (into a pit, off a lift)? */
static boolean B_DropAhead(mobj_t *self, angle_t an)
{
    fixed_t x = self->x + FixedMul(48 * FRACUNIT, finecosine[an >> ANGLETOFINESHIFT]);
    fixed_t y = self->y + FixedMul(48 * FRACUNIT, finesine[an >> ANGLETOFINESHIFT]);
    return R_PointInSubsector(x, y)->sector->floorheight < self->floorz - 24 * FRACUNIT;
}

static int B_PackStick(int sx, int sy)
{
    if (sx > 80) sx = 80;
    if (sx < -80) sx = -80;
    if (sy > 80) sy = 80;
    if (sy < -80) sy = -80;
    return ((sx & 0xff) << 8) | (sy & 0xff);
}

/* stick and strafe buttons that move the bot toward world angle 'movean', whichever way it faces */
static int B_MoveToward(mobj_t *self, buttons_t *cb, angle_t movean, int *buttons)
{
    angle_t rel = (movean - self->angle) >> ANGLETOFINESHIFT;
    int forward = 0;

    if (finecosine[rel] > FRACUNIT / 3)
        forward = 80;
    else if (finecosine[rel] < -FRACUNIT / 3)
        forward = -80;
    if (finesine[rel] > FRACUNIT / 3)
        *buttons |= cb->BT_STRAFELEFT;
    else if (finesine[rel] < -FRACUNIT / 3)
        *buttons |= cb->BT_STRAFERIGHT;
    return forward;
}

/* a way to back off from whatever the bot is stuck on: sideways, back, or diagonally, whichever is open */
static angle_t B_FreeAngle(mobj_t *self)
{
    static const angle_t tries[4] = { ANG90, ANG90 + ANG45, ANG180, ANG45 };
    int i, side, flip = P_Random() & 1;
    angle_t an;

    for (i = 0; i < 4; i++)
    {
        for (side = 0; side < 2; side++)
        {
            an = self->angle + (((side ^ flip) != 0) ? -tries[i] : tries[i]);
            if (B_Walkable(self, self->x + FixedMul(64 * FRACUNIT, finecosine[an >> ANGLETOFINESHIFT]),
                           self->y + FixedMul(64 * FRACUNIT, finesine[an >> ANGLETOFINESHIFT])))
                return an;
        }
    }
    return self->angle + ANG180 + ((angle_t)(P_Random() - 128) << 22);
}

/* Stuck: back off in an open direction, then replan. 'ban' (no progress for seconds, e.g. sliding along a wall
   or pushing into a corner next to an opening) also leaves the opening it was trying to get through out of its
   routes for a while: the route graph only knows sector heights, not how wide a gap is or what stands in it. */
static void B_Unstick(int p, boolean ban)
{
    bot_t *b = &bots[p];
    mobj_t *self = players[p].mo;

    if (ban && b->pathpos < b->pathlen)
    {
        b->bans.edge[b->bans.next] = b->path[b->pathpos];
        b->bans.until[b->bans.next] = gametic + 15 * TICRATE;
        b->bans.next = (b->bans.next + 1) % MAXBANS;
    }
    b->stucktics = 0;
    b->unsticktics = 12 + (P_Random() & 15);
    b->unstickangle = B_FreeAngle(self);
    b->pathlen = 0;
    b->pathpos = 0;
    b->replantic = gametic; /* replan from wherever we end up */
    B_ResetProgress(b);

    if (++b->stuckcount >= 3)
    {
        b->stuckcount = 0;
        B_DropGoal(b, 10 * TICRATE);
        b->wanderangle = self->angle + ANG90 + ((angle_t)(P_Random() & 127) << 24);
    }
}

int B_BuildButtons(int p)
{
    player_t *pl = &players[p];
    mobj_t *self = pl->mo;
    bot_t *b = &bots[p];
    buttons_t *cb = BT_DATA[p];
    int skill = mpsettings.botskill & 3;
    int buttons = 0;
    int forward = 0;
    angle_t want, diff;
    fixed_t dist, tx = 0, ty = 0;
    boolean routing = false, chase = false, onpath, needuse = false, wait = false, watch = false;

    if (gamepaused || self == NULL || self == &emptymobj)
        return 0;

    /* dead: respawn after a short wait */
    if (pl->playerstate == PST_DEAD)
    {
        if ((gametic & 31) == 0)
            buttons |= cb->BT_USE | PAD_A;
        /* respawning somewhere else: start over */
        b->pathlen = 0;
        b->pathfor = ROUTE_NONE;
        b->goal = NULL;
        b->enemy = NULL;
        b->unsticktics = 0;
        b->swline = 0;
        B_ResetProgress(b);
        return buttons;
    }

    /* re-think every 4 tics, staggered per bot */
    if (((gametic + p) & 3) == 0)
    {
        if (b->enemy && (!B_StillValid(b->enemy) || b->enemy->health <= 0 || !P_CheckSight(self, b->enemy)))
            b->enemy = NULL;

        if (b->enemy == NULL)
        {
            b->enemy = B_FindEnemy(p);
            if (b->enemy)
            {
                b->reaction = bot_reaction[skill];
                b->bursttics = bot_burston[skill];
            }
        }

        /* an unused switch in sight (looked for every 16 tics, not while fighting) */
        if (b->enemy == NULL && b->swline == 0 && ((gametic + p) & 15) == 0 && numbotswitches)
            B_LookForSwitch(p);

        /* goals are kept up to date while fighting too: an under-armed bot goes for a weapon */
        if (b->enemy == NULL || B_UnderArmed(pl))
        {
            /* drop a goal that is gone or no longer worth anything to us. Items that stay in the world after
               being touched (deathmatch weapon stay, full ammo) would otherwise be circled for ever. */
            if (b->goal && (!B_StillValid(b->goal) || !(b->goal->flags & MF_SPECIAL) || B_ItemValue(pl, b->goal) <= 0))
            {
                b->goal = NULL;
                b->pathlen = 0;
            }
            /* still not there after a long time (a route the bot can't actually take): try something else */
            if (b->goal && gametic - b->goaltic > 20 * TICRATE)
                B_DropGoal(b, 20 * TICRATE);
            /* periodic re-pick, staggered per bot. This block only runs when (gametic + p) is a multiple of 4,
               so the test must use the same phase: (gametic & 63) == p never matched for bots 1 and 3. */
            if ((b->goal == NULL && gametic >= b->nogoaltic) || (((gametic + p) & 63) == 0))
            {
                mobj_t *g = B_FindGoal(p);
                if (g != b->goal)
                {
                    b->stuckcount = 0;
                    b->goaltic = gametic;
                    b->pathfor = ROUTE_NONE;
                    B_ResetProgress(b);
                }
                b->goal = g;
                if (g && nav_ready)
                    B_SetPath(b, g->subsector - subsectors, ROUTE_GOAL); /* straight from the search's flood */
                else if (!g)
                    b->nogoaltic = gametic + TICRATE; /* nothing worth having: don't search every think */
            }
        }
    }

    if (b->enemy)
    {
        /* aim error that drifts slowly, so shots really miss instead of averaging out */
        if (--b->aimtics <= 0)
        {
            b->aimtics = 20 + (P_Random() & 15);
            b->aimerr = ((P_Random() - 128) * bot_aimerr[skill]) / 128;
        }
        want = R_PointToAngle2(self->x, self->y, b->enemy->x, b->enemy->y);
        want += (b->aimerr >= 0) ? BANG(b->aimerr) : -BANG(-b->aimerr);
        B_TurnTo(self, want, bot_turn[skill]);

        dist = P_AproxDistance(b->enemy->x - self->x, b->enemy->y - self->y);
        diff = self->angle - want;
        if ((int)diff < 0) diff = -diff;

        /* burst fire with pauses (lower skills pause longer) */
        if (b->bursttics > 0)
        {
            if (--b->bursttics == 0)
                b->bursttics = -bot_burstoff[skill];
        }
        else if (b->bursttics < 0)
        {
            if (++b->bursttics == 0)
                b->bursttics = bot_burston[skill];
        }

        if (b->reaction > 0)
            b->reaction--;
        else if (diff < bot_cone[skill] && b->bursttics > 0)
            buttons |= cb->BT_ATTACK;

        /* Move along a route while still facing and shooting: under-armed with a weapon goal, toward the
           weapon; with a melee weapon or a far-off enemy, toward the enemy. Walking straight at an enemy seen
           through a window or across a pit only pushes into the wall in between. */
        routing = B_UnderArmed(pl) && b->goal && B_IsWeaponType(b->goal->type);
        chase = !routing && nav_ready && gametic >= b->nochasetic &&
                (pl->readyweapon == wp_fist || pl->readyweapon == wp_chainsaw || dist > 512 * FRACUNIT);
        if (routing || chase)
        {
            int kind = routing ? ROUTE_GOAL : ROUTE_ENEMY;
            mobj_t *dest = routing ? b->goal : b->enemy;
            fixed_t tdist;

            if ((b->pathfor != kind || gametic >= b->replantic) && nav_plannedtic != gametic)
            {
                if (!B_Plan(p, dest->x, dest->y, kind) && kind == ROUTE_ENEMY)
                    b->nochasetic = gametic + 3 * TICRATE; /* seen across a pit or through a window: hold */
                else if (kind == ROUTE_ENEMY)
                    b->replantic = gametic + 20; /* it moves */
            }
            onpath = (b->pathfor == kind) && B_FollowPath(p, &tx, &ty, &needuse, &wait);
            if (!onpath)
            {
                tx = dest->x;
                ty = dest->y;
                needuse = wait = false;
            }
            tdist = P_AproxDistance(tx - self->x, ty - self->y);
            B_RouteProgress(b, onpath, tdist);
            watch = true;
            forward = B_MoveToward(self, cb, R_PointToAngle2(self->x, self->y, tx, ty), &buttons);
            if (needuse && B_RouteUse(b))
                buttons |= cb->BT_USE;
            if (wait)
            {
                forward = 0;
                buttons &= ~(cb->BT_STRAFELEFT | cb->BT_STRAFERIGHT);
            }
            b->strafing = false;
        }
        /* keep a working distance; melee weapons close in */
        else
        {
            if (nav_ready && dist > 512 * FRACUNIT)
                forward = 0; /* there's no route to it (or the bot would be chasing it) */
            else if (pl->readyweapon == wp_fist || pl->readyweapon == wp_chainsaw)
                forward = 80;
            else if (dist > 512 * FRACUNIT)
                forward = 60;
            else if (dist < 160 * FRACUNIT)
                forward = -50;

            if (--b->strafetics <= 0)
            {
                b->strafetics = 20 + (P_Random() & 31);
                b->strafedir = (P_Random() & 1) ? 1 : -1;
                b->strafing = P_Random() < bot_strafe[skill];
            }
            if (b->strafing)
            {
                /* fighting moves (strafe, back off, close in) never step off a ledge: a bot that strafes off a
                   lift or a bridge into a pit spends the rest of the fight, and more, climbing back out */
                if (B_DropAhead(self, self->angle + ((b->strafedir > 0) ? -ANG90 : ANG90)))
                    b->strafedir = -b->strafedir;
                if (B_DropAhead(self, self->angle + ((b->strafedir > 0) ? -ANG90 : ANG90)))
                    b->strafing = false;
                else
                    buttons |= (b->strafedir > 0) ? cb->BT_STRAFERIGHT : cb->BT_STRAFELEFT;
            }
            if (forward != 0 && B_DropAhead(self, (forward > 0) ? self->angle : self->angle + ANG180))
                forward = 0;
        }
    }
    else
    {
        int kind = b->goal ? ROUTE_GOAL : ROUTE_WANDER;
        boolean atswitch = false;

        /* a switch to press comes first (until pressed, or given up on after 12 s) */
        if (b->swline && !B_SwitchCandidate(&lines[b->swline - 1]))
        {
            b->swline = 0;
            b->pathfor = ROUTE_NONE;
        }
        else if (b->swline && gametic - b->swtic > 12 * TICRATE)
            B_GiveUpSwitch(b);
        if (b->swline)
            kind = ROUTE_SWITCH;

        /* route to the switch or the goal item, or to a random reachable spot when there is none */
        if (nav_ready)
        {
            if (kind == ROUTE_SWITCH && (b->pathfor != kind || gametic >= b->replantic) &&
                nav_plannedtic != gametic && !B_Plan(p, b->swx, b->swy, kind))
            {
                B_GiveUpSwitch(b);
                kind = b->goal ? ROUTE_GOAL : ROUTE_WANDER;
            }
            if (kind == ROUTE_SWITCH)
                ;
            else if (kind == ROUTE_GOAL)
            {
                if ((b->pathfor != kind || gametic >= b->replantic) && nav_plannedtic != gametic &&
                    !B_Plan(p, b->goal->x, b->goal->y, kind))
                {
                    B_DropGoal(b, 10 * TICRATE); /* out of reach now (routes it got stuck on are left out) */
                    kind = ROUTE_WANDER;
                }
            }
            else if ((b->pathfor != kind || b->pathpos >= b->pathlen) && gametic >= b->wandertic)
            {
                b->wandertic = gametic + TICRATE / 2;
                B_Wander(p);
            }
            else if (b->pathfor == kind && gametic >= b->replantic)
                B_Plan(p, b->wx, b->wy, kind);
        }

        dist = MAXINT;
        onpath = (b->pathfor == kind) && B_FollowPath(p, &tx, &ty, &needuse, &wait);
        if (onpath)
        {
            want = R_PointToAngle2(self->x, self->y, tx, ty);
            dist = P_AproxDistance(tx - self->x, ty - self->y);
            if (needuse && dist < 96 * FRACUNIT && B_RouteUse(b))
                buttons |= cb->BT_USE;
        }
        else if (kind == ROUTE_SWITCH)
        {
            tx = b->swx;
            ty = b->swy;
            want = R_PointToAngle2(self->x, self->y, tx, ty);
            dist = P_AproxDistance(tx - self->x, ty - self->y);
        }
        else if (b->goal)
        {
            tx = b->goal->x;
            ty = b->goal->y;
            want = R_PointToAngle2(self->x, self->y, tx, ty);
            dist = P_AproxDistance(tx - self->x, ty - self->y);
        }
        else
            want = b->wanderangle;

        /* at the switch: face it and press use */
        if (kind == ROUTE_SWITCH)
        {
            fixed_t sx, sy, smx, smy;
            B_SwitchSpot(&lines[b->swline - 1], &sx, &sy, &smx, &smy);
            if (P_AproxDistance(smx - self->x, smy - self->y) < 80 * FRACUNIT)
            {
                atswitch = true;
                needuse = wait = false;
                tx = smx;
                ty = smy;
                want = R_PointToAngle2(self->x, self->y, smx, smy);
                dist = P_AproxDistance(smx - self->x, smy - self->y);
            }
        }

        if (onpath || b->goal || kind == ROUTE_SWITCH)
        {
            B_RouteProgress(b, onpath, dist);
            watch = true;
        }

        B_TurnTo(self, want, bot_turn[skill]);
        diff = self->angle - want;
        if ((int)diff < 0) diff = -diff;
        /* far off course near the target: turn on the spot. Creeping forward while turning at a skill-limited
           rate circles the target at a radius wider than the pickup distance, for as long as the item stays. */
        if (atswitch)
        {
            forward = (diff < ANG45 / 2 && dist > 40 * FRACUNIT) ? 30 : 0;
            if (diff < ANG45 / 2 && B_RouteUse(b))
            {
                buttons |= cb->BT_USE;
                bot_swpressed++;
            }
        }
        else if (wait)
            forward = 0;
        else if (needuse && dist < 96 * FRACUNIT)
            forward = (diff < ANG45 / 4) ? 40 : 0; /* square up to a door or lift before pushing on it: coming in
                                                     at an angle the bot slides along the wall and its use
                                                     presses miss the line */
        else if (diff < ANG45)
            forward = 80;
        else
            forward = (dist < 192 * FRACUNIT) ? 0 : 20;
    }

    if (wait)
        b->progresstic = gametic; /* riding a lift */

    /* Stuck: not moving at all while trying to (a wall, a corner, another player), or not getting any closer
       for seconds (sliding along a wall, wedged next to an opening). Back off in an open direction and replan;
       after repeated failures give up on the goal for a while. */
    if (b->unsticktics > 0)
    {
        b->unsticktics--;
        buttons &= ~(cb->BT_STRAFELEFT | cb->BT_STRAFERIGHT);
        forward = B_MoveToward(self, cb, b->unstickangle, &buttons);
        b->progresstic = gametic;
    }
    else
    {
        if (forward != 0)
        {
            if (P_AproxDistance(self->x - b->lastx, self->y - b->lasty) < 2 * FRACUNIT)
                b->stucktics++;
            else
                b->stucktics = 0;

            if (b->stucktics > 6)
                buttons |= cb->BT_USE;

            if (b->stucktics > 14)
                B_Unstick(p, false);
        }
        if (watch && b->unsticktics == 0 && gametic - b->progresstic > (needuse ? 5 : 3) * TICRATE)
            B_Unstick(p, true);
    }
    b->lastx = self->x;
    b->lasty = self->y;

    if (b->goal == NULL && b->enemy == NULL && (P_Random() < 3))
        b->wanderangle += (angle_t)((P_Random() - 128) << 22);

    bot_dbg[p * 4] = (((tx >> FRACBITS) & 0xffff) << 16) | ((ty >> FRACBITS) & 0xffff);
    bot_dbg[p * 4 + 1] = b->goal ? (((b->goal->x >> FRACBITS) & 0xffff) << 16) | ((b->goal->y >> FRACBITS) & 0xffff) : 0;
    bot_dbg[p * 4 + 2] = ((b->pathpos & 0xff) << 24) | ((b->stuckcount & 0xff) << 16) | ((b->unsticktics & 0xff) << 8) | (forward & 0xff);
    bot_dbg[p * 4 + 3] = (((self->z >> FRACBITS) & 0xffff) << 16) | (((self->angle >> 16) * 360) >> 16);

    return buttons | B_PackStick(0, forward);
}
