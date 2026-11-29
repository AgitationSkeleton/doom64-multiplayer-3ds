/*
 * c_audio.c - NDSP output for the shared software synth (platform/common/synth.c).
 *
 * The synth mixes WESS's voices at the N64 rate (22050 Hz, stereo 16-bit); one NDSP channel plays it, so no resampling
 * is needed. A thread on the second CPU core (Old 3DS: the syscore, 30% granted with APT_SetAppCpuTimeLimit; New 3DS:
 * core 2) keeps a ring of wave buffers filled. NDSP needs the console's dumped DSP firmware (sdmc:/3ds/dspfirm.cdc);
 * without it the game runs silent and says so in the log.
 */
#include <3ds.h>
#include <string.h>
#include <stdlib.h>
#include "../common/plat.h"
#include "c_ctr.h"

#define NBUF    4
#define FRAMES  512           /* per buffer: 23 ms at 22050 Hz */

static ndspWaveBuf wbuf[NBUF];
static s16 *pcm;
static Thread thread;
static volatile int running;
static LightEvent ev;
static int underruns;
static int up;

/* L+R+Y (c_input.c): the next 8 s of the mix, sent to the log relay as a WAV (c_main.c) */
#define REC_FRAMES (22050 * 8)
static s16 *rec_buf;
static volatile int rec_have;

void ctr_audio_record_start(void)
{
    if (rec_buf) return;
    rec_have = 0;
    rec_buf = (s16 *)malloc(REC_FRAMES * 4);
}

/* a finished recording as a WAV file (caller frees), or NULL */
u8 *ctr_audio_record_take(int *len)
{
    u8 *w;
    u32 v;
    if (!rec_buf || rec_have < REC_FRAMES) return NULL;
    w = (u8 *)malloc(44 + REC_FRAMES * 4);
    if (w) {
        memcpy(w, "RIFF", 4); v = 36 + REC_FRAMES * 4; memcpy(w + 4, &v, 4); memcpy(w + 8, "WAVEfmt ", 8);
        v = 16; memcpy(w + 16, &v, 4); v = 0x00020001; memcpy(w + 20, &v, 4); v = 22050; memcpy(w + 24, &v, 4);
        v = 22050 * 4; memcpy(w + 28, &v, 4); v = 0x00100004; memcpy(w + 32, &v, 4);
        memcpy(w + 36, "data", 4); v = REC_FRAMES * 4; memcpy(w + 40, &v, 4);
        memcpy(w + 44, rec_buf, REC_FRAMES * 4);
        *len = 44 + REC_FRAMES * 4;
    }
    free(rec_buf);
    rec_buf = NULL;
    return w;
}

static void dsp_callback(void *arg) { (void)arg; LightEvent_Signal(&ev); }

static void audio_thread(void *arg)
{
    netlog_install_crash_handler();
    int i;
    (void)arg;
    while (running) {
        for (i = 0; i < NBUF; i++) {
            if (wbuf[i].status == NDSP_WBUF_DONE || wbuf[i].status == NDSP_WBUF_FREE) {
                if (wbuf[i].status == NDSP_WBUF_DONE) {
                    /* if every buffer finished before we refilled, the DSP ran dry */
                    int j, queued = 0;
                    for (j = 0; j < NBUF; j++) if (wbuf[j].status == NDSP_WBUF_QUEUED || wbuf[j].status == NDSP_WBUF_PLAYING) queued++;
                    if (queued == 0) underruns++;
                }
                synth_render(wbuf[i].data_pcm16, FRAMES);
                if (rec_buf && rec_have < REC_FRAMES) {
                    int n = REC_FRAMES - rec_have < FRAMES ? REC_FRAMES - rec_have : FRAMES;
                    memcpy(rec_buf + rec_have * 2, wbuf[i].data_pcm16, n * 4);
                    rec_have += n;
                }
                DSP_FlushDataCache(wbuf[i].data_pcm16, FRAMES * 4);
                ndspChnWaveBufAdd(0, &wbuf[i]);
            }
        }
        LightEvent_Wait(&ev);
    }
}

int plat_audio_rate(void) { return 22050; }
int plat_audio_enabled(void) { return up; }
int ctr_audio_underruns(void) { return underruns; }

int ctr_audio_init(int new3ds)
{
    float mix[12];
    int i;
    s32 prio = 0x30;

    if (R_FAILED(ndspInit())) {
        plat_log("audio: ndspInit failed (no sdmc:/3ds/dspfirm.cdc?) - running without sound");
        return 0;
    }
    ndspSetOutputMode(NDSP_OUTPUT_STEREO);
    ndspChnReset(0);
    ndspChnSetInterp(0, NDSP_INTERP_LINEAR);
    ndspChnSetRate(0, 22050.0f);
    ndspChnSetFormat(0, NDSP_FORMAT_STEREO_PCM16);
    memset(mix, 0, sizeof(mix));
    mix[0] = mix[1] = 1.0f;
    ndspChnSetMix(0, mix);

    pcm = (s16 *)linearAlloc(NBUF * FRAMES * 4);
    if (!pcm) { ndspExit(); return 0; }
    memset(pcm, 0, NBUF * FRAMES * 4);
    memset(wbuf, 0, sizeof(wbuf));
    for (i = 0; i < NBUF; i++) {
        wbuf[i].data_pcm16 = pcm + i * FRAMES * 2;
        wbuf[i].nsamples = FRAMES;
        wbuf[i].status = NDSP_WBUF_FREE;
    }
    LightEvent_Init(&ev, RESET_ONESHOT);
    ndspSetCallback(dsp_callback, NULL);

    running = 1;
    svcGetThreadPriority(&prio, CUR_THREAD_HANDLE);
    /* Old 3DS: core 1 (needs APT_SetAppCpuTimeLimit, done in c_main); New 3DS: core 2 */
    thread = threadCreate(audio_thread, NULL, 32 * 1024, prio - 1, new3ds ? 2 : 1, false);
    if (!thread) thread = threadCreate(audio_thread, NULL, 32 * 1024, prio - 1, -2, false);
    if (!thread) {
        plat_log("audio: could not start the mixer thread");
        running = 0;
        ndspExit();
        return 0;
    }
    up = 1;
    plat_log("audio: NDSP 22050 Hz stereo, %d x %d frames, mixer on core %d", NBUF, FRAMES, new3ds ? 2 : 1);
    return 1;
}

void ctr_audio_exit(void)
{
    if (!up) return;
    running = 0;
    LightEvent_Signal(&ev);
    threadJoin(thread, U64_MAX);
    threadFree(thread);
    ndspChnReset(0);
    ndspExit();
    linearFree(pcm);
    up = 0;
}
