/* net_lockstep.h - 2-4 console input lockstep.
 *
 * The networked game is a "virtual N64 with one controller port per console": from the moment the host starts the
 * session, every console runs the game from boot with identical input, one 32-bit pad word per slot per tic.
 * The host's slot 0 drives the menus exactly as pad 1 does on N64; slots 1-3 are the guests' pads.
 * Bots run on every console from shared state. Nothing but pad words crosses the link.
 */
#ifndef NET_LOCKSTEP_H
#define NET_LOCKSTEP_H

#include "net_transport.h"

#define NET_SLOTS        4
#define NET_PROTO        2   /* 2: bundles carry each slot's round trip (link health on every console) */
#define NET_MAX_EPISODES 12

enum {
    NET_OFF,        /* no session: local play */
    NET_LOBBY,      /* host: waiting for guests; guest: looking for / joined a host */
    NET_RUNNING,    /* game running in lockstep */
    NET_ENDED       /* session over (host left, desync, refused): see net_end_reason() */
};

enum {
    NET_END_NONE,
    NET_END_HOST_LEFT,
    NET_END_DESYNC,
    NET_END_REFUSED_BUILD,
    NET_END_REFUSED_DATA,
    NET_END_REFUSED_FULL,
    NET_END_REFUSED_STARTED
};

/* What a console brings: its build, its base data and the multiplayer episodes it has (by content hash, in its
   own MPINFO order). Filled by net_game.c before the session is opened. */
typedef struct {
    unsigned build_id;
    unsigned base_hash;
    int      nep;
    unsigned ep_hash[NET_MAX_EPISODES];
    char     name[16];
} net_identity_t;

typedef struct {
    void     (*log)(const char *fmt, ...);
    unsigned (*time_ms)(void);
    unsigned (*state_hash)(void);          /* game state after the last tic */
    void     (*tic_begin)(int tic, int present_mask, int prev_mask);  /* before a tic's input is used */
} net_hooks_t;

void net_setup(net_transport_t *t, const net_hooks_t *hooks, const net_identity_t *id);
void net_open_host(int input_delay);
void net_open_guest(void);
void net_host_start(void);             /* host: lobby -> running (the guests start with the first bundle) */
void net_poll(void);                   /* receive and send; call at least once per frame */
void net_shutdown(void);               /* leave politely (BYE) */

int  net_state(void);
int  net_is_host(void);
int  net_slot(void);                   /* this console's slot (0 = host) */
int  net_lobby_mask(void);             /* slots taken (lobby) or playing (running) */
const char *net_slot_name(int slot);
int  net_end_reason(void);
const char *net_end_text(void);
int  net_input_delay(void);
int  net_allowed_episodes(unsigned *hashes);   /* agreed episode list (host order), valid once running */

/* game hooks (running) */
int  net_lockstep_tics(void);          /* MiniLoop: how many tics may run this frame */
int  net_pad(int pad);                 /* I_GetPadData; pad 0 starts the next tic */
int  net_present_mask(void);           /* gamepad_bit_pattern for the current tic */
void net_set_local_input(unsigned word);
int  net_current_tic(void);

/* stats for the overlay / log */
typedef struct {
    int rtt_ms[NET_SLOTS];
    int behind[NET_SLOTS];             /* host: tics a guest's acks trail the newest bundle */
    int waits;                         /* frames that ran no tic for lack of input */
    int sent, received, bad;
    int committed, executed;
} net_stats_t;
void net_get_stats(net_stats_t *s);

/* link health as PsyDoom 3DS shows it (NetworkUds3DS::getHealth): nothing heard for 500 ms or a round trip over
   120 ms = poor, over 40 ms or not measured yet = fair, else good; the lobby counts as searching */
enum { NET_LINK_NONE, NET_LINK_SEARCHING, NET_LINK_GOOD, NET_LINK_FAIR, NET_LINK_POOR };
int  net_link_health(void);

/* fault injection for the PC harness (percent, ms) */
void net_set_faults(int drop_pct, int dup_pct, int delay_ms);

#endif
