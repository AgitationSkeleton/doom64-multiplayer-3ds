/* P_Macros.c */
#include "doomdef.h"
#include "r_local.h"
#include "p_local.h"
#include "st_main.h"
#include "mp_main.h"

/* MACRO Variables */
macro_t     *activemacro;       // 800A6094
mobj_t      *macroactivator;    // 800A6098
line_t      macrotempline;      // 800A60A0
line_t      *macroline;         // 800A60EC
thinker_t   *macrothinker;      // 800A60F0
int         macrointeger;       // 800A60F4
macro_t     *restartmacro;      // 800A60F8
int         macrocounter;       // 800A60FC
macroactivator_t macroqueue[4]; // 800A6100
int         macroidx1;          // 800A6120
int         macroidx2;          // 800A6124

// [GEC]
// Prevents crashes when changing the special line to 0,
// causing the index of the initial macro to be lost.
int         tempMacroIndex;

/* [MP] Parallel Scripts (mpsettings.parallelmacros, multiplayer only): the original game runs one macro at a time,
   so while one runs (or loops forever) every other macro trigger in the map does nothing, and with several players
   setting off sequences at once the scripting falls apart. Extra slots let up to MAXMACROSLOTS macros run side by
   side. Slot 0 is the original global state above, untouched; an extra slot's state is swapped into the globals
   while it runs, so all the macro specials work unchanged. With the setting off (and in single player) only slot 0
   is used: the original behaviour. */
#define MAXMACROSLOTS   8

typedef struct
{
    macro_t     *active;
    mobj_t      *activator;
    line_t      templine;
    line_t      *line;
    thinker_t   *thinker;
    int         integer;
    macro_t     *restart;
    int         counter;
    int         index;
} macroslot_t;

static macroslot_t  mslots[MAXMACROSLOTS];  /* [0] unused: slot 0 lives in the globals */
static macroslot_t  mslot0;                 /* slot 0 parked here while an extra slot is swapped in */
static int          mslot_cur;              /* slot whose state is in the globals (0 unless swapped) */
static boolean      mslot_exec;             /* inside P_RunMacros: a macro step is running */
int                 macro_dbg[2];           /* AutoDrive watches: macros started in an extra slot, most slots busy */

static void P_SaveMacroState(macroslot_t *s)
{
    s->active = activemacro;
    s->activator = macroactivator;
    D_memcpy(&s->templine, &macrotempline, sizeof(line_t));
    s->line = macroline;
    s->thinker = macrothinker;
    s->integer = macrointeger;
    s->restart = restartmacro;
    s->counter = macrocounter;
    s->index = tempMacroIndex;
}

static void P_LoadMacroState(macroslot_t *s)
{
    activemacro = s->active;
    macroactivator = s->activator;
    D_memcpy(&macrotempline, &s->templine, sizeof(line_t));
    macroline = s->line;
    macrothinker = s->thinker;
    macrointeger = s->integer;
    restartmacro = s->restart;
    macrocounter = s->counter;
    tempMacroIndex = s->index;
}

static void P_SwapInSlot(int k)
{
    P_SaveMacroState(&mslot0);
    P_LoadMacroState(&mslots[k]);
    mslot_cur = k;
}

static void P_SwapOutSlot(void)
{
    P_SaveMacroState(&mslots[mslot_cur]);
    P_LoadMacroState(&mslot0);
    mslot_cur = 0;
}

void P_InitMacroSlots(void)
{
    D_memset(mslots, 0, sizeof(mslots));
    mslot_cur = 0;
    mslot_exec = false;
}

static boolean P_ParallelMacros(void)
{
    return MP_ACTIVE() && mpsettings.parallelmacros;
}

/* is macro 'index' (0-based) running in any slot? */
boolean P_MacroRunning(int index)
{
    int k;

    if (mslot_cur == 0 ? (activemacro && tempMacroIndex == index) : (mslot0.active && mslot0.index == index))
        return true;
    for (k = 1; k < MAXMACROSLOTS; k++)
        if (k == mslot_cur ? (activemacro && tempMacroIndex == index) : (mslots[k].active && mslots[k].index == index))
            return true;
    return false;
}

/* running macros (0-based indices) into out[MAXMACROSLOTS]; returns how many */
int P_RunningMacros(int *out)
{
    int k, n = 0;

    for (k = 0; k < MAXMACROSLOTS; k++)
    {
        macroslot_t *s = (k == 0) ? &mslot0 : &mslots[k];
        if (k == mslot_cur ? activemacro != NULL : s->active != NULL)
            out[n++] = (k == mslot_cur) ? tempMacroIndex : s->index;
    }
    return n;
}

boolean P_AnyMacroActive(void)
{
    int tmp[MAXMACROSLOTS];
    return P_RunningMacros(tmp) != 0;
}

/* stop macro 'index' wherever it runs (as if it reached its end) */
void P_StopMacro(int index)
{
    int k;

    if (mslot_cur != 0)
        return; /* only from outside the macro runner */
    if (activemacro && tempMacroIndex == index)
    {
        P_SuspendMacro();
        return;
    }
    for (k = 1; k < MAXMACROSLOTS; k++)
    {
        if (mslots[k].active && mslots[k].index == index)
        {
            P_SwapInSlot(k);
            P_SuspendMacro();
            P_SwapOutSlot();
            return;
        }
    }
}

/* a thinker went away: no macro waits for it any more */
void P_MacroThinkerRemoved(thinker_t *thinker)
{
    int k;

    if (thinker == macrothinker)
        macrothinker = NULL;
    if (mslot_cur != 0 && mslot0.thinker == thinker)
        mslot0.thinker = NULL;
    for (k = 1; k < MAXMACROSLOTS; k++)
        if (k != mslot_cur && mslots[k].thinker == thinker)
            mslots[k].thinker = NULL;
}

/* [MP] does this macro end the level (an exit or secret exit special anywhere in it)? */
boolean P_MacroExits(int macroindex)
{
    macro_t *macro;
    int sp;

    if (macroindex < 256 || macroindex - 256 >= nummacros)
        return false;
    for (macro = macros[macroindex-256]; macro->id != 0; macro++)
    {
        sp = SPECIALMASK(macro->special);
        if (sp == 52 || sp == 124)
            return true;
    }
    return false;
}

int P_StartMacro(int macroindex, line_t *line, mobj_t *thing) // 80021088
{
    macro_t *macro;
    int k;

    if (activemacro)
    {
        /* [MP] Parallel Scripts: outside the macro runner a busy slot 0 is not the end, unless this very macro
           is already running. A macro started from inside a running macro is refused, as in the original. */
        if (mslot_exec || !P_ParallelMacros() || P_MacroRunning(macroindex-256))
            return 0;

        macro = macros[macroindex-256];
        if (macro->id <= 0)
        {
            if (macro->id == 0)
                line->special = 0;
            return 0;
        }
        for (k = 1; k < MAXMACROSLOTS; k++)
            if (!mslots[k].active)
                break;
        if (k == MAXMACROSLOTS)
            return 0;

        P_SwapInSlot(k);
        activemacro = macro;
        macroactivator = thing;
        macrothinker = NULL;
        macroline = line;
        macrocounter = 0;
        tempMacroIndex = SPECIALMASK(macroline->special)-256;
        D_memcpy(&macrotempline, line, sizeof(line_t));
        P_SwapOutSlot();

        P_ChangeSwitchTexture(line, line->special & MLU_REPEAT);
        macro_dbg[0]++;
        return 1;
    }
    if (mslot_cur == 0 && P_MacroRunning(macroindex-256))
        return 0; /* [MP] already running in an extra slot */

    macro = macros[macroindex-256];
    if (macro->id <= 0)
    {
        if (macro->id == 0)
            line->special = 0;

        return 0;
    }

    activemacro = macro;
    macroactivator = thing;
    macrothinker = NULL;
    macroline = line;
    tempMacroIndex = SPECIALMASK(macroline->special)-256; // [GEC] temporarily save macro index

    D_memcpy(&macrotempline, line, sizeof(line_t));
    P_ChangeSwitchTexture(line, line->special & MLU_REPEAT);

    return 1;
}

int P_SuspendMacro(void) // 80021148
{
    macroactivator_t *activatorInfo;

    if(!activemacro)
        return 0;

    macrothinker = NULL;
    macrocounter = 0;
    activemacro = NULL;

    if (!(macroline->special & MLU_REPEAT))
    {
        //macros[SPECIALMASK(macroline->special)-256]->id = 0;
        macros[tempMacroIndex]->id = 0;
        macroline->special = 0;
    }

    if (macroidx2 != macroidx1)
    {
        activatorInfo = &macroqueue[macroidx2];
        macroidx2 = (macroidx2 + 1) & 3;

        P_ActivateLineByTag(activatorInfo->tag, activatorInfo->activator);
    }

    return 1;
}

void P_ToggleMacros(int tag, boolean toggleon) // 80021214
{
    macro_t *macro = macros[tag-256];

    if(toggleon)
    {
        if(macro->id >= 0)
            return;
    }
    else
    {
        if(macro->id <= 0)
            return;
    }

    macro->id = -macro->id;
}

static void P_RunMacroSlot(void);

void P_RunMacros(void) // 8002126C
{
    int k, busy = (activemacro != NULL);

    for (k = 1; k < MAXMACROSLOTS; k++)
        busy += (mslots[k].active != NULL);
    if (busy > macro_dbg[1])
        macro_dbg[1] = busy;

    mslot_exec = true;
    P_RunMacroSlot();

    /* [MP] Parallel Scripts: the extra slots, each swapped into the globals while it runs */
    for (k = 1; k < MAXMACROSLOTS; k++)
    {
        if (!mslots[k].active)
            continue;
        P_SwapInSlot(k);
        P_RunMacroSlot();
        P_SwapOutSlot();
    }
    mslot_exec = false;
}

static void P_RunMacroSlot(void)
{
    thinker_t *thinker;
    int id;

    if(!activemacro)
        return;

    if(macrothinker)
    {
        //ST_DebugPrint("macrothinker %x wait", macrothinker);
        return; /* must wait for this thinker to finish */
    }

    //ST_DebugPrint("activemacro->id %d",activemacro->id);


    /* keep track of the current thinker */
    thinker = thinkercap.prev;

    while(activemacro->id != 0)
    {
        id = activemacro->id;

        macrotempline.special = activemacro->special;
        macrotempline.tag = activemacro->tag;

        activemacro++;

        /* invoke a line special from this macro */
        P_UseSpecialLine(&macrotempline, macroactivator);

        /* keep executing macros until reaching a new batch ID */
        if (id != activemacro->id)
        {
            if (activemacro->id == 0)
            {
                //ST_DebugPrint("P_SuspendMacro act->id %d",activemacro->id);
                P_SuspendMacro();
                return;
            }

            /* if the last macro produced a new thinker then keep track of it */
            if (thinker != thinkercap.prev)
            {
                /* don't execute any more macros until this thinker is done */
                macrothinker = thinkercap.prev;
                return;
            }
        }

        thinker = thinkercap.prev;
    }
}

void P_RestartMacro(line_t *line, int id) // 80021384
{
    macro_t *macro;

    if(!activemacro)
        return;

    if (macrocounter == 0)
    {
        //macro = macros[SPECIALMASK(macroline->special)-256];
        macro = macros[tempMacroIndex];

        /* find the first macro in the batch to restart on */
        while((macro->id != 0) && (macro->id != id))
        {
            macro++;
        }

        if ((macro->id != 0) && (line->tag != 0))
        {
            /* its now set */
            activemacro = macro;
            restartmacro = macro;
            macrocounter = line->tag;

        }
    }
    else
    {
        if(macrocounter > 0)
        {
            if(--macrocounter == 0)
                return;
        }

        // restart the macro
        activemacro = restartmacro;
    }
}
