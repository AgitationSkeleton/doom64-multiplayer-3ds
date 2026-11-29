/*
 * net_udp.c - UDP transport for the PC host build: the lockstep test harness (plan 5.7, milestone T1).
 * The host binds a port; guests send to it. Several instances can run on one PC (127.0.0.1).
 */
#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
typedef int socklen_t;
#else
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <unistd.h>
#include <fcntl.h>
#define closesocket close
#endif
#include <string.h>
#include <stdio.h>
#include <stdlib.h>
#include "net_transport.h"
#include "net_udp.h"

#define MAX_PEERS 8

static int sock = -1;
static int hosting;
static struct sockaddr_in host_addr;
static struct sockaddr_in peers[MAX_PEERS + 1];   /* index = node id (1..) */
static int npeers;

static int udp_send(int node, const void *data, int len)
{
    int i;
    if (sock < 0) return 0;
    if (!hosting) return sendto(sock, (const char *)data, len, 0, (struct sockaddr *)&host_addr, sizeof(host_addr)) == len;
    if (node == NET_BROADCAST) {
        for (i = 1; i <= npeers; i++)
            sendto(sock, (const char *)data, len, 0, (struct sockaddr *)&peers[i], sizeof(peers[i]));
        return 1;
    }
    if (node < 1 || node > npeers) return 0;
    return sendto(sock, (const char *)data, len, 0, (struct sockaddr *)&peers[node], sizeof(peers[node])) == len;
}

static int udp_recv(int *node, void *data, int max)
{
    struct sockaddr_in from;
    socklen_t fl = sizeof(from);
    int n, i;
    for (;;) {
        n = recvfrom(sock, (char *)data, max, 0, (struct sockaddr *)&from, &fl);
        if (n <= 0) return 0;
        if (!hosting) { *node = 0; return n; }
        for (i = 1; i <= npeers; i++)
            if (peers[i].sin_addr.s_addr == from.sin_addr.s_addr && peers[i].sin_port == from.sin_port) break;
        if (i > npeers) {
            if (npeers == MAX_PEERS) continue;
            peers[++npeers] = from;
            i = npeers;
        }
        *node = i;
        return n;
    }
}

static void udp_close(void)
{
    if (sock >= 0) closesocket(sock);
    sock = -1;
}

static net_transport_t udp_tp = { udp_send, udp_recv, udp_close };

static int open_socket(int port)
{
    struct sockaddr_in a;
#ifdef _WIN32
    WSADATA w;
    u_long nb = 1;
    WSAStartup(MAKEWORD(2, 2), &w);
#endif
    sock = (int)socket(AF_INET, SOCK_DGRAM, 0);
    if (sock < 0) return 0;
    memset(&a, 0, sizeof(a));
    a.sin_family = AF_INET;
    a.sin_addr.s_addr = htonl(INADDR_ANY);
    a.sin_port = htons((unsigned short)port);
    if (bind(sock, (struct sockaddr *)&a, sizeof(a)) != 0) { udp_close(); return 0; }
#ifdef _WIN32
    ioctlsocket(sock, FIONBIO, &nb);
#else
    fcntl(sock, F_SETFL, O_NONBLOCK);
#endif
    return 1;
}

net_transport_t *net_udp_host(int port)
{
    hosting = 1;
    return open_socket(port) ? &udp_tp : NULL;
}

net_transport_t *net_udp_join(const char *ip, int port)
{
    hosting = 0;
    if (!open_socket(0)) return NULL;
    memset(&host_addr, 0, sizeof(host_addr));
    host_addr.sin_family = AF_INET;
    host_addr.sin_addr.s_addr = inet_addr(ip);
    host_addr.sin_port = htons((unsigned short)port);
    return &udp_tp;
}
