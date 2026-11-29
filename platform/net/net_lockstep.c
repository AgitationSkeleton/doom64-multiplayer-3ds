/*
 * net_lockstep.c - 2-4 console input lockstep over an unreliable datagram transport.
 *
 * Model: the host owns tic order. Every console produces its pad word for tic t+D when it
 * begins tic t (D = input delay) and sends it to the host; guests resend everything the host has not acknowledged in
 * every packet, so a lost datagram is covered by the next one. The host "commits" tic t once it holds every active
 * slot's input for t, and broadcasts all committed tics some guest has not acknowledged yet (BUNDLE). Every console
 * runs committed tics only, so all run the same tics with the same input. The host paces itself with its clock
 * (30 Hz); guests run whatever has arrived (up to MAXCATCHUPTICS per frame in MiniLoop), so a slow renderer only
 * loses frames, not game speed.
 *
 * Desync detection: every console hashes the game state after each tic; guests send theirs, the host sends its own,
 * and a mismatch on either side ends the session for everyone at once.
 *
 * Nothing here includes game headers: game-specific work goes through net_hooks_t (net_game.c).
 */
#include <string.h>
#include <stdio.h>
#include "net_lockstep.h"

#define RING        256
#define RMASK       (RING - 1)
#define TIC_MS_X3   100             /* 3 tics = 100 ms: 30 Hz without drift */
#define MAX_BUNDLE  16              /* tics per BUNDLE */
#define MAX_TICS    16              /* inputs per TICS */
#define TIMEOUT_MS  5000
#define RESEND_MS   30
#define LOBBY_MS    250
#define MAXCATCHUP  4

enum { P_HELLO = 1, P_WELCOME, P_REJECT, P_LOBBY, P_BUNDLE, P_TICS, P_BYE };

static net_transport_t *tp;
static net_hooks_t      hk;
static net_identity_t   me;

static int state = NET_OFF, is_host, my_slot, end_reason;
static int delay = 3;

/* slots */
static int      slot_node[NET_SLOTS];       /* host: transport node of each slot, -1 free (slot 0 = host itself) */
static unsigned slot_heard[NET_SLOTS];
static char     slot_name[NET_SLOTS][16];
static net_identity_t slot_id[NET_SLOTS];
static int      lobby_mask;                 /* slots taken */
static int      active_mask;                /* host: slots whose input is needed for new tics */
static int      start_mask;

static unsigned allowed[NET_MAX_EPISODES];
static int      nallowed;

/* tic data (both sides): committed tic t lives at [t & RMASK] when tag == t */
static int      tic_tag[RING];
static unsigned char tic_present[RING];
static unsigned tic_cmd[RING][NET_SLOTS];
static int      committed = -1;             /* host: newest committed tic; guest: newest contiguous received */
static int      executed = -1;              /* newest tic begun */
static int      prev_present;

/* host: inputs received */
static int      in_tag[NET_SLOTS][RING];
static unsigned in_cmd[NET_SLOTS][RING];
static int      in_through[NET_SLOTS];      /* newest contiguous input held for the slot */
static int      g_ack[NET_SLOTS];           /* newest contiguous tic the guest has from us */
static unsigned host_t0;                    /* clock origin of tic 0 */

/* guest: my inputs not yet acknowledged */
static int      my_tag[RING];
static unsigned my_cmd[RING];
static int      my_newest = -1;
static int      host_inack = -1;            /* host holds my input through this tic */

/* hashes */
static int      h_tag[RING];                /* my hash after tic t */
static unsigned h_val[RING];
static int      rh_tag[RING];               /* the other side's (guest: host's; host: unused) */
static unsigned rh_val[RING];
static int      desync_tic = -1;

static unsigned local_word;
static unsigned last_send, last_lobby, last_heard_host, last_hello;
static int      rtt_ms[NET_SLOTS];
static int      my_rtt = -1;          /* guest: this console's round trip, as the host measured it */
static net_stats_t st;
static int      dirty;                      /* something new to send */

/* fault injection */
static int f_drop, f_dup, f_delay;
static unsigned rng = 12345;

/* ------------------------------------------------------------------ helpers */

static unsigned now(void) { return hk.time_ms(); }
static unsigned rnd(void) { rng = rng * 1103515245u + 12345u; return rng >> 16; }

typedef struct { unsigned char *p, *end; int bad; } wbuf;

static void w8(wbuf *b, unsigned v) { if (b->p < b->end) *b->p++ = (unsigned char)v; else b->bad = 1; }
static void w16(wbuf *b, unsigned v) { w8(b, v); w8(b, v >> 8); }
static void w32(wbuf *b, unsigned v) { w16(b, v & 0xffff); w16(b, v >> 16); }
static unsigned r8(wbuf *b) { if (b->p < b->end) return *b->p++; b->bad = 1; return 0; }
static unsigned r16(wbuf *b) { unsigned v = r8(b); return v | (r8(b) << 8); }
static unsigned r32(wbuf *b) { unsigned v = r16(b); return v | (r16(b) << 16); }

static void header_n(wbuf *b, unsigned char *buf, int size, int type)
{
    b->p = buf; b->end = buf + size; b->bad = 0;
    w16(b, 0x3644);   /* "D6" */
    w8(b, NET_PROTO);
    w8(b, type);
}
#define header(b, buf, type) header_n(b, buf, (int)sizeof(buf), type)

/* delayed packets (fault injection) */
typedef struct { unsigned due; int node, len; unsigned char data[NET_MAX_PACKET]; } delayed_t;
static delayed_t dq[32];
static int ndq;

static void raw_send(int node, const unsigned char *data, int len)
{
    int copies = 1, i;
    if (f_drop && (int)(rnd() % 100) < f_drop) return;
    if (f_dup && (int)(rnd() % 100) < f_dup) copies = 2;
    for (i = 0; i < copies; i++) {
        if (f_delay && ndq < 32) {
            delayed_t *d = &dq[ndq++];
            d->due = now() + (unsigned)(rnd() % (unsigned)(f_delay + 1));
            d->node = node; d->len = len;
            memcpy(d->data, data, len);
        } else {
            tp->send(node, data, len);
        }
    }
    st.sent++;
}

static void flush_delayed(void)
{
    int i = 0;
    unsigned t = now();
    while (i < ndq) {
        if ((int)(t - dq[i].due) >= 0) {
            tp->send(dq[i].node, dq[i].data, dq[i].len);
            dq[i] = dq[--ndq];
        } else i++;
    }
}

static void send_buf(int node, wbuf *b, unsigned char *buf)
{
    if (b->bad) { hk.log("net: packet overflow"); return; }
    raw_send(node, buf, (int)(b->p - buf));
}

static void end_session(int reason)
{
    if (state == NET_ENDED) return;
    state = NET_ENDED;
    end_reason = reason;
    hk.log("net: session ended (%s) at tic %d", net_end_text(), executed);
}

/* ------------------------------------------------------------------ setup */

void net_setup(net_transport_t *t, const net_hooks_t *hooks, const net_identity_t *id)
{
    int i;
    tp = t;
    hk = *hooks;
    me = *id;
    for (i = 0; i < RING; i++) { tic_tag[i] = -1; my_tag[i] = -1; h_tag[i] = -1; rh_tag[i] = -1; }
    for (i = 0; i < NET_SLOTS; i++) {
        int j;
        slot_node[i] = -1;
        in_through[i] = -1;
        g_ack[i] = -1;
        for (j = 0; j < RING; j++) in_tag[i][j] = -1;
    }
    committed = executed = my_newest = host_inack = -1;
    memset(&st, 0, sizeof(st));
}

void net_open_host(int input_delay)
{
    is_host = 1;
    my_slot = 0;
    delay = input_delay < 1 ? 1 : input_delay > 8 ? 8 : input_delay;
    state = NET_LOBBY;
    slot_node[0] = 0;
    lobby_mask = 1;
    slot_id[0] = me;
    memcpy(slot_name[0], me.name, 16);
    hk.log("net: hosting (input delay %d)", delay);
}

void net_open_guest(void)
{
    is_host = 0;
    my_slot = -1;
    state = NET_LOBBY;
    last_heard_host = now();
    hk.log("net: joining");
}

void net_set_faults(int drop_pct, int dup_pct, int delay_ms) { f_drop = drop_pct; f_dup = dup_pct; f_delay = delay_ms; }

/* ------------------------------------------------------------------ host */

static void host_commit(void)
{
    int adv = 0;
    for (;;) {
        int t = committed + 1, s, ok = 1;
        if (t >= delay) {
            for (s = 0; s < NET_SLOTS; s++)
                if ((active_mask & (1 << s)) && in_tag[s][t & RMASK] != t) { ok = 0; break; }
        }
        if (!ok) break;
        /* never let a tic overwrite one some guest still needs */
        for (s = 1; s < NET_SLOTS; s++)
            if ((active_mask & (1 << s)) && t - g_ack[s] >= RING - MAX_BUNDLE) ok = 0;
        if (!ok) break;
        tic_tag[t & RMASK] = t;
        tic_present[t & RMASK] = (unsigned char)active_mask;
        for (s = 0; s < NET_SLOTS; s++)
            tic_cmd[t & RMASK][s] = (t >= delay && (active_mask & (1 << s))) ? in_cmd[s][t & RMASK] : 0;
        committed = t;
        adv = 1;
    }
    if (adv) dirty = 1;
}

static void host_send_bundle(void)
{
    unsigned char buf[NET_MAX_PACKET];
    wbuf b;
    int s, lo = committed + 1, t, count, i, flags = 0;

    for (s = 1; s < NET_SLOTS; s++)
        if ((active_mask & (1 << s)) && g_ack[s] + 1 < lo) lo = g_ack[s] + 1;
    if (lo < 0) lo = 0;
    count = committed - lo + 1;
    if (count > MAX_BUNDLE) count = MAX_BUNDLE;
    if (count < 0) count = 0;

    header(&b, buf, P_BUNDLE);
    if (desync_tic >= 0) flags |= 1;
    if (state == NET_ENDED && end_reason != NET_END_DESYNC) flags |= 2;
    w8(&b, flags);
    w8(&b, delay);
    w8(&b, start_mask);
    w8(&b, nallowed);
    for (i = 0; i < nallowed; i++) w32(&b, allowed[i]);
    for (s = 0; s < NET_SLOTS; s++) w32(&b, (unsigned)in_through[s]);
    w32(&b, (unsigned)desync_tic);
    /* my newest hash */
    t = executed - 1;
    if (t >= 0 && h_tag[t & RMASK] == t) { w32(&b, (unsigned)t); w32(&b, h_val[t & RMASK]); }
    else { w32(&b, 0xffffffffu); w32(&b, 0); }
    w32(&b, now());   /* time echo source */
    w32(&b, (unsigned)lo);
    w8(&b, count);
    for (t = lo; t < lo + count; t++) {
        w8(&b, tic_present[t & RMASK]);
        for (s = 0; s < NET_SLOTS; s++)
            if (tic_present[t & RMASK] & (1 << s)) w32(&b, tic_cmd[t & RMASK][s]);
    }
    for (s = 0; s < NET_SLOTS; s++) w16(&b, (unsigned)(rtt_ms[s] > 0 && rtt_ms[s] < 65535 ? rtt_ms[s] : 0));
    send_buf(NET_BROADCAST, &b, buf);
}

static void host_send_lobby(void)
{
    unsigned char buf[NET_MAX_PACKET];
    wbuf b;
    int s, i;
    header(&b, buf, P_LOBBY);
    w8(&b, lobby_mask);
    for (s = 0; s < NET_SLOTS; s++)
        for (i = 0; i < 16; i++) w8(&b, slot_name[s][i]);
    send_buf(NET_BROADCAST, &b, buf);
}

static void host_reply(int node, int type, int arg)
{
    unsigned char buf[64];
    wbuf b;
    header(&b, buf, type);
    w8(&b, arg);
    send_buf(node, &b, buf);
}

static int slot_of_node(int node)
{
    int s;
    for (s = 1; s < NET_SLOTS; s++) if (slot_node[s] == node) return s;
    return -1;
}

static void host_drop(int s, const char *why)
{
    hk.log("net: slot %d (%s) dropped: %s", s, slot_name[s], why);
    slot_node[s] = -1;
    lobby_mask &= ~(1 << s);
    active_mask &= ~(1 << s);
    if (state == NET_LOBBY) memset(slot_name[s], 0, 16);
    dirty = 1;
}

static void host_recv(int node, wbuf *b, int type)
{
    int s = slot_of_node(node);
    if (s >= 0) slot_heard[s] = now();

    if (type == P_HELLO) {
        net_identity_t id;
        int i;
        memset(&id, 0, sizeof(id));
        id.build_id = r32(b);
        id.base_hash = r32(b);
        id.nep = (int)r8(b);
        if (id.nep > NET_MAX_EPISODES) id.nep = NET_MAX_EPISODES;
        for (i = 0; i < id.nep; i++) id.ep_hash[i] = r32(b);
        for (i = 0; i < 16; i++) id.name[i] = (char)r8(b);
        id.name[15] = 0;
        if (b->bad) return;
        if (s >= 0) { host_reply(node, P_WELCOME, s); return; }   /* repeated hello */
        if (id.build_id != me.build_id) { host_reply(node, P_REJECT, NET_END_REFUSED_BUILD); return; }
        if (id.base_hash != me.base_hash) { host_reply(node, P_REJECT, NET_END_REFUSED_DATA); return; }
        if (state != NET_LOBBY) { host_reply(node, P_REJECT, NET_END_REFUSED_STARTED); return; }
        for (s = 1; s < NET_SLOTS; s++) if (slot_node[s] < 0) break;
        if (s == NET_SLOTS) { host_reply(node, P_REJECT, NET_END_REFUSED_FULL); return; }
        slot_node[s] = node;
        slot_heard[s] = now();
        slot_id[s] = id;
        memcpy(slot_name[s], id.name, 16);
        lobby_mask |= 1 << s;
        hk.log("net: '%s' joined as slot %d", id.name, s);
        host_reply(node, P_WELCOME, s);
        return;
    }
    if (s < 0) return;
    if (type == P_BYE) { host_drop(s, "left"); return; }
    if (type == P_TICS) {
        int flags, ack, hashtic, first, count, i;
        unsigned hash, echo;
        r8(b);                    /* slot (we trust the node mapping) */
        flags = (int)r8(b);
        ack = (int)r32(b);
        hashtic = (int)r32(b);
        hash = r32(b);
        echo = r32(b);
        first = (int)r32(b);
        count = (int)r8(b);
        if (b->bad || count > MAX_TICS) { st.bad++; return; }
        if (echo) rtt_ms[s] = (int)(now() - echo);
        if (ack > g_ack[s]) g_ack[s] = ack;
        for (i = 0; i < count; i++) {
            int t = first + i;
            unsigned c = r32(b);
            if (b->bad) break;
            if (t > committed && t - committed < RING - MAX_TICS) { in_tag[s][t & RMASK] = t; in_cmd[s][t & RMASK] = c; }
        }
        while (in_tag[s][(in_through[s] + 1) & RMASK] == in_through[s] + 1) in_through[s]++;
        if (in_through[s] < committed) in_through[s] = committed;   /* (slot re-added or behind: never needed) */
        if (flags & 1) { if (desync_tic < 0) desync_tic = hashtic; end_session(NET_END_DESYNC); }
        if (hashtic >= 0 && h_tag[hashtic & RMASK] == hashtic && h_val[hashtic & RMASK] != hash) {
            hk.log("net: DESYNC slot %d tic %d: host %08x guest %08x", s, hashtic, h_val[hashtic & RMASK], hash);
            if (desync_tic < 0) desync_tic = hashtic;
            end_session(NET_END_DESYNC);
        }
        /* only once running: in the lobby no slot is active yet, and with an empty mask this would commit forever
           (a guest's keep-alive is a TICS packet; seen when a lobby waits, as one started from the menu does) */
        if (state == NET_RUNNING)
            host_commit();
    }
}

void net_host_start(void)
{
    int i, s, n = 0;
    if (!is_host || state != NET_LOBBY) return;
    /* episodes every console has, in the host's order */
    for (i = 0; i < me.nep; i++) {
        int ok = 1;
        for (s = 1; s < NET_SLOTS; s++) {
            int j, found = 0;
            if (!(lobby_mask & (1 << s))) continue;
            for (j = 0; j < slot_id[s].nep; j++) if (slot_id[s].ep_hash[j] == me.ep_hash[i]) found = 1;
            if (!found) ok = 0;
        }
        if (ok && n < NET_MAX_EPISODES) allowed[n++] = me.ep_hash[i];
    }
    nallowed = n;
    start_mask = active_mask = lobby_mask;
    prev_present = start_mask;
    state = NET_RUNNING;
    host_t0 = now();
    host_commit();
    hk.log("net: game started, slots 0x%x, %d/%d episodes shared, input delay %d", start_mask, nallowed, me.nep, delay);
}

/* ------------------------------------------------------------------ guest */

static unsigned host_time_echo;     /* host clock from its newest bundle, echoed for RTT */

static void guest_send_tics(void)
{
    unsigned char buf[NET_MAX_PACKET];
    wbuf b;
    int first = host_inack + 1, count, t, ht = executed - 1;
    if (first < 0) first = 0;
    if (first < delay) first = delay;
    count = my_newest - first + 1;
    if (count > MAX_TICS) count = MAX_TICS;
    if (count < 0) count = 0;
    header(&b, buf, P_TICS);
    w8(&b, my_slot);
    w8(&b, desync_tic >= 0 ? 1 : 0);
    w32(&b, (unsigned)committed);
    if (ht >= 0 && h_tag[ht & RMASK] == ht) { w32(&b, (unsigned)ht); w32(&b, h_val[ht & RMASK]); }
    else { w32(&b, 0xffffffffu); w32(&b, 0); }
    w32(&b, host_time_echo);
    w32(&b, (unsigned)first);
    w8(&b, count);
    for (t = first; t < first + count; t++) w32(&b, my_tag[t & RMASK] == t ? my_cmd[t & RMASK] : 0);
    send_buf(0, &b, buf);
}

static void guest_recv(int node, wbuf *b, int type)
{
    if (node != 0) return;
    last_heard_host = now();
    if (type == P_WELCOME) {
        int s = (int)r8(b);
        if (my_slot < 0 && s > 0 && s < NET_SLOTS) { my_slot = s; hk.log("net: joined as slot %d", s); }
        return;
    }
    if (type == P_REJECT) { end_session((int)r8(b)); return; }
    if (type == P_BYE) { end_session(NET_END_HOST_LEFT); return; }
    if (type == P_LOBBY) {
        int s, i;
        lobby_mask = (int)r8(b);
        for (s = 0; s < NET_SLOTS; s++) for (i = 0; i < 16; i++) slot_name[s][i] = (char)r8(b);
        return;
    }
    if (type == P_BUNDLE) {
        int flags, i, s, first, count, t, hashtic, dtic, through;
        unsigned hash;
        if (my_slot < 0) return;
        flags = (int)r8(b);
        delay = (int)r8(b);
        start_mask = (int)r8(b);
        nallowed = (int)r8(b);
        if (nallowed > NET_MAX_EPISODES) { st.bad++; return; }
        for (i = 0; i < nallowed; i++) allowed[i] = r32(b);
        for (s = 0; s < NET_SLOTS; s++) { through = (int)r32(b); if (s == my_slot && through > host_inack) host_inack = through; }
        dtic = (int)r32(b);
        hashtic = (int)r32(b);
        hash = r32(b);
        host_time_echo = r32(b);
        first = (int)r32(b);
        count = (int)r8(b);
        if (b->bad || count > MAX_BUNDLE) { st.bad++; return; }
        if (state == NET_LOBBY) {
            state = NET_RUNNING;
            prev_present = start_mask;
            lobby_mask = start_mask;
            hk.log("net: game started by host, slots 0x%x, %d episodes, input delay %d", start_mask, nallowed, delay);
        }
        if (hashtic >= 0) { rh_tag[hashtic & RMASK] = hashtic; rh_val[hashtic & RMASK] = hash; }
        for (i = 0; i < count; i++) {
            int pres;
            t = first + i;
            pres = (int)r8(b);
            for (s = 0; s < NET_SLOTS; s++) {
                unsigned c = (pres & (1 << s)) ? r32(b) : 0;
                if (b->bad) break;
                if (t > executed && t - executed < RING) { tic_cmd[t & RMASK][s] = c; }
            }
            if (b->bad) { st.bad++; break; }
            if (t > executed && t - executed < RING) { tic_tag[t & RMASK] = t; tic_present[t & RMASK] = (unsigned char)pres; }
        }
        {
            int r[NET_SLOTS];
            for (s = 0; s < NET_SLOTS; s++) r[s] = (int)r16(b);
            if (!b->bad && my_slot > 0 && my_slot < NET_SLOTS && r[my_slot] > 0) my_rtt = r[my_slot];
        }
        while (tic_tag[(committed + 1) & RMASK] == committed + 1) committed++;
        if (flags & 1) { if (desync_tic < 0) desync_tic = dtic; end_session(NET_END_DESYNC); }
        if (flags & 2) end_session(NET_END_HOST_LEFT);
        /* compare when both hashes are known */
        if (hashtic >= 0 && desync_tic < 0 && h_tag[hashtic & RMASK] == hashtic && h_val[hashtic & RMASK] != hash) {
            hk.log("net: DESYNC at tic %d: mine %08x host %08x", hashtic, h_val[hashtic & RMASK], hash);
            desync_tic = hashtic;
            dirty = 1;
        }
    }
}

static void guest_hello(void)
{
    unsigned char buf[NET_MAX_PACKET];
    wbuf b;
    int i;
    header(&b, buf, P_HELLO);
    w32(&b, me.build_id);
    w32(&b, me.base_hash);
    w8(&b, me.nep);
    for (i = 0; i < me.nep; i++) w32(&b, me.ep_hash[i]);
    for (i = 0; i < 16; i++) w8(&b, me.name[i]);
    send_buf(0, &b, buf);
}

/* ------------------------------------------------------------------ poll */

void net_poll(void)
{
    unsigned char buf[NET_MAX_PACKET];
    int node, len, s;
    unsigned t;

    if (!tp || state == NET_OFF) return;
    flush_delayed();

    while ((len = tp->recv(&node, buf, sizeof(buf))) > 0) {
        wbuf b;
        int type;
        b.p = buf; b.end = buf + len; b.bad = 0;
        if (r16(&b) != 0x3644 || r8(&b) != NET_PROTO) { st.bad++; continue; }
        type = (int)r8(&b);
        st.received++;
        if (is_host) host_recv(node, &b, type);
        else guest_recv(node, &b, type);
    }

    t = now();
    if (state == NET_ENDED) {
        /* keep telling the others for a moment so they stop at once instead of timing out */
        if ((int)(t - last_send) >= 100) {
            last_send = t;
            if (is_host) host_send_bundle(); else if (my_slot > 0) guest_send_tics();
        }
        return;
    }

    if (is_host) {
        for (s = 1; s < NET_SLOTS; s++)
            if (slot_node[s] >= 0 && (int)(t - slot_heard[s]) > TIMEOUT_MS) host_drop(s, "timed out");
        if (state == NET_LOBBY) {
            if ((int)(t - last_lobby) >= LOBBY_MS) { last_lobby = t; host_send_lobby(); }
        } else {
            host_commit();
            if (dirty || (int)(t - last_send) >= RESEND_MS) { host_send_bundle(); last_send = t; dirty = 0; }
        }
    } else {
        if ((int)(t - last_heard_host) > TIMEOUT_MS) { end_session(NET_END_HOST_LEFT); return; }
        if (my_slot < 0) {
            if ((int)(t - last_hello) >= LOBBY_MS) { last_hello = t; guest_hello(); }
        } else if (state == NET_LOBBY) {
            if ((int)(t - last_hello) >= LOBBY_MS * 2) { last_hello = t; guest_send_tics(); }   /* keep-alive */
        } else if (dirty || (int)(t - last_send) >= RESEND_MS) {
            guest_send_tics();
            last_send = t;
            dirty = 0;
        }
    }
}

void net_shutdown(void)
{
    unsigned char buf[16];
    wbuf b;
    int i;
    if (!tp || state == NET_OFF) return;
    header(&b, buf, P_BYE);
    w8(&b, my_slot < 0 ? 0 : my_slot);
    for (i = 0; i < 3; i++) tp->send(is_host ? NET_BROADCAST : 0, buf, (int)(b.p - buf));
    state = NET_OFF;
}

/* ------------------------------------------------------------------ game hooks */

int net_lockstep_tics(void)
{
    int n;
    net_poll();
    if (state != NET_RUNNING) return 0;
    n = committed - executed;
    if (is_host) {
        /* 30 Hz by the host's clock; after a long stall (level load) do not race to catch up */
        int due = (int)((now() - host_t0) * 3 / TIC_MS_X3);
        if (due - executed > 8) { host_t0 = now() - (unsigned)(executed + 1) * TIC_MS_X3 / 3; due = executed + 1; }
        if (due - executed < n) n = due - executed;
    }
    if (n > MAXCATCHUP) n = MAXCATCHUP;
    if (n <= 0) { st.waits++; n = 0; }
    return n;
}

static void record_my_input(int t)
{
    int s;
    if (is_host) {
        in_tag[0][t & RMASK] = t;
        in_cmd[0][t & RMASK] = local_word;
        while (in_tag[0][(in_through[0] + 1) & RMASK] == in_through[0] + 1) in_through[0]++;
        host_commit();
    } else {
        my_tag[t & RMASK] = t;
        my_cmd[t & RMASK] = local_word;
        if (t > my_newest) my_newest = t;
        dirty = 1;
    }
    (void)s;
}

static void begin_tic(void)
{
    int t = executed + 1, pres;
    if (t > committed || tic_tag[t & RMASK] != t) {
        hk.log("net: tic %d begun without its input (committed %d)", t, committed);
        return;
    }
    if (t > 0) {
        int p = t - 1;
        unsigned h = hk.state_hash();
        h_tag[p & RMASK] = p;
        h_val[p & RMASK] = h;
        if (!is_host && rh_tag[p & RMASK] == p && rh_val[p & RMASK] != h && desync_tic < 0) {
            hk.log("net: DESYNC at tic %d: mine %08x host %08x", p, h, rh_val[p & RMASK]);
            desync_tic = p;
            dirty = 1;
        }
    }
    executed = t;
    pres = tic_present[t & RMASK];
    hk.tic_begin(t, pres, prev_present);
    prev_present = pres;
    record_my_input(t + delay);
    /* send at once: a frame's wait here is latency every other console pays */
    if (is_host) { host_send_bundle(); last_send = now(); dirty = 0; }
    else { guest_send_tics(); last_send = now(); dirty = 0; }
}

int net_pad(int pad)
{
    int t;
    if (state != NET_RUNNING && state != NET_ENDED) return 0;
    if (pad == 0) begin_tic();
    t = executed;
    if (t < 0 || tic_tag[t & RMASK] != t || pad < 0 || pad >= NET_SLOTS) return 0;
    if (!(tic_present[t & RMASK] & (1 << pad))) return 0;
    return (int)tic_cmd[t & RMASK][pad];
}

int  net_present_mask(void) { return prev_present ? prev_present : (state == NET_RUNNING ? start_mask : lobby_mask); }
void net_set_local_input(unsigned word) { local_word = word; }
int  net_current_tic(void) { return executed; }

/* ------------------------------------------------------------------ queries */

int  net_state(void) { return state; }
int  net_is_host(void) { return is_host; }
int  net_slot(void) { return my_slot; }
int  net_lobby_mask(void) { return state == NET_RUNNING ? (is_host ? active_mask : prev_present) : lobby_mask; }
const char *net_slot_name(int s) { return (s >= 0 && s < NET_SLOTS) ? slot_name[s] : ""; }
int  net_end_reason(void) { return end_reason; }
int  net_input_delay(void) { return delay; }

int net_allowed_episodes(unsigned *hashes)
{
    memcpy(hashes, allowed, sizeof(unsigned) * nallowed);
    return nallowed;
}

const char *net_end_text(void)
{
    switch (end_reason) {
    case NET_END_HOST_LEFT:       return "the host left or the link was lost";
    case NET_END_DESYNC:          return "the consoles went out of sync";
    case NET_END_REFUSED_BUILD:   return "the host runs a different build";
    case NET_END_REFUSED_DATA:    return "the host's game data differs";
    case NET_END_REFUSED_FULL:    return "the game is full";
    case NET_END_REFUSED_STARTED: return "the game has already started";
    default:                      return "";
    }
}

void net_get_stats(net_stats_t *s)
{
    int i;
    *s = st;
    for (i = 0; i < NET_SLOTS; i++) {
        s->rtt_ms[i] = rtt_ms[i];
        s->behind[i] = (is_host && (active_mask & (1 << i))) ? committed - g_ack[i] : 0;
    }
    s->committed = committed;
    s->executed = executed;
}

int net_link_health(void)
{
    unsigned t, since;
    int rtt = -1, s;
    if (state == NET_LOBBY) return NET_LINK_SEARCHING;
    if (state != NET_RUNNING) return NET_LINK_NONE;
    t = now();   /* only in a session: before net_setup the clock hook is NULL (calling it first crashed the boot) */
    if (is_host) {
        /* the host judges by its worst guest */
        since = 0;
        for (s = 1; s < NET_SLOTS; s++)
            if (active_mask & (1 << s)) {
                if ((unsigned)(t - slot_heard[s]) > since) since = t - slot_heard[s];
                if (rtt_ms[s] > rtt) rtt = rtt_ms[s];
            }
        if (!(active_mask & ~1)) return NET_LINK_GOOD;   /* (everyone else left: no link to judge) */
    } else {
        since = t - last_heard_host;
        rtt = my_rtt;
    }
    if (since > 500) return NET_LINK_POOR;
    if (rtt <= 0) return NET_LINK_FAIR;
    if (rtt > 120) return NET_LINK_POOR;
    if (rtt > 40) return NET_LINK_FAIR;
    return NET_LINK_GOOD;
}
