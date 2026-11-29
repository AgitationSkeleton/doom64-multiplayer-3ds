/* net_udp.h - UDP transport (PC harness) */
#ifndef NET_UDP_H
#define NET_UDP_H

#include "net_transport.h"

net_transport_t *net_udp_host(int port);
net_transport_t *net_udp_join(const char *ip, int port);

#endif
