/*
 * net_uds.c - 3DS local wireless (UDS) transport for the lockstep layer (net_transport.h).
 *
 * The host creates a UDS network for up to 4 consoles; guests scan for beacons and connect as clients. All data goes
 * over one data channel. A guest talks only to the host (UDS node 1 = lockstep node 0); the host addresses guests by
 * their UDS node id (2..), or broadcasts. Beacon application data carries a magic, the protocol and build id and the
 * host's name, so the join list can show "incompatible" before connecting.
 * Lessons from PsyDoom 3DS (NetworkUds3DS.cpp): one bind context, nonblocking pulls, a fixed comm id and passphrase.
 */
#include <3ds.h>
#include <string.h>
#include <stdio.h>
#include <malloc.h>
#include "../net/net_transport.h"
#include "net_uds.h"

#define COMM_ID      0x4436344Du        /* "D64M" (was "D64S" before the rename to Doom 64 Multiplayer) */
#define DATA_CHANNEL 1
#define APPDATA_MAGIC 0x44363441u        /* "D64A" */

static const char passphrase[] = "doom64-multiplayer-3ds lockstep v1";

static int  uds_up, hosting, connected;
static udsBindContext bindctx;
static u8   scanbuf[0x4000];
static udsNetworkScanInfo *networks;
static size_t nnetworks;

typedef struct {
    u32 magic, proto, build;
    u8  players, started;
    char name[16];
} appdata_t;

static int t_send(int node, const void *data, int len)
{
    u16 dst;
    Result r;
    if (!connected) return 0;
    if (!hosting) dst = UDS_HOST_NETWORKNODEID;
    else dst = (node == NET_BROADCAST) ? UDS_BROADCAST_NETWORKNODEID : (u16)node;
    r = udsSendTo(dst, DATA_CHANNEL, UDS_SENDFLAG_Default, data, len);
    if (UDS_CHECK_SENDTO_FATALERROR(r)) return 0;
    return 1;
}

static int t_recv(int *node, void *data, int max)
{
    size_t actual = 0;
    u16 src = 0;
    if (!connected) return 0;
    if (R_FAILED(udsPullPacket(&bindctx, data, max, &actual, &src)) || actual == 0) return 0;
    if (!hosting) {
        if (src != UDS_HOST_NETWORKNODEID) return 0;
        *node = 0;
    } else {
        *node = src;
    }
    return (int)actual;
}

static void t_close(void) { net_uds_exit(); }

static net_transport_t uds_tp = { t_send, t_recv, t_close };

int net_uds_init(const char *name)
{
    Result r;
    if (uds_up) return 1;
    r = udsInit(0x3000, NULL);
    if (R_FAILED(r)) return 0;
    (void)name;
    uds_up = 1;
    return 1;
}

void net_uds_exit(void)
{
    if (!uds_up) return;
    if (connected) {
        if (hosting) udsDestroyNetwork(); else udsDisconnectNetwork();
        udsUnbind(&bindctx);
    }
    connected = 0;
    udsExit();
    uds_up = 0;
}

net_transport_t *net_uds_host(const char *name, unsigned build_id, int proto)
{
    udsNetworkStruct net;
    appdata_t ad;
    Result r;
    if (!uds_up) return NULL;
    udsGenerateDefaultNetworkStruct(&net, COMM_ID, 0, 4);
    r = udsCreateNetwork(&net, passphrase, sizeof(passphrase), &bindctx, DATA_CHANNEL, UDS_DEFAULT_RECVBUFSIZE);
    if (R_FAILED(r)) return NULL;
    memset(&ad, 0, sizeof(ad));
    ad.magic = APPDATA_MAGIC; ad.proto = proto; ad.build = build_id; ad.players = 1;
    strncpy(ad.name, name, 15);
    udsSetApplicationData(&ad, sizeof(ad));
    hosting = 1;
    connected = 1;
    return &uds_tp;
}

void net_uds_host_update(int players, int started)
{
    appdata_t ad;
    size_t actual;
    if (!hosting || !connected) return;
    if (R_FAILED(udsGetApplicationData(&ad, sizeof(ad), &actual)) || actual != sizeof(ad)) return;
    ad.players = (u8)players;
    ad.started = (u8)started;
    udsSetApplicationData(&ad, sizeof(ad));
    if (started) udsSetNewConnectionsBlocked(true, true, false);
}

int net_uds_scan(net_uds_host_t *out, int max, unsigned build_id, int proto)
{
    size_t i;
    int n = 0;
    networks = NULL;
    nnetworks = 0;
    if (!uds_up) return 0;
    memset(scanbuf, 0, sizeof(scanbuf));
    if (R_FAILED(udsScanBeacons(scanbuf, sizeof(scanbuf), &networks, &nnetworks, COMM_ID, 0, NULL, false))) return 0;
    for (i = 0; i < nnetworks && n < max; i++) {
        appdata_t ad;
        size_t actual = 0;
        memset(&ad, 0, sizeof(ad));
        udsGetNetworkStructApplicationData(&networks[i].network, &ad, sizeof(ad), &actual);
        if (actual != sizeof(ad) || ad.magic != APPDATA_MAGIC) continue;
        memset(&out[n], 0, sizeof(out[n]));
        memcpy(out[n].name, ad.name, 15);
        out[n].players = ad.players;
        out[n].started = ad.started;
        out[n].compatible = (ad.build == build_id && (int)ad.proto == proto);
        out[n].index = (int)i;
        n++;
    }
    return n;
}

net_transport_t *net_uds_join(int index)
{
    Result r;
    if (!uds_up || !networks || index < 0 || (size_t)index >= nnetworks) return NULL;
    r = udsConnectNetwork(&networks[index].network, passphrase, sizeof(passphrase), &bindctx, UDS_BROADCAST_NETWORKNODEID,
                          UDSCONTYPE_Client, DATA_CHANNEL, UDS_DEFAULT_RECVBUFSIZE);
    if (R_FAILED(r)) return NULL;
    hosting = 0;
    connected = 1;
    return &uds_tp;
}
