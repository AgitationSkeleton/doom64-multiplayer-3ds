/*
 * x_reset.c - soft reset: put every game variable back to its value at program start.
 *
 * A networked session runs the game from boot on every console with identical input (net_lockstep.h). To start one
 * from the game's own main menu, every console goes back to that boot state first: the build links all game
 * objects into one relocatable object and moves its initialised data and its zeroed data into sections of their own
 * (Makefile.3ds: gdata/gbss; Makefile.host: .data$g/.data$h between two marker variables). x_reset_snapshot() copies
 * the initialised data at start-up, before any game code runs; x_reset_restore() copies it back and clears the rest.
 *
 * Game-facing state that lives in platform files (i_platform.c, synth.c, the GBI interpreter) is reset by their own
 * reset functions, called from here. The caller then runs D_DoomMain again (plat_main_run).
 */
#include <string.h>
#include <stdlib.h>
#include "plat.h"
#include "x_platform.h"

#if defined(__3DS__)
extern char __start_gdata[], __stop_gdata[], __start_gbss[], __stop_gbss[];
#define DATA_LO __start_gdata
#define DATA_HI __stop_gdata
#define BSS_LO  __start_gbss
#define BSS_HI  __stop_gbss
#else
/* PE: the linker sorts .data$* by suffix: f < g (game data) < h (game zeroed data, made initialised) < i */
__attribute__((section(".data$f"))) char x_gdata_lo[4] = { 1, 2, 3, 4 };
__attribute__((section(".data$i"))) char x_gdata_hi[4] = { 1, 2, 3, 4 };
#define DATA_LO (x_gdata_lo + sizeof(x_gdata_lo))
#define DATA_HI x_gdata_hi
#define BSS_LO  NULL
#define BSS_HI  NULL
#endif

static char *snap;
static size_t snap_n;

void x_reset_snapshot(void)
{
    snap_n = (size_t)(DATA_HI - DATA_LO);
    snap = (char *)malloc(snap_n ? snap_n : 1);
    if (snap) memcpy(snap, DATA_LO, snap_n);
    plat_log("reset: game data %u bytes saved, zeroed data %u bytes", (unsigned)snap_n,
             (unsigned)(BSS_HI ? (size_t)(BSS_HI - BSS_LO) : 0));
}

extern void x_platform_reset(void);   /* i_platform.c */
extern void synth_reset(void);        /* synth.c */
extern void gbi_init(void);

int x_reset_restore(void)
{
    if (!snap) return 0;
    synth_reset();                    /* first: the audio thread must stop calling into the game */
    memcpy(DATA_LO, snap, snap_n);
    if (BSS_HI) memset(BSS_LO, 0, (size_t)(BSS_HI - BSS_LO));
    x_platform_reset();
    gbi_init();
    plat_log("reset: game state back to start-up");
    return 1;
}
