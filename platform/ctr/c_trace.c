/*
 * c_trace.c - call trace of the game thread for the watchdog (debug builds: TRACE=1 adds -finstrument-functions to
 * the game code). Every game function entry/exit on the game thread pushes/pops its address; the watchdog logs the
 * stack of the stuck tic and the last functions entered ("TRACE:" lines, resolved by tools/logrelay.py).
 */
#include <3ds.h>
#include <stdio.h>
#include <string.h>
#include "../common/plat.h"

#define DEPTH 96
#define RECENT 32

static void *tls_main;
static void *stack[DEPTH];
static volatile int depth;
static void *recent[RECENT];
static volatile unsigned nrecent;

__attribute__((no_instrument_function)) void ctr_trace_init(void) { tls_main = getThreadLocalStorage(); }

__attribute__((no_instrument_function)) void __cyg_profile_func_enter(void *fn, void *site)
{
    (void)site;
    if (getThreadLocalStorage() != tls_main) return;
    if (depth < DEPTH) stack[depth] = fn;
    depth++;
    recent[nrecent++ % RECENT] = fn;
}

__attribute__((no_instrument_function)) void __cyg_profile_func_exit(void *fn, void *site)
{
    (void)fn; (void)site;
    if (getThreadLocalStorage() != tls_main) return;
    if (depth > 0) depth--;
}

__attribute__((no_instrument_function)) void ctr_trace_dump(void)
{
    char line[256];
    int i, d = depth, n;
    unsigned r = nrecent;
    if (!tls_main) return;
    plat_log("TRACE: depth %d (innermost last)", d);
    n = 0;
    snprintf(line, sizeof(line), "TRACE: stack");
    for (i = 0; i < d && i < DEPTH; i++) {
        snprintf(line + strlen(line), sizeof(line) - strlen(line), " %08lx", (unsigned long)stack[i]);
        if (++n % 8 == 0) { plat_log("%s", line); snprintf(line, sizeof(line), "TRACE: stack"); }
    }
    if (n % 8) plat_log("%s", line);
    snprintf(line, sizeof(line), "TRACE: recent");
    for (i = 0, n = 0; i < RECENT && i < (int)r; i++) {
        snprintf(line + strlen(line), sizeof(line) - strlen(line), " %08lx",
                 (unsigned long)recent[(r - RECENT + i) % RECENT]);
        if (++n % 8 == 0) { plat_log("%s", line); snprintf(line, sizeof(line), "TRACE: recent"); }
    }
    if (n % 8) plat_log("%s", line);
}
