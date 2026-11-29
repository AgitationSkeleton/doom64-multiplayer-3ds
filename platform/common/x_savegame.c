/*
 * x_savegame.c - save game files for the game's SAVEGAMES build (game/doom64/p_saveg.c, m_saveg.c).
 *
 * One file per slot in the target's save folder ("save:gameN.sav": sdmc:/3ds/doom64mp/saves/ on 3DS, the --saves
 * folder on the PC test build), written with plat_save_file (atomic replace). Also the test harness pieces the PC
 * build drives from the command line: saving / loading at a chosen frame and a hash of the level state.
 */

#include <stdlib.h>
#include <string.h>
#include "doomdef.h"
#include "p_local.h"
#include "plat.h"
#include "x_platform.h"

extern int prndindex, rndindex;

static void slot_name(char *buf, int slot)
{
    sprintf(buf, "save:game%d.sav", slot);
}

void *I_SaveGameRead(int slot, int *size)
{
    char name[32];
    if (slot < 0 || slot >= SAVESLOTS) return NULL;
    slot_name(name, slot);
    return plat_load_file(name, size);
}

void I_SaveGameFree(void *data) { free(data); }

int I_SaveGameWrite(int slot, void *data, int size)
{
    char name[32];
    if (slot < 0 || slot >= SAVESLOTS) return 0;
    slot_name(name, slot);
    return plat_save_file(name, data, size);
}

void *I_SaveGameAlloc(int size) { return malloc(size > 0 ? size : 1); }
void  I_SaveGameRelease(void *data) { free(data); }

void (*x_save_loaded_hook)(void);

void I_SaveGameLoaded(void)
{
    plat_log("savegame: loaded map %d, tic %d", gamemap, gametic);
    if (x_save_loaded_hook) x_save_loaded_hook();
}

/* ------------------------------------------------------------------ test harness */

static unsigned fnv(unsigned h, unsigned v)
{
    int i;
    for (i = 0; i < 4; i++) { h ^= (v >> (i * 8)) & 0xff; h *= 0x01000193u; }
    return h;
}

/* the level state: every mobj, the player, sectors, lines, sides, thinkers, RNG and clocks */
unsigned x_save_state_hash(int *out_mobjs, int *out_thinkers)
{
    unsigned h = 0x811c9dc5u;
    mobj_t *mo;
    thinker_t *th;
    player_t *p = &players[0];
    int i, n = 0, t = 0;

    h = fnv(h, prndindex); h = fnv(h, gametic); h = fnv(h, gamemap); h = fnv(h, totalkills); h = fnv(h, totalitems);
    for (mo = mobjhead.next; mo && mo != &mobjhead; mo = mo->next, n++) {
        h = fnv(h, mo->type); h = fnv(h, mo->x); h = fnv(h, mo->y); h = fnv(h, mo->z); h = fnv(h, mo->angle);
        h = fnv(h, mo->momx); h = fnv(h, mo->momy); h = fnv(h, mo->momz); h = fnv(h, mo->health); h = fnv(h, mo->flags);
        h = fnv(h, mo->tics); h = fnv(h, mo->state ? (unsigned)(mo->state - states) : 0xffffffffu);
        h = fnv(h, mo->movedir); h = fnv(h, mo->movecount); h = fnv(h, mo->threshold); h = fnv(h, mo->alpha);
        h = fnv(h, mo->target ? (unsigned)mo->target->type : 0xffffu); h = fnv(h, mo->floorz); h = fnv(h, mo->ceilingz);
    }
    for (th = thinkercap.next; th && th != &thinkercap; th = th->next)
        if (th->function != (think_t)-1) t++;
    h = fnv(h, n); h = fnv(h, t);
    for (i = 0; i < numsectors; i++) {
        h = fnv(h, sectors[i].floorheight); h = fnv(h, sectors[i].ceilingheight); h = fnv(h, sectors[i].lightlevel);
        h = fnv(h, sectors[i].special); h = fnv(h, sectors[i].floorpic); h = fnv(h, sectors[i].ceilingpic);
        h = fnv(h, sectors[i].specialdata != NULL);
    }
    for (i = 0; i < numlines; i++) { h = fnv(h, lines[i].special); h = fnv(h, lines[i].flags); }
    for (i = 0; i < numsides; i++) { h = fnv(h, sides[i].textureoffset); h = fnv(h, sides[i].midtexture); }
    if (p->mo) {
        h = fnv(h, p->health); h = fnv(h, p->armorpoints); h = fnv(h, p->readyweapon); h = fnv(h, p->pendingweapon);
        h = fnv(h, p->viewz); h = fnv(h, p->bob); h = fnv(h, p->killcount); h = fnv(h, p->itemcount);
        for (i = 0; i < NUMAMMO; i++) h = fnv(h, p->ammo[i]);
        for (i = 0; i < NUMPSPRITES; i++) {
            h = fnv(h, p->psprites[i].state ? (unsigned)(p->psprites[i].state - states) : 0xffffffffu);
            h = fnv(h, p->psprites[i].tics); h = fnv(h, p->psprites[i].sx); h = fnv(h, p->psprites[i].sy);
        }
    }
    if (out_mobjs) *out_mobjs = n;
    if (out_thinkers) *out_thinkers = t;
    return h;
}

/* is the world running (a level, not paused, single player)? */
int x_save_in_level(void)
{
    return DrawerStatus == 1 && mp_inlevel && !gamepaused && players[0].mo && players[0].mo != &emptymobj;
}

/* test: save now (between tics). 1 = written */
int x_save_test_save(int slot)
{
    int ok;
    if (!x_save_in_level()) { plat_log("savegame test: not in a level, slot %d not saved", slot); return 0; }
    ok = P_SaveGame(slot);
    plat_log("savegame test: save slot %d at tic %d: %s (error %d)", slot, gametic, ok ? "ok" : "FAILED", saveg_lasterror);
    return ok;
}

/* test: load (leaves the level on the next tic; P_Start loads). 1 = the save is good */
int x_save_test_load(int slot)
{
    int ok = G_LoadGame(slot);
    if (ok) saveg_loadrequest = 1;
    plat_log("savegame test: load slot %d: %s", slot, ok ? "requested" : "FAILED (no good save)");
    return ok;
}

/* test: log every mobj (debugging a hash difference) */
void x_save_dump(const char *why)
{
    mobj_t *mo;
    int n = 0;
    plat_log("dump %s: tic %d prnd %d rnd %d", why, gametic, prndindex, rndindex);
    for (mo = mobjhead.next; mo && mo != &mobjhead; mo = mo->next, n++)
        plat_log("  mo %d type %d x %d y %d z %d st %d tics %d hp %d fl %08x tgt %d", n, mo->type, mo->x >> 16, mo->y >> 16,
                 mo->z >> 16, mo->state ? (int)(mo->state - states) : -1, mo->tics, mo->health, mo->flags,
                 mo->target ? mo->target->type : -1);
}

/* test: list the lines with a special and the player position */
void x_save_dump_lines(void)
{
    int i;
    plat_log("player at %d %d angle %u", players[0].mo->x >> 16, players[0].mo->y >> 16, players[0].mo->angle >> 24);
    for (i = 0; i < numlines; i++) {
        line_t *l = &lines[i];
        if (!l->special) continue;
        plat_log("  line %d special %d (raw %x) tag %d (%d,%d)-(%d,%d)", i, l->special & 0x1ff, l->special, l->tag,
                 l->v1->x >> 16, l->v1->y >> 16, l->v2->x >> 16, l->v2->y >> 16);
    }
}

/* test: use line 'i' as the player would (starts its special or macro) */
void x_save_use_line(int i)
{
    if (!x_save_in_level() || i < 0 || i >= numlines) return;
    plat_log("savegame test: use line %d (special %d tag %d): %d", i, lines[i].special & 0x1ff, lines[i].tag,
             P_UseSpecialLine(&lines[i], players[0].mo));
}
