/* p_dmfix.h -- [MP] deathmatch map fixes: all keys, and one-way triggers made reversible (p_dmfix.c) */
#ifndef P_DMFIX_H
#define P_DMFIX_H

/* deathmatch with the DM Trigger Fixes flag (DM Flags menu, default on) */
#define DMFIX_ON()  (MP_DM() && mpsettings.dmtriggerfix)

void DM_GiveKeys(player_t *p);          /* p_mobj.c P_SpawnPlayerAt: deathmatch players carry all six keys */
void DM_SkippedThing(mapthing_t *mt);   /* p_mobj.c P_SpawnMapThing: a map thing the MP filter did not spawn */
boolean DM_GateStepSkipped(int macroindex, int sp); /* p_spec.c P_UseSpecialLine: macro step of a gate macro */
void DM_LevelSetup(void);               /* p_mobj.c P_SpawnPlayer: after P_SpawnSpecials, before the players */

#endif
