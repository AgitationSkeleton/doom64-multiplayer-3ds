/*
 * c_lobby.c - the game's Host Game / Join Game screens (game m_lobby.c, MENU_NETLOBBY) over local wireless (net_uds.c).
 *
 * The screens run in the game's own loop with local input. When the session starts (the host picks Start Game, or a
 * guest sees the first bundle), every console restarts the game from boot (x_soft_restart) with the session running,
 * exactly as a session started before boot always did; I_NetFreshSession() then sends the game straight to the
 * Multiplayer menu, which the host's pad drives for everyone.
 *
 * Leaving: I_NetLeave (the title menu's Local Wireless entry in a session) or the session ending (host gone, desync)
 * restarts the game for local play, with a notice on the bottom screen.
 */
#include <string.h>
#include <stdio.h>
#define putchar d64_putchar   /* graph.h declares a putchar of its own */
#include "doomdef.h"
#undef putchar
#include "../common/plat.h"
#include "../net/net_game.h"
#include "c_ctr.h"
#include "net_uds.h"

extern unsigned long long osGetTime(void);   /* libctru; its header clashes with the game's boolean */

static int fresh;                   /* survives the restart: platform memory */
static int lb_host, lb_open, lb_joining, scan_wait;
static net_uds_host_t found[LOBBY_MAX];
static int nfound;
static char lb_error[48];
static net_identity_t id;

char ctr_notice[64];                /* shown on the bottom screen for a while (c_bottom.c) */
int  ctr_notice_frames;

static void get_name(char *out)
{
    snprintf(out, 16, "%s", ctr_profile_name());   /* the console's profile name */
}

int I_NetFreshSession(void) { return fresh; }
void I_NetFreshDone(void) { fresh = 0; }
int I_NetSession(void) { return net_state() == NET_RUNNING; }

int I_NetConsoles(void)
{
    int m = net_lobby_mask(), n = 0, s;
    for (s = 0; s < NET_SLOTS; s++) if (m & (1 << s)) n++;
    return n;
}

static void lobby_teardown(void)
{
    if (net_state() != NET_OFF) net_shutdown();
    net_uds_exit();
    lb_open = 0;
    lb_joining = 0;
    netlog_resume();
}

int I_LobbyOpen(int host)
{
    net_hooks_t hk;
    char name[16];

    lb_error[0] = 0;
    lb_host = host;
    lb_joining = 0;
    nfound = 0;
    scan_wait = 0;
    get_name(name);
    net_game_identity(&id, name);
    netlog_suspend();               /* local wireless takes the Wi-Fi radio */
    if (!net_uds_init(name)) {
        snprintf(lb_error, sizeof(lb_error), "Local wireless is off");
        plat_log("lobby: UDS init failed (wireless switched off?)");
        netlog_resume();
        return 0;
    }
    lb_open = 1;
    if (host) {
        net_transport_t *t = net_uds_host(name, id.build_id, NET_PROTO);
        if (!t) {
            snprintf(lb_error, sizeof(lb_error), "Could not create the game");
            lobby_teardown();
            return 0;
        }
        net_game_hooks(&hk);
        net_setup(t, &hk, &id);
        net_open_host(3);
        plat_log("lobby: hosting as %s", name);
    } else
        plat_log("lobby: searching as %s", name);
    return 1;
}

void I_LobbyPoll(lobbyinfo_t *li)
{
    int s, m;

    memset(li, 0, sizeof(*li));
    if (!lb_open) {
        li->state = LOBBY_FAILED;
        snprintf(li->message, sizeof(li->message), "%s", lb_error[0] ? lb_error : "Local wireless is off");
        return;
    }

    if (lb_host || lb_joining) {
        net_poll();
        if (net_state() == NET_ENDED) {
            snprintf(lb_error, sizeof(lb_error), "%s", net_end_text());
            plat_log("lobby: ended: %s", net_end_text());
            lobby_teardown();
            li->state = LOBBY_FAILED;
            snprintf(li->message, sizeof(li->message), "%s", lb_error);
            return;
        }
        if (!lb_host && net_state() == NET_RUNNING) {
            /* the host started: restart the game into the session (does not return) */
            plat_log("lobby: session started, I am player %d", net_slot() + 1);
            fresh = 1;
            x_soft_restart();
        }
        m = net_lobby_mask();
        for (s = 0; s < NET_SLOTS; s++)
            if (m & (1 << s)) {
                snprintf(li->name[li->count], 16, "%s", net_slot_name(s));
                li->count++;
            }
        if (lb_host) net_uds_host_update(li->count, 0);
        li->you = net_slot();
        li->state = lb_host ? LOBBY_HOSTING : (net_slot() >= 0 && li->count ? LOBBY_JOINED : LOBBY_JOINING);
        return;
    }

    /* searching: a scan blocks for a moment, so only every 2 s */
    if (scan_wait-- <= 0) {
        net_uds_host_t h[LOBBY_MAX];
        nfound = net_uds_scan(h, LOBBY_MAX, id.build_id, NET_PROTO);
        memcpy(found, h, sizeof(h));
        scan_wait = 60;
    }
    li->state = LOBBY_SEARCHING;
    li->count = nfound;
    for (s = 0; s < nfound; s++) {
        snprintf(li->name[s], 16, "%s", found[s].name);
        li->players[s] = found[s].players;
        li->usable[s] = found[s].compatible && !found[s].started;
    }
}

void I_LobbyJoin(int index)
{
    net_hooks_t hk;
    net_transport_t *t;
    if (index < 0 || index >= nfound) return;
    t = net_uds_join(found[index].index);
    if (!t) { plat_log("lobby: could not connect to %s", found[index].name); scan_wait = 0; return; }
    net_game_hooks(&hk);
    net_setup(t, &hk, &id);
    net_open_guest();
    lb_joining = 1;
    plat_log("lobby: joining %s", found[index].name);
}

void I_LobbyStart(void)
{
    if (!lb_host || net_state() != NET_LOBBY) return;
    net_uds_host_update(I_NetConsoles(), 1);
    net_host_start();
    plat_log("lobby: starting the session with %d consoles", I_NetConsoles());
    fresh = 1;
    x_soft_restart();
}

void I_LobbyClose(void)
{
    if (lb_open) lobby_teardown();
    plat_log("lobby: closed");
}

void I_NetLeave(void)
{
    plat_log("net: leaving the session");
    lobby_teardown();
    fresh = 0;
    x_soft_restart();
}

/* the session ended under us (host left, desync): back to local play */
void ctr_net_ended(void)
{
    snprintf(ctr_notice, sizeof(ctr_notice), "%s", net_end_text());
    ctr_notice_frames = 300;
    plat_log("net: ENDED: %s - back to local play", net_end_text());
    lobby_teardown();
    fresh = 0;
    x_soft_restart();
}

/* the Join screen is looking for games (the link indicator blinks, as PsyDoom 3DS does while searching) */
int ctr_lobby_searching(void) { return lb_open && !lb_host && !lb_joining; }

/* game MP_PlayerName: in a session each console's lobby name (its profile name); alone, player 1 is this console */
const char *I_PlayerName(int p)
{
    if (net_state() == NET_RUNNING)
        return (net_lobby_mask() & (1 << p)) ? net_slot_name(p) : NULL;
    return (p == 0) ? ctr_profile_name() : NULL;
}
