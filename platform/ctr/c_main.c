/*
 * c_main.c - Nintendo 3DS target: entry point, logging, clock, files, pads, the local-wireless lobby, presenting.
 *
 * Screens (T2): the top screen shows the game through citro3d (c_gfx.c); the bottom screen is a text console with
 * the lobby, status and log lines. The bottom-screen automap/touch HUD is milestone T5.
 *
 * Files: data is looked for in sdmc:/3ds/doom64mp/data/ first, then romfs:/data/ (full builds embed it). Saves and
 * logs live in sdmc:/3ds/doom64mp/ (works the same for .3dsx and .cia; plan 2.6). Builds from before the rename to
 * "Doom 64 Multiplayer" used sdmc:/3ds/doom64ss/: migrate_old_root() moves it over on the first start.
 *   launch.log   every start-up step, the file opened and closed each time (PsyDoom 3DS "Startup Diagnostics")
 *   d64mp.log    the run's log
 * Test hooks for emulators, where input cannot be injected (memory note no-input-automation):
 *   input.txt    scripted pad input, platform/common/x_input_script.c format; also picks "Play alone" in the lobby
 *   shots.txt    one frame number per line: those frames are saved as shots/fNNNNN.bmp
 *   autonet.txt  "host N" or "join": run the lobby without input (host starts once N consoles are in)
 */
#include <3ds.h>
#include <citro3d.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>
#include <sys/stat.h>
#include <dirent.h>
#include <malloc.h>
#include "../common/plat.h"
#include "../common/x_platform.h"
#include "../common/x_input_script.h"
#include "../common/gfx_backend.h"
#include "../common/gbi_tex.h"
#include "../net/net_game.h"
#include "c_ctr.h"
#include "net_uds.h"

/* memory (PsyDoom 3DS lessons): explicit linear heap, 1 MiB stack */
u32 __ctru_linear_heap_size = 24 * 1024 * 1024;
u32 __stacksize__ = 1024 * 1024;

#ifndef BUILD_ID
#define BUILD_ID "dev"
#endif

char ctr_root[] = "sdmc:/3ds/doom64mp";
static const char old_root[] = "sdmc:/3ds/doom64ss";   /* builds named "Doom 64 Splitscreen" */
static char migrate_note[160];                        /* migrate_old_root() result, logged once the log is open */
int  ctr_is_new3ds;
static int ctr_greenblood;            /* Display > Blood (controls.ini blood=red|green) */

static FILE *logfp;
static PrintConsole con;
static int con_quiet = 1;          /* the bottom screen shows only fatal errors (the log goes to the SD card and the relay) */
static int frame_no;
static int shot_frames[64], nshots;
static char data_dir[64];
static RecursiveLock plat_rl;
static u64 tick0;
static int app_quit;

/* ------------------------------------------------------------------ log */

void ctr_launch_step(const char *msg)
{
    char path[96];
    FILE *f;
    snprintf(path, sizeof(path), "%s/launch.log", ctr_root);
    f = fopen(path, "a");
    if (!f) f = fopen(path, "w");   /* (some SD implementations refuse "a" on a missing file) */
    {
        char l[300];
        snprintf(l, sizeof(l), "launch: %s", msg);
        netlog_write(l);
    }
    if (!f) return;
    fprintf(f, "%s\n", msg);
    fflush(f);
    fclose(f);
}

void plat_log(const char *fmt, ...)
{
    char buf[512];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    if (logfp) { fprintf(logfp, "[%6d] %s\n", frame_no, buf); fflush(logfp); }
    {
        char l[540];
        snprintf(l, sizeof(l), "[%6d] %s", frame_no, buf);
        netlog_write(l);
    }
    if (ctr_bottom_owned) return;
    if (!con_quiet || strncmp(buf, "net:", 4) == 0 || strstr(buf, "FATAL") || strstr(buf, "I_Error")) {
        buf[39 * 3] = 0;
        printf("%s\n", buf);
    }
}

static void wait_start_and_exit(void)
{
    printf("\nPress START to exit.\n");
    while (aptMainLoop()) {
        hidScanInput();
        if (hidKeysDown() & KEY_START) break;
        netlog_poll();
        gspWaitForVBlank();
    }
    net_shutdown();
    netlog_exit();
    ctr_audio_exit();
    if (logfp) fclose(logfp);
    gfxExit();
    exit(0);
}

void plat_fatal(const char *msg)
{
    char line[300];
    snprintf(line, sizeof(line), "FATAL: %s", msg);
    ctr_launch_step(line);
    con_quiet = 0;
    ctr_gfx_release_bottom();
    consoleInit(GFX_BOTTOM, &con);
    plat_log("%s", line);
    consoleSelect(&con);
    printf("\x1b[31m%s\x1b[0m\n", msg);
    wait_start_and_exit();
}

/* ------------------------------------------------------------------ clock, lock */

u64 plat_time_us(void)
{
    u64 t = svcGetSystemTick() - tick0;
    return (t / SYSCLOCK_ARM11) * 1000000ull + (t % SYSCLOCK_ARM11) * 1000000ull / SYSCLOCK_ARM11;
}

void plat_sleep_us(u32 us) { svcSleepThread((s64)us * 1000); }
void plat_lock(void) { RecursiveLock_Lock(&plat_rl); }
void plat_unlock(void) { RecursiveLock_Unlock(&plat_rl); }
void plat_init(void) { }
void plat_shutdown(void) { }

/* ------------------------------------------------------------------ files */

static void mkdirs(void)
{
    char p[96];
    mkdir("sdmc:/3ds", 0777);
    mkdir(ctr_root, 0777);
    snprintf(p, sizeof(p), "%s/saves", ctr_root); mkdir(p, 0777);
    snprintf(p, sizeof(p), "%s/shots", ctr_root); mkdir(p, 0777);
    snprintf(p, sizeof(p), "%s/logs", ctr_root); mkdir(p, 0777);
}

static void *load_path(const char *path, int *size)
{
    FILE *f = fopen(path, "rb");
    long n;
    void *buf;
    if (!f) return NULL;
    fseek(f, 0, SEEK_END);
    n = ftell(f);
    fseek(f, 0, SEEK_SET);
    buf = malloc(n ? n : 1);
    if (!buf) { fclose(f); plat_log("out of memory loading %s (%ld bytes)", path, n); return NULL; }
    if (fread(buf, 1, n, f) != (size_t)n) { fclose(f); free(buf); return NULL; }
    fclose(f);
    *size = (int)n;
    return buf;
}

void *plat_load_file(const char *name, int *size)
{
    char path[160];
    if (strncmp(name, "save:", 5) == 0) {
        snprintf(path, sizeof(path), "%s/saves/%s", ctr_root, name + 5);
        return load_path(path, size);
    }
    snprintf(path, sizeof(path), "%s/%s", data_dir, name);
    return load_path(path, size);
}

int plat_save_file(const char *name, const void *data, int size)
{
    char path[160], tmp[168];
    FILE *f;
    if (strncmp(name, "save:", 5) == 0) name += 5;
    snprintf(path, sizeof(path), "%s/saves/%s", ctr_root, name);
    snprintf(tmp, sizeof(tmp), "%s.tmp", path);
    f = fopen(tmp, "wb");
    if (!f) return 0;
    if (fwrite(data, 1, size, f) != (size_t)size) { fclose(f); return 0; }
    fflush(f);
    fclose(f);
    remove(path);
    return rename(tmp, path) == 0;
}

static int file_exists(const char *p) { struct stat st; return stat(p, &st) == 0; }

/* ------------------------------------------------------------------ old save folder */

static int copy_file(const char *src, const char *dst)
{
    static u8 buf[16384];
    FILE *in = fopen(src, "rb"), *out;
    size_t n;
    int ok = 1;
    if (!in) return 0;
    out = fopen(dst, "wb");
    if (!out) { fclose(in); return 0; }
    while ((n = fread(buf, 1, sizeof(buf), in)) > 0)
        if (fwrite(buf, 1, n, out) != n) { ok = 0; break; }
    fclose(in);
    if (fclose(out)) ok = 0;
    if (!ok) remove(dst);
    return ok;
}

/* copy a folder tree, never overwriting a file that already exists; returns the number of failures */
static int copy_tree(const char *src, const char *dst, int depth)
{
    char s[256], t[256];
    struct dirent *e;
    struct stat st;
    int fails = 0;
    DIR *d;
    mkdir(dst, 0777);
    if (depth > 4 || !(d = opendir(src))) return 1;
    while ((e = readdir(d)) != NULL) {
        if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..")) continue;
        if (snprintf(s, sizeof(s), "%s/%s", src, e->d_name) >= (int)sizeof(s) ||
            snprintf(t, sizeof(t), "%s/%s", dst, e->d_name) >= (int)sizeof(t)) { fails++; continue; }
        if (stat(s, &st)) { fails++; continue; }
        if (S_ISDIR(st.st_mode)) fails += copy_tree(s, t, depth + 1);
        else if (!file_exists(t) && !copy_file(s, t)) fails++;
    }
    closedir(d);
    return fails;
}

/* Builds named "Doom 64 Splitscreen" kept saves, controls.ini and SD data in sdmc:/3ds/doom64ss. Runs before anything
   is created in the new folder: when that does not exist yet, the old folder is simply renamed (one SD operation, so
   nothing is duplicated). If the new folder already exists (e.g. a tester made data/ there first), the old files are
   copied in without overwriting anything, and the old folder is kept with a marker file so this happens only once.
   Nothing is ever deleted. */
static void migrate_old_root(void)
{
    char marker[96];
    struct stat st;
    int fails;
    if (stat(old_root, &st) || !S_ISDIR(st.st_mode)) return;
    snprintf(marker, sizeof(marker), "%s/MOVED_TO_doom64mp.txt", old_root);
    if (file_exists(marker)) return;
    mkdir("sdmc:/3ds", 0777);
    if (stat(ctr_root, &st) && rename(old_root, ctr_root) == 0) {
        snprintf(migrate_note, sizeof(migrate_note), "migrated: moved %s to %s", old_root, ctr_root);
        return;
    }
    fails = copy_tree(old_root, ctr_root, 0);
    if (fails == 0) {
        FILE *f = fopen(marker, "w");
        if (f) { fprintf(f, "Copied to %s by Doom 64 Multiplayer. This folder can be deleted.\n", ctr_root); fclose(f); }
    }
    snprintf(migrate_note, sizeof(migrate_note), "migrated: copied %s to %s (%d failed; old folder kept)",
             old_root, ctr_root, fails);
}

static char *read_text(const char *name)
{
    char path[128];
    int size;
    char *t, *raw;
    snprintf(path, sizeof(path), "%s/%s", ctr_root, name);
    raw = (char *)load_path(path, &size);
    if (!raw) return NULL;
    t = (char *)malloc(size + 1);
    memcpy(t, raw, size);
    t[size] = 0;
    free(raw);
    return t;
}

/* test-hook files on the SD card (input scripts, screenshot frames, self tests...): read only in builds made with
   TESTHOOKS (dev and screenshot builds; release builds ignore them) */
static char *read_test(const char *name)
{
#ifdef TESTHOOKS
    return read_text(name);
#else
    (void)name;
    return NULL;
#endif
}

/* ------------------------------------------------------------------ video */

void plat_video_rect(int *out_w, int *out_h, int *gx, int *gy, int *gw, int *gh)
{
    *out_w = 400; *out_h = 240; *gx = 40; *gy = 0; *gw = 320; *gh = 240;
}

static void save_bmp_rgb(const char *path, const u8 *rgb, int w, int h)
{
    FILE *f = fopen(path, "wb");
    u8 hd[54];
    int y, x;
    u32 v;
    if (!f) return;
    memset(hd, 0, 54);
    hd[0] = 'B'; hd[1] = 'M';
    v = 54 + w * h * 3; memcpy(hd + 2, &v, 4);
    v = 54; memcpy(hd + 10, &v, 4);
    v = 40; memcpy(hd + 14, &v, 4);
    v = w; memcpy(hd + 18, &v, 4);
    v = h; memcpy(hd + 22, &v, 4);
    hd[26] = 1; hd[28] = 24;
    fwrite(hd, 1, 54, f);
    for (y = h - 1; y >= 0; y--) {
        static u8 row[400 * 3];
        for (x = 0; x < w; x++) {
            row[x * 3 + 0] = rgb[(y * w + x) * 3 + 2];
            row[x * 3 + 1] = rgb[(y * w + x) * 3 + 1];
            row[x * 3 + 2] = rgb[(y * w + x) * 3 + 0];
        }
        fwrite(row, 1, w * 3, f);
    }
    fclose(f);
}

static void save_bmp(const char *path, const u8 *rgba)
{
    FILE *f = fopen(path, "wb");
    u8 h[54];
    int y, x;
    u32 v;
    if (!f) return;
    memset(h, 0, 54);
    h[0] = 'B'; h[1] = 'M';
    v = 54 + 320 * 240 * 3; memcpy(h + 2, &v, 4);
    v = 54; memcpy(h + 10, &v, 4);
    v = 40; memcpy(h + 14, &v, 4);
    v = 320; memcpy(h + 18, &v, 4);
    v = 240; memcpy(h + 22, &v, 4);
    h[26] = 1; h[28] = 24;
    fwrite(h, 1, 54, f);
    for (y = 239; y >= 0; y--) {
        u8 row[320 * 3];
        for (x = 0; x < 320; x++) {
            row[x * 3 + 0] = rgba[(y * 320 + x) * 4 + 2];
            row[x * 3 + 1] = rgba[(y * 320 + x) * 4 + 1];
            row[x * 3 + 2] = rgba[(y * 320 + x) * 4 + 0];
        }
        fwrite(row, 1, sizeof(row), f);
    }
    fclose(f);
}

/* bottom-screen status panel (the automap/touch HUD there is milestone T5): refreshed twice a second, cheap */
static void status_panel(void)
{
    extern float x_ema_game, x_ema_gbi, x_ema_present, x_ema_frame;
    extern int x_frame_mode;
    int uploads, cached;
    if ((frame_no % 15) != 0) return;
    gtex_stats(&uploads, &cached);
    consoleSelect(&con);
    printf("[22;0H[2K[33m%2.0f fps[0m game %4.1f gbi %4.1f wait %4.1f",
           x_ema_frame > 0 ? 1000.0f / x_ema_frame : 0.0f, x_ema_game, x_ema_gbi, x_ema_present);
    printf("[23;0H[2Ktex %4d KB %3d cached  lin %5d KB  snd %d", ctr_gfx_tex_bytes() / 1024, cached,
           (int)(linearSpaceFree() / 1024), ctr_audio_underruns());
    if (net_state() != NET_OFF) {
        net_stats_t ns;
        net_get_stats(&ns);
        printf("[24;0H[2K[36mP%d[0m tic %d d%d rtt %d/%d/%d wait %d", net_slot() + 1, ns.executed,
               net_input_delay(), ns.rtt_ms[1], ns.rtt_ms[2], ns.rtt_ms[3], ns.waits);
    } else {
        printf("[24;0H[2K%s 3DS  %s", ctr_is_new3ds ? "New" : "Old", x_frame_mode == 2 ? "30/60 auto" : "30 fps");
    }
}

volatile int ctr_presented;

/* a 24-bit BMP of an RGB image, in memory (screenshots over the log relay) */
static u8 *bmp_encode(const u8 *rgb, int w, int h, int *len)
{
    int row = (w * 3 + 3) & ~3, y, x;
    u32 v;
    u8 *b = (u8 *)malloc(54 + row * h);
    if (!b) return NULL;
    memset(b, 0, 54 + row * h);
    b[0] = 'B'; b[1] = 'M';
    v = 54 + row * h; memcpy(b + 2, &v, 4);
    v = 54; memcpy(b + 10, &v, 4);
    v = 40; memcpy(b + 14, &v, 4);
    v = w; memcpy(b + 18, &v, 4);
    v = h; memcpy(b + 22, &v, 4);
    b[26] = 1; b[28] = 24;
    for (y = 0; y < h; y++)
        for (x = 0; x < w; x++) {
            const u8 *s = rgb + ((h - 1 - y) * w + x) * 3;
            u8 *d = b + 54 + y * row + x * 3;
            d[0] = s[2]; d[1] = s[1]; d[2] = s[0];
        }
    *len = 54 + row * h;
    return b;
}

/* L+R+SELECT: both screens as displayed, to the log relay (tools/logrelay.py saves them) and to shots/ */
static void capture_screens(void)
{
    static u8 top[400 * 240 * 3], bot[320 * 240 * 3];
    char path[96];
    u8 *b;
    int n, sent = 0;
    ctr_gfx_grab_screen(top);
    ctr_gfx_grab_bottom(bot);
    if ((b = bmp_encode(top, 400, 240, &n))) {
        sent += netlog_send_blob("top.bmp", b, n);
        snprintf(path, sizeof(path), "%s/shots/top%05d.bmp", ctr_root, frame_no);
        save_bmp_rgb(path, top, 400, 240);
        free(b);
    }
    if (ctr_gfx_grab_right(top) && (b = bmp_encode(top, 400, 240, &n))) {
        netlog_send_blob("right.bmp", b, n);      /* the right eye (3D slider up) */
        snprintf(path, sizeof(path), "%s/shots/right%05d.bmp", ctr_root, frame_no);
        save_bmp_rgb(path, top, 400, 240);
        free(b);
    }
    if ((b = bmp_encode(bot, 320, 240, &n))) {
        sent += netlog_send_blob("bottom.bmp", b, n);
        snprintf(path, sizeof(path), "%s/shots/bot%05d.bmp", ctr_root, frame_no);
        save_bmp_rgb(path, bot, 320, 240);
        free(b);
    }
    plat_log("screenshot (frame %d): %s", frame_no, sent == 2 ? "sent to the log relay" : "saved to shots/ only");
}

void plat_present(void)
{
    int i;
    x_touch_frame_end();
    ctr_where = "present";
    ctr_gfx_present();
    ctr_presented++;
#ifdef DEVTOOLS
    if (ctr_capture_req) { ctr_capture_req = 0; capture_screens(); }
    if (ctr_record_req) { ctr_record_req = 0; ctr_audio_record_start(); plat_log("audio: recording 8 s"); }
    {
        int n;
        u8 *w = ctr_audio_record_take(&n);
        if (w) { plat_log("audio: recording %s", netlog_send_blob("audio.wav", w, n) ? "sent" : "not sent (no relay)"); free(w); }
    }
#endif
    if (frame_no < 3) { char m[48]; snprintf(m, sizeof(m), "frame %d presented", frame_no); ctr_launch_step(m); }
    for (i = 0; i < nshots; i++) {
        if (shot_frames[i] == frame_no) {
            static u8 buf[320 * 240 * 4];
            char path[96];
            gfxb_grab_320x240(buf);
            static u8 scr[400 * 240 * 3];
            snprintf(path, sizeof(path), "%s/shots/f%05d.bmp", ctr_root, frame_no);
            save_bmp(path, buf);
            ctr_gfx_grab_screen(scr);
            snprintf(path, sizeof(path), "%s/shots/s%05d.bmp", ctr_root, frame_no);
            save_bmp_rgb(path, scr, 400, 240);
            if (ctr_gfx_grab_right(scr)) {
                snprintf(path, sizeof(path), "%s/shots/r%05d.bmp", ctr_root, frame_no);
                save_bmp_rgb(path, scr, 400, 240);
            }
            ctr_gfx_grab_bottom(scr);
            snprintf(path, sizeof(path), "%s/shots/b%05d.bmp", ctr_root, frame_no);
            save_bmp_rgb(path, scr, 320, 240);
            plat_log("shot frame %d -> %s", frame_no, path);
        }
    }
#ifdef DEVTOOLS
    {
        extern int x_perf_every;
        if (x_perf_every < 300 && frame_no && (frame_no % x_perf_every) == 0) {
            float up, gr, dr;
            int nu, nd;
            ctr_gfx_take_stats(&up, &gr, &dr, &nu, &nd);
            extern float ctr_gfx_wait_ms;
            plat_log("gfx %d frames: uploads %d (%.1f ms), grabs %.1f ms, draw calls %d (%.1f ms), gpu wait %.1f ms", x_perf_every,
                     nu, up, gr, nd, dr, ctr_gfx_wait_ms);
        }
    }
    if ((frame_no % 300) == 0 && frame_no) {
        int tris, draws;
        extern int x_frame_mode, x_min_vbls;   /* (x_tics_read: c_ctr.h) */
        static int last_tics;
        static u64 last_us;
        u64 us = plat_time_us();
        if (last_us)
            plat_log("timing: %d frames in %d ms = %.1f fps, %d tics = %.1f tics/s (30 expected in play), mode %d vbls %d",
                     300, (int)((us - last_us) / 1000), 300.0 * 1e6 / (double)(us - last_us), x_tics_read - last_tics,
                     (x_tics_read - last_tics) * 1e6 / (double)(us - last_us), x_frame_mode, x_min_vbls);
        last_us = us;
        last_tics = x_tics_read;
        {
            extern void gbi_fog_stats(int *, int *, float *, float *, u32 *, int *, int *);
            int fd, ff, fm, fo;
            float f0, f1;
            u32 fc;
            gbi_fog_stats(&fd, &ff, &f0, &f1, &fc, &fm, &fo);
            plat_log("fog: %d of %d draws fogged, factor %.2f..%.2f, colour %08lx, position m %d o %d", ff, fd,
                     ff ? f0 : 0.0f, ff ? f1 : 0.0f, (unsigned long)fc, fm, fo);
        }
        gbi_stats(&tris, &draws);
        plat_log("frame %d: %d tris, %d draws, tex %d KB, linear free %d KB, audio underruns %d", frame_no, tris, draws,
                 ctr_gfx_tex_bytes() / 1024, (int)(linearSpaceFree() / 1024), ctr_audio_underruns());
        if (net_state() != NET_OFF) {
            net_stats_t ns;
            net_get_stats(&ns);
            plat_log("net: tic %d committed %d waits %d rtt %d/%d/%d", ns.executed, ns.committed, ns.waits,
                     ns.rtt_ms[1], ns.rtt_ms[2], ns.rtt_ms[3]);
        }
    }
#endif /* DEVTOOLS: periodic performance, fog and network statistics in the log */
    if (net_state() == NET_ENDED) {
        frame_no++;
        ctr_net_ended();                /* back to local play (restarts the game, does not return) */
    }
    frame_no++;
    netlog_poll();
    ctr_where = "game (between frames)";
    if (!aptMainLoop()) app_quit = 1;
    if (app_quit) {
        plat_log("quit requested");
        net_shutdown();
        netlog_exit();
        ctr_audio_exit();
        if (logfp) fclose(logfp);
        C3D_Fini();
        gfxExit();
        exit(0);
    }
}

/* ------------------------------------------------------------------ input */


/* PsyDoom 3DS's control schemes, mapped onto Doom 64's pad (c_input.c, docs/CONTROLS.md) */
int ctr_touch_down, ctr_touch_x, ctr_touch_y;   /* bottom screen, 320x240 pixels (c_bottom.c automap panning) */
int ctr_touch_ui;                               /* this frame's touch went to a menu row or a button */

void plat_read_pads(OSContPad pads[4], u8 *present)
{
    u32 k;
    circlePosition cp, cs;
    touchPosition tp;
    int i;

    for (i = 0; i < 4; i++) memset(&pads[i], 0, sizeof(OSContPad));
    hidScanInput();                          /* exactly once per frame (PsyDoom 3DS lost input to a second scan) */
    k = hidKeysHeld();
    hidCircleRead(&cp);
    cs.dx = cs.dy = 0;
    if (ctr_is_new3ds) hidCstickRead(&cs);
    hidTouchRead(&tp);
    ctr_touch_down = (k & KEY_TOUCH) != 0;
    ctr_touch_x = tp.px; ctr_touch_y = tp.py;
    ctr_build_pad(k, cp.dx, cp.dy, cs.dx, cs.dy, &pads[0]);
    *present = 1;
    xis_apply(net_state() == NET_RUNNING ? net_current_tic() + net_input_delay() : frame_no, pads, present);
    {
        /* touch-screen menus and the Menu/Back buttons (platform/common/x_touch.c); a scripted stylus for tests */
        int tx = ctr_touch_x, ty = ctr_touch_y, down = ctr_touch_down;
        if (xis_touch(net_state() == NET_RUNNING ? net_current_tic() + net_input_delay() : frame_no, &tx, &ty)) down = 1;
        ctr_touch_x = tx; ctr_touch_y = ty; ctr_touch_down = down;
#ifdef DEVTOOLS
        {
            /* debug buttons that never reach the game: SHOT (bottom left: both screens) and REC (bottom right: 8 s of
               audio), sent to tools/logrelay.py (c_bottom.c draws them) */
            static int corner;
            int c = !down || ty < 216 ? 0 : tx < 48 ? 1 : tx >= 272 ? 2 : 0;
            if (c && c != corner) {
                if (c == 1) ctr_capture_req = 1; else ctr_record_req = 1;
            }
            corner = c;
            if (c) down = 0;              /* the corners are not menu rows or map drags */
            ctr_touch_down = down;
        }
#endif
        ctr_touch_ui = x_touch_pad(down, tx, ty);
        x_touch_apply(&pads[0], ctr_touch_ui);
    }
}

/* ------------------------------------------------------------------ lobby */

static void lobby_header(void)
{
    consoleClear();
    printf("\x1b[1;31mDOOM 64 MULTIPLAYER\x1b[0m  3DS\n");
    printf("build %s\n", BUILD_ID);
    printf("%s 3DS\n", ctr_is_new3ds ? "New" : "Old");
    if (netlog_address()) printf("log relay: %s\n", netlog_address());
    printf("\n");
}

static void get_name(char *out)
{
    /* the console's user name would need cfg:u UTF-16 handling; keep a short generic name */
    snprintf(out, 16, "3DS-%04X", (unsigned)(osGetTime() & 0xffff));
}

static int auto_host_players;      /* autonet.txt: host N */
static int auto_join;

static int run_host(const net_identity_t *id, const net_hooks_t *hk)
{
    net_transport_t *t = net_uds_host(id->name, id->build_id, NET_PROTO);
    int delay = 3;
    if (!t) { printf("Could not create the wireless network.\n"); return 0; }
    net_setup(t, hk, id);
    net_open_host(delay);
    while (aptMainLoop()) {
        int m, s, n = 0;
        u32 kd;
        hidScanInput();
        kd = hidKeysDown();
        net_poll();
        m = net_lobby_mask();
        for (s = 0; s < NET_SLOTS; s++) if (m & (1 << s)) n++;
        net_uds_host_update(n, 0);
        lobby_header();
        printf("HOSTING  (input delay %d)\n\n", delay);
        for (s = 0; s < NET_SLOTS; s++)
            printf(" %d  %s\n", s + 1, (m & (1 << s)) ? net_slot_name(s) : "\x1b[2m(empty)\x1b[0m");
        printf("\n START  begin (%d console%s)\n B      cancel\n", n, n == 1 ? "" : "s");
        printf("\nIn the game, open MULTIPLAYER\nand set Players to %d.\nBots can fill the other slots.\n", n);
        if ((kd & KEY_START) || (auto_host_players && n >= auto_host_players)) {
            net_uds_host_update(n, 1);
            net_host_start();
            return 1;
        }
        if (kd & KEY_B) { net_shutdown(); net_uds_exit(); net_uds_init(NULL); return 0; }
        gspWaitForVBlank();
    }
    return 0;
}

static int run_join(const net_identity_t *id, const net_hooks_t *hk)
{
    net_uds_host_t hosts[8];
    int nh = 0, sel = 0, scan_wait = 0;
    while (aptMainLoop()) {
        u32 kd;
        int i;
        hidScanInput();
        kd = hidKeysDown();
        if (scan_wait-- <= 0) { nh = net_uds_scan(hosts, 8, id->build_id, NET_PROTO); scan_wait = 60; }
        if (sel >= nh) sel = nh ? nh - 1 : 0;
        lobby_header();
        printf("JOIN A GAME\n\n");
        if (!nh) printf(" searching...\n");
        for (i = 0; i < nh; i++)
            printf("%s %-15s %d/4 %s\n", i == sel ? ">" : " ", hosts[i].name, hosts[i].players,
                   !hosts[i].compatible ? "\x1b[31mdifferent build\x1b[0m" : hosts[i].started ? "started" : "");
        printf("\n A  join   B  back\n");
        if (kd & KEY_DUP) sel = sel > 0 ? sel - 1 : 0;
        if (kd & KEY_DDOWN) sel = sel + 1 < nh ? sel + 1 : sel;
        if (kd & KEY_B) return 0;
        if (((kd & KEY_A) || auto_join) && nh && hosts[sel].compatible && !hosts[sel].started) {
            net_transport_t *t = net_uds_join(hosts[sel].index);
            if (!t) { printf("Could not connect.\n"); scan_wait = 0; continue; }
            net_setup(t, hk, id);
            net_open_guest();
            while (aptMainLoop()) {
                hidScanInput();
                net_poll();
                if (net_state() == NET_RUNNING) return 1;
                if (net_state() == NET_ENDED) {
                    printf("\x1b[31m%s\x1b[0m\n", net_end_text());
                    svcSleepThread(2000000000ll);
                    net_shutdown();
                    net_uds_exit();
                    net_uds_init(NULL);
                    break;
                }
                lobby_header();
                printf("JOINED %s\n\n", hosts[sel].name);
                {
                    int m = net_lobby_mask(), s;
                    for (s = 0; s < NET_SLOTS; s++)
                        printf(" %d  %s%s\n", s + 1, (m & (1 << s)) ? net_slot_name(s) : "\x1b[2m(empty)\x1b[0m",
                               s == net_slot() ? "  (you)" : "");
                }
                printf("\nWaiting for the host to start.\n B  leave\n");
                if (hidKeysDown() & KEY_B) { net_shutdown(); net_uds_exit(); net_uds_init(NULL); break; }
                gspWaitForVBlank();
            }
        }
        gspWaitForVBlank();
    }
    return 0;
}

static void lobby(void)
{
    static net_identity_t id;
    net_hooks_t hk;
    char name[16];
    char *autonet = read_test("autonet.txt");

    if (autonet) {
        if (!strncmp(autonet, "host", 4)) auto_host_players = atoi(autonet + 4) > 1 ? atoi(autonet + 4) : 2;
        else if (!strncmp(autonet, "join", 4)) auto_join = 1;
        free(autonet);
    }
    if (!auto_host_players && !auto_join) return;   /* Host/Join are in the game's main menu (Local Wireless) */

    get_name(name);
    net_game_identity(&id, name);
    net_game_hooks(&hk);

    for (;;) {
        u32 kd = 0;
        if (!auto_host_players && !auto_join) {
            lobby_header();
            printf(" A  Play alone\n    (campaign, or Multiplayer with\n     Players 1 = you vs bots)\n\n");
            printf(" X  Host a local wireless game\n Y  Join a local wireless game\n\n");
            printf("Each player needs their own 3DS\nwith the game installed.\n");
            while (aptMainLoop()) {
                hidScanInput();
                kd = hidKeysDown();
                if (kd & (KEY_A | KEY_X | KEY_Y)) break;
                netlog_poll();
                gspWaitForVBlank();
            }
            if (!aptMainLoop()) { app_quit = 1; return; }
            if (kd & KEY_A) return;
        }
        netlog_suspend();                    /* local wireless takes the Wi-Fi radio */
        if (!net_uds_init(name)) {
            printf("\x1b[31mLocal wireless is not available\n(wireless switched off?).\x1b[0m\n");
            svcSleepThread(2000000000ll);
            if (auto_host_players || auto_join) return;
            continue;
        }
        if ((auto_host_players || (kd & KEY_X)) ? run_host(&id, &hk) : run_join(&id, &hk)) {
            lobby_header();
            printf("Starting: you are player %d.\n", net_slot() + 1);
            return;
        }
        if (auto_host_players || auto_join) return;
    }
}

/* ------------------------------------------------------------------ main */

int main(int argc, char **argv)
{
    char *t;
    bool isnew = false;
    char path[128];

    tick0 = svcGetSystemTick();
    netlog_install_crash_handler();
    ctr_trace_init();
    RecursiveLock_Init(&plat_rl);
    gfxInitDefault();
    gfxSetDoubleBuffering(GFX_BOTTOM, false);
    consoleInit(GFX_BOTTOM, &con);
    migrate_old_root();
    mkdirs();
    {
        char p[96];
        snprintf(p, sizeof(p), "%s/launch.log", ctr_root);
        remove(p);
    }
    ctr_launch_step("start " BUILD_ID);
    ctr_launch_step(ctr_root);
    if (migrate_note[0]) ctr_launch_step(migrate_note);

    APT_CheckNew3DS(&isnew);
    ctr_is_new3ds = isnew;
    if (isnew) osSetSpeedupEnable(true);           /* 804 MHz + L2 on New 3DS */
    APT_SetAppCpuTimeLimit(30);                    /* Old 3DS: the audio mixer runs on the syscore */
    ctr_launch_step(isnew ? "model: New 3DS (speedup on)" : "model: Old 3DS");

    snprintf(path, sizeof(path), "%s/d64mp.log", ctr_root);
    logfp = fopen(path, "w");
    ctr_launch_step(logfp ? "log opened" : "log could not be opened");
    plat_log("Doom 64 Multiplayer 3DS %s (%s 3DS)", BUILD_ID, isnew ? "New" : "Old");
    if (migrate_note[0]) plat_log("%s", migrate_note);
    netlog_init();

    if (R_SUCCEEDED(romfsInit())) ctr_launch_step("romfs mounted");
    else ctr_launch_step("no romfs");
    snprintf(path, sizeof(path), "%s/data/DOOM64.WAD", ctr_root);
    if (file_exists(path)) snprintf(data_dir, sizeof(data_dir), "%s/data", ctr_root);
    else snprintf(data_dir, sizeof(data_dir), "romfs:/data");
    plat_log("data: %s", data_dir);
    ctr_launch_step(data_dir);

    {
        extern int x_perf_every;
        t = read_test("perf.txt");   /* test hook: perf log every N frames */
        if (t) { x_perf_every = atoi(t) > 0 ? atoi(t) : 300; free(t); }
    }
    t = read_text("controls.ini");   /* scheme=modern|psx|psxalt (default: Modern on New 3DS, PSX on Old, as PsyDoom 3DS) */
    if (t) {
        extern int ctr_scheme;
        if (strstr(t, "psxalt")) ctr_scheme = 2; else if (strstr(t, "psx")) ctr_scheme = 1; else if (strstr(t, "modern")) ctr_scheme = 0;
        if (strstr(t, "wide=0")) ctr_wideview = 0;
        if (strstr(t, "blood=green")) ctr_greenblood = 1;
        free(t);
    }
    t = read_test("hashlog.on");   /* test: a hash of the game state every tic (x_hashlog.c), compared with the PC build */
    if (t) {
        char hp[96];
        free(t);
        snprintf(hp, sizeof(hp), "%s/hashlog.txt", ctr_root);
        setenv("D64_HASHLOG", hp, 1);
        plat_log("test: state hash log -> %s", hp);
    }
    t = read_test("nopak.on");     /* test: as without the Expansion Pak (the original demos instead of bot matches) */
    if (t) { extern u32 osMemSize; free(t); osMemSize = 0x400000; plat_log("test: no Expansion Pak"); }
    t = read_test("input.txt");
    if (t) {
        extern int x_fixed_step;
        plat_log("input script: %d lines (fixed step: one tic per frame, as the host's --fixedstep)", xis_load(t));
        free(t);
        x_fixed_step = 1;
    }
    t = read_test("shots.txt");
    if (t) {
        char *p = t;
        while (*p && nshots < 64) {
            int f = atoi(p);
            if (f > 0) shot_frames[nshots++] = f;
            while (*p && *p != '\n') p++;
            if (*p) p++;
        }
        free(t);
        plat_log("%d screenshot frames", nshots);
    }

    if (!ctr_gfx_init()) plat_fatal("citro3d initialisation failed");
    ctr_launch_step("gfx up");
    t = read_test("nosound.txt");   /* test hook: no audio thread (Citra runs every thread on one host core) */
    if (t) { free(t); ctr_launch_step("audio off (nosound.txt)"); }
    else if (ctr_audio_init(isnew)) ctr_launch_step("audio up");
    else ctr_launch_step("audio unavailable");

    t = read_test("selftest.txt");
    if (t) {
        /* renderer self test (emulator calibration): clear red, one green triangle, one textured quad */
        static u8 buf[320 * 240 * 4], scr[400 * 240 * 3];
        static u32 tex[16 * 16];
        GState st;
        GVtx v[6];
        int i;
        free(t);
        for (i = 0; i < 256; i++) tex[i] = (((i & 15) < 8) ^ ((i >> 4) < 8)) ? 0xff0000ffu : 0xffff00ffu;  /* bytes R,G,B,A: red / magenta; quarters */
        tex[0] = 0xffffffffu;   /* texel (0,0) white: shows where the origin lands */
        for (i = 0; i < 4; i++) {
            gfxb_begin_frame();
            /* (no second clear) */
            {
                /* quadrants: TL triangle SHADE green, TR quad PRIM blue, BL quad TEXEL0, BR quad SHADE*TEXEL0 */
                static const float qx[4] = { -1, 0, -1, 0 }, qy[4] = { 1, 1, 0, 0 };
                int k, qd;
                st.tex = NULL;
                for (qd = 0; qd < 4; qd++) {
                    memset(&st, 0, sizeof(st));
                    st.ncycles = 1;
                    st.scissor[2] = 320; st.scissor[3] = 240;
                    st.cyc[0].c[0] = CC_ZERO; st.cyc[0].c[1] = CC_ZERO; st.cyc[0].c[2] = CC_ZERO;
                    st.cyc[0].a[0] = CC_ZERO; st.cyc[0].a[1] = CC_ZERO; st.cyc[0].a[2] = CC_ZERO; st.cyc[0].a[3] = CC_ONE;
                    st.prim[2] = 1; st.prim[3] = 1;
                    if (qd == 0) st.cyc[0].c[3] = CC_SHADE;
                    if (qd == 1) st.cyc[0].c[3] = CC_PRIM;
                    if (qd >= 2) {
                        static void *tx;
                        if (!tx) tx = gfxb_tex_create(16, 16, tex, 0, 0);
                        st.use_tex = 1; st.tex = tx;
                        st.cyc[0].c[3] = CC_TEXEL0;
                        if (qd == 3) { st.cyc[0].c[0] = CC_SHADE; st.cyc[0].c[2] = CC_TEXEL0; st.cyc[0].c[3] = CC_ZERO; }
                    }
                    {
                        float q[6][4] = { {0, 0, 0, 0}, {1, 0, 1, 0}, {1, -1, 1, 1}, {0, 0, 0, 0}, {1, -1, 1, 1}, {0, -1, 0, 1} };
                        for (k = 0; k < 6; k++) {
                            memset(&v[k], 0, sizeof(GVtx));
                            v[k].x = qx[qd] + q[k][0]; v[k].y = qy[qd] + q[k][1]; v[k].u = q[k][2]; v[k].v = q[k][3];
                            v[k].w = 1; v[k].a = 1; v[k].g = 1;
                        }
                    }
                    if (qd == 0) { extern void ctr_gfx_selftest_raw(const GVtx *v, int n); ctr_gfx_selftest_raw(v, 3); }
                    else gfxb_draw_tris(&st, v, 6);
                }
            }
            gfxb_end_frame();
            ctr_gfx_present();
            gspWaitForVBlank();
        }
        gfxb_grab_320x240(buf);
        snprintf(path, sizeof(path), "%s/shots/selftest_grab.bmp", ctr_root);
        save_bmp(path, buf);
        ctr_gfx_grab_screen(scr);
        snprintf(path, sizeof(path), "%s/shots/selftest_screen.bmp", ctr_root);
        save_bmp_rgb(path, scr, 400, 240);
        plat_log("selftest written");
        ctr_launch_step("selftest written");
    }

    if (!plat_main_load()) plat_fatal("game data could not be loaded");
    ctr_launch_step("data loaded");
    t = read_test("selfcheck.on");   /* test: the start-up rendering self-check (draws test colours on the top screen) */
    if (t) { free(t); ctr_selfcheck(); }
    plat_log("heap: linear free %d KB", (int)(linearSpaceFree() / 1024));

    lobby();
    {
        /* frame mode (i_platform.c): Old 3DS 30 fps lock; New 3DS auto 30/60 with interpolation. Net games run at
           30 fps on every model for now (the lockstep interpolation fraction is not driven yet). */
        extern int x_frame_mode;
        x_frame_mode = (isnew && net_state() == NET_OFF) ? 2 : 0;
    }
    ctr_launch_step(net_state() == NET_RUNNING ? "net game starting" : "local game starting");
    ctr_start_watchdog();
    consoleClear();
    if (ctr_scheme < 0) ctr_scheme = ctr_is_new3ds ? 0 : 1;
    plat_main_run();
    return 0;
}

/* [3DS] soft restart (a network game started from the main menu): the frame mode as for a game started at boot */
void plat_on_restart(void)
{
    extern int x_frame_mode;
    ctr_gfx_end_open_frame();
    x_frame_mode = (ctr_is_new3ds && net_state() == NET_OFF) ? 2 : 0;
    plat_log("soft restart: running the game again (%s)", net_state() == NET_RUNNING ? "network game" : "local");
}

/* [3DS] Options > Controls (game PAD_FIXEDLAYOUT): PsyDoom 3DS's schemes, saved to controls.ini. A console's scheme is
   only how its own buttons become pad words, so it is not game state; in a network game the menus follow the host's
   pad on every console, so it is left alone there. */
const char *I_PadSchemeName(void) { return ctr_scheme_name(); }

static void write_controls_ini(void)
{
    char path[96];
    FILE *f;
    snprintf(path, sizeof(path), "%s/controls.ini", ctr_root);
    f = fopen(path, "w");
    if (f) {
        fprintf(f, "scheme=%s\nwide=%d\nblood=%s\n", ctr_scheme == 0 ? "modern" : ctr_scheme == 1 ? "psx" : "psxalt",
                ctr_wideview, ctr_greenblood ? "green" : "red");
        fclose(f);
    }
}

/* Settings are written off the game thread: an SD card write (creating the file the first time especially) can
   block for a good part of a second, which stalled the frame on the first menu toggle. A toggle marks the file
   dirty; one detached worker writes it until nothing changed meanwhile. */
static LightLock ini_lk;
static int ini_lk_init, ini_dirty, ini_busy;

static void ini_worker(void *arg)
{
    (void)arg;
    LightLock_Lock(&ini_lk);
    while (ini_dirty) {
        ini_dirty = 0;
        LightLock_Unlock(&ini_lk);
        write_controls_ini();
        LightLock_Lock(&ini_lk);
    }
    ini_busy = 0;
    LightLock_Unlock(&ini_lk);
}

static void save_controls_ini(void)
{
    int start;
    s32 prio = 0x30;
    if (!ini_lk_init) { LightLock_Init(&ini_lk); ini_lk_init = 1; }
    LightLock_Lock(&ini_lk);
    ini_dirty = 1;
    start = !ini_busy;
    if (start) ini_busy = 1;
    LightLock_Unlock(&ini_lk);
    if (!start) return;
    svcGetThreadPriority(&prio, CUR_THREAD_HANDLE);
    if (!threadCreate(ini_worker, NULL, 16 * 1024, prio + 1, ctr_is_new3ds ? 2 : 1, true) &&
        !threadCreate(ini_worker, NULL, 16 * 1024, prio + 1, -2, true)) {
        ini_worker(NULL);   /* no thread: write it here */
    }
}

void I_PadSchemeCycle(int dir)
{
    if (net_state() == NET_RUNNING) return;
    ctr_scheme = (ctr_scheme + (dir < 0 ? 2 : 1)) % 3;
    save_controls_ini();
    plat_log("controls: %s", ctr_scheme_name());
}

/* [3DS] Display > Blood (game MENU_TOUCH): red or green, as Doom 64 EX offers; rendering only */
int I_GreenBlood(void) { return ctr_greenblood; }

void I_GreenBloodToggle(void)
{
    ctr_greenblood = !ctr_greenblood;
    save_controls_ini();
    plat_log("display: %s blood", ctr_greenblood ? "green" : "red");
}

/* [3DS] Display > Widescreen (game WIDEVIEW): the single view 5:3 across the whole top screen, or 4:3 with bars.
   Rendering only, so a network game needs no agreement on it. */
int I_WideView(void) { return ctr_wideview; }

void I_WideViewToggle(void)
{
    ctr_wideview = !ctr_wideview;
    save_controls_ini();
    plat_log("display: widescreen %s", ctr_wideview ? "on" : "off");
}

/* Watchdog: a frozen picture with the music still playing means the game thread is stuck (a loop, a lock, or a wait
   on the GPU), which no crash handler sees. If no frame is presented for 3 s, log where the game thread last was
   (ctr_where) and keep the log relay going from here. */
static void watchdog(void *arg)
{
    int last = -1, still = 0, reported = 0;
    (void)arg;
    for (;;) {
        svcSleepThread(500000000ll);
        if (ctr_presented != last) { last = ctr_presented; still = 0; reported = 0; continue; }
        if (++still >= 6 && (reported == 0 || still % 20 == 0)) {
            extern int x_frame_mode;
            extern int gametic, ticon, gamevbls, gamemap;
            plat_log("WATCHDOG: no frame for %d s (frame %d), game thread at: %s; linear free %d KB, frame mode %d",
                     still / 2, ctr_presented, ctr_where, (int)(linearSpaceFree() / 1024), x_frame_mode);
            plat_log("WATCHDOG: tics read %d, WAD reads %d, decompressions %d; gametic %d ticon %d gamevbls %d map %d",
                     x_tics_read, x_dmas, x_decodes, gametic, ticon, gamevbls, gamemap);
            ctr_trace_dump();
            ctr_launch_step("WATCHDOG: game thread stuck (see d64mp.log)");
            reported = 1;
        }
        netlog_poll();
    }
}

void ctr_start_watchdog(void)
{
    s32 prio = 0x30;
    svcGetThreadPriority(&prio, CUR_THREAD_HANDLE);
    /* on the audio thread's core (not the game's: a game thread spinning on its core would starve it) */
    if (!threadCreate(watchdog, NULL, 8 * 1024, prio - 1, ctr_is_new3ds ? 2 : 1, true))
        plat_log("watchdog: could not start");
}

/* The console's profile name (System Settings > Profile > User Name), for the player's name in scores, CTF messages and
   the wireless lobby. UTF-16 in the config block 0x000A0000; only what Doom 64's fonts can draw is kept. */
const char *ctr_profile_name(void)
{
    static char name[16];
    static int done;
    if (!done) {
        u16 u[14];
        int i, n = 0;
        done = 1;
        memset(u, 0, sizeof(u));
        if (R_SUCCEEDED(cfguInit())) {
            if (R_FAILED(CFGU_GetConfigInfoBlk2(0x1C, 0x000A0000, u))) u[0] = 0;
            cfguExit();
        }
        for (i = 0; i < 14 && u[i] && n < 10; i++) {
            u16 c = u[i];
            if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') ||
                c == ' ' || c == '!' || c == '-' || c == '.' || c == ':' || c == '?' || c == '%')
                name[n++] = (char)c;
        }
        while (n > 0 && name[n - 1] == ' ') n--;
        name[n] = 0;
        if (!n) snprintf(name, sizeof(name), "3DS");
        plat_log("profile name: %s", name);
    }
    return name;
}
