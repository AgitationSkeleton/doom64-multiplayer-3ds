/*
 * synth.c - software replacement for the libultra audio manager (doom64/audio.c) and the alSyn* synthesizer that
 * WESS drives through n64cmd.c / wessshell.c.
 *
 * - wess_init() does what audio.c's wess_init/amCreateAudioMgr did for WESS: WDD location, output rate, the voice
 *   table WESS indexes (voice[refindx]), and the 120 Hz sequencer player (SSP_SeqpNew).
 * - The synthesizer mixes at the N64 rate (22050 Hz): VADPCM (order-2 books) and raw 16-bit big-endian samples read
 *   straight from DOOM64.WDD, linear-interpolated pitch, volume ramps over ALMicroTime, equal-power pan, and a small
 *   multi-tap reverb send standing in for libultra's BIGROOM.
 * - Players (alSynAddPlayer) are called back on output-sample time, as in libultra, so the sequencer runs inside the
 *   audio stream exactly like on N64.
 * - synth_render() is the audio thread's entry; it resamples 22050 Hz to the device rate. WESS calls from the game
 *   thread are serialised against it through wesssys_disable_ints (a recursive lock).
 */
#include <string.h>
#include <math.h>
#include "doomdef.h"
#include "plat.h"
#include "x_platform.h"

extern void N64_wdd_location(char *wdd_location);
extern void N64_set_output_rate(u32 rate);
extern int  wesssys_init(void);
extern void SSP_SeqpNew(void);
extern int  wess_driver_voices;

static ALGlobals synth_globals;
ALGlobals *alGlobals = &synth_globals;
ALVoice *voice;
char *reverb_status;
volatile int synth_ready;

#define SYN_RATE   22050
#define MAX_VOICES 32

/* ------------------------------------------------------------------ wave table layout as WESS fixes it up (wessarc.h) */

typedef struct {
    u8  *base;
    s32  len;
    u8   type, flags;
    void *loop;
    void *book;
} Wave;   /* == ALWaveTable2 */

typedef struct { u32 start, end, count; s16 state[16]; u32 pad; } AdpcmLoop;   /* == ALADPCMloop2 */
typedef struct { u32 start, end, count, pad; } RawLoop;                       /* == ALRawLoop2 */
typedef struct { s32 order, npredictors; s16 book[128]; } AdpcmBook;          /* == ALADPCMBook2 */

typedef struct {
    int    active;
    const Wave *w;
    double pos;           /* sample position */
    double inc;           /* pitch ratio */
    u32    nsamples;
    u32    loop_start, loop_end;
    s32    loop_count;    /* -1 = forever */
    /* decoded cache: one 16-sample ADPCM frame */
    s32    cached_frame;
    s16    frame[16];
    s16    hist1, hist2;  /* decoder history at the end of cached_frame */
    s32    next_frame;    /* frame the history belongs before */
    s32    prev_frame;    /* the frame decoded before cached_frame, kept: interpolation reads one sample ahead */
    s16    prevbuf[16];
    /* gains */
    float  vol, vol_target, vol_step;
    int    vol_steps;
    float  pan_l, pan_r;
    float  fx;
    float  last_l, last_r;
} SVoice;

static SVoice sv[MAX_VOICES];
static ALPlayer *syn_players;
static int output_rate = SYN_RATE;

/* ------------------------------------------------------------------ locking */

unsigned long wesssys_disable_ints(void) { plat_lock(); return 1; }
void wesssys_restore_ints(unsigned long state) { plat_unlock(); }

/* ------------------------------------------------------------------ audio manager */

int wess_memfill(void *dst, unsigned char fill, int count) { memset(dst, fill, count); return 0; }

int wess_rom_copy(char *src, char *dest, int len)
{
    if (len > 0) memcpy(dest, src, len);   /* the sound "ROM" segments are plain memory (x_ultra.c) */
    return len;
}

s32 milli_to_param(s32 paramvalue, s32 rate)
{
    return (s32)((f32)paramvalue * ((f32)rate / 1000.0f)) & ~0x7;
}

void wess_init(WessConfig *wessconfig)
{
    int i;
    output_rate = wessconfig->outputsamplerate;
    N64_wdd_location(wessconfig->wdd_location);
    N64_set_output_rate(output_rate);

    voice = (ALVoice *)alHeapAlloc(wessconfig->heap_ptr, 1, wess_driver_voices * sizeof(ALVoice));
    memset(voice, 0, wess_driver_voices * sizeof(ALVoice));
    for (i = 0; i < wess_driver_voices; i++) voice[i].index = -1;
    reverb_status = (char *)alHeapAlloc(wessconfig->heap_ptr, 1, wess_driver_voices);
    memset(reverb_status, 0, wess_driver_voices);

    SSP_SeqpNew();
    wesssys_init();
    synth_ready = 1;
}

OSTask *wess_work(void) { return NULL; }
void wess_exit(void) { }

/* ------------------------------------------------------------------ alSyn* */

static SVoice *slot(ALVoice *v)
{
    int i = (int)(v - voice);
    if (!voice || i < 0 || i >= MAX_VOICES || i >= wess_driver_voices) return NULL;
    return &sv[i];
}

void alSynAddPlayer(ALSynth *s, ALPlayer *client)
{
    plat_lock();
    client->samplesLeft = 0;
    client->next = syn_players;
    syn_players = client;
    plat_unlock();
}

s32 alSynAllocVoice(ALSynth *s, ALVoice *v, ALVoiceConfig *vc)
{
    SVoice *x = slot(v);
    if (!x) return 0;
    v->index = (int)(v - voice);
    v->priority = vc->priority;
    x->active = 0;
    return 1;
}

void alSynFreeVoice(ALSynth *s, ALVoice *v)
{
    SVoice *x = slot(v);
    if (x) x->active = 0;
    v->index = -1;
}

static void set_ramp(SVoice *x, float target, ALMicroTime t)
{
    int steps = (int)((double)t * SYN_RATE / 1000000.0);
    x->vol_target = target;
    if (steps <= 0) { x->vol = target; x->vol_steps = 0; x->vol_step = 0; return; }
    x->vol_steps = steps;
    x->vol_step = (target - x->vol) / (float)steps;
}

static void set_pan(SVoice *x, int pan)
{
    float a = (float)(pan < 0 ? 0 : pan > 127 ? 127 : pan) / 127.0f * 1.5707963f;
    x->pan_l = cosf(a);
    x->pan_r = sinf(a);
}

void alSynStartVoiceParams(ALSynth *s, ALVoice *v, ALWaveTable *wt, f32 pitch, s16 vol, ALPan pan, u8 fxmix,
                           ALMicroTime t)
{
    SVoice *x = slot(v);
    const Wave *w = (const Wave *)wt;
    if (!x || !w || !w->base) return;
    memset(x, 0, sizeof(*x));
    x->w = w;
    x->inc = pitch;
    if (w->type == AL_ADPCM_WAVE) {
        const AdpcmLoop *l = (const AdpcmLoop *)w->loop;
        x->nsamples = (u32)(w->len / 9) * 16;
        if (l && l->count) { x->loop_start = l->start; x->loop_end = l->end; x->loop_count = (s32)l->count; }
    } else {
        const RawLoop *l = (const RawLoop *)w->loop;
        x->nsamples = (u32)(w->len / 2);
        if (l && l->count) { x->loop_start = l->start; x->loop_end = l->end; x->loop_count = (s32)l->count; }
    }
    if (x->loop_count && (x->loop_end <= x->loop_start || x->loop_end > x->nsamples)) x->loop_count = 0;
    x->cached_frame = -1;
    x->prev_frame = -1;
    x->next_frame = 0;
    set_pan(x, pan);
    x->fx = fxmix / 127.0f;
    x->vol = 0;
    set_ramp(x, vol / 32767.0f, t);
    x->active = 1;
}

void alSynStopVoice(ALSynth *s, ALVoice *v) { SVoice *x = slot(v); if (x) x->active = 0; }
void alSynSetPitch(ALSynth *s, ALVoice *v, f32 ratio) { SVoice *x = slot(v); if (x) x->inc = ratio; }
void alSynSetVol(ALSynth *s, ALVoice *v, s16 volume, ALMicroTime t) { SVoice *x = slot(v); if (x) set_ramp(x, volume / 32767.0f, t); }
void alSynSetPan(ALSynth *s, ALVoice *v, ALPan pan) { SVoice *x = slot(v); if (x) set_pan(x, pan); }
void alSynSetPriority(ALSynth *s, ALVoice *v, s16 priority) { v->priority = priority; }
void alSynSetFXMix(ALSynth *s, ALVoice *v, u8 fxmix) { SVoice *x = slot(v); if (x) x->fx = fxmix / 127.0f; }

/* ------------------------------------------------------------------ sample fetch */

static s16 clamp16(s32 v) { return (s16)(v < -32768 ? -32768 : v > 32767 ? 32767 : v); }

/* decode ADPCM frame f (9 bytes -> 16 samples) with history h2,h1 */
static void adpcm_frame(const u8 *src, const AdpcmBook *bk, s16 *h2, s16 *h1, s16 *out)
{
    int scale = 1 << (src[0] >> 4), pred = src[0] & 15, half, i, j;
    const s16 *b0, *b1;
    if (pred >= bk->npredictors) pred = 0;
    b0 = &bk->book[pred * 16];
    b1 = b0 + 8;
    for (half = 0; half < 2; half++) {
        s32 in[8];
        for (i = 0; i < 8; i++) {
            int n = src[1 + half * 4 + i / 2];
            n = (i & 1) ? (n & 15) : (n >> 4);
            if (n >= 8) n -= 16;
            in[i] = n * scale;
        }
        for (i = 0; i < 8; i++) {
            s32 acc = b0[i] * *h2 + b1[i] * *h1;
            for (j = 0; j < i; j++) acc += b1[i - j - 1] * in[j];
            acc += in[i] << 11;
            out[half * 8 + i] = clamp16(acc >> 11);
        }
        *h2 = out[half * 8 + 6];
        *h1 = out[half * 8 + 7];
    }
}

static s16 fetch(SVoice *x, u32 n)
{
    const Wave *w = x->w;
    if (n >= x->nsamples) return 0;
    if (w->type != AL_ADPCM_WAVE) {
        const u8 *p = w->base + n * 2;
        return (s16)((p[0] << 8) | p[1]);
    } else {
        s32 f = (s32)(n >> 4);
        /* Interpolation reads sample n+1, which at a frame's last sample is in the next frame; the sample after that
           is back in this frame. Without the previous frame kept, going back looked like a jump, the predictor
           history was reset to zero and the following frames decoded wrongly: static in music and looping sounds. */
        if (f == x->prev_frame && f != x->cached_frame)
            return x->prevbuf[n & 15];
        if (f != x->cached_frame) {
            const AdpcmBook *bk = (const AdpcmBook *)w->book;
            if (!bk) return 0;
            if (f != x->next_frame) {
                /* jumped (loop): restart history from the loop state when going back to the loop start */
                const AdpcmLoop *l = (const AdpcmLoop *)w->loop;
                x->hist2 = 0; x->hist1 = 0;
                if (l && x->loop_count && f == (s32)(x->loop_start >> 4)) { x->hist2 = l->state[14]; x->hist1 = l->state[15]; }
            }
            x->prev_frame = x->cached_frame;
            memcpy(x->prevbuf, x->frame, sizeof(x->prevbuf));
            adpcm_frame(w->base + f * 9, bk, &x->hist2, &x->hist1, x->frame);
            x->cached_frame = f;
            x->next_frame = f + 1;
        }
        return x->frame[n & 15];
    }
}

/* ------------------------------------------------------------------ mixing */

#define REV_LEN 8192
static float rev_buf[REV_LEN];
static int rev_pos;

static void mix(float *l, float *r, int n)
{
    int i, k;
    float wet[512];
    memset(l, 0, n * sizeof(float));
    memset(r, 0, n * sizeof(float));
    memset(wet, 0, sizeof(wet));
    for (k = 0; k < MAX_VOICES; k++) {
        SVoice *x = &sv[k];
        if (!x->active) continue;
        for (i = 0; i < n; i++) {
            u32 ip = (u32)x->pos;
            float fr = (float)(x->pos - ip), s, g;
            u32 ip1 = ip + 1;
            s16 a, b;
            /* across a loop end the next sample is the loop start, not what follows the loop in the data */
            if (x->loop_count && ip1 >= x->loop_end && x->loop_end > x->loop_start)
                ip1 = x->loop_start + (ip1 - x->loop_end);
            a = fetch(x, ip);
            b = fetch(x, ip1);
            s = (a + (b - a) * fr) * (1.0f / 32768.0f);
            if (x->vol_steps > 0) { x->vol += x->vol_step; if (--x->vol_steps == 0) x->vol = x->vol_target; }
            g = s * x->vol;
            l[i] += g * x->pan_l;
            r[i] += g * x->pan_r;
            wet[i] += g * x->fx;
            x->pos += x->inc;
            if (x->loop_count && x->pos >= x->loop_end) {
                x->pos -= (x->loop_end - x->loop_start);
                if (x->loop_count > 0) x->loop_count--;
            } else if (x->pos >= x->nsamples) {
                x->active = 0;
                break;
            }
        }
    }
    /* BIGROOM stand-in: a few feedback taps around 30-120 ms */
    for (i = 0; i < n; i++) {
        float t = rev_buf[(rev_pos + REV_LEN - 661) & (REV_LEN - 1)] * 0.35f +
                  rev_buf[(rev_pos + REV_LEN - 1543) & (REV_LEN - 1)] * 0.25f +
                  rev_buf[(rev_pos + REV_LEN - 2557) & (REV_LEN - 1)] * 0.18f;
        rev_buf[rev_pos] = wet[i] * 0.6f + t * 0.5f;
        rev_pos = (rev_pos + 1) & (REV_LEN - 1);
        l[i] += t * 0.55f;
        r[i] += t * 0.55f;
    }
}

/* run players up to the next callback and mix; produces exactly n samples at SYN_RATE */
static double player_carry;

static void synth_block(float *l, float *r, int n)
{
    int done = 0;
    while (done < n) {
        int chunk = n - done;
        ALPlayer *p;
        for (p = syn_players; p; p = p->next) {
            if (p->samplesLeft <= 0) {
                ALMicroTime dt = p->handler(p);
                double s = (double)dt * SYN_RATE / 1000000.0 + player_carry;
                p->samplesLeft = (s32)s;
                player_carry = s - p->samplesLeft;
                if (p->samplesLeft < 1) p->samplesLeft = 1;
            }
        }
        if (chunk > 512) chunk = 512;
        for (p = syn_players; p; p = p->next) if (p->samplesLeft < chunk) chunk = p->samplesLeft;
        mix(l + done, r + done, chunk);
        for (p = syn_players; p; p = p->next) p->samplesLeft -= chunk;
        done += chunk;
    }
}

/* ------------------------------------------------------------------ render (audio thread) */

static float src_l[1024], src_r[1024];
static int src_have, src_used;
static double src_frac;

void synth_render(s16 *stereo, int frames)
{
    int rate = plat_audio_rate(), i;
    double step = (double)SYN_RATE / (double)rate;
    if (!synth_ready) { memset(stereo, 0, frames * 4); return; }
    plat_lock();
    for (i = 0; i < frames; i++) {
        float a, b, fl, fr;
        int idx;
        while (src_used + 2 > src_have) {
            /* keep the last sample for interpolation, refill the rest */
            if (src_have > 0) { src_l[0] = src_l[src_have - 1]; src_r[0] = src_r[src_have - 1]; src_used -= src_have - 1; src_have = 1; }
            synth_block(src_l + src_have, src_r + src_have, 512);
            src_have += 512;
        }
        idx = src_used;
        a = src_l[idx]; b = src_l[idx + 1];
        fl = a + (b - a) * (float)src_frac;
        a = src_r[idx]; b = src_r[idx + 1];
        fr = a + (b - a) * (float)src_frac;
        stereo[i * 2] = clamp16((s32)(fl * 26000.0f));
        stereo[i * 2 + 1] = clamp16((s32)(fr * 26000.0f));
        src_frac += step;
        while (src_frac >= 1.0) { src_frac -= 1.0; src_used++; }
    }
    plat_unlock();
}

/* [3DS] soft reset (x_reset.c): forget every player and voice, which point into game memory about to be reset.
   wess_init() (from S_Init when the game starts again) sets everything up afresh. */
void synth_reset(void)
{
    plat_lock();
    synth_ready = 0;
    syn_players = NULL;
    memset(sv, 0, sizeof(sv));
    voice = NULL;
    reverb_status = NULL;
    plat_unlock();
}
