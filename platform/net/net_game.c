/*
 * net_game.c - the game side of the lockstep session: data identity (base + per-episode hashes), the agreed
 * episode list, per-tic game hooks (pad mask, dropped player -> bot), the desync hash and the platform glue
 * shared by the 3DS and the PC harness.
 *
 * Data identity (user decision 7): consoles may join when the *base game* matches; the multiplayer episodes are
 * hashed one by one and the lobby offers only the episodes every console has. So a console without Brutal Doom 64
 * maps can join a host that has them; the BD64 episode is just hidden for that session.
 *   base hash    = every WAD lump except MAPxx and MPINFO (name + bytes), plus WMD/WSD/WDD
 *   episode hash = name, first/last map, dm/coop flags, each map lump's bytes, and the MPINFO "map" lines in range
 */
#include <string.h>
#include "doomdef.h"   /* (no <stdio.h>: the game's graph.h declares its own putchar) */
#include "p_local.h"
#include "../common/plat.h"
#include "net_lockstep.h"
#include "net_game.h"

int sscanf(const char *, const char *, ...);
int vsnprintf(char *, unsigned int, const char *, va_list);

extern int prndindex;
extern u8 gamepad_bit_pattern;
extern int (*I_LockstepTics)(void);
extern int lockstep_halftic;

/* x_ultra.c */
const u8 *x_wad_image(int *size);
extern char _doom64_wmdSegmentRomStart[], _doom64_wsdSegmentRomStart[], _doom64_wddSegmentRomStart[];
extern int x_wmd_size, x_wsd_size, x_wdd_size;

typedef struct { char name[24]; int first, last, flags; unsigned hash; } ep_t;
static ep_t eps[NET_MAX_EPISODES];
static int  neps;
static unsigned base_hash;
static int  episodes_applied;
static int  botdrive;
static int  inject_desync_tic = -1;   /* test: corrupt this console's state at this tic */
static unsigned bd_rng;

static unsigned fnv(unsigned h, const void *p, int n)
{
    const u8 *b = (const u8 *)p;
    while (n-- > 0) h = (h ^ *b++) * 16777619u;
    return h;
}
static unsigned fnv32(unsigned h, unsigned v) { return fnv(h, &v, 4); }

/* ------------------------------------------------------------------ WAD directory */

static const u8 *wad;
static int wad_size, nlumps, dirofs;

static void lump_info(int i, int *pos, int *size, char name[9])
{
    const u8 *d = wad + dirofs + 16 * i;
    memcpy(pos, d, 4);
    memcpy(size, d + 4, 4);
    memcpy(name, d + 8, 8);
    name[8] = 0;
    name[0] &= 0x7f;
}

static int find_lump(const char *want)
{
    int i, pos, size;
    char name[9];
    for (i = nlumps - 1; i >= 0; i--) {
        lump_info(i, &pos, &size, name);
        if (strncmp(name, want, 8) == 0) return i;
    }
    return -1;
}

static int is_map_lump(const char *n)
{
    return n[0] == 'M' && n[1] == 'A' && n[2] == 'P' && n[3] >= '0' && n[3] <= '9' && n[4] >= '0' && n[4] <= '9' && n[5] == 0;
}

static unsigned hash_lump(unsigned h, int i)
{
    int pos, size;
    char name[9];
    lump_info(i, &pos, &size, name);
    h = fnv(h, name, 8);
    if (pos >= 0 && size > 0 && pos < wad_size) {
        int i2 = i + 1, next = wad_size, p2, s2;
        char n2[9];
        /* compressed lumps store fewer bytes than 'size': hash up to the next lump's data */
        for (; i2 < nlumps; i2++) { lump_info(i2, &p2, &s2, n2); if (p2 > pos) { next = p2; break; } }
        if (next > dirofs && pos < dirofs) next = dirofs;
        if (next - pos < size) size = next - pos;
        if (pos + size > wad_size) size = wad_size - pos;
        h = fnv(h, wad + pos, size);
    }
    return h;
}

static void add_episode(const char *name, int first, int last, int flags)
{
    ep_t *e;
    if (neps >= NET_MAX_EPISODES) return;
    e = &eps[neps++];
    memset(e, 0, sizeof(*e));
    strncpy(e->name, name, 23);   /* MP_AddEpisode keeps 23 characters too */
    e->first = first; e->last = last; e->flags = flags;
}

static void parse_mpinfo(const char *text, int size)
{
    const char *p = text, *end = text + size;
    while (p < end) {
        const char *line = p, *le;
        while (p < end && *p != '\n') p++;
        le = p;
        if (p < end) p++;
        while (line < le && (*line == ' ' || *line == '\t')) line++;
        if (le - line > 8 && strncmp(line, "episode", 7) == 0) {
            char name[40] = { 0 };
            int first = 0, last = 0, flags = 3, n = 0;
            const char *q = line + 7, *s;
            while (q < le && *q != '"') q++;
            if (q < le) q++;
            s = q;
            while (q < le && *q != '"') q++;
            n = (int)(q - s); if (n > 39) n = 39;
            memcpy(name, s, n);
            if (q < le) q++;
            if (sscanf(q, "%d %d", &first, &last) == 2) {
                const char *k = q;
                while (k < le && (*k == ' ' || *k == '\t' || (*k >= '0' && *k <= '9') || *k == '-')) k++;
                if (le - k >= 2 && k[0] == 'd' && k[1] == 'm') flags = 1;
                else if (le - k >= 4 && strncmp(k, "coop", 4) == 0) flags = 2;
                add_episode(name, first, last, flags);
            }
        }
    }
}

static unsigned mpinfo_map_lines_hash(unsigned h, const char *text, int size, int first, int last)
{
    const char *p = text, *end = text + size;
    while (p < end) {
        const char *line = p, *le;
        int num;
        while (p < end && *p != '\n') p++;
        le = p;
        if (p < end) p++;
        while (line < le && (*line == ' ' || *line == '\t')) line++;
        if (le - line > 4 && strncmp(line, "map", 3) == 0 && (line[3] == ' ' || line[3] == '\t') &&
            sscanf(line + 3, "%d", &num) == 1 && num >= first && num <= last) {
            int n = (int)(le - line);
            while (n > 0 && (line[n - 1] == '\r' || line[n - 1] == ' ')) n--;
            h = fnv(h, line, n);
        }
    }
    return h;
}

void net_game_identity(net_identity_t *id, const char *name)
{
    int i, pos, size, mp;
    char lname[9];
    const char *mpinfo = NULL;
    int mpsize = 0;
    unsigned h;

    wad = x_wad_image(&wad_size);
    memcpy(&nlumps, wad + 4, 4);
    memcpy(&dirofs, wad + 8, 4);

    h = 0x811c9dc5u;
    for (i = 0; i < nlumps; i++) {
        lump_info(i, &pos, &size, lname);
        if (is_map_lump(lname) || strcmp(lname, "MPINFO") == 0) continue;
        h = hash_lump(h, i);
    }
    h = fnv(h, _doom64_wmdSegmentRomStart, x_wmd_size);
    h = fnv(h, _doom64_wsdSegmentRomStart, x_wsd_size);
    h = fnv(h, _doom64_wddSegmentRomStart, x_wdd_size);
    base_hash = h;

    neps = 0;
    add_episode("Doom 64", 1, 28, 3);          /* MP_InitMapInfo's built-in episodes */
    add_episode("Secret Levels", 29, 32, 3);
    mp = find_lump("MPINFO");
    if (mp >= 0) {
        lump_info(mp, &pos, &size, lname);
        mpinfo = (const char *)wad + pos;
        mpsize = size;
        parse_mpinfo(mpinfo, mpsize);
    }
    for (i = 0; i < neps; i++) {
        ep_t *e = &eps[i];
        int m;
        h = fnv(0x811c9dc5u, e->name, (int)strlen(e->name));
        h = fnv32(h, e->first); h = fnv32(h, e->last); h = fnv32(h, e->flags);
        for (m = e->first; m <= e->last; m++) {
            char mn[9];
            int l;
            sprintf(mn, "MAP%02d", m);
            l = find_lump(mn);
            h = fnv32(h, (unsigned)m);
            if (l >= 0) h = hash_lump(h, l); else h = fnv32(h, 0xdeadu);
        }
        if (mpinfo) h = mpinfo_map_lines_hash(h, mpinfo, mpsize, e->first, e->last);
        e->hash = h ? h : 1;
    }

    memset(id, 0, sizeof(*id));
    id->build_id = net_game_build_id();
    id->base_hash = base_hash;
    id->nep = neps;
    for (i = 0; i < neps; i++) id->ep_hash[i] = eps[i].hash;
    strncpy(id->name, name, 15);
    plat_log("net: build %08x, base data %08x, %d episodes", id->build_id, base_hash, neps);
    for (i = 0; i < neps; i++)
        plat_log("net:   episode %-22s maps %2d-%2d %s  %08x", eps[i].name, eps[i].first, eps[i].last,
                 eps[i].flags == 1 ? "dm  " : eps[i].flags == 2 ? "coop" : "both", eps[i].hash);
}

unsigned net_game_build_id(void)
{
#ifndef BUILD_ID
#define BUILD_ID "dev"
#endif
    return fnv(0x811c9dc5u, BUILD_ID, (int)strlen(BUILD_ID));
}

/* Keep only the agreed episodes, in the host's order. Runs at the first tic after MP_InitMapInfo on every console. */
static void apply_episodes(void)
{
    unsigned allowed[NET_MAX_EPISODES];
    mpepisode_t keep[MAXMPEPISODES];
    int n = net_allowed_episodes(allowed), i, j, k, nk = 0;

    for (i = 0; i < n; i++) {
        for (j = 0; j < neps; j++) {
            if (eps[j].hash != allowed[i]) continue;
            for (k = 0; k < nummpepisodes; k++) {
                if (mpepisodes[k].first == eps[j].first && mpepisodes[k].last == eps[j].last &&
                    strncmp(mpepisodes[k].name, eps[j].name, 23) == 0 && nk < MAXMPEPISODES) {
                    keep[nk++] = mpepisodes[k];
                    break;
                }
            }
            break;
        }
    }
    if (nk == 0) {
        plat_log("net: no shared episode matched; keeping the original campaign only");
        keep[0] = mpepisodes[0];
        nk = 1;
    }
    memcpy(mpepisodes, keep, sizeof(mpepisode_t) * nk);
    nummpepisodes = nk;
    plat_log("net: %d shared episodes in the lobby", nk);
}

/* ------------------------------------------------------------------ hooks */

static unsigned hook_time_ms(void) { return (unsigned)(plat_time_us() / 1000); }

static void hook_log(const char *fmt, ...)
{
    char buf[512];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    plat_log("%s", buf);
}

static unsigned hook_state_hash(void)
{
    unsigned h = 0x811c9dc5u;
    int p;
    h = fnv32(h, (unsigned)prndindex);
    h = fnv32(h, (unsigned)gametic);
    h = fnv32(h, (unsigned)gameaction);
    h = fnv32(h, (unsigned)gamemap);
    h = fnv32(h, (unsigned)netgame);
    for (p = 0; p < MAXPLAYERS; p++) {
        player_t *pl = &players[p];
        h = fnv32(h, (unsigned)playeringame[p] | ((unsigned)playerisbot[p] << 1));
        if (!mp_inlevel) continue;   /* outside a level the mobjs are freed memory */
        if (!playeringame[p] || !pl->mo || pl->mo == &emptymobj) continue;
        h = fnv32(h, (unsigned)pl->mo->x); h = fnv32(h, (unsigned)pl->mo->y); h = fnv32(h, (unsigned)pl->mo->z);
        h = fnv32(h, (unsigned)pl->mo->angle);
        h = fnv32(h, (unsigned)pl->mo->momx); h = fnv32(h, (unsigned)pl->mo->momy);
        h = fnv32(h, (unsigned)pl->health); h = fnv32(h, (unsigned)pl->armorpoints);
        h = fnv32(h, (unsigned)pl->readyweapon); h = fnv32(h, (unsigned)pl->frags);
        h = fnv32(h, (unsigned)pl->playerstate);
    }
    /* every 8th tic: every thing in the level */
    if (mp_inlevel && (net_current_tic() & 7) == 0 && mobjhead.next) {
        mobj_t *mo;
        int n = 0;
        for (mo = mobjhead.next; mo && mo != &mobjhead && n < 4096; mo = mo->next, n++) {
            h = fnv32(h, (unsigned)mo->type);
            h = fnv32(h, (unsigned)mo->x); h = fnv32(h, (unsigned)mo->y); h = fnv32(h, (unsigned)mo->z);
            h = fnv32(h, (unsigned)mo->health);
        }
        h = fnv32(h, (unsigned)n);
    }
    return h;
}

static void hook_tic_begin(int tic, int present, int prev)
{
    int s;
    if (!episodes_applied && nummpepisodes > 0) {
        apply_episodes();
        episodes_applied = 1;
    }
    gamepad_bit_pattern = (u8)present;
    if (tic == inject_desync_tic) {
        plat_log("net: TEST: injecting a desync at tic %d", tic);
        prndindex = (prndindex + 1) & 0xff;
    }
    /* a console that left: its player carries on as a bot, from this tic on every console */
    for (s = 1; s < MAXPLAYERS; s++) {
        if ((prev & (1 << s)) && !(present & (1 << s))) {
            plat_log("net: tic %d: slot %d left%s", tic, s, (MP_ACTIVE() && playeringame[s]) ? ", now a bot" : "");
            if (MP_ACTIVE() && playeringame[s]) playerisbot[s] = true;
        }
    }
}

void net_game_hooks(net_hooks_t *h)
{
    h->log = hook_log;
    h->time_ms = hook_time_ms;
    h->state_hash = hook_state_hash;
    h->tic_begin = hook_tic_begin;
}

/* ------------------------------------------------------------------ platform glue */

int net_game_active(void) { return net_state() == NET_RUNNING || net_state() == NET_ENDED; }

void net_game_begin(void)
{
    extern void x_pak_ram_only(void);
    I_LockstepTics = net_lockstep_tics;
    mp_localplayer = net_slot();
    if (mp_localplayer > 0 && mp_localplayer < MAXPLAYERS)
        mp_autorun[mp_localplayer] = mp_autorun[0];   /* this console's autorun (Bot Match player 1's) for its slot */
    gamepad_bit_pattern = (u8)net_present_mask();
    x_pak_ram_only();   /* identical empty Controller Pak on every console */
    plat_log("net: game begins, local player %d", mp_localplayer);
}

void net_game_inject_desync(int tic) { inject_desync_tic = tic; }

void net_game_set_botdrive(int on) { botdrive = on; bd_rng = 0x1234567u + (unsigned)net_slot() * 77u; }

/* PC harness: a random walker for the local human (never START, never the menu). Local input only. */
static unsigned bd_word(void)
{
    static int turn, hold;
    unsigned b = 0;
    int sx, sy;
    bd_rng = bd_rng * 1664525u + 1013904223u;
    if (--hold <= 0) { turn = (int)((bd_rng >> 24) % 5) - 2; hold = 10 + (int)((bd_rng >> 8) % 40); }
    sx = turn * 30;
    sy = 60;
    if (((bd_rng >> 12) & 7) == 0) b |= CONT_G;     /* fire */
    if (((bd_rng >> 16) & 31) == 0) b |= CONT_F;    /* use */
    if (((bd_rng >> 20) & 63) == 0) b |= CONT_A;    /* weapon */
    return (b << 16) | ((u32)(u8)(s8)sx << 8) | (u32)(u8)(s8)sy;
}

void net_game_frame(unsigned local_word)
{
    if (net_state() == NET_RUNNING && botdrive && mp_inlevel) local_word = bd_word();
    net_set_local_input(local_word);
    gamepad_bit_pattern = (u8)net_present_mask();
}
