/*
 * x_wess_swap.c - convert the N64 sound module (DOOM64.WMD) and sequence file (DOOM64.WSD) headers from big-endian
 * to the host byte order at load time, before WESS parses them as C structs.
 *
 * Only structure fields are swapped. Sequence event streams are read byte by byte by wessseq.c/n64cmd.c and need
 * nothing; ADPCM/raw sample data (DOOM64.WDD) stays big-endian and is decoded as such by synth.c.
 * Layouts follow wessarc.h (module_header, patch_group_header, patches/patchmaps/patchinfo, loop and book tables;
 * seq_header, track_header, label lists) and the offsets the loaders compute in wessapi.c, n64cmd.c, seqload.c.
 */
#include <string.h>
#include "plat.h"

static void s16at(unsigned char *p) { unsigned char t = p[0]; p[0] = p[1]; p[1] = t; }
static void s32at(unsigned char *p)
{
    unsigned char t = p[0]; p[0] = p[3]; p[3] = t;
    t = p[1]; p[1] = p[2]; p[2] = t;
}
static unsigned rd16(const unsigned char *p) { return p[0] | (p[1] << 8); }
static unsigned rd32(const unsigned char *p) { return p[0] | (p[1] << 8) | (p[2] << 16) | ((unsigned)p[3] << 24); }

static void swap_module_header(unsigned char *h)
{
    s32at(h + 0); s32at(h + 4); s32at(h + 8); s16at(h + 12); s16at(h + 14);
    s32at(h + 20); s32at(h + 24); s32at(h + 28);
}

static int align8(int o) { return (o + 7) & ~7; }

int x_swap_wmd(unsigned char *wmd, int size)
{
    unsigned char *g = wmd + 32, *d = wmd + 56;
    int i, o = 0, patches, patchmaps, patchinfo, drummaps, rawcount, adpcmcount, end, nbooks;

    if (size < 56 || memcmp(wmd, "SN64", 4) != 0) { plat_log("WMD: bad header"); return 0; }
    swap_module_header(wmd);
    if (wmd[16] != 0) { plat_log("WMD: compressed modules are not supported"); return 0; }
    s32at(g + 0);
    for (i = 4; i < 20; i += 2) s16at(g + i);
    s32at(g + 20);
    patches = rd16(g + 4); patchmaps = rd16(g + 8); patchinfo = rd16(g + 12); drummaps = rd16(g + 16);
    end = (int)rd32(wmd + 24);
    if (56 + end > size) { plat_log("WMD: data_size beyond file"); return 0; }

    for (i = 0; i < patches; i++) s16at(d + o + i * 4 + 2);
    o = align8(o + patches * 4);
    for (i = 0; i < patchmaps; i++) {
        unsigned char *p = d + o + i * 20;
        s16at(p + 10); s16at(p + 12); s16at(p + 14); s16at(p + 16);
    }
    o = align8(o + patchmaps * 20);
    for (i = 0; i < patchinfo; i++) {
        unsigned char *p = d + o + i * 24;
        s32at(p + 0); s32at(p + 4); s32at(p + 12); s32at(p + 16); s32at(p + 20);
    }
    o = align8(o + patchinfo * 24);
    for (i = 0; i < drummaps; i++) s32at(d + o + i * 4);
    o = align8(o + drummaps * 4);

    for (i = 0; i < 8; i += 2) s16at(d + o + i);
    rawcount = rd16(d + o + 2); adpcmcount = rd16(d + o + 4);
    o += 8;
    for (i = 0; i < rawcount * 4; i++) s32at(d + o + i * 4);
    o += rawcount * 16;
    for (i = 0; i < adpcmcount; i++) {
        unsigned char *p = d + o + i * 48;
        int k;
        s32at(p); s32at(p + 4); s32at(p + 8);
        for (k = 0; k < 16; k++) s16at(p + 12 + k * 2);
        s32at(p + 44);
    }
    o += adpcmcount * 48;
    nbooks = (end - o) / 264;
    for (i = 0; i < nbooks; i++) {
        unsigned char *p = d + o + i * 264;
        int k;
        s32at(p); s32at(p + 4);
        for (k = 0; k < 128; k++) s16at(p + 8 + k * 2);
    }
    plat_log("WMD: %d patches, %d patchmaps, %d samples, %d raw / %d adpcm loops, %d books",
             patches, patchmaps, patchinfo, rawcount, adpcmcount, nbooks);
    return 1;
}

int x_swap_wsd(unsigned char *wsd, int size)
{
    int i, nseq, data_size, ntracks_total = 0;
    unsigned char *seqs = wsd + 32;

    if (size < 32 || memcmp(wsd, "SSEQ", 4) != 0) { plat_log("WSD: bad header"); return 0; }
    swap_module_header(wsd);
    nseq = rd16(wsd + 14);
    data_size = (int)rd32(wsd + 24);
    if (wsd[16] != 0) { plat_log("WSD: compressed sequences are not supported"); return 0; }

    for (i = 0; i < nseq; i++) {
        unsigned char *s = seqs + i * 16, *t;
        int tracks, k, len, pos;
        s16at(s); s16at(s + 2); s32at(s + 4); s32at(s + 8);
        tracks = rd16(s);
        len = (int)rd32(s + 4);
        pos = (int)rd32(s + 8);
        if (rd16(s + 2) != 0) continue;
        t = wsd + 32 + data_size + pos;
        if (32 + data_size + pos + len > size) { plat_log("WSD: sequence %d beyond file", i); return 0; }
        for (k = 0; k < tracks; k++) {
            int labels, dsize, l;
            s16at(t + 2); s16at(t + 4); s16at(t + 10); s16at(t + 12); s16at(t + 14); s32at(t + 16);
            labels = rd16(t + 14);
            dsize = (int)rd32(t + 16);
            t += 20;
            for (l = 0; l < labels; l++) s32at(t + l * 4);
            t += labels * 4 + dsize;
        }
        ntracks_total += tracks;
    }
    plat_log("WSD: %d sequences, %d tracks", nseq, ntracks_total);
    return 1;
}
