/*
 * x_ultra.c - the libultra calls Doom 64 game code still makes, implemented for a single-threaded 32-bit
 * x86 target, plus the ROM segment model and load-time byte-order fixups.
 *
 * ROM segments: the WAD is loaded into heap memory and reached through osPiStartDma(devAddr = the address of
 * _doom64_wadSegmentRomStart + offset), exactly as w_wad.c computes it. The three sound files live in
 * fixed-size arrays that ARE the segment symbols, so WESS's wess_rom_copy() and the synth's sample pointers
 * (wdd_location + offset) are plain memory.
 *
 * Byte order: WAD directories and map lumps are little-endian (the game's LONGSWAP/LITTLESHORT become identity
 * here). The N64-native lumps hold big-endian headers that the game reads as C structs; those headers are
 * swapped as the lump lands in memory, either straight from "DMA" (uncompressed lumps) or after decompression
 * (DecodeD64/DecodeJaguar are wrapped: decodes.c is compiled with them renamed). Pixel and palette data stay
 * big-endian: the TMEM emulation reads them in N64 order.
 */
#include <string.h>
#include <stdlib.h>
#include "doomdef.h"
#ifdef __3DS__
#define osGetTime n64_osGetTime   /* [3DS] libctru has its own osGetTime */
#endif
#include "plat.h"
#include "x_platform.h"

/* ------------------------------------------------------------------ globals libultra provides */

u32 osMemSize = 0x800000;   /* "Expansion Pak present" for the MP menu */
s32 osTvType = OS_TV_NTSC;
long long int gspF3DEX_NoN_fifoTextStart[1], gspF3DEX_NoN_fifoDataStart[1];
long long int gspL3DEX_fifoTextStart[1], gspL3DEX_fifoDataStart[1];
long long int rspbootTextStart[1], rspbootTextEnd[1];

/* ------------------------------------------------------------------ ROM segments */

#define WMD_MAX 0x20000
#define WSD_MAX 0x20000
#define WDD_MAX 0x200000

char _doom64_wadSegmentRomStart[16], _doom64_wadSegmentRomEnd[16];
char _doom64_wmdSegmentRomStart[WMD_MAX], _doom64_wmdSegmentRomEnd[16];
char _doom64_wsdSegmentRomStart[WSD_MAX], _doom64_wsdSegmentRomEnd[16];
char _doom64_wddSegmentRomStart[WDD_MAX], _doom64_wddSegmentRomEnd[16];

static u8  *wad_image;
static int  wad_size;
int x_wmd_size, x_wsd_size, x_wdd_size;

/* WAD directory copy, for classifying lumps by name/range */
typedef struct { int pos, size; char name[9]; u8 compressed; u8 kind; } XLump;
static XLump *xl;
static int    xl_count;

enum { LK_NONE, LK_SPRITE, LK_TEXTURE, LK_GFX, LK_DEMO };

static int name_is(const char *a, const char *b) { return strcmp(a, b) == 0; }

static void classify_lumps(void)
{
    int i, s0 = -1, s1 = -1, t0 = -1, t1 = -1;
    for (i = 0; i < xl_count; i++) {
        if (name_is(xl[i].name, "S_START")) s0 = i;
        else if (name_is(xl[i].name, "S_END")) s1 = i;
        else if (name_is(xl[i].name, "T_START")) t0 = i;
        else if (name_is(xl[i].name, "T_END")) t1 = i;
    }
    for (i = 0; i < xl_count; i++) {
        const char *n = xl[i].name;
        XLump *l = &xl[i];
        l->kind = LK_NONE;
        if (i > s0 && i < s1 && strncmp(n, "PAL", 3) != 0) l->kind = LK_SPRITE;
        else if (i > t0 && i < t1) l->kind = LK_TEXTURE;
        else if (name_is(n, "SFONT") || name_is(n, "STATUS") || name_is(n, "SPACE") ||
                 name_is(n, "MOUNTA") || name_is(n, "MOUNTB") || name_is(n, "MOUNTC")) l->kind = LK_SPRITE;
        else if (name_is(n, "SYMBOLS") || name_is(n, "TITLE") || name_is(n, "USLEGAL") || name_is(n, "EVIL") ||
                 name_is(n, "IDCRED1") || name_is(n, "IDCRED2") || name_is(n, "WMSCRED1") ||
                 name_is(n, "WMSCRED2") || name_is(n, "FINAL")) l->kind = LK_GFX;
        else if (strncmp(n, "DEMO", 4) == 0 && strlen(n) == 8 && name_is(n + 5, "LMP")) l->kind = LK_DEMO;
    }
}

static u16 sw16(u16 v) { return (u16)((v >> 8) | (v << 8)); }
static u32 sw32(u32 v) { return (v >> 24) | ((v >> 8) & 0xff00) | ((v & 0xff00) << 8) | (v << 24); }

static void swap16s(void *p, int n)
{
    u16 *s = (u16 *)p;
    int i;
    for (i = 0; i < n; i++) s[i] = sw16(s[i]);
}

/* swap the big-endian header of lump `idx` that was just written to dst (len bytes valid) */
static void fix_lump(int idx, void *dst, int len)
{
    if (idx < 0 || idx >= xl_count) return;
    switch (xl[idx].kind) {
    case LK_SPRITE:  if (len >= 16) swap16s(dst, 8); break;
    case LK_TEXTURE: if (len >= 8) swap16s(dst, 4); break;
    case LK_GFX:     if (len >= 8) swap16s(dst, 4); break;
    case LK_DEMO: {
        u32 *w = (u32 *)dst;
        int i;
        for (i = 0; i < len / 4; i++) w[i] = sw32(w[i]);
        break;
    }
    default: break;
    }
}

static int lump_at(int filepos)
{
    int lo = 0, hi = xl_count - 1;
    /* lumps are sorted by filepos except zero-size markers; binary search then linear fallback */
    while (lo <= hi) {
        int mid = (lo + hi) >> 1;
        if (xl[mid].pos == filepos && xl[mid].size > 0) return mid;
        if (xl[mid].pos < filepos) lo = mid + 1; else hi = mid - 1;
    }
    for (lo = 0; lo < xl_count; lo++) if (xl[lo].pos == filepos && xl[lo].size > 0) return lo;
    return -1;
}

static int load_into(const char *name, char *dst, int max, int *outsize)
{
    int size;
    void *p = plat_load_file(name, &size);
    if (!p) return 0;
    if (size > max) { free(p); plat_log("%s too large (%d > %d)", name, size, max); return 0; }
    memcpy(dst, p, size);
    free(p);
    *outsize = size;
    return 1;
}

int x_load_data(void)
{
    int i, n, ofs;
    char msg[128];

    wad_image = (u8 *)plat_load_file("DOOM64.WAD", &wad_size);
    if (!wad_image) { plat_fatal("data\\DOOM64.WAD not found. Run scripts\\make_data.ps1 with your Doom 64 ROM."); return 0; }
    if (memcmp(wad_image, "IWAD", 4) != 0) { plat_fatal("DOOM64.WAD is not an N64 IWAD"); return 0; }
    if (!load_into("DOOM64.WMD", _doom64_wmdSegmentRomStart, WMD_MAX, &x_wmd_size) ||
        !load_into("DOOM64.WSD", _doom64_wsdSegmentRomStart, WSD_MAX, &x_wsd_size) ||
        !load_into("DOOM64.WDD", _doom64_wddSegmentRomStart, WDD_MAX, &x_wdd_size)) {
        plat_fatal("DOOM64.WMD/WSD/WDD missing or too large");
        return 0;
    }

    if (!x_swap_wmd((unsigned char *)_doom64_wmdSegmentRomStart, x_wmd_size) ||
        !x_swap_wsd((unsigned char *)_doom64_wsdSegmentRomStart, x_wsd_size)) {
        plat_fatal("DOOM64.WMD/WSD could not be converted");
        return 0;
    }

    memcpy(&n, wad_image + 4, 4);
    memcpy(&ofs, wad_image + 8, 4);
    xl = (XLump *)calloc(n, sizeof(XLump));
    xl_count = n;
    for (i = 0; i < n; i++) {
        const u8 *d = wad_image + ofs + 16 * i;
        memcpy(&xl[i].pos, d, 4);
        memcpy(&xl[i].size, d + 4, 4);
        memcpy(xl[i].name, d + 8, 8);
        xl[i].name[8] = 0;
        xl[i].compressed = (u8)((xl[i].name[0] & 0x80) != 0);
        xl[i].name[0] &= 0x7f;
    }
    classify_lumps();
    sprintf(msg, "data: WAD %d bytes, %d lumps; WMD %d WSD %d WDD %d", wad_size, n, x_wmd_size, x_wsd_size, x_wdd_size);
    plat_log("%s", msg);
    return 1;
}

/* [3DS] the whole WAD image, for the net layer's data identity (net_game.c) */
const u8 *x_wad_image(int *size) { *size = wad_size; return wad_image; }

/* last raw read, to tie a following decode to its lump */
static const void *last_dma_dst;
static int last_dma_lump = -1;

s32 osPiStartDma(OSIoMesg *mb, s32 pri, s32 direction, u32 devAddr, void *vAddr, u32 nbytes, OSMesgQueue *mq)
{
    u32 off = devAddr - (u32)_doom64_wadSegmentRomStart;
    int idx;
    extern const char *volatile x_where;
    extern volatile int x_dmas;
    x_dmas++;
    x_where = "game: WAD read (osPiStartDma)";
    if (!wad_image || off > (u32)wad_size) { plat_log("osPiStartDma: bad address %08x", devAddr); return -1; }
    if (off + nbytes > (u32)wad_size) nbytes = wad_size - off;
    memcpy(vAddr, wad_image + off, nbytes);
    idx = lump_at((int)off);
    last_dma_dst = vAddr;
    last_dma_lump = idx;
    if (idx >= 0 && !xl[idx].compressed)
        fix_lump(idx, vAddr, (int)nbytes);
    return 0;
}

extern void DecodeD64_impl(unsigned char *input, unsigned char *output);
extern void DecodeJaguar_impl(unsigned char *input, unsigned char *output);

void DecodeD64(unsigned char *input, unsigned char *output)
{
    int idx = (input == last_dma_dst) ? last_dma_lump : -1;
    extern const char *volatile x_where;
    extern volatile int x_decodes;
    x_decodes++;
    x_where = "game: decompressing a lump (DecodeD64)";
    DecodeD64_impl(input, output);
    x_where = "game: after a decompression";
    if (idx >= 0) fix_lump(idx, output, xl[idx].size);
}

void DecodeJaguar(unsigned char *input, unsigned char *output)
{
    int idx = (input == last_dma_dst) ? last_dma_lump : -1;
    extern const char *volatile x_where;
    extern volatile int x_decodes;
    x_decodes++;
    x_where = "game: decompressing a lump (DecodeJaguar)";
    DecodeJaguar_impl(input, output);
    x_where = "game: after a decompression";
    if (idx >= 0) fix_lump(idx, output, xl[idx].size);
}

/* ------------------------------------------------------------------ messages, caches, misc */

void osCreateMesgQueue(OSMesgQueue *mq, OSMesg *msg, s32 count)
{
    mq->validCount = 0; mq->first = 0; mq->msgCount = count; mq->msg = msg;
}
s32 osSendMesg(OSMesgQueue *mq, OSMesg msg, s32 flag) { return 0; }
s32 osJamMesg(OSMesgQueue *mq, OSMesg msg, s32 flag) { return 0; }
s32 osRecvMesg(OSMesgQueue *mq, OSMesg *msg, s32 flag) { return 0; }
void osInvalDCache(void *vaddr, s32 nbytes) { }
void osWritebackDCache(void *vaddr, s32 nbytes) { }
void osWritebackDCacheAll(void) { }
void osYieldThread(void) { }
u32 __osGetFpcCsr(void) { return 0; }
u32 __osSetFpcCsr(u32 v) { return 0; }
OSTime osGetTime(void) { return (OSTime)plat_time_us(); }
/* CPU count register (46.875 MHz). The game reads it only to seed d_attract.c's bot matches (map, bot skill,
   followed bot, random indexes). [3DS] In a lockstep session every console must pick the same match, so it
   returns a value derived from the session's tic number instead of each console's own clock. */
extern int (*I_LockstepTics)(void);
int net_current_tic(void);
u32 osGetCount(void)
{
    if (I_LockstepTics) return (u32)net_current_tic() * 2654435761u;
    {
        extern int x_fixed_step, gametic;
        if (x_fixed_step) return (u32)gametic * 2654435761u;   /* tests: deterministic attract matches */
    }
    return (u32)(plat_time_us() * 46875 / 1000);
}

static u16 dbg_fb[320 * 240];
void *osViGetNextFramebuffer(void) { return dbg_fb; }
void *osViGetCurrentFramebuffer(void) { return dbg_fb; }

/* ------------------------------------------------------------------ endian helpers: data is already native */

long LongSwap(long dat) { return dat; }
short LittleShort(short dat) { return dat; }
short BigShort(short dat) { return dat; }

/* ------------------------------------------------------------------ gu */

void guFrustumF(float mf[4][4], float l, float r, float b, float t, float n, float f, float scale)
{
    int i, j;
    for (i = 0; i < 4; i++) for (j = 0; j < 4; j++) mf[i][j] = (i == j) ? 1.0f : 0.0f;
    mf[0][0] = 2 * n / (r - l);
    mf[1][1] = 2 * n / (t - b);
    mf[2][0] = (r + l) / (r - l);
    mf[2][1] = (t + b) / (t - b);
    mf[2][2] = -(f + n) / (f - n);
    mf[2][3] = -1;
    mf[3][2] = -2 * f * n / (f - n);
    mf[3][3] = 0;
    for (i = 0; i < 4; i++) for (j = 0; j < 4; j++) mf[i][j] *= scale;
}

void guMtxF2L(float mf[4][4], Mtx *m)
{
    u32 *w = (u32 *)m->m;
    int k;
    memset(m, 0, sizeof(Mtx));
    for (k = 0; k < 16; k++) {
        s32 e = (s32)(mf[k >> 2][k & 3] * 65536.0f);
        u32 ip = ((u32)e >> 16) & 0xffff, fp = (u32)e & 0xffff;
        if (k & 1) { w[k >> 1] |= ip; w[8 + (k >> 1)] |= fp; }
        else { w[k >> 1] |= ip << 16; w[8 + (k >> 1)] |= fp << 16; }
    }
}

void guFrustum(Mtx *m, float l, float r, float b, float t, float n, float f, float scale)
{
    float mf[4][4];
    guFrustumF(mf, l, r, b, t, n, f, scale);
    guMtxF2L(mf, m);
}

/* ------------------------------------------------------------------ WESS architecture pieces */

/* wessarc.c's CalcPartsPerInt is MIPS inline asm; it is compiled renamed and replaced by this. */
unsigned long CalcPartsPerInt(short ips, short ppq, short qpm)
{
    u64 v = ((u64)(s64)qpm << 16) * (u64)(s64)ppq;
    v /= 60;
    v /= (u64)(s64)ips;
    return (unsigned long)v;
}
void __ll_mul(void) { }
void __ull_div(void) { }

/* heap used by S_Init/WESS.
   With the Expansion Pak (osMemSize 8 MB above) s_sound.c puts the audio heap at the top of N64 RDRAM:
   alHeapInit(..., (u8 *)AUDIO_HEAP_BIG_BASE, AUDIO_HEAP_BIG), an N64 KSEG0 address (doomdef.h). That address means
   nothing here, so the same-sized heap is a static array instead. S_Init measures its use from sys_aheap.base, so
   nothing else needs to know. */
#ifdef AUDIO_HEAP_BIG
static u64 x_audio_heap_big[AUDIO_HEAP_BIG / sizeof(u64)];
#endif

void alHeapInit(ALHeap *hp, u8 *base, s32 len)
{
#ifdef AUDIO_HEAP_BIG
    if (base == (u8 *)(AUDIO_HEAP_BIG_BASE) && len <= (s32)sizeof(x_audio_heap_big))
        base = (u8 *)x_audio_heap_big;
#endif
    hp->base = base; hp->cur = base; hp->len = len; hp->count = 0;
}

void *alHeapDBAlloc(u8 *file, s32 line, ALHeap *hp, s32 num, s32 size)
{
    s32 bytes = (num * size + 15) & ~15;
    u8 *p = hp->cur;
    if (hp->cur + bytes > hp->base + hp->len) { plat_log("alHeapAlloc: out of audio heap"); return NULL; }
    hp->cur += bytes;
    hp->count++;
    return p;
}
