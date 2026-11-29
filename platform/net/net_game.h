/* net_game.h - game-side glue of the lockstep session (net_game.c) */
#ifndef NET_GAME_H
#define NET_GAME_H

#include "net_lockstep.h"

void     net_game_identity(net_identity_t *id, const char *name);   /* after x_load_data() */
unsigned net_game_build_id(void);
void     net_game_hooks(net_hooks_t *h);
void     net_game_begin(void);              /* session running: install the game hooks (before D_DoomMain) */
int      net_game_active(void);
void     net_game_frame(unsigned local_word);   /* once per presented frame: this console's pad word */
void     net_game_set_botdrive(int on);     /* PC harness: random walker for the local human */

void     net_game_inject_desync(int tic);  /* test: perturb this console's P_Random index at that tic */

#endif
