/*
 * x_hashlog.c - test: a hash of the whole gameplay state at the start of every tic, written to a file
 * (environment D64_HASHLOG=path). Two builds that must play identically (e.g. int enums vs ARM-style short enums,
 * -fshort-enums) are compared line by line. Pointers are hashed as indices so builds with different layouts agree.
 */
#include <stdio.h>
#include <stdlib.h>
#define putchar d64_putchar
#include "doomdef.h"
#undef putchar
#include "p_local.h"
#include "r_local.h"

static FILE *hf;
static int opened;

static unsigned fnv32(unsigned h, unsigned v)
{
    int i;
    for (i = 0; i < 4; i++) { h = (h ^ (v & 0xff)) * 16777619u; v >>= 8; }
    return h;
}

extern state_t states[];
extern int rndindex, prndindex;

static unsigned mobj_index(mobj_t *m)
{
    mobj_t *mo;
    unsigned n = 1;
    if (!m) return 0;
    for (mo = mobjhead.next; mo && mo != &mobjhead; mo = mo->next, n++)
        if (mo == m) return n;
    return 0xffffffffu;
}

void x_hashlog_tic(void)
{
    unsigned h = 0x811c9dc5u, nmo = 0;
    int p, i;
    if (!opened) {
        const char *path = getenv("D64_HASHLOG");
        opened = 1;
        if (path) hf = fopen(path, "w");
    }
    if (!hf) return;
    h = fnv32(h, (unsigned)prndindex);
    h = fnv32(h, (unsigned)rndindex);
    h = fnv32(h, (unsigned)gamemap);
    h = fnv32(h, (unsigned)gameaction);
    for (p = 0; p < MAXPLAYERS; p++) {
        player_t *pl = &players[p];
        h = fnv32(h, (unsigned)playeringame[p]);
        if (!mp_inlevel || !playeringame[p] || !pl->mo || pl->mo == &emptymobj) continue;
        h = fnv32(h, (unsigned)pl->health); h = fnv32(h, (unsigned)pl->armorpoints);
        h = fnv32(h, (unsigned)pl->readyweapon); h = fnv32(h, (unsigned)pl->pendingweapon);
        h = fnv32(h, (unsigned)pl->playerstate); h = fnv32(h, (unsigned)pl->frags);
        for (i = 0; i < NUMAMMO; i++) h = fnv32(h, (unsigned)pl->ammo[i]);
        for (i = 0; i < NUMPSPRITES; i++)
            h = fnv32(h, pl->psprites[i].state ? (unsigned)(pl->psprites[i].state - states) : 0xffffffffu);
    }
    if (mp_inlevel && mobjhead.next) {
        mobj_t *mo;
        for (mo = mobjhead.next; mo && mo != &mobjhead && nmo < 8192; mo = mo->next, nmo++) {
            h = fnv32(h, (unsigned)mo->type);
            h = fnv32(h, (unsigned)mo->x); h = fnv32(h, (unsigned)mo->y); h = fnv32(h, (unsigned)mo->z);
            h = fnv32(h, (unsigned)mo->momx); h = fnv32(h, (unsigned)mo->momy); h = fnv32(h, (unsigned)mo->momz);
            h = fnv32(h, (unsigned)mo->angle);
            h = fnv32(h, (unsigned)mo->health);
            h = fnv32(h, (unsigned)mo->flags);
            h = fnv32(h, (unsigned)mo->tics);
            h = fnv32(h, mo->state ? (unsigned)(mo->state - states) : 0xffffffffu);
            h = fnv32(h, (unsigned)mo->movedir); h = fnv32(h, (unsigned)mo->movecount);
            h = fnv32(h, (unsigned)mo->reactiontime);
            h = fnv32(h, mobj_index(mo->target));
        }
        for (i = 0; i < numsectors; i++) {
            h = fnv32(h, (unsigned)sectors[i].floorheight);
            h = fnv32(h, (unsigned)sectors[i].ceilingheight);
            h = fnv32(h, (unsigned)sectors[i].special);
            h = fnv32(h, (unsigned)sectors[i].lightlevel);
        }
    }
    fprintf(hf, "%d %d %u %08x\n", gametic, gamemap, nmo, h);
    {
        /* D64_DETAIL="map from to": every field, one line each, for those tics of that map */
        static int dmap = -2, dfrom, dto;
        if (dmap == -2) {
            const char *d = getenv("D64_DETAIL");
            dmap = -1;
            if (d) sscanf(d, "%d %d %d", &dmap, &dfrom, &dto);
        }
        if (gamemap == dmap && gametic >= dfrom && gametic <= dto && mp_inlevel) {
            mobj_t *mo;
            int n = 0;
            fprintf(hf, " rng %d %d\n", prndindex, rndindex);
            for (p = 0; p < MAXPLAYERS; p++)
                if (playeringame[p])
                    fprintf(hf, " pl%d h%d a%d w%d pw%d st%d bt %08x\n", p, players[p].health, players[p].armorpoints,
                            (int)players[p].readyweapon, (int)players[p].pendingweapon, (int)players[p].playerstate,
                            (unsigned)ticbuttons[p]);
            for (p = 0; p < MAXPLAYERS; p++)
                if (playeringame[p]) {
                    fprintf(hf, " pl%d ammo", p);
                    for (i = 0; i < NUMAMMO; i++) fprintf(hf, " %d", players[p].ammo[i]);
                    for (i = 0; i < NUMPSPRITES; i++)
                        fprintf(hf, " ps%d", players[p].psprites[i].state ? (int)(players[p].psprites[i].state - states) : -1);
                    fprintf(hf, "\n");
                }
            for (i = 0; i < numsectors; i++)
                fprintf(hf, " sec%d %d %d sp%d l%d\n", i, sectors[i].floorheight, sectors[i].ceilingheight,
                        (int)sectors[i].special, sectors[i].lightlevel);
            for (mo = mobjhead.next; mo && mo != &mobjhead && n < 8192; mo = mo->next, n++)
                fprintf(hf, " mo%d t%d %d %d %d m%d %d %d a%u h%d f%08x tic%d s%d dir%d mc%d rt%d tg%u\n", n, (int)mo->type,
                        mo->x, mo->y, mo->z, mo->momx, mo->momy, mo->momz, mo->angle, mo->health, mo->flags, mo->tics,
                        mo->state ? (int)(mo->state - states) : -1, (int)mo->movedir, mo->movecount, mo->reactiontime,
                        mobj_index(mo->target));
        }
    }
    fflush(hf);
}
