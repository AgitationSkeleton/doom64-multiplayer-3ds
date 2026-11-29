/* gfx_backend.h - what the GBI interpreter (gbi_interp.c) asks of a GPU backend.
 *
 * The interpreter does all N64-specific work on the CPU: display-list decode, matrix stack, vertex transform,
 * near-plane (w) clipping, fog factor, TMEM emulation and texture decode, RDP mode decode. A backend only has to
 * draw already-clipped triangles with:
 *   - positions in clip space of the full 320x240 N64 frame (x,y in [-w,w] covers the frame; z unused, no depth);
 *   - one RGBA8 texture (normalised u,v), point or bilinear, wrap/mirror/clamp per axis;
 *   - an RDP colour combiner (1 or 2 cycles of (A-B)*C+D on rgb and alpha), with PRIM/ENV/PRIM_LOD_FRAC constants;
 *   - optional fog (mix to fog colour by the vertex alpha slot `fog`), alpha test, and src-alpha blending;
 *   - a scissor rectangle in N64 pixels.
 * Backends: platform/host/gl_backend.c (OpenGL 2.0), platform/xbox/nv2a_backend.c (pbkit register combiners).
 */
#ifndef GFX_BACKEND_H
#define GFX_BACKEND_H

#include <ultra64.h>

typedef struct {
    float x, y, z, w;        /* clip space (frame-normalised) */
    float u, v;              /* normalised texture coordinates */
    float r, g, b, a;        /* shade colour, 0..1 */
    float fog;               /* fog factor 0..1 (1 = full fog colour) */
} GVtx;

/* decoded combiner input selectors (one cycle) */
enum {
    CC_COMBINED, CC_TEXEL0, CC_TEXEL1, CC_PRIM, CC_SHADE, CC_ENV, CC_ONE, CC_ZERO,
    CC_COMBINED_A, CC_TEXEL0_A, CC_TEXEL1_A, CC_PRIM_A, CC_SHADE_A, CC_ENV_A, CC_PRIM_LOD, CC_NOISE,
    CC_COUNT
};

typedef struct {
    u8 c[4];                 /* rgb a,b,c,d */
    u8 a[4];                 /* alpha a,b,c,d */
} GCycle;

typedef struct {
    GCycle cyc[2];
    u8  ncycles;             /* 1 or 2 */
    u8  blend;               /* 1 = src*a + dst*(1-a) */
    u8  fog;                 /* 1 = mix(colour, fogcolor, fog) before blending */
    u8  tex_filter;          /* 0 point, 1 bilinear */
    u8  use_tex;             /* combiner reads TEXEL0 */
    u8  pad[3];
    float alpha_ref;         /* alpha test: discard if alpha < ref; 0 = off */
    float prim[4], env[4], fogc[4];
    float prim_lod;
    void *tex;               /* backend texture handle (from gfxb_tex_create) */
    float scissor[4];        /* ulx, uly, lrx, lry in N64 pixels */
} GState;

/* frame */
void  gfxb_begin_frame(void);
void  gfxb_end_frame(void);              /* submit; present happens in plat code */
void  gfxb_clear(float r, float g, float b);

/* draw a list of triangles (n multiple of 3) */
void  gfxb_draw_tris(const GState *st, const GVtx *v, int n);

/* textures: RGBA8 pixels, row-major, w*h*4 bytes. wrap: 0 wrap, 1 mirror, 2 clamp */
void *gfxb_tex_create(int w, int h, const u32 *rgba, int wrap_s, int wrap_t);
void  gfxb_tex_destroy(void *tex);
int   gfxb_tex_pool_full(void);           /* backend ran out of texture memory: flush the cache next frame */
void  gfxb_tex_pool_reset(void);          /* called after every texture was destroyed */

/* screen grab for wipes: 320x240, bytes R,G,B,A per pixel (N64 cfb order), of the last presented frame */
void  gfxb_grab_320x240(u8 *dst);

/* [3DS] wipes drawn from one persistent copy of the last presented frame (i_platform.c), instead of a full-screen
   texture upload per strip per frame through the texture cache. 0 = not supported (the GBI path is used). */
int   gfxb_fbtex_supported(void);
void  gfxb_fbtex_capture(void);           /* the last presented frame -> the frame texture */
/* draw rows v0..v1 of the frame texture at N64 rows y0..y1 (full width); mode 0: colour = tex * k (opaque),
   mode 1: colour = tex + k, blended at alpha a (the melt) */
void  gfxb_fbtex_draw(float y0, float y1, float v0, float v1, const float *k, float a, int mode);

#endif
