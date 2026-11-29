/*
 * c_netlog.c - the run's log over Wi-Fi, and a crash handler that reports where the game died.
 *
 * Every log line (plat_log, launch steps) is kept in a 256 KB ring from the first line of the run. When the console is
 * connected to an access point, a TCP server on port 5064 hands that backlog to whoever connects, then each new line
 * as it is written. The PC side is tools/logrelay.py: it finds the console on the local network by itself (it
 * connects out, so Windows asks no firewall question), saves the stream under logs/realhw/ and resolves crash
 * addresses against the matching build/3ds/d64mp-<build>.elf.
 *
 * Local wireless (UDS) and an access point connection cannot be up at the same time: netlog_suspend() closes the
 * sockets before a lobby starts; lines keep going to the ring and the SD log.
 *
 * The crash handler (netlog_install_crash_handler, per thread) catches data/prefetch aborts and undefined
 * instructions, writes the registers and the code addresses found on the stack to the log (SD, launch.log and the
 * socket, which it keeps flushing for a few seconds) and then waits for START. Luma3DS crash dumps still work as a
 * fallback if it never runs.
 */
#include <3ds.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <malloc.h>
#include <errno.h>
#include <fcntl.h>
#include <unistd.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include "../common/plat.h"
#include "c_ctr.h"

#define RING_BYTES   (256 * 1024)
#define SOC_BYTES    0x40000
#define LOG_PORT     5064

static char ring[RING_BYTES];
static u64 ring_head;               /* total bytes ever written; ring position = head % RING_BYTES */
static u64 sent;                    /* client: bytes of the ring already sent */
static u32 *soc_buf;
static int soc_up, lsock = -1, csock = -1;
static u32 my_ip;
static int suspended;
static LightLock lk;
static int lk_init;

static void lock(void)   { if (!lk_init) { LightLock_Init(&lk); lk_init = 1; } LightLock_Lock(&lk); }
static void unlock(void) { LightLock_Unlock(&lk); }

const char *netlog_address(void)
{
    static char s[32];
    if (!soc_up || !my_ip) return NULL;
    snprintf(s, sizeof(s), "%lu.%lu.%lu.%lu:%d", my_ip & 255, (my_ip >> 8) & 255, (my_ip >> 16) & 255, my_ip >> 24, LOG_PORT);
    return s;
}

static void drop_client(void)
{
    if (csock >= 0) { closesocket(csock); csock = -1; }
}

/* send what the client has not had yet; never blocks */
static void flush_locked(void)
{
    if (csock < 0) return;
    if (ring_head - sent > RING_BYTES) {
        /* the client fell so far behind that the ring wrapped over it: note the gap and skip ahead */
        static const char gap[] = "\n[netlog: lines lost here, the client fell behind]\n";
        send(csock, gap, sizeof(gap) - 1, 0);
        sent = ring_head - RING_BYTES / 2;
    }
    while (sent < ring_head) {
        u32 pos = (u32)(sent % RING_BYTES);
        u32 n = (u32)(ring_head - sent);
        int r;
        if (n > RING_BYTES - pos) n = RING_BYTES - pos;
        if (n > 8192) n = 8192;
        r = send(csock, ring + pos, n, 0);
        if (r > 0) { sent += r; continue; }
        if (r < 0 && (errno == EAGAIN || errno == EWOULDBLOCK)) return;
        drop_client();
        return;
    }
}

void netlog_write(const char *line)
{
    u32 n = strlen(line), i;
    lock();
    for (i = 0; i < n; i++) ring[(ring_head + i) % RING_BYTES] = line[i];
    ring_head += n;
    ring[ring_head % RING_BYTES] = '\n';
    ring_head++;
    flush_locked();
    unlock();
}

void netlog_poll(void)
{
    static int retry;
    if (!soc_up && !suspended && ++retry >= 300) { retry = 0; netlog_init(); }   /* Wi-Fi back after local wireless */
    if (!soc_up || lsock < 0) return;
    lock();
    {
        struct sockaddr_in a;
        socklen_t al = sizeof(a);
        int s = accept(lsock, (struct sockaddr *)&a, &al);
        if (s >= 0) {
            char hello[160];
            drop_client();                          /* one listener at a time: the newest wins */
            csock = s;
            fcntl(csock, F_SETFL, fcntl(csock, F_GETFL, 0) | O_NONBLOCK);
            sent = ring_head > RING_BYTES ? ring_head - RING_BYTES : 0;
            snprintf(hello, sizeof(hello), "[netlog: connected; %llu bytes of backlog follow]\n",
                     (unsigned long long)(ring_head - sent));
            send(csock, hello, strlen(hello), 0);
        }
    }
    flush_locked();
    unlock();
}

int netlog_init(void)
{
    struct sockaddr_in a;
    char m[96];
#ifndef DEVTOOLS
    (void)a; (void)m;
    return 0;            /* release builds: no log server on the network (the log stays on the SD card) */
#endif
    if (soc_up || suspended) return soc_up;
    soc_buf = (u32 *)memalign(0x1000, SOC_BYTES);
    if (!soc_buf) { ctr_launch_step("netlog: no memory for sockets"); return 0; }
    if (R_FAILED(socInit(soc_buf, SOC_BYTES))) { free(soc_buf); soc_buf = NULL; ctr_launch_step("netlog: socInit failed"); return 0; }
    soc_up = 1;
    my_ip = (u32)gethostid();
    if (!my_ip) {
        plat_log("netlog: no Wi-Fi connection, log is on the SD card only");
        socExit(); free(soc_buf); soc_buf = NULL; soc_up = 0;
        return 0;
    }
    lsock = socket(AF_INET, SOCK_STREAM, 0);
    if (lsock < 0) { plat_log("netlog: socket() failed (%d)", errno); return 0; }
    memset(&a, 0, sizeof(a));
    a.sin_family = AF_INET;
    a.sin_port = htons(LOG_PORT);
    a.sin_addr.s_addr = INADDR_ANY;
    if (bind(lsock, (struct sockaddr *)&a, sizeof(a)) < 0 || listen(lsock, 2) < 0) {
        plat_log("netlog: bind/listen failed (%d)", errno);
        closesocket(lsock); lsock = -1;
        return 0;
    }
    fcntl(lsock, F_SETFL, fcntl(lsock, F_GETFL, 0) | O_NONBLOCK);
    snprintf(m, sizeof(m), "netlog: listening on %s (tools/logrelay.py)", netlog_address());
    ctr_launch_step(m);
    plat_log("%s", m);
    return 1;
}

/* before local wireless: Wi-Fi goes down, so close cleanly (lines stay in the ring and the SD log) */
void netlog_suspend(void)
{
    if (!soc_up) { suspended = 1; return; }
    plat_log("netlog: closing for local wireless");
    lock();
    flush_locked();
    drop_client();
    if (lsock >= 0) { closesocket(lsock); lsock = -1; }
    socExit();
    free(soc_buf); soc_buf = NULL;
    soc_up = 0;
    suspended = 1;
    unlock();
}

void netlog_resume(void)
{
    suspended = 0;                  /* netlog_poll retries netlog_init until Wi-Fi is connected again */
}

void netlog_exit(void)
{
    if (!soc_up) return;
    lock();
    flush_locked();
    drop_client();
    if (lsock >= 0) { closesocket(lsock); lsock = -1; }
    socExit();
    soc_up = 0;
    unlock();
}

/* ------------------------------------------------------------------ crash handler */

extern char __etext[] __attribute__((weak));
static u8 crash_stack[0x4000] __attribute__((aligned(8)));

static int code_addr(u32 v)
{
    u32 lo = 0x00100000, hi = __etext ? (u32)__etext : 0x00800000;
    return v >= lo && v < hi;
}

static void crash_handler(ERRF_ExceptionInfo *e, CpuRegisters *r)
{
    static const char *names[] = { "prefetch abort", "data abort", "undefined instruction", "VFP exception" };
    char line[256];
    u32 *sp = (u32 *)r->sp;
    int i, n;
    u64 t0;

    /* the lock may be held by the faulting thread: take it over */
    lk_init = 0;
    snprintf(line, sizeof(line), "CRASH: %s  pc=%08lx lr=%08lx sp=%08lx far=%08lx fsr=%08lx cpsr=%08lx",
             (u32)e->type < 4 ? names[e->type] : "exception", r->pc, r->lr, r->sp, e->far, e->fsr, r->cpsr);
    plat_log("%s", line);
    ctr_launch_step(line);
    for (i = 0; i < 13; i += 4) {
        snprintf(line, sizeof(line), "CRASH: r%d-r%d %08lx %08lx %08lx %08lx", i, i + 3 > 12 ? 12 : i + 3, r->r[i],
                 i + 1 < 13 ? r->r[i + 1] : 0, i + 2 < 13 ? r->r[i + 2] : 0, i + 3 < 13 ? r->r[i + 3] : 0);
        plat_log("%s", line);
    }
    /* return addresses on the stack (a rough backtrace): words that point into the code */
    n = 0;
    snprintf(line, sizeof(line), "CRASH: stack");
    if ((u32)sp >= 0x08000000 && (u32)sp < 0x10000000 && !((u32)sp & 3)) {
        for (i = 0; i < 1024 && n < 24; i++) {
            u32 v = sp[i];
            if (code_addr(v)) {
                snprintf(line + strlen(line), sizeof(line) - strlen(line), " %08lx", v);
                if (++n % 8 == 0) { plat_log("%s", line); snprintf(line, sizeof(line), "CRASH: stack"); }
            }
        }
    }
    if (n % 8) plat_log("%s", line);
    plat_log("CRASH: end (send d64mp.log and launch.log if the relay was not running)");
    ctr_launch_step("CRASH: details in d64mp.log");
    /* keep the relay going for a while so the lines get out, then wait for START */
    t0 = svcGetSystemTick();
    while (svcGetSystemTick() - t0 < 4ull * SYSCLOCK_ARM11) { netlog_poll(); svcSleepThread(50000000ll); }
    for (;;) {
        hidScanInput();
        if (hidKeysDown() & KEY_START) break;
        netlog_poll();
        svcSleepThread(50000000ll);
    }
    svcExitProcess();
}

void netlog_install_crash_handler(void)
{
    threadOnException(crash_handler, crash_stack + sizeof(crash_stack), WRITE_DATA_TO_HANDLER_STACK);
}

/* Send a file (a screenshot) to the connected log client, in stream order after the log lines so far:
   a line "[BLOB name size]" then the raw bytes. Blocks until sent (debug use only). Returns 1 if sent. */
int netlog_send_blob(const char *name, const void *data, int size)
{
    char hdr[96];
    const char *p = (const char *)data;
    int left = size, ok = 1;
    if (!soc_up || csock < 0) return 0;
    lock();
    fcntl(csock, F_SETFL, fcntl(csock, F_GETFL, 0) & ~O_NONBLOCK);
    while (sent < ring_head && csock >= 0) {
        u32 pos = (u32)(sent % RING_BYTES), n = (u32)(ring_head - sent);
        int r;
        if (n > RING_BYTES - pos) n = RING_BYTES - pos;
        r = send(csock, ring + pos, n, 0);
        if (r <= 0) { ok = 0; break; }
        sent += r;
    }
    snprintf(hdr, sizeof(hdr), "\n[BLOB %s %d]\n", name, size);
    if (ok && send(csock, hdr, strlen(hdr), 0) <= 0) ok = 0;
    while (ok && left > 0) {
        int r = send(csock, p, left > 16384 ? 16384 : left, 0);
        if (r <= 0) { ok = 0; break; }
        p += r; left -= r;
    }
    if (csock >= 0) fcntl(csock, F_SETFL, fcntl(csock, F_GETFL, 0) | O_NONBLOCK);
    if (!ok) drop_client();
    unlock();
    return ok;
}
