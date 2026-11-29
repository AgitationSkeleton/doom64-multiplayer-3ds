/* gbi_tex.h - RDP texture memory (TMEM) emulation and decoded-texture cache. */
#ifndef GBI_TEX_H
#define GBI_TEX_H

#include <ultra64.h>

typedef struct {
    void *handle;      /* backend texture */
    int   w, h;        /* decoded size in texels */
    int   shift_s, shift_t;
    float uls, ult;    /* tile origin in texels */
} GTexInfo;

void gtex_init(void);
void gtex_begin_frame(void);
void gtex_set_timg(u32 w0, u32 w1);
void gtex_set_tile(u32 w0, u32 w1);
void gtex_set_tile_size(u32 w0, u32 w1);
void gtex_load_block(u32 w0, u32 w1);
void gtex_load_tile(u32 w0, u32 w1);
void gtex_load_tlut(u32 w0, u32 w1);
int  gtex_bind(int tile, u32 othermode_h, GTexInfo *out);
void gtex_set_budget(int bytes);
void gtex_stats(int *uploads, int *cached);

#endif
