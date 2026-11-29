/* p_saveg.c -- [3DS] save and load single player games (SAVEGAMES ports, after Doom 64 EX)
 *
 * A save holds the whole single player level state: every mobj (with its pointers to other mobjs stored as list
 * indices), the sector and blockmap link order, every thinker, the player, sectors, lines, sides, lights, animated
 * textures, macro state, switch timers, the random number indices and the level clocks. Loading starts the saved map
 * through the normal level setup (G_InitNew, P_SetupLevel), then P_Start replaces the dynamic state with the file's,
 * as Doom's p_saveg does, so play resumes exactly where it was saved.
 *
 * The file is a header and a stream of little-endian 32-bit words, written field by field (not raw structs), so it
 * does not depend on the compiler's struct layout. The platform reads and writes the files (I_SaveGame*, doomdef.h).
 * Nothing here is compiled on N64.
 */
#include "doomdef.h"
#include "p_local.h"
#include "st_main.h"

#ifdef SAVEGAMES

#define SAVE_VERSION    1
#define SAVE_HEADER     80      /* bytes before the body */

#define TAG(a,b,c,d)    ((a) | ((b) << 8) | ((c) << 16) | ((d) << 24))

extern int      rndindex, prndindex;
extern int      start_time;
extern int      deathmocktics;
extern int      pls_animpic;
extern int      ticremainder[MAXPLAYERS];
extern int      tempMacroIndex;
extern maplights_t *maplights;
void T_LaserThinker(laser_t *laser);
void T_Combine(combine_t *combine);

int             saveg_leveltics;        /* world tics run in this level (shown in the slot list) */
int             saveg_pausegametic;     /* gametic when the game was paused (the menus restart gametic) */
int             saveg_loadrequest;      /* P_Ticker: leave the level to load the pending save */
int             saveg_lasterror;        /* why the last save failed (0 = it did not) */

/* the save waiting to be loaded (from the menu, until P_Start applies it) */
static byte     *ld_file;
static int      ld_filesize;
static int      ld_map, ld_skill;

/*============================================================================ */
/* writer / reader */

static byte     *sv_buf;
static int      sv_len, sv_cap;
static boolean  sv_fail;

static void SV_Grow(int n)
{
    byte *nb;
    int cap;

    if (sv_len + n <= sv_cap)
        return;
    cap = sv_cap ? sv_cap : 0x20000;
    while (cap < sv_len + n)
        cap <<= 1;
    nb = (byte *)I_SaveGameAlloc(cap);
    if (!nb)
    {
        sv_fail = true;
        sv_len = 0;
        return;
    }
    if (sv_buf)
    {
        D_memcpy(nb, sv_buf, sv_len);
        I_SaveGameRelease(sv_buf);
    }
    sv_buf = nb;
    sv_cap = cap;
}

static void SV_Int(int v)
{
    byte *p;

    SV_Grow(4);
    if (sv_fail)
        return;
    p = sv_buf + sv_len;
    p[0] = (byte)v;
    p[1] = (byte)(v >> 8);
    p[2] = (byte)(v >> 16);
    p[3] = (byte)(v >> 24);
    sv_len += 4;
}

static byte     *ld_buf;
static int      ld_pos, ld_len;
static boolean  ld_bad;

static int LD_Int(void)
{
    byte *p;

    if (ld_pos + 4 > ld_len)
    {
        ld_bad = true;
        return 0;
    }
    p = ld_buf + ld_pos;
    ld_pos += 4;
    return (int)((unsigned int)p[0] | ((unsigned int)p[1] << 8) | ((unsigned int)p[2] << 16) | ((unsigned int)p[3] << 24));
}

static void LD_Tag(int tag)
{
    if (LD_Int() != tag)
        I_Error("Load Game: the save is damaged (%c%c%c%c)", tag & 0xff, (tag >> 8) & 0xff, (tag >> 16) & 0xff, (tag >> 24) & 0xff);
}

static int RD32(byte *p)
{
    return (int)((unsigned int)p[0] | ((unsigned int)p[1] << 8) | ((unsigned int)p[2] << 16) | ((unsigned int)p[3] << 24));
}

static void WR32(byte *p, int v)
{
    p[0] = (byte)v;
    p[1] = (byte)(v >> 8);
    p[2] = (byte)(v >> 16);
    p[3] = (byte)(v >> 24);
}

static unsigned int SV_Checksum(byte *p, int n)
{
    unsigned int h = 0x811c9dc5u;

    while (n-- > 0)
        h = (h ^ *p++) * 0x01000193u;
    return h;
}

/*============================================================================ */
/* pointer <-> index */

typedef struct
{
    unsigned long   p;
    int             i;
} ptrmap_t;

static ptrmap_t *mobjmap, *thinkmap;
static int      nummobjs, numthinks;
static mobj_t   **ld_mobjs;
static thinker_t **ld_thinks;

static void SV_SortMap(ptrmap_t *m, int n)
{
    int gap, i, j;
    ptrmap_t t;

    for (gap = n / 2; gap > 0; gap /= 2)
    {
        for (i = gap; i < n; i++)
        {
            t = m[i];
            for (j = i; j >= gap && m[j - gap].p > t.p; j -= gap)
                m[j] = m[j - gap];
            m[j] = t;
        }
    }
}

static int SV_FindMap(ptrmap_t *m, int n, void *ptr)
{
    unsigned long p = (unsigned long)ptr;
    int lo = 0, hi = n - 1, mid;

    if (!ptr)
        return -1;
    while (lo <= hi)
    {
        mid = (lo + hi) >> 1;
        if (m[mid].p == p)
            return m[mid].i;
        if (m[mid].p < p)
            lo = mid + 1;
        else
            hi = mid - 1;
    }
    return -2;  /* not in the level any more (a stale pointer): loads as NULL */
}

static int sv_stale;    /* stale pointers met while saving (logged) */

static int SV_Mobj(mobj_t *mo)
{
    int i = SV_FindMap(mobjmap, nummobjs, mo);

    if (i == -2)
        sv_stale++;
    return i;
}

static int SV_Thinker(void *th)
{
    int i = SV_FindMap(thinkmap, numthinks, th);

    if (i == -2)
        sv_stale++;
    return i;
}

static int SV_Sector(void *sec)
{
    sector_t *s = (sector_t *)sec;

    if (!s || s < sectors || s >= sectors + numsectors)
        return -1;
    return s - sectors;
}

static int SV_Line(line_t *l)
{
    if (!l)
        return -1;
    if (l == &macrotempline)
        return -2;
    if (l < lines || l >= lines + numlines)
        return -3;
    return l - lines;
}

static int SV_State(state_t *st)
{
    if (!st || st < states || st >= states + NUMSTATES)
        return -1;
    return st - states;
}

static int SV_Macro(macro_t *m)
{
    if (!m || !nummacros)
        return -1;
    return m - macros[0];
}

static mobj_t *LD_Mobj(int i)
{
    if (i < 0)
        return NULL;
    if (i >= nummobjs)
        I_Error("Load Game: bad mobj %d", i);
    return ld_mobjs[i];
}

static void *LD_Thinker(int i)
{
    if (i < 0)
        return NULL;
    if (i >= numthinks)
        I_Error("Load Game: bad thinker %d", i);
    return ld_thinks[i];
}

static sector_t *LD_Sector(int i)
{
    if (i < 0)
        return NULL;
    if (i >= numsectors)
        I_Error("Load Game: bad sector %d", i);
    return &sectors[i];
}

static line_t *LD_Line(int i)
{
    if (i == -2)
        return &macrotempline;
    if (i < 0)
        return NULL;
    if (i >= numlines)
        I_Error("Load Game: bad line %d", i);
    return &lines[i];
}

static state_t *LD_State(int i)
{
    if (i < 0)
        return NULL;
    if (i >= NUMSTATES)
        I_Error("Load Game: bad state %d", i);
    return &states[i];
}

static macro_t *LD_Macro(int i)
{
    if (i < 0 || !nummacros)
        return NULL;
    return macros[0] + i;
}

/*============================================================================ */
/* thinker types */

enum
{
    TT_CEILING = 1, TT_DOOR, TT_FLOOR, TT_PLAT, TT_SPLIT, TT_FIREFLICKER, TT_LIGHTFLASH, TT_STROBE, TT_GLOW,
    TT_SEQGLOW, TT_LIGHTMORPH, TT_COMBINE, TT_AIMCAMERA, TT_MOVECAMERA, TT_DELAY, TT_FADE, TT_QUAKE,
    TT_FADEBRIGHT, TT_MOBJEXP, TT_LASER
};

static boolean P_InActivePlats(thinker_t *th)
{
    int i;
    for (i = 0; i < MAXPLATS; i++)
        if (activeplats[i] && &activeplats[i]->thinker == th)
            return true;
    return false;
}

static boolean P_InActiveCeilings(thinker_t *th)
{
    int i;
    for (i = 0; i < MAXCEILINGS; i++)
        if (activeceilings[i] && &activeceilings[i]->thinker == th)
            return true;
    return false;
}

/* 0 = not saved (being removed), -1 = unknown kind (the level cannot be saved) */
static int P_ThinkerType(thinker_t *th)
{
    think_t f = th->function;

    if (f == (think_t)-1)
        return 0;
    if (f == (think_t)T_PlatRaise || (!f && P_InActivePlats(th)))
        return TT_PLAT;
    if (f == (think_t)T_MoveCeiling || (!f && P_InActiveCeilings(th)))
        return TT_CEILING;
    if (f == (think_t)T_VerticalDoor)       return TT_DOOR;
    if (f == (think_t)T_MoveFloor)          return TT_FLOOR;
    if (f == (think_t)T_MoveSplitPlane)     return TT_SPLIT;
    if (f == (think_t)T_FireFlicker)        return TT_FIREFLICKER;
    if (f == (think_t)T_LightFlash)         return TT_LIGHTFLASH;
    if (f == (think_t)T_StrobeFlash)        return TT_STROBE;
    if (f == (think_t)T_Glow)               return TT_GLOW;
    if (f == (think_t)T_SequenceGlow)       return TT_SEQGLOW;
    if (f == (think_t)T_LightMorph)         return TT_LIGHTMORPH;
    if (f == (think_t)T_Combine)            return TT_COMBINE;
    if (f == (think_t)T_AimCamera)          return TT_AIMCAMERA;
    if (f == (think_t)T_MoveCamera)         return TT_MOVECAMERA;
    if (f == (think_t)T_CountdownTimer)     return TT_DELAY;
    if (f == (think_t)T_FadeThinker)        return TT_FADE;
    if (f == (think_t)T_Quake)              return TT_QUAKE;
    if (f == (think_t)T_FadeInBrightness)   return TT_FADEBRIGHT;
    if (f == (think_t)T_MobjExplode)        return TT_MOBJEXP;
    if (f == (think_t)T_LaserThinker)       return TT_LASER;
    return -1;
}

static think_t P_ThinkerFunc(int type)
{
    switch (type)
    {
    case TT_CEILING:     return (think_t)T_MoveCeiling;
    case TT_DOOR:        return (think_t)T_VerticalDoor;
    case TT_FLOOR:       return (think_t)T_MoveFloor;
    case TT_PLAT:        return (think_t)T_PlatRaise;
    case TT_SPLIT:       return (think_t)T_MoveSplitPlane;
    case TT_FIREFLICKER: return (think_t)T_FireFlicker;
    case TT_LIGHTFLASH:  return (think_t)T_LightFlash;
    case TT_STROBE:      return (think_t)T_StrobeFlash;
    case TT_GLOW:        return (think_t)T_Glow;
    case TT_SEQGLOW:     return (think_t)T_SequenceGlow;
    case TT_LIGHTMORPH:  return (think_t)T_LightMorph;
    case TT_COMBINE:     return (think_t)T_Combine;
    case TT_AIMCAMERA:   return (think_t)T_AimCamera;
    case TT_MOVECAMERA:  return (think_t)T_MoveCamera;
    case TT_DELAY:       return (think_t)T_CountdownTimer;
    case TT_FADE:        return (think_t)T_FadeThinker;
    case TT_QUAKE:       return (think_t)T_Quake;
    case TT_FADEBRIGHT:  return (think_t)T_FadeInBrightness;
    case TT_MOBJEXP:     return (think_t)T_MobjExplode;
    case TT_LASER:       return (think_t)T_LaserThinker;
    }
    return NULL;
}

static int P_ThinkerSize(int type)
{
    switch (type)
    {
    case TT_CEILING:     return sizeof(ceiling_t);
    case TT_DOOR:        return sizeof(vldoor_t);
    case TT_FLOOR:       return sizeof(floormove_t);
    case TT_PLAT:        return sizeof(plat_t);
    case TT_SPLIT:       return sizeof(splitmove_t);
    case TT_FIREFLICKER: return sizeof(fireflicker_t);
    case TT_LIGHTFLASH:  return sizeof(lightflash_t);
    case TT_STROBE:      return sizeof(strobe_t);
    case TT_GLOW:        return sizeof(glow_t);
    case TT_SEQGLOW:     return sizeof(sequenceglow_t);
    case TT_LIGHTMORPH:  return sizeof(lightmorph_t);
    case TT_COMBINE:     return sizeof(combine_t);
    case TT_AIMCAMERA:   return sizeof(aimcamera_t);
    case TT_MOVECAMERA:  return sizeof(movecamera_t);
    case TT_DELAY:       return sizeof(delay_t);
    case TT_FADE:        return sizeof(fade_t);
    case TT_QUAKE:       return sizeof(quake_t);
    case TT_FADEBRIGHT:  return sizeof(fadebright_t);
    case TT_MOBJEXP:     return sizeof(mobjexp_t);
    case TT_LASER:       return sizeof(laser_t);
    }
    return 0;
}

/* the delay timers' finish functions */
static int SV_DelayFunc(void (*f)(void))
{
    if (!f)
        return 0;
    if (f == G_CompleteLevel)
        return 1;
    return -1;
}

static void (*LD_DelayFunc(int i))(void)
{
    return (i == 1) ? G_CompleteLevel : NULL;
}

/* the latecall a mobj may still hold between tics (only the state action matters: the others are cleared) */
static int SV_Latecall(mobj_t *mo)
{
    if (!mo->latecall)
        return 0;
    if (mo->state && mo->latecall == (latecall_t)mo->state->action)
        return 1;
    if (mo->latecall == P_RemoveMobj)
        return 2;
    if (mo->latecall == L_SkullBash)
        return 3;
    if (mo->latecall == L_MissileHit)
        return 4;
    if (mo->latecall == P_ExplodeMissile)
        return 5;
    return -1;
}

static latecall_t LD_Latecall(mobj_t *mo, int code)
{
    switch (code)
    {
    case 1: return mo->state ? (latecall_t)mo->state->action : NULL;
    case 2: return P_RemoveMobj;
    case 3: return L_SkullBash;
    case 4: return L_MissileHit;
    case 5: return P_ExplodeMissile;
    }
    return NULL;
}

/*============================================================================ */
/* can the game be saved now? */

boolean P_SaveLoadAllowed(void)
{
    if (DrawerStatus != 1 || MP_ACTIVE() || demoplayback || demorecording || mp_attract || mp_indemo || gamemap == 33)
        return false;
#ifdef MENU_NETLOBBY
    if (I_NetSession())
        return false;
#endif
    return true;
}

boolean P_CanSaveGame(void)
{
    if (!P_SaveLoadAllowed())
        return false;
    if (!players[0].mo || players[0].mo == &emptymobj || players[0].playerstate != PST_LIVE)
        return false;
    return true;
}

/*============================================================================ */
/* archive */

static void SV_BuildMaps(void)
{
    mobj_t *mo;
    thinker_t *th;
    int n;

    nummobjs = 0;
    for (mo = mobjhead.next; mo != &mobjhead; mo = mo->next)
        nummobjs++;
    numthinks = 0;
    for (th = thinkercap.next; th != &thinkercap; th = th->next)
        if (P_ThinkerType(th) > 0)
            numthinks++;

    mobjmap = (ptrmap_t *)I_SaveGameAlloc((nummobjs + 1) * sizeof(ptrmap_t));
    thinkmap = (ptrmap_t *)I_SaveGameAlloc((numthinks + 1) * sizeof(ptrmap_t));
    if (!mobjmap || !thinkmap)
    {
        sv_fail = true;
        return;
    }

    n = 0;
    for (mo = mobjhead.next; mo != &mobjhead; mo = mo->next, n++)
    {
        mobjmap[n].p = (unsigned long)mo;
        mobjmap[n].i = n;
    }
    SV_SortMap(mobjmap, nummobjs);

    n = 0;
    for (th = thinkercap.next; th != &thinkercap; th = th->next)
    {
        if (P_ThinkerType(th) <= 0)
            continue;
        thinkmap[n].p = (unsigned long)th;
        thinkmap[n].i = n;
        n++;
    }
    SV_SortMap(thinkmap, numthinks);
}

static void SV_FreeMaps(void)
{
    if (mobjmap)
        I_SaveGameRelease(mobjmap);
    if (thinkmap)
        I_SaveGameRelease(thinkmap);
    mobjmap = thinkmap = NULL;
}

static void SV_Globals(int savetic, int saveticon)
{
    int i;

    SV_Int(TAG('G','L','O','B'));
    SV_Int(numsectors);
    SV_Int(numlines);
    SV_Int(numsides);
    SV_Int(numlights);
    SV_Int(nummacros);
    SV_Int(numtextures);
    SV_Int(bmapwidth * bmapheight);

    SV_Int(gameskill);
    SV_Int(gamemap);
    SV_Int(nextmap);
    SV_Int(savetic);
    SV_Int(saveticon);
    SV_Int(saveg_leveltics);
    SV_Int(saveticon - start_time);
    SV_Int(saveticon - deathmocktics);
    SV_Int(prndindex);
    SV_Int(rndindex);
    SV_Int(validcount);
    SV_Int(totalkills);
    SV_Int(totalitems);
    SV_Int(totalsecret);
    SV_Int(brightness);
    SV_Int(infraredFactor);
    SV_Int(quakeviewx);
    SV_Int(quakeviewy);
    SV_Int(camviewpitch);
    SV_Int(FlashEnvColor);
    SV_Int(scrollfrac);
    SV_Int(pls_animpic);
    SV_Int(ticremainder[0]);
    SV_Int(ticbuttons[0]);      /* becomes oldticbuttons on the next tic (button edges) */
    for (i = 0; i < 6; i++)
    {
        SV_Int(flashCards[i].active);
        SV_Int(flashCards[i].doDraw);
        SV_Int(flashCards[i].delay);
        SV_Int(flashCards[i].times);
        SV_Int(tryopen[i]);
    }
    SV_Int(MapBlueKeyType);
    SV_Int(MapYellowKeyType);
    SV_Int(MapRedKeyType);
}

static void SV_Mobjs(void)
{
    mobj_t *mo;

    SV_Int(TAG('M','O','B','J'));
    SV_Int(nummobjs);
    for (mo = mobjhead.next; mo != &mobjhead; mo = mo->next)
    {
        SV_Int(mo->type);
        SV_Int(mo->x);
        SV_Int(mo->y);
        SV_Int(mo->z);
        SV_Int(mo->subsector ? (mo->subsector - subsectors) : -1);
        SV_Int(mo->flags);
        SV_Int(mo->player ? (mo->player - players) : -1);
        SV_Int(SV_Mobj(mo->target));
        SV_Int(SV_Mobj(mo->tracer));
        SV_Int(mo->angle);
        SV_Int(mo->sprite);
        SV_Int(mo->frame);
        SV_Int(mo->floorz);
        SV_Int(mo->ceilingz);
        SV_Int(mo->radius);
        SV_Int(mo->height);
        SV_Int(mo->momx);
        SV_Int(mo->momy);
        SV_Int(mo->momz);
        SV_Int(mo->tics);
        SV_Int(SV_State(mo->state));
        SV_Int(mo->health);
        SV_Int(mo->movedir);
        SV_Int(mo->movecount);
        SV_Int(mo->reactiontime);
        SV_Int(mo->threshold);
        SV_Int(mo->alpha);
        /* extradata: a counter (A_SpidRefire) for most; the laser markers point at their laser (set from the laser) */
        SV_Int((mo->type == MT_LASERMARKER) ? 0 : (int)(long)mo->extradata);
        SV_Int(SV_Latecall(mo));
        SV_Int(mo->tid);
        SV_Int(mo->palette);
    }
}

/* the order of the things in each sector and blockmap cell */
static void SV_Links(void)
{
    mobj_t *mo;
    int i, n, cells;

    SV_Int(TAG('L','I','N','K'));
    for (i = 0; i < numsectors; i++)
    {
        n = 0;
        for (mo = sectors[i].thinglist; mo; mo = mo->snext)
            n++;
        if (!n)
            continue;
        SV_Int(i);
        SV_Int(n);
        for (mo = sectors[i].thinglist; mo; mo = mo->snext)
            SV_Int(SV_Mobj(mo));
    }
    SV_Int(-1);

    cells = bmapwidth * bmapheight;
    for (i = 0; i < cells; i++)
    {
        n = 0;
        for (mo = blocklinks[i]; mo; mo = mo->bnext)
            n++;
        if (!n)
            continue;
        SV_Int(i);
        SV_Int(n);
        for (mo = blocklinks[i]; mo; mo = mo->bnext)
            SV_Int(SV_Mobj(mo));
    }
    SV_Int(-1);
}

static int sv_typecount[TT_LASER + 1];

static void SV_Thinkers(void)
{
    thinker_t *th;
    int type;

    D_memset(sv_typecount, 0, sizeof(sv_typecount));

    SV_Int(TAG('T','H','N','K'));
    SV_Int(numthinks);
    for (th = thinkercap.next; th != &thinkercap; th = th->next)
    {
        type = P_ThinkerType(th);
        if (type <= 0)
            continue;
        sv_typecount[type]++;
        SV_Int(type);
        SV_Int(th->function != NULL);

        switch (type)
        {
        case TT_CEILING:
            {
                ceiling_t *c = (ceiling_t *)th;
                SV_Int(c->type); SV_Int(SV_Sector(c->sector)); SV_Int(c->bottomheight); SV_Int(c->topheight);
                SV_Int(c->speed); SV_Int(c->crush); SV_Int(c->direction); SV_Int(c->tag); SV_Int(c->olddirection);
                SV_Int(c->instant);
            }
            break;
        case TT_DOOR:
            {
                vldoor_t *d = (vldoor_t *)th;
                SV_Int(d->type); SV_Int(SV_Sector(d->sector)); SV_Int(d->topheight); SV_Int(d->bottomheight);
                SV_Int(d->initceiling); SV_Int(d->speed); SV_Int(d->direction); SV_Int(d->topwait);
                SV_Int(d->topcountdown);
            }
            break;
        case TT_FLOOR:
            {
                floormove_t *f = (floormove_t *)th;
                SV_Int(f->type); SV_Int(f->crush); SV_Int(SV_Sector(f->sector)); SV_Int(f->direction);
                SV_Int(f->newspecial); SV_Int(f->texture); SV_Int(f->floordestheight); SV_Int(f->speed);
                SV_Int(f->instant);
            }
            break;
        case TT_PLAT:
            {
                plat_t *p = (plat_t *)th;
                SV_Int(SV_Sector(p->sector)); SV_Int(p->speed); SV_Int(p->low); SV_Int(p->high); SV_Int(p->wait);
                SV_Int(p->count); SV_Int(p->status); SV_Int(p->oldstatus); SV_Int(p->crush); SV_Int(p->tag);
                SV_Int(p->type);
            }
            break;
        case TT_SPLIT:
            {
                splitmove_t *s = (splitmove_t *)th;
                SV_Int(SV_Sector(s->sector)); SV_Int(s->ceildest); SV_Int(s->flrdest); SV_Int(s->ceildir);
                SV_Int(s->flrdir);
            }
            break;
        case TT_FIREFLICKER:
            {
                fireflicker_t *l = (fireflicker_t *)th;
                SV_Int(SV_Sector(l->sector)); SV_Int(l->count); SV_Int(l->special);
            }
            break;
        case TT_LIGHTFLASH:
            {
                lightflash_t *l = (lightflash_t *)th;
                SV_Int(SV_Sector(l->sector)); SV_Int(l->count); SV_Int(l->special);
            }
            break;
        case TT_STROBE:
            {
                strobe_t *l = (strobe_t *)th;
                SV_Int(SV_Sector(l->sector)); SV_Int(l->count); SV_Int(l->maxlight); SV_Int(l->darktime);
                SV_Int(l->brighttime); SV_Int(l->special);
            }
            break;
        case TT_GLOW:
            {
                glow_t *l = (glow_t *)th;
                SV_Int(SV_Sector(l->sector)); SV_Int(l->type); SV_Int(l->count); SV_Int(l->direction);
                SV_Int(l->minlight); SV_Int(l->maxlight); SV_Int(l->special);
            }
            break;
        case TT_SEQGLOW:
            {
                sequenceglow_t *l = (sequenceglow_t *)th;
                SV_Int(SV_Sector(l->sector)); SV_Int(SV_Sector(l->headsector)); SV_Int(l->count); SV_Int(l->start);
                SV_Int(l->index); SV_Int(l->special);
            }
            break;
        case TT_LIGHTMORPH:
            {
                lightmorph_t *l = (lightmorph_t *)th;
                SV_Int(l->dest); SV_Int(l->src); SV_Int(l->r); SV_Int(l->g); SV_Int(l->b); SV_Int(l->inc);
            }
            break;
        case TT_COMBINE:
            {
                combine_t *l = (combine_t *)th;
                SV_Int(SV_Sector(l->sector)); SV_Int(SV_Sector(l->combiner)); SV_Int(l->special);
            }
            break;
        case TT_AIMCAMERA:
            SV_Int(SV_Mobj(((aimcamera_t *)th)->viewmobj));
            break;
        case TT_MOVECAMERA:
            {
                movecamera_t *c = (movecamera_t *)th;
                SV_Int(c->x); SV_Int(c->y); SV_Int(c->z); SV_Int(c->slopex); SV_Int(c->slopey); SV_Int(c->slopez);
                SV_Int(c->tic); SV_Int(c->current);
            }
            break;
        case TT_DELAY:
            SV_Int(((delay_t *)th)->tics);
            SV_Int(SV_DelayFunc(((delay_t *)th)->finishfunc));
            break;
        case TT_FADE:
            {
                fade_t *f = (fade_t *)th;
                SV_Int(SV_Mobj(f->mobj)); SV_Int(f->amount); SV_Int(f->destAlpha); SV_Int(f->flagReserve);
            }
            break;
        case TT_QUAKE:
            SV_Int(((quake_t *)th)->tics);
            break;
        case TT_FADEBRIGHT:
            SV_Int(((fadebright_t *)th)->factor);
            break;
        case TT_MOBJEXP:
            {
                mobjexp_t *e = (mobjexp_t *)th;
                SV_Int(e->delay); SV_Int(e->lifetime); SV_Int(e->delaydefault); SV_Int(SV_Mobj(e->mobj));
            }
            break;
        case TT_LASER:
            {
                laser_t *l = (laser_t *)th;
                laserdata_t *d;
                int n = 0;

                SV_Int(SV_Mobj(l->marker));
                for (d = l->laserdata; d; d = d->next)
                    n++;
                SV_Int(n);
                for (d = l->laserdata; d; d = d->next)
                {
                    SV_Int(d->x1); SV_Int(d->y1); SV_Int(d->z1); SV_Int(d->x2); SV_Int(d->y2); SV_Int(d->z2);
                    SV_Int(d->slopex); SV_Int(d->slopey); SV_Int(d->slopez); SV_Int(d->distmax); SV_Int(d->dist);
                    SV_Int(SV_Mobj(d->marker));
                }
            }
            break;
        }
    }

    SV_Int(TAG('A','C','T','V'));
    {
        int i;
        for (i = 0; i < MAXPLATS; i++)
            SV_Int(activeplats[i] ? SV_Thinker(activeplats[i]) : -1);
        for (i = 0; i < MAXCEILINGS; i++)
            SV_Int(activeceilings[i] ? SV_Thinker(activeceilings[i]) : -1);
    }
}

static void SV_World(void)
{
    sector_t *sec;
    line_t *li;
    side_t *si;
    int i, j;

    SV_Int(TAG('S','E','C','T'));
    for (i = 0, sec = sectors; i < numsectors; i++, sec++)
    {
        SV_Int(sec->floorheight);
        SV_Int(sec->ceilingheight);
        SV_Int(sec->floorpic);
        SV_Int(sec->ceilingpic);
        for (j = 0; j < 5; j++)
            SV_Int(sec->colors[j]);
        SV_Int(sec->lightlevel);
        SV_Int(sec->special);
        SV_Int(sec->tag);
        SV_Int(sec->xoffset);
        SV_Int(sec->yoffset);
        SV_Int(sec->soundtraversed);
        SV_Int(SV_Mobj(sec->soundtarget));
        SV_Int(sec->flags);
        SV_Int(sec->soundorg.x);
        SV_Int(sec->soundorg.y);
        SV_Int(sec->soundorg.z);
        SV_Int(sec->validcount);
        SV_Int(SV_Thinker(sec->specialdata));
    }

    SV_Int(TAG('L','I','N','E'));
    for (i = 0, li = lines; i < numlines; i++, li++)
    {
        SV_Int(li->flags);
        SV_Int(li->special);
        SV_Int(li->tag);
        SV_Int(li->validcount);
        SV_Int(SV_Thinker(li->specialdata));
    }

    SV_Int(TAG('S','I','D','E'));
    for (i = 0, si = sides; i < numsides; i++, si++)
    {
        SV_Int(si->textureoffset);
        SV_Int(si->rowoffset);
        SV_Int(si->toptexture);
        SV_Int(si->bottomtexture);
        SV_Int(si->midtexture);
    }

    SV_Int(TAG('L','I','T','E'));
    for (i = 0; i < numlights; i++)
    {
        SV_Int(lights[i].rgba);
        SV_Int(lights[i].tag);
    }
    for (i = 0; i < numlights - 256; i++)
    {
        SV_Int(maplights[i].r | (maplights[i].g << 8) | (maplights[i].b << 16) | (maplights[i].a << 24));
        SV_Int(maplights[i].tag);
    }

    SV_Int(TAG('T','E','X','A'));
    for (i = 0; i < numtextures; i++)
        SV_Int(textures[i]);
    SV_Int(lastanim - anims);
    for (i = 0; i < MAXANIMS; i++)
    {
        anim_t *a = &anims[i];
        SV_Int(a->basepic); SV_Int(a->picstart); SV_Int(a->picend); SV_Int(a->current); SV_Int(a->frame);
        SV_Int(a->tics); SV_Int(a->delay); SV_Int(a->delaycnt); SV_Int(a->isreverse);
    }
}

static void SV_Player(void)
{
    player_t *p = &players[0];
    int i;

    SV_Int(TAG('P','L','Y','R'));
    SV_Int(SV_Mobj(p->mo));
    SV_Int(p->playerstate);
    SV_Int(p->forwardmove);
    SV_Int(p->sidemove);
    SV_Int(p->angleturn);
    SV_Int(p->viewz);
    SV_Int(p->viewheight);
    SV_Int(p->deltaviewheight);
    SV_Int(p->bob);
    SV_Int(p->recoilpitch);
    SV_Int(p->health);
    SV_Int(p->armorpoints);
    SV_Int(p->armortype);
    for (i = 0; i < NUMPOWERS; i++)
        SV_Int(p->powers[i]);
    for (i = 0; i < NUMCARDS; i++)
        SV_Int(p->cards[i]);
    SV_Int(p->artifacts);
    SV_Int(p->backpack);
    SV_Int(p->frags);
    SV_Int(p->readyweapon);
    SV_Int(p->pendingweapon);
    for (i = 0; i < NUMWEAPONS; i++)
        SV_Int(p->weaponowned[i]);
    for (i = 0; i < NUMAMMO; i++)
    {
        SV_Int(p->ammo[i]);
        SV_Int(p->maxammo[i]);
    }
    SV_Int(p->attackdown);
    SV_Int(p->usedown);
    SV_Int(p->cheats);
    SV_Int(p->refire);
    SV_Int(p->killcount);
    SV_Int(p->itemcount);
    SV_Int(p->secretcount);
    /* the hint message: its text (it may point into a buffer that is gone after loading) */
    if (p->message)
    {
        int len = D_strlen(p->message);
        if (len > 79)
            len = 79;
        SV_Int(len);
        for (i = 0; i < len; i++)
            SV_Int((byte)p->message[i]);
    }
    else
        SV_Int(-1);
    SV_Int(p->messagetic);
    SV_Int(p->damagecount);
    SV_Int(p->bonuscount);
    SV_Int(p->bfgcount);
    SV_Int(SV_Mobj(p->attacker));
    SV_Int(p->extralight);
    for (i = 0; i < NUMPSPRITES; i++)
    {
        SV_Int(SV_State(p->psprites[i].state));
        SV_Int(p->psprites[i].tics);
        SV_Int(p->psprites[i].alpha);
        SV_Int(p->psprites[i].sx);
        SV_Int(p->psprites[i].sy);
    }
    SV_Int(SV_Sector(p->lastsoundsector));
    SV_Int(p->automapx);
    SV_Int(p->automapy);
    SV_Int(p->automapscale);
    SV_Int(p->automapflags);
    SV_Int(p->turnheld);
    SV_Int(p->onground);
}

/* the line macrotempline was copied from (its geometry), so the copy can be rebuilt */
static int SV_TempLineSource(void)
{
    int i;

    for (i = 0; i < numlines; i++)
        if (lines[i].v1 == macrotempline.v1 && lines[i].v2 == macrotempline.v2 &&
            lines[i].sidenum[0] == macrotempline.sidenum[0] && lines[i].sidenum[1] == macrotempline.sidenum[1])
            return i;
    return -1;
}

static void SV_Specials(void)
{
    int i;

    SV_Int(TAG('M','A','C','R'));
    /* (with no macro running, the macro pointers are leftovers that P_StartMacro sets again: saved as none) */
    SV_Int(SV_Macro(activemacro));
    SV_Int(activemacro ? SV_Mobj(macroactivator) : -1);
    SV_Int(SV_TempLineSource());
    SV_Int(macrotempline.flags);
    SV_Int(macrotempline.special);
    SV_Int(macrotempline.tag);
    SV_Int(macrotempline.validcount);
    SV_Int(activemacro ? SV_Line(macroline) : -1);
    SV_Int(activemacro ? SV_Thinker(macrothinker) : -1);
    SV_Int(macrointeger);
    SV_Int(SV_Macro(restartmacro));
    SV_Int(macrocounter);
    for (i = 0; i < 4; i++)
    {
        SV_Int(macroqueue[i].tag);
        SV_Int(SV_Mobj(macroqueue[i].activator));
    }
    SV_Int(macroidx1);
    SV_Int(macroidx2);
    SV_Int(tempMacroIndex);
    for (i = 0; i < nummacros; i++)
        SV_Int(macros[i]->id);

    SV_Int(TAG('B','U','T','N'));
    for (i = 0; i < MAXBUTTONS; i++)
    {
        button_t *b = &buttonlist[i];
        int sec = -1, j;

        for (j = 0; j < numsectors; j++)
            if (b->soundorg == (mobj_t *)&sectors[j].soundorg)
            {
                sec = j;
                break;
            }
        SV_Int((b->side >= sides && b->side < sides + numsides) ? (b->side - sides) : -1);
        SV_Int(b->where);
        SV_Int(b->btexture);
        SV_Int(b->btimer);
        SV_Int(sec);
    }

    SV_Int(TAG('M','I','S','C'));
    SV_Int(SV_Mobj(cameratarget));
    SV_Int(TAG('E','N','D','!'));
}

/* fill the header in front of the body (sv_buf[0..SAVE_HEADER-1]) */
static void SV_Header(void)
{
    byte *h = sv_buf;
    char *name;
    int i;

    D_memset(h, 0, SAVE_HEADER);
    D_memcpy(h, "D64SAVE", 8);
    WR32(h + 8, SAVE_VERSION);
    WR32(h + 12, SAVE_HEADER);
    WR32(h + 16, gamemap);
    WR32(h + 20, gameskill);
    WR32(h + 24, saveg_leveltics);
    WR32(h + 28, sv_len - SAVE_HEADER);
    WR32(h + 32, (int)SV_Checksum(sv_buf + SAVE_HEADER, sv_len - SAVE_HEADER));
    WR32(h + 36, players[0].health);
    name = MP_MapName(gamemap);
    for (i = 0; name && name[i] && i < 31; i++)
        h[40 + i] = name[i];
}

/* 1 = written. saveg_lasterror: 1 = this level cannot be saved now, 2 = out of memory, 3 = the file failed */
int P_SaveGame(int slot)
{
    int savetic, saveticon, ok;
    thinker_t *th;

    saveg_lasterror = 0;
    if (!P_CanSaveGame())
    {
        saveg_lasterror = 1;
        return 0;
    }
    for (th = thinkercap.next; th != &thinkercap; th = th->next)
    {
        if (P_ThinkerType(th) < 0)
        {
            I_DebugLog("[save] unknown thinker %p: not saved", th->function);
            saveg_lasterror = 1;
            return 0;
        }
    }

    /* paused (the menus): the tic the pause began; else (a test save between tics) the current one */
    if (gamepaused)
    {
        savetic = saveg_pausegametic;
        saveticon = lastticon;
    }
    else
    {
        savetic = gametic;
        saveticon = ticon;
    }

    sv_buf = NULL;
    sv_len = sv_cap = 0;
    sv_fail = false;
    sv_stale = 0;
    SV_BuildMaps();

    SV_Grow(SAVE_HEADER);
    sv_len = SAVE_HEADER;
    SV_Globals(savetic, saveticon);
    SV_Mobjs();
    SV_Links();
    SV_Thinkers();
    SV_World();
    SV_Player();
    SV_Specials();
    SV_FreeMaps();

    if (sv_fail)
    {
        if (sv_buf)
            I_SaveGameRelease(sv_buf);
        sv_buf = NULL;
        saveg_lasterror = 2;
        return 0;
    }

    SV_Header();
    ok = I_SaveGameWrite(slot, sv_buf, sv_len);
    I_DebugLog("[save] slot %d: map %d, %d mobjs, %d thinkers, %d bytes, %d stale pointers%s", slot, gamemap, nummobjs,
               numthinks, sv_len, sv_stale, ok ? "" : ", WRITE FAILED");
    {
        /* thinkers by kind (TT_*), for the test logs */
        char buf[200], *b = buf;
        int k;
        *b = 0;
        for (k = 1; k <= TT_LASER; k++)
            if (sv_typecount[k])
                b += sprintf(b, " %d:%d", k, sv_typecount[k]);
        I_DebugLog("[save] thinker kinds:%s", buf);
    }
    I_SaveGameRelease(sv_buf);
    sv_buf = NULL;
    if (!ok)
        saveg_lasterror = 3;
    return ok;
}

/*============================================================================ */
/* slot list */

static boolean P_CheckFile(byte *f, int size)
{
    int body;

    if (!f || size < SAVE_HEADER || D_strncasecmp((char *)f, "D64SAVE", 8) != 0)
        return false;
    if (RD32(f + 8) != SAVE_VERSION || RD32(f + 12) != SAVE_HEADER)
        return false;
    body = RD32(f + 28);
    if (body < 0 || SAVE_HEADER + body > size)
        return false;
    return SV_Checksum(f + SAVE_HEADER, body) == (unsigned int)RD32(f + 32);
}

void P_ReadSaveInfo(int slot, saveinfo_t *info)
{
    byte *f;
    int size = 0, i;

    D_memset(info, 0, sizeof(*info));
    f = (byte *)I_SaveGameRead(slot, &size);
    if (!f)
        return;
    if (P_CheckFile(f, size))
    {
        info->used = 1;
        info->map = RD32(f + 16);
        info->skill = RD32(f + 20);
        info->tics = RD32(f + 24);
        info->health = RD32(f + 36);
        for (i = 0; i < 31; i++)
            info->name[i] = f[40 + i];
        info->name[31] = 0;
    }
    else
        info->used = -1;    /* a file that is not a (current) save */
    I_SaveGameFree(f);
}

/*============================================================================ */
/* unarchive */

/* read a save to load: 1 = it is good and waits for G_RunGame / P_Start */
int G_LoadGame(int slot)
{
    byte *f;
    int size = 0;

    G_CancelLoad();
    f = (byte *)I_SaveGameRead(slot, &size);
    if (!f)
        return 0;
    if (!P_CheckFile(f, size))
    {
        I_SaveGameFree(f);
        return 0;
    }
    ld_file = f;
    ld_filesize = size;
    ld_map = RD32(f + 16);
    ld_skill = RD32(f + 20);
    return 1;
}

void G_CancelLoad(void)
{
    if (ld_file)
        I_SaveGameFree(ld_file);
    ld_file = NULL;
    saveg_loadrequest = 0;
}

boolean G_LoadPending(void) { return ld_file != NULL; }
int G_LoadMap(void) { return ld_map; }
int G_LoadSkill(void) { return ld_skill; }

static void LD_FreeLevel(void)
{
    mobj_t *mo, *next;
    thinker_t *th, *tnext;
    int i;

    S_StopAll();

    for (mo = mobjhead.next; mo != &mobjhead; mo = next)
    {
        next = mo->next;
        Z_Free(mo);
    }
    mobjhead.next = mobjhead.prev = &mobjhead;

    for (th = thinkercap.next; th != &thinkercap; th = tnext)
    {
        tnext = th->next;
        if (th->function == (think_t)T_LaserThinker)
        {
            laserdata_t *d, *dn;
            for (d = ((laser_t *)th)->laserdata; d; d = dn)
            {
                dn = d->next;
                Z_Free(d);
            }
        }
        Z_Free(th);
    }
    thinkercap.next = thinkercap.prev = &thinkercap;

    for (i = 0; i < MAXPLATS; i++)
        activeplats[i] = NULL;
    for (i = 0; i < MAXCEILINGS; i++)
        activeceilings[i] = NULL;
    for (i = 0; i < numsectors; i++)
    {
        sectors[i].thinglist = NULL;
        sectors[i].specialdata = NULL;
        sectors[i].soundtarget = NULL;
    }
    for (i = 0; i < numlines; i++)
        lines[i].specialdata = NULL;
    for (i = 0; i < bmapwidth * bmapheight; i++)
        blocklinks[i] = NULL;
    cameratarget = NULL;
}

static void LD_Mobjs(void)
{
    mobj_t *mo;
    int i, n, *refs;

    LD_Tag(TAG('M','O','B','J'));
    n = LD_Int();
    if (n < 0 || n > 0x100000)
        I_Error("Load Game: bad mobj count %d", n);
    nummobjs = n;
    ld_mobjs = (mobj_t **)I_SaveGameAlloc((n + 1) * sizeof(mobj_t *));
    refs = (int *)I_SaveGameAlloc((n + 1) * 2 * sizeof(int));
    if (!ld_mobjs || !refs)
        I_Error("Load Game: out of memory");

    for (i = 0; i < n; i++)
    {
        int ss, pl, extra, late;

        mo = Z_Malloc(sizeof(*mo), PU_LEVEL, NULL);
        D_memset(mo, 0, sizeof(*mo));
        ld_mobjs[i] = mo;

        mo->type = LD_Int();
        if (mo->type < 0 || mo->type >= NUMMOBJTYPES)
            I_Error("Load Game: bad mobj type %d", mo->type);
        mo->info = &mobjinfo[mo->type];
        mo->x = LD_Int();
        mo->y = LD_Int();
        mo->z = LD_Int();
        ss = LD_Int();
        mo->subsector = (ss >= 0 && ss < numsubsectors) ? &subsectors[ss] : R_PointInSubsector(mo->x, mo->y);
        mo->flags = LD_Int();
        pl = LD_Int();
        mo->player = (pl >= 0 && pl < MAXPLAYERS) ? &players[pl] : NULL;
        refs[i * 2] = LD_Int();
        refs[i * 2 + 1] = LD_Int();
        mo->angle = LD_Int();
        mo->sprite = LD_Int();
        mo->frame = LD_Int();
        mo->floorz = LD_Int();
        mo->ceilingz = LD_Int();
        mo->radius = LD_Int();
        mo->height = LD_Int();
        mo->momx = LD_Int();
        mo->momy = LD_Int();
        mo->momz = LD_Int();
        mo->tics = LD_Int();
        mo->state = LD_State(LD_Int());
        mo->health = LD_Int();
        mo->movedir = LD_Int();
        mo->movecount = LD_Int();
        mo->reactiontime = LD_Int();
        mo->threshold = LD_Int();
        mo->alpha = LD_Int();
        extra = LD_Int();
        mo->extradata = (void *)(long)extra;
        late = LD_Int();
        mo->latecall = LD_Latecall(mo, late);
        mo->tid = LD_Int();
        mo->palette = LD_Int();
#ifdef R_INTERP
        mo->ix = mo->cx = mo->x;
        mo->iy = mo->cy = mo->y;
        mo->iz = mo->cz = mo->z;
        mo->iangle = mo->cangle = mo->angle;
        mo->itic = 0;
#endif

        mobjhead.prev->next = mo;
        mo->next = &mobjhead;
        mo->prev = mobjhead.prev;
        mobjhead.prev = mo;
    }

    for (i = 0; i < n; i++)
    {
        ld_mobjs[i]->target = LD_Mobj(refs[i * 2]);
        ld_mobjs[i]->tracer = LD_Mobj(refs[i * 2 + 1]);
    }
    I_SaveGameRelease(refs);
}

static void LD_Links(void)
{
    int i, n, k, cells;
    mobj_t *mo, *prev;

    LD_Tag(TAG('L','I','N','K'));
    while ((i = LD_Int()) >= 0 && !ld_bad)
    {
        if (i >= numsectors)
            I_Error("Load Game: bad sector link %d", i);
        n = LD_Int();
        prev = NULL;
        for (k = 0; k < n; k++)
        {
            mo = LD_Mobj(LD_Int());
            if (!mo)
                I_Error("Load Game: bad sector link");
            mo->sprev = prev;
            mo->snext = NULL;
            if (prev)
                prev->snext = mo;
            else
                sectors[i].thinglist = mo;
            prev = mo;
        }
    }

    cells = bmapwidth * bmapheight;
    while ((i = LD_Int()) >= 0 && !ld_bad)
    {
        if (i >= cells)
            I_Error("Load Game: bad block link %d", i);
        n = LD_Int();
        prev = NULL;
        for (k = 0; k < n; k++)
        {
            mo = LD_Mobj(LD_Int());
            if (!mo)
                I_Error("Load Game: bad block link");
            mo->bprev = prev;
            mo->bnext = NULL;
            if (prev)
                prev->bnext = mo;
            else
                blocklinks[i] = mo;
            prev = mo;
        }
    }
}

static void LD_Thinkers(void)
{
    thinker_t *th;
    int i, n, type, active, size;

    LD_Tag(TAG('T','H','N','K'));
    n = LD_Int();
    if (n < 0 || n > 0x100000)
        I_Error("Load Game: bad thinker count %d", n);
    numthinks = n;
    ld_thinks = (thinker_t **)I_SaveGameAlloc((n + 1) * sizeof(thinker_t *));
    if (!ld_thinks)
        I_Error("Load Game: out of memory");

    for (i = 0; i < n; i++)
    {
        type = LD_Int();
        active = LD_Int();
        size = P_ThinkerSize(type);
        if (!size)
            I_Error("Load Game: bad thinker type %d", type);
        th = Z_Malloc(size, PU_LEVSPEC, NULL);
        D_memset(th, 0, size);
        ld_thinks[i] = th;
        P_AddThinker(th);
        th->function = active ? P_ThinkerFunc(type) : NULL;

        switch (type)
        {
        case TT_CEILING:
            {
                ceiling_t *c = (ceiling_t *)th;
                c->type = LD_Int(); c->sector = LD_Sector(LD_Int()); c->bottomheight = LD_Int(); c->topheight = LD_Int();
                c->speed = LD_Int(); c->crush = LD_Int(); c->direction = LD_Int(); c->tag = LD_Int();
                c->olddirection = LD_Int(); c->instant = LD_Int();
            }
            break;
        case TT_DOOR:
            {
                vldoor_t *d = (vldoor_t *)th;
                d->type = LD_Int(); d->sector = LD_Sector(LD_Int()); d->topheight = LD_Int(); d->bottomheight = LD_Int();
                d->initceiling = LD_Int(); d->speed = LD_Int(); d->direction = LD_Int(); d->topwait = LD_Int();
                d->topcountdown = LD_Int();
            }
            break;
        case TT_FLOOR:
            {
                floormove_t *f = (floormove_t *)th;
                f->type = LD_Int(); f->crush = LD_Int(); f->sector = LD_Sector(LD_Int()); f->direction = LD_Int();
                f->newspecial = LD_Int(); f->texture = LD_Int(); f->floordestheight = LD_Int(); f->speed = LD_Int();
                f->instant = LD_Int();
            }
            break;
        case TT_PLAT:
            {
                plat_t *p = (plat_t *)th;
                p->sector = LD_Sector(LD_Int()); p->speed = LD_Int(); p->low = LD_Int(); p->high = LD_Int();
                p->wait = LD_Int(); p->count = LD_Int(); p->status = LD_Int(); p->oldstatus = LD_Int();
                p->crush = LD_Int(); p->tag = LD_Int(); p->type = LD_Int();
            }
            break;
        case TT_SPLIT:
            {
                splitmove_t *s = (splitmove_t *)th;
                s->sector = LD_Sector(LD_Int()); s->ceildest = LD_Int(); s->flrdest = LD_Int(); s->ceildir = LD_Int();
                s->flrdir = LD_Int();
            }
            break;
        case TT_FIREFLICKER:
            {
                fireflicker_t *l = (fireflicker_t *)th;
                l->sector = LD_Sector(LD_Int()); l->count = LD_Int(); l->special = LD_Int();
            }
            break;
        case TT_LIGHTFLASH:
            {
                lightflash_t *l = (lightflash_t *)th;
                l->sector = LD_Sector(LD_Int()); l->count = LD_Int(); l->special = LD_Int();
            }
            break;
        case TT_STROBE:
            {
                strobe_t *l = (strobe_t *)th;
                l->sector = LD_Sector(LD_Int()); l->count = LD_Int(); l->maxlight = LD_Int(); l->darktime = LD_Int();
                l->brighttime = LD_Int(); l->special = LD_Int();
            }
            break;
        case TT_GLOW:
            {
                glow_t *l = (glow_t *)th;
                l->sector = LD_Sector(LD_Int()); l->type = LD_Int(); l->count = LD_Int(); l->direction = LD_Int();
                l->minlight = LD_Int(); l->maxlight = LD_Int(); l->special = LD_Int();
            }
            break;
        case TT_SEQGLOW:
            {
                sequenceglow_t *l = (sequenceglow_t *)th;
                l->sector = LD_Sector(LD_Int()); l->headsector = LD_Sector(LD_Int()); l->count = LD_Int();
                l->start = LD_Int(); l->index = LD_Int(); l->special = LD_Int();
            }
            break;
        case TT_LIGHTMORPH:
            {
                lightmorph_t *l = (lightmorph_t *)th;
                l->dest = LD_Int(); l->src = LD_Int(); l->r = LD_Int(); l->g = LD_Int(); l->b = LD_Int();
                l->inc = LD_Int();
                if (l->dest < 0 || l->dest >= numlights || l->src < 0 || l->src >= numlights)
                    I_Error("Load Game: bad light morph");
            }
            break;
        case TT_COMBINE:
            {
                combine_t *l = (combine_t *)th;
                l->sector = LD_Sector(LD_Int()); l->combiner = LD_Sector(LD_Int()); l->special = LD_Int();
            }
            break;
        case TT_AIMCAMERA:
            ((aimcamera_t *)th)->viewmobj = LD_Mobj(LD_Int());
            break;
        case TT_MOVECAMERA:
            {
                movecamera_t *c = (movecamera_t *)th;
                c->x = LD_Int(); c->y = LD_Int(); c->z = LD_Int(); c->slopex = LD_Int(); c->slopey = LD_Int();
                c->slopez = LD_Int(); c->tic = LD_Int(); c->current = LD_Int();
            }
            break;
        case TT_DELAY:
            ((delay_t *)th)->tics = LD_Int();
            ((delay_t *)th)->finishfunc = LD_DelayFunc(LD_Int());
            break;
        case TT_FADE:
            {
                fade_t *f = (fade_t *)th;
                f->mobj = LD_Mobj(LD_Int()); f->amount = LD_Int(); f->destAlpha = LD_Int(); f->flagReserve = LD_Int();
            }
            break;
        case TT_QUAKE:
            ((quake_t *)th)->tics = LD_Int();
            break;
        case TT_FADEBRIGHT:
            ((fadebright_t *)th)->factor = LD_Int();
            break;
        case TT_MOBJEXP:
            {
                mobjexp_t *e = (mobjexp_t *)th;
                e->delay = LD_Int(); e->lifetime = LD_Int(); e->delaydefault = LD_Int(); e->mobj = LD_Mobj(LD_Int());
            }
            break;
        case TT_LASER:
            {
                laser_t *l = (laser_t *)th;
                laserdata_t *d, *prev = NULL;
                int k, nd;

                l->marker = LD_Mobj(LD_Int());
                nd = LD_Int();
                for (k = 0; k < nd && !ld_bad; k++)
                {
                    d = (laserdata_t *)Z_Malloc(sizeof(*d), PU_LEVSPEC, 0);
                    d->x1 = LD_Int(); d->y1 = LD_Int(); d->z1 = LD_Int(); d->x2 = LD_Int(); d->y2 = LD_Int();
                    d->z2 = LD_Int(); d->slopex = LD_Int(); d->slopey = LD_Int(); d->slopez = LD_Int();
                    d->distmax = LD_Int(); d->dist = LD_Int(); d->marker = LD_Mobj(LD_Int());
                    d->next = NULL;
                    if (d->marker)
                        d->marker->extradata = (void *)d;
                    if (prev)
                        prev->next = d;
                    else
                        l->laserdata = d;
                    prev = d;
                }
            }
            break;
        }
    }

    LD_Tag(TAG('A','C','T','V'));
    for (i = 0; i < MAXPLATS; i++)
        activeplats[i] = (plat_t *)LD_Thinker(LD_Int());
    for (i = 0; i < MAXCEILINGS; i++)
        activeceilings[i] = (ceiling_t *)LD_Thinker(LD_Int());
}

static void LD_World(void)
{
    sector_t *sec;
    line_t *li;
    side_t *si;
    int i, j, n;

    LD_Tag(TAG('S','E','C','T'));
    for (i = 0, sec = sectors; i < numsectors; i++, sec++)
    {
        sec->floorheight = LD_Int();
        sec->ceilingheight = LD_Int();
        sec->floorpic = LD_Int();
        sec->ceilingpic = LD_Int();
        for (j = 0; j < 5; j++)
            sec->colors[j] = LD_Int();
        sec->lightlevel = LD_Int();
        sec->special = LD_Int();
        sec->tag = LD_Int();
        sec->xoffset = LD_Int();
        sec->yoffset = LD_Int();
        sec->soundtraversed = LD_Int();
        sec->soundtarget = LD_Mobj(LD_Int());
        sec->flags = LD_Int();
        sec->soundorg.x = LD_Int();
        sec->soundorg.y = LD_Int();
        sec->soundorg.z = LD_Int();
        sec->validcount = LD_Int();
        sec->specialdata = LD_Thinker(LD_Int());
#ifdef R_INTERP
        sec->ifloor = sec->cfloor = sec->floorheight;
        sec->iceil = sec->cceil = sec->ceilingheight;
#endif
    }

    LD_Tag(TAG('L','I','N','E'));
    for (i = 0, li = lines; i < numlines; i++, li++)
    {
        li->flags = LD_Int();
        li->special = LD_Int();
        li->tag = LD_Int();
        li->validcount = LD_Int();
        li->specialdata = LD_Thinker(LD_Int());
    }

    LD_Tag(TAG('S','I','D','E'));
    for (i = 0, si = sides; i < numsides; i++, si++)
    {
        si->textureoffset = LD_Int();
        si->rowoffset = LD_Int();
        si->toptexture = LD_Int();
        si->bottomtexture = LD_Int();
        si->midtexture = LD_Int();
    }

    LD_Tag(TAG('L','I','T','E'));
    for (i = 0; i < numlights; i++)
    {
        lights[i].rgba = LD_Int();
        lights[i].tag = LD_Int();
    }
    for (i = 0; i < numlights - 256; i++)
    {
        int rgba = LD_Int();
        maplights[i].r = (byte)rgba;
        maplights[i].g = (byte)(rgba >> 8);
        maplights[i].b = (byte)(rgba >> 16);
        maplights[i].a = (byte)(rgba >> 24);
        maplights[i].tag = LD_Int();
    }

    LD_Tag(TAG('T','E','X','A'));
    for (i = 0; i < numtextures; i++)
        textures[i] = LD_Int();
    n = LD_Int();
    if (n < 0 || n > MAXANIMS)
        I_Error("Load Game: bad animation count");
    lastanim = anims + n;
    for (i = 0; i < MAXANIMS; i++)
    {
        anim_t *a = &anims[i];
        a->basepic = LD_Int(); a->picstart = LD_Int(); a->picend = LD_Int(); a->current = LD_Int();
        a->frame = LD_Int(); a->tics = LD_Int(); a->delay = LD_Int(); a->delaycnt = LD_Int();
        a->isreverse = LD_Int();
    }
}

static char ld_message[80];
static thinker_t ld_stalethinker;   /* never run, never in the list: only compared with */

static void LD_Player(void)
{
    player_t *p = &players[0];
    int i, len;

    LD_Tag(TAG('P','L','Y','R'));
    p->mo = LD_Mobj(LD_Int());
    if (!p->mo)
        I_Error("Load Game: no player");
    p->mo->player = p;
    p->playerstate = LD_Int();
    p->forwardmove = LD_Int();
    p->sidemove = LD_Int();
    p->angleturn = LD_Int();
    p->viewz = LD_Int();
    p->viewheight = LD_Int();
    p->deltaviewheight = LD_Int();
    p->bob = LD_Int();
    p->recoilpitch = LD_Int();
    p->health = LD_Int();
    p->armorpoints = LD_Int();
    p->armortype = LD_Int();
    for (i = 0; i < NUMPOWERS; i++)
        p->powers[i] = LD_Int();
    for (i = 0; i < NUMCARDS; i++)
        p->cards[i] = LD_Int();
    p->artifacts = LD_Int();
    p->backpack = LD_Int();
    p->frags = LD_Int();
    p->readyweapon = LD_Int();
    p->pendingweapon = LD_Int();
    for (i = 0; i < NUMWEAPONS; i++)
        p->weaponowned[i] = LD_Int();
    for (i = 0; i < NUMAMMO; i++)
    {
        p->ammo[i] = LD_Int();
        p->maxammo[i] = LD_Int();
    }
    p->attackdown = LD_Int();
    p->usedown = LD_Int();
    p->cheats = LD_Int();
    p->refire = LD_Int();
    p->killcount = LD_Int();
    p->itemcount = LD_Int();
    p->secretcount = LD_Int();
    len = LD_Int();
    if (len >= 0)
    {
        if (len > 79)
            I_Error("Load Game: bad message");
        for (i = 0; i < len; i++)
            ld_message[i] = (char)LD_Int();
        ld_message[len] = 0;
        p->message = ld_message;
    }
    else
        p->message = NULL;
    p->messagetic = LD_Int();
    p->damagecount = LD_Int();
    p->bonuscount = LD_Int();
    p->bfgcount = LD_Int();
    p->attacker = LD_Mobj(LD_Int());
    p->extralight = LD_Int();
    for (i = 0; i < NUMPSPRITES; i++)
    {
        p->psprites[i].state = LD_State(LD_Int());
        p->psprites[i].tics = LD_Int();
        p->psprites[i].alpha = LD_Int();
        p->psprites[i].sx = LD_Int();
        p->psprites[i].sy = LD_Int();
    }
    p->lastsoundsector = LD_Sector(LD_Int());
    p->automapx = LD_Int();
    p->automapy = LD_Int();
    p->automapscale = LD_Int();
    p->automapflags = LD_Int();
    p->turnheld = LD_Int();
    p->onground = LD_Int();
#ifdef R_INTERP
    p->iviewz = p->cviewz = p->viewz;
    for (i = 0; i < NUMPSPRITES; i++)
    {
        p->ipsx[i] = p->cpsx[i] = p->psprites[i].sx;
        p->ipsy[i] = p->cpsy[i] = p->psprites[i].sy;
    }
#endif
}

static void LD_Specials(void)
{
    int i, src;

    LD_Tag(TAG('M','A','C','R'));
    activemacro = LD_Macro(LD_Int());
    macroactivator = LD_Mobj(LD_Int());
    src = LD_Int();
    if (src >= 0 && src < numlines)
        D_memcpy(&macrotempline, &lines[src], sizeof(line_t));
    else
        D_memset(&macrotempline, 0, sizeof(line_t));
    macrotempline.flags = LD_Int();
    macrotempline.special = LD_Int();
    macrotempline.tag = LD_Int();
    macrotempline.validcount = LD_Int();
    macrotempline.specialdata = NULL;
    macroline = LD_Line(LD_Int());
    i = LD_Int();
    /* a macro waiting on a thinker that is gone waits for good, as it did before the save */
    macrothinker = (i == -2) ? &ld_stalethinker : (thinker_t *)LD_Thinker(i);
    macrointeger = LD_Int();
    restartmacro = LD_Macro(LD_Int());
    macrocounter = LD_Int();
    for (i = 0; i < 4; i++)
    {
        macroqueue[i].tag = LD_Int();
        macroqueue[i].activator = LD_Mobj(LD_Int());
    }
    macroidx1 = LD_Int();
    macroidx2 = LD_Int();
    tempMacroIndex = LD_Int();
    for (i = 0; i < nummacros; i++)
        macros[i]->id = LD_Int();
    P_InitMacroSlots();

    LD_Tag(TAG('B','U','T','N'));
    for (i = 0; i < MAXBUTTONS; i++)
    {
        button_t *b = &buttonlist[i];
        int side, sec;

        side = LD_Int();
        b->side = (side >= 0 && side < numsides) ? &sides[side] : NULL;
        b->where = LD_Int();
        b->btexture = LD_Int();
        b->btimer = LD_Int();
        sec = LD_Int();
        b->soundorg = (sec >= 0 && sec < numsectors) ? (mobj_t *)&sectors[sec].soundorg : NULL;
    }

    LD_Tag(TAG('M','I','S','C'));
    cameratarget = LD_Mobj(LD_Int());
    if (!cameratarget)
        cameratarget = players[0].mo;
    LD_Tag(TAG('E','N','D','!'));
}

/* P_Start: replace the freshly set up level with the pending save's state */
int P_LoadGameState(void)
{
    int i, savedbright, savetic, saveticon, elapsed, mock;

    if (!ld_file)
        return 0;
    if (gamemap != ld_map || gameskill != ld_skill || MP_ACTIVE())
    {
        G_CancelLoad();
        return 0;
    }

    ld_buf = ld_file + SAVE_HEADER;
    ld_len = RD32(ld_file + 28);
    ld_pos = 0;
    ld_bad = false;

    /* check everything that has to match before anything is changed */
    LD_Tag(TAG('G','L','O','B'));
    if (LD_Int() != numsectors || LD_Int() != numlines || LD_Int() != numsides || LD_Int() != numlights ||
        LD_Int() != nummacros || LD_Int() != numtextures || LD_Int() != bmapwidth * bmapheight)
    {
        I_DebugLog("[save] the save does not match map %d: not loaded", gamemap);
        G_CancelLoad();
        return 0;
    }

    LD_FreeLevel();

    gameskill = LD_Int();
    gamemap = LD_Int();
    nextmap = LD_Int();
    savetic = LD_Int();
    saveticon = LD_Int();
    saveg_leveltics = LD_Int();
    elapsed = LD_Int();
    mock = LD_Int();
    prndindex = LD_Int();
    rndindex = LD_Int();
    validcount = LD_Int();
    totalkills = LD_Int();
    totalitems = LD_Int();
    totalsecret = LD_Int();
    savedbright = LD_Int();
    infraredFactor = LD_Int();
    quakeviewx = LD_Int();
    quakeviewy = LD_Int();
    camviewpitch = LD_Int();
    FlashEnvColor = LD_Int();
    scrollfrac = LD_Int();
    pls_animpic = LD_Int();
    ticremainder[0] = LD_Int();
    ticbuttons[0] = LD_Int();
    for (i = 0; i < 6; i++)
    {
        flashCards[i].active = LD_Int();
        flashCards[i].doDraw = LD_Int();
        flashCards[i].delay = LD_Int();
        flashCards[i].times = LD_Int();
        tryopen[i] = LD_Int();
    }
    MapBlueKeyType = LD_Int();
    MapYellowKeyType = LD_Int();
    MapRedKeyType = LD_Int();

    LD_Mobjs();
    LD_Links();
    LD_Thinkers();
    LD_World();
    LD_Player();
    LD_Specials();

    if (ld_bad)
        I_Error("Load Game: the save is damaged");

    I_SaveGameRelease(ld_mobjs);
    I_SaveGameRelease(ld_thinks);
    ld_mobjs = NULL;
    ld_thinks = NULL;

    /* the clocks: the next world tic runs as gametic savetic+1, one frame (2 vblanks) after the save */
    gametic = savetic;
    gamevbls = savetic;
    ticon = saveticon + 2;
    ticsinframe = (saveticon >> 1);
    lastticon = ticon;
    start_time = ticon - 2 - elapsed;
    deathmocktics = ticon - 2 - mock;
    saveg_pausegametic = savetic;

    /* the lights were saved with the saver's brightness setting */
    if (savedbright != brightness)
        P_RefreshBrightness();

    I_DebugLog("[save] loaded map %d: %d mobjs, %d thinkers, tic %d", gamemap, nummobjs, numthinks, gametic);
    G_CancelLoad();
    I_SaveGameLoaded();
    return 1;
}

#endif /* SAVEGAMES */
