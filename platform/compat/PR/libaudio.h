/* Clean-room libaudio subset for the Xbox/host build. WESS (n64cmd.c, wessshell.c) drives the synthesizer
   only through the alSyn* calls declared here; platform/common/synth.c implements them in software.
   Layouts follow the public libaudio documentation where WESS depends on them (ALPlayer, ALVoiceConfig,
   ALHeap, ADPCM state). */
#ifndef _LIBAUDIO_H_
#define _LIBAUDIO_H_

#include "ultratypes.h"

typedef s32 ALMicroTime;
typedef u8  ALPan;

#define AL_ADPCM_WAVE 0
#define AL_RAW16_WAVE 1

typedef short ADPCM_STATE[16];

typedef struct ALLink_s { struct ALLink_s *next, *prev; } ALLink;

typedef struct {
    u8  *base;
    u8  *cur;
    s32  len;
    s32  count;
} ALHeap;

typedef struct { s32 order; s32 npredictors; s16 book[1]; } ALADPCMBook;
typedef struct { u32 start, end, count; ADPCM_STATE state; } ALADPCMloop;
typedef struct { u32 start, end, count; } ALRawLoop;
typedef struct { ALADPCMloop *loop; ALADPCMBook *book; } ALADPCMWaveInfo;
typedef struct { ALRawLoop *loop; } ALRAWWaveInfo;

typedef struct {
    u8  *base;
    s32  len;
    u8   type;
    u8   flags;
    union { ALADPCMWaveInfo adpcmWave; ALRAWWaveInfo rawWave; } waveInfo;
} ALWaveTable;

typedef ALMicroTime (*ALVoiceHandler)(void *);

typedef struct ALPlayer_s {
    struct ALPlayer_s *next;
    void              *clientData;
    ALVoiceHandler     handler;
    ALMicroTime        callTime;
    s32                samplesLeft;
} ALPlayer;

typedef struct {
    s16 priority;
    s16 fxBus;
    s16 unityPitch;
} ALVoiceConfig;

typedef struct ALVoice_s {
    ALLink node;
    int    index;    /* slot in the software synth's voice table, -1 when unallocated */
    s16    priority;
} ALVoice;

typedef struct { int dummy; } ALSynth;
typedef struct { ALSynth drvr; } ALGlobals;

typedef struct {
    s32 maxVVoices, maxPVoices, maxUpdates, maxFXbusses;
    void *dmaproc;
    ALHeap *heap;
    s32 outputRate;
    s32 fxType;
    s32 *params;
} ALSynConfig;

typedef s32 (*ALDMAproc)(s32 addr, s32 len, void *state);

#define AL_FX_NONE      0
#define AL_FX_SMALLROOM 1
#define AL_FX_BIGROOM   2
#define AL_FX_CHORUS    3
#define AL_FX_FLANGE    4
#define AL_FX_ECHO      5
#define AL_FX_CUSTOM    6

extern ALGlobals *alGlobals;

void  alHeapInit(ALHeap *hp, u8 *base, s32 len);
void *alHeapDBAlloc(u8 *file, s32 line, ALHeap *hp, s32 num, s32 size);
#define alHeapAlloc(hp, elem, size) alHeapDBAlloc(0, 0, (hp), (elem), (size))

void alSynAddPlayer(ALSynth *s, ALPlayer *client);
s32  alSynAllocVoice(ALSynth *s, ALVoice *voice, ALVoiceConfig *vc);
void alSynFreeVoice(ALSynth *s, ALVoice *voice);
void alSynStartVoiceParams(ALSynth *s, ALVoice *v, ALWaveTable *w, f32 pitch, s16 vol, ALPan pan, u8 fxmix,
                           ALMicroTime t);
void alSynStopVoice(ALSynth *s, ALVoice *voice);
void alSynSetPitch(ALSynth *s, ALVoice *voice, f32 ratio);
void alSynSetVol(ALSynth *s, ALVoice *v, s16 volume, ALMicroTime t);
void alSynSetPan(ALSynth *s, ALVoice *voice, ALPan pan);
void alSynSetPriority(ALSynth *s, ALVoice *voice, s16 priority);
void alSynSetFXMix(ALSynth *s, ALVoice *voice, u8 fxmix);

#endif
