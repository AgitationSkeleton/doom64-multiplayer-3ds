/* net_uds.h - 3DS local wireless transport */
#ifndef NET_UDS_H
#define NET_UDS_H

#include "../net/net_transport.h"

typedef struct {
    char name[16];
    int  players, started, compatible, index;
} net_uds_host_t;

int  net_uds_init(const char *name);
void net_uds_exit(void);
net_transport_t *net_uds_host(const char *name, unsigned build_id, int proto);
void net_uds_host_update(int players, int started);
int  net_uds_scan(net_uds_host_t *out, int max, unsigned build_id, int proto);
net_transport_t *net_uds_join(int index);

#endif
