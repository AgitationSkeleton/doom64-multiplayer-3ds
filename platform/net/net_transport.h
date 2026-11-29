/* net_transport.h - the datagram interface the lockstep layer (net_lockstep.c) needs.
 *
 * Implementations: net_udp.c (PC host build, the test harness) and platform/ctr/net_uds.c (3DS local wireless).
 * Datagrams are unreliable and unordered; the protocol copes with loss, duplication and reordering.
 * Node ids are chosen by the transport: the host is always node 0 for a guest; on the host every guest gets a
 * small positive id (stable for the session).
 */
#ifndef NET_TRANSPORT_H
#define NET_TRANSPORT_H

#define NET_BROADCAST   (-1)
#define NET_MAX_PACKET  1400

typedef struct net_transport {
    /* send one datagram to a node (host: a guest id or NET_BROADCAST; guest: 0 = the host) */
    int  (*send)(int node, const void *data, int len);
    /* receive one datagram if one is waiting: returns its length (0 = none), *node = sender */
    int  (*recv)(int *node, void *data, int max);
    void (*close)(void);
} net_transport_t;

#endif
