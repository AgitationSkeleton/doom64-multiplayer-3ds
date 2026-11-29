/*
 * Clean-room minimal F3DEX (GBI1) display-list header for the Xbox/host build of Doom 64 splitscreen.
 *
 * Written from public descriptions of the RDP/F3DEX command formats. It defines only what the Doom 64 code
 * base uses, and its encodings are what platform/common/gbi_interp.c decodes. Nintendo SDK headers are not
 * copied. Word layout: every command is two 32-bit words (w0, w1); pointers sit in w1 (32-bit targets only).
 */
#ifndef _GBI_H_
#define _GBI_H_

#include "ultratypes.h"

/* ---------------------------------------------------------------- types */

typedef struct { u32 w0, w1; } Gwords;
typedef union { Gwords words; long long int force_structure_alignment; } Gfx;

typedef struct {
    short          ob[3];   /* x, y, z */
    unsigned short flag;
    short          tc[2];   /* s, t (S10.5) */
    unsigned char  cn[4];   /* colour, written by the game as one 32-bit RGBA int */
} Vtx_t;
typedef union { Vtx_t v; long long int force_structure_alignment; } Vtx;

typedef long Mtx_t[4][4];   /* N64 fixed point: words 0-7 integer halves, 8-15 fraction halves */
typedef union { Mtx_t m; long long int force_structure_alignment; } Mtx;

typedef struct { short vscale[4]; short vtrans[4]; } Vp_t;  /* quarter pixels */
typedef union { Vp_t vp; long long int force_structure_alignment; } Vp;

typedef struct { u32 w0, w1; } Acmd;   /* unused audio list type (audio.h prototypes only) */

/* ---------------------------------------------------------------- opcodes */

#define G_SPNOOP            0x00
#define G_MTX               0x01
#define G_MOVEMEM           0x03
#define G_VTX               0x04
#define G_DL                0x06
#define G_TRI2              0xB1
#define G_RDPHALF_2         0xB3
#define G_RDPHALF_1         0xB4
#define G_LINE3D            0xB5
#define G_CLEARGEOMETRYMODE 0xB6
#define G_SETGEOMETRYMODE   0xB7
#define G_ENDDL             0xB8
#define G_SETOTHERMODE_L    0xB9
#define G_SETOTHERMODE_H    0xBA
#define G_TEXTURE           0xBB
#define G_MOVEWORD          0xBC
#define G_POPMTX            0xBD
#define G_CULLDL            0xBE
#define G_TRI1              0xBF

#define G_NOOP              0xC0
#define G_TEXRECT           0xE4
#define G_TEXRECTFLIP       0xE5
#define G_RDPLOADSYNC       0xE6
#define G_RDPPIPESYNC       0xE7
#define G_RDPTILESYNC       0xE8
#define G_RDPFULLSYNC       0xE9
#define G_SETSCISSOR        0xED
#define G_SETPRIMDEPTH      0xEE
#define G_RDPSETOTHERMODE   0xEF
#define G_LOADTLUT          0xF0
#define G_SETTILESIZE       0xF2
#define G_LOADBLOCK         0xF3
#define G_LOADTILE          0xF4
#define G_SETTILE           0xF5
#define G_FILLRECT          0xF6
#define G_SETFILLCOLOR      0xF7
#define G_SETFOGCOLOR       0xF8
#define G_SETBLENDCOLOR     0xF9
#define G_SETPRIMCOLOR      0xFA
#define G_SETENVCOLOR       0xFB
#define G_SETCOMBINE        0xFC
#define G_SETTIMG           0xFD
#define G_SETZIMG           0xFE
#define G_SETCIMG           0xFF

/* ---------------------------------------------------------------- constants */

#define G_ON  1
#define G_OFF 0
#define G_MAXZ 0x03ff

#define G_MTX_MODELVIEW  0x00
#define G_MTX_PROJECTION 0x01
#define G_MTX_MUL        0x00
#define G_MTX_LOAD       0x02
#define G_MTX_NOPUSH     0x00
#define G_MTX_PUSH       0x04

#define G_MV_VIEWPORT 0x80

#define G_MW_MATRIX     0x00
#define G_MW_NUMLIGHT   0x02
#define G_MW_CLIP       0x04
#define G_MW_SEGMENT    0x06
#define G_MW_FOG        0x08
#define G_MW_LIGHTCOL   0x0a
#define G_MW_POINTS     0x0c
#define G_MW_PERSPNORM  0x0e

#define G_MWO_SEGMENT_0       0x00
#define G_MWO_CLIP_RNX        0x04
#define G_MWO_CLIP_RNY        0x0c
#define G_MWO_CLIP_RPX        0x14
#define G_MWO_CLIP_RPY        0x1c
#define G_MWO_FOG             0x00
#define G_MWO_MATRIX_XX_XY_I  0x00

#define G_ZBUFFER            0x00000001
#define G_SHADE              0x00000004
#define G_SHADING_SMOOTH     0x00000200
#define G_CULL_FRONT         0x00001000
#define G_CULL_BACK          0x00002000
#define G_CULL_BOTH          0x00003000
#define G_FOG                0x00010000
#define G_LIGHTING           0x00020000
#define G_TEXTURE_GEN        0x00040000
#define G_TEXTURE_GEN_LINEAR 0x00080000
#define G_LOD                0x00100000
#define G_CLIPPING           0x00800000

#define G_IM_FMT_RGBA 0
#define G_IM_FMT_YUV  1
#define G_IM_FMT_CI   2
#define G_IM_FMT_IA   3
#define G_IM_FMT_I    4
#define G_IM_SIZ_4b   0
#define G_IM_SIZ_8b   1
#define G_IM_SIZ_16b  2
#define G_IM_SIZ_32b  3

#define G_TX_LOADTILE   7
#define G_TX_RENDERTILE 0
#define G_TX_NOMIRROR   0
#define G_TX_WRAP       0
#define G_TX_MIRROR     0x1
#define G_TX_CLAMP      0x2
#define G_TX_NOMASK     0
#define G_TX_NOLOD      0

#define G_SC_NON_INTERLACE 0
#define G_SC_ODD_INTERLACE 3
#define G_SC_EVEN_INTERLACE 2

/* other mode H */
#define G_MDSFT_ALPHADITHER 4
#define G_MDSFT_RGBDITHER   6
#define G_MDSFT_COMBKEY     8
#define G_MDSFT_TEXTCONV    9
#define G_MDSFT_TEXTFILT    12
#define G_MDSFT_TEXTLUT     14
#define G_MDSFT_TEXTLOD     16
#define G_MDSFT_TEXTDETAIL  17
#define G_MDSFT_TEXTPERSP   19
#define G_MDSFT_CYCLETYPE   20
#define G_MDSFT_PIPELINE    23
/* other mode L */
#define G_MDSFT_ALPHACOMPARE 0
#define G_MDSFT_ZSRCSEL      2
#define G_MDSFT_RENDERMODE   3

#define G_CYC_1CYCLE (0 << G_MDSFT_CYCLETYPE)
#define G_CYC_2CYCLE (1 << G_MDSFT_CYCLETYPE)
#define G_CYC_COPY   (2 << G_MDSFT_CYCLETYPE)
#define G_CYC_FILL   (3 << G_MDSFT_CYCLETYPE)
#define G_TP_NONE    (0 << G_MDSFT_TEXTPERSP)
#define G_TP_PERSP   (1 << G_MDSFT_TEXTPERSP)
#define G_TL_TILE    (0 << G_MDSFT_TEXTLOD)
#define G_TL_LOD     (1 << G_MDSFT_TEXTLOD)
#define G_TT_NONE    (0 << G_MDSFT_TEXTLUT)
#define G_TT_RGBA16  (2 << G_MDSFT_TEXTLUT)
#define G_TT_IA16    (3 << G_MDSFT_TEXTLUT)
#define G_TF_POINT   (0 << G_MDSFT_TEXTFILT)
#define G_TF_AVERAGE (3 << G_MDSFT_TEXTFILT)
#define G_TF_BILERP  (2 << G_MDSFT_TEXTFILT)
#define G_AC_NONE      (0 << G_MDSFT_ALPHACOMPARE)
#define G_AC_THRESHOLD (1 << G_MDSFT_ALPHACOMPARE)
#define G_AC_DITHER    (3 << G_MDSFT_ALPHACOMPARE)

/* combiner inputs */
#define G_CCMUX_COMBINED        0
#define G_CCMUX_TEXEL0          1
#define G_CCMUX_TEXEL1          2
#define G_CCMUX_PRIMITIVE       3
#define G_CCMUX_SHADE           4
#define G_CCMUX_ENVIRONMENT     5
#define G_CCMUX_CENTER          6
#define G_CCMUX_SCALE           6
#define G_CCMUX_COMBINED_ALPHA  7
#define G_CCMUX_TEXEL0_ALPHA    8
#define G_CCMUX_TEXEL1_ALPHA    9
#define G_CCMUX_PRIMITIVE_ALPHA 10
#define G_CCMUX_SHADE_ALPHA     11
#define G_CCMUX_ENV_ALPHA       12
#define G_CCMUX_LOD_FRACTION    13
#define G_CCMUX_PRIM_LOD_FRAC   14
#define G_CCMUX_NOISE           7
#define G_CCMUX_K4              7
#define G_CCMUX_K5              15
#define G_CCMUX_1               6
#define G_CCMUX_0               31

#define G_ACMUX_COMBINED      0
#define G_ACMUX_TEXEL0        1
#define G_ACMUX_TEXEL1        2
#define G_ACMUX_PRIMITIVE     3
#define G_ACMUX_SHADE         4
#define G_ACMUX_ENVIRONMENT   5
#define G_ACMUX_LOD_FRACTION  0
#define G_ACMUX_PRIM_LOD_FRAC 6
#define G_ACMUX_1             6
#define G_ACMUX_0             7

#define G_CC_SHADE 0, 0, 0, SHADE, 0, 0, 0, SHADE
#define G_CC_PASS2 0, 0, 0, COMBINED, 0, 0, 0, COMBINED

/* render mode bits */
#define AA_EN          0x8
#define Z_CMP          0x10
#define Z_UPD          0x20
#define IM_RD          0x40
#define CLR_ON_CVG     0x80
#define CVG_DST_CLAMP  0
#define CVG_DST_WRAP   0x100
#define CVG_DST_FULL   0x200
#define CVG_DST_SAVE   0x300
#define ZMODE_OPA      0
#define ZMODE_INTER    0x400
#define ZMODE_XLU      0x800
#define ZMODE_DEC      0xc00
#define CVG_X_ALPHA    0x1000
#define ALPHA_CVG_SEL  0x2000
#define FORCE_BL       0x4000
#define TEX_EDGE       0x0000

#define G_BL_CLR_IN  0
#define G_BL_CLR_MEM 1
#define G_BL_CLR_BL  2
#define G_BL_CLR_FOG 3
#define G_BL_1MA     0
#define G_BL_A_MEM   1
#define G_BL_A_IN    0
#define G_BL_A_FOG   1
#define G_BL_A_SHADE 2
#define G_BL_1       2
#define G_BL_0       3

#define GBL_c1(m1a, m1b, m2a, m2b) (m1a) << 30 | (m1b) << 26 | (m2a) << 22 | (m2b) << 18
#define GBL_c2(m1a, m1b, m2a, m2b) (m1a) << 28 | (m1b) << 24 | (m2a) << 20 | (m2b) << 16

#define RM_AA_OPA_SURF(clk) AA_EN | IM_RD | CVG_DST_CLAMP | ZMODE_OPA | ALPHA_CVG_SEL | \
    GBL_c##clk(G_BL_CLR_IN, G_BL_A_IN, G_BL_CLR_MEM, G_BL_A_MEM)
#define RM_RA_OPA_SURF(clk) AA_EN | CVG_DST_CLAMP | ZMODE_OPA | ALPHA_CVG_SEL | \
    GBL_c##clk(G_BL_CLR_IN, G_BL_A_IN, G_BL_CLR_MEM, G_BL_A_MEM)
#define RM_AA_XLU_LINE(clk) AA_EN | IM_RD | CVG_DST_CLAMP | CVG_X_ALPHA | ALPHA_CVG_SEL | FORCE_BL | ZMODE_XLU | \
    GBL_c##clk(G_BL_CLR_IN, G_BL_A_IN, G_BL_CLR_MEM, G_BL_1MA)
#define RM_OPA_SURF(clk) CVG_DST_CLAMP | FORCE_BL | ZMODE_OPA | \
    GBL_c##clk(G_BL_CLR_IN, G_BL_0, G_BL_CLR_IN, G_BL_1)
#define RM_XLU_SURF(clk) IM_RD | CVG_DST_FULL | FORCE_BL | ZMODE_OPA | \
    GBL_c##clk(G_BL_CLR_IN, G_BL_A_IN, G_BL_CLR_MEM, G_BL_1MA)
#define RM_TEX_EDGE(clk) CVG_DST_CLAMP | CVG_X_ALPHA | ALPHA_CVG_SEL | FORCE_BL | ZMODE_OPA | TEX_EDGE | AA_EN | \
    GBL_c##clk(G_BL_CLR_IN, G_BL_0, G_BL_CLR_IN, G_BL_1)

#define G_RM_AA_OPA_SURF   RM_AA_OPA_SURF(1)
#define G_RM_AA_OPA_SURF2  RM_AA_OPA_SURF(2)
#define G_RM_RA_OPA_SURF   RM_RA_OPA_SURF(1)
#define G_RM_RA_OPA_SURF2  RM_RA_OPA_SURF(2)
#define G_RM_AA_XLU_LINE   RM_AA_XLU_LINE(1)
#define G_RM_AA_XLU_LINE2  RM_AA_XLU_LINE(2)
#define G_RM_OPA_SURF      RM_OPA_SURF(1)
#define G_RM_OPA_SURF2     RM_OPA_SURF(2)
#define G_RM_XLU_SURF      RM_XLU_SURF(1)
#define G_RM_XLU_SURF2     RM_XLU_SURF(2)
#define G_RM_TEX_EDGE      RM_TEX_EDGE(1)
#define G_RM_TEX_EDGE2     RM_TEX_EDGE(2)
#define G_RM_FOG_SHADE_A   GBL_c1(G_BL_CLR_FOG, G_BL_A_SHADE, G_BL_CLR_IN, G_BL_1MA)
#define G_RM_FOG_PRIM_A    GBL_c1(G_BL_CLR_FOG, G_BL_A_FOG, G_BL_CLR_IN, G_BL_1MA)
#define G_RM_PASS          GBL_c1(G_BL_CLR_IN, G_BL_0, G_BL_CLR_IN, G_BL_1)
#define G_RM_OPA_CI        CVG_DST_CLAMP | ZMODE_OPA | GBL_c1(G_BL_CLR_IN, G_BL_0, G_BL_CLR_IN, G_BL_1)
#define G_RM_OPA_CI2       CVG_DST_CLAMP | ZMODE_OPA | GBL_c2(G_BL_CLR_IN, G_BL_0, G_BL_CLR_IN, G_BL_1)
#define G_RM_NOOP          GBL_c1(0, 0, 0, 0)
#define G_RM_NOOP2         GBL_c2(0, 0, 0, 0)

#define GPACK_RGBA5551(r, g, b, a) ((((r) << 8) & 0xf800) | (((g) << 3) & 0x7c0) | (((b) >> 2) & 0x3e) | ((a) & 0x1))

/* ---------------------------------------------------------------- packing helpers */

#define _SHIFTL(v, s, w) ((unsigned int)(((unsigned int)(v) & ((0x01 << (w)) - 1)) << (s)))
#define _SHIFTR(v, s, w) ((unsigned int)(((unsigned int)(v) >> (s)) & ((0x01 << (w)) - 1)))

#define gDma0p(pkt, c, s, l)   do { Gfx *_g = (Gfx *)(pkt); _g->words.w0 = _SHIFTL((c), 24, 8) | _SHIFTL((l), 0, 24); \
                                 _g->words.w1 = (unsigned int)(s); } while (0)
#define gImmp1(pkt, c, p0)     do { Gfx *_g = (Gfx *)(pkt); _g->words.w0 = _SHIFTL((c), 24, 8); _g->words.w1 = (unsigned int)(p0); } while (0)
#define gDPNoParam(pkt, cmd)   do { Gfx *_g = (Gfx *)(pkt); _g->words.w0 = _SHIFTL((cmd), 24, 8); _g->words.w1 = 0; } while (0)

/* ---------------------------------------------------------------- RSP */

#define gSPNoOp(pkt) gDPNoParam(pkt, G_SPNOOP)

#define gSPMatrix(pkt, m, p) do { Gfx *_g = (Gfx *)(pkt); \
    _g->words.w0 = _SHIFTL(G_MTX, 24, 8) | _SHIFTL((p), 16, 8) | _SHIFTL(sizeof(Mtx), 0, 16); \
    _g->words.w1 = (unsigned int)(m); } while (0)

#define gSPViewport(pkt, v) do { Gfx *_g = (Gfx *)(pkt); \
    _g->words.w0 = _SHIFTL(G_MOVEMEM, 24, 8) | _SHIFTL(G_MV_VIEWPORT, 16, 8) | _SHIFTL(sizeof(Vp), 0, 16); \
    _g->words.w1 = (unsigned int)(v); } while (0)

#define gSPVertex(pkt, v, n, v0) do { Gfx *_g = (Gfx *)(pkt); \
    _g->words.w0 = _SHIFTL(G_VTX, 24, 8) | _SHIFTL((v0) * 2, 16, 8) | _SHIFTL((n), 10, 6) | \
                   _SHIFTL(sizeof(Vtx) * (n) - 1, 0, 10); \
    _g->words.w1 = (unsigned int)(v); } while (0)

#define __gsTri(v0, v1, v2) (_SHIFTL((v0) * 2, 16, 8) | _SHIFTL((v1) * 2, 8, 8) | _SHIFTL((v2) * 2, 0, 8))

#define gSP1Triangle(pkt, v0, v1, v2, flag) do { Gfx *_g = (Gfx *)(pkt); \
    _g->words.w0 = _SHIFTL(G_TRI1, 24, 8); _g->words.w1 = __gsTri(v0, v1, v2); } while (0)

#define gSP2Triangles(pkt, v00, v01, v02, flag0, v10, v11, v12, flag1) do { Gfx *_g = (Gfx *)(pkt); \
    _g->words.w0 = _SHIFTL(G_TRI2, 24, 8) | __gsTri(v00, v01, v02); _g->words.w1 = __gsTri(v10, v11, v12); } while (0)

#define gSP1Quadrangle(pkt, v0, v1, v2, v3, flag) do { Gfx *_g = (Gfx *)(pkt); \
    _g->words.w0 = _SHIFTL(G_TRI2, 24, 8) | __gsTri(v0, v1, v2); _g->words.w1 = __gsTri(v0, v2, v3); } while (0)

#define gSPLine3D(pkt, v0, v1, flag) do { Gfx *_g = (Gfx *)(pkt); \
    _g->words.w0 = _SHIFTL(G_LINE3D, 24, 8); _g->words.w1 = __gsTri(v0, v1, 0); } while (0)

#define gSPTexture(pkt, s, t, level, tile, on) do { Gfx *_g = (Gfx *)(pkt); \
    _g->words.w0 = _SHIFTL(G_TEXTURE, 24, 8) | _SHIFTL((level), 11, 3) | _SHIFTL((tile), 8, 3) | _SHIFTL((on), 0, 8); \
    _g->words.w1 = _SHIFTL((s), 16, 16) | _SHIFTL((t), 0, 16); } while (0)

#define gSPSetGeometryMode(pkt, word)   gImmp1(pkt, G_SETGEOMETRYMODE, word)
#define gSPClearGeometryMode(pkt, word) gImmp1(pkt, G_CLEARGEOMETRYMODE, word)

#define gMoveWd(pkt, index, offset, data) do { Gfx *_g = (Gfx *)(pkt); \
    _g->words.w0 = _SHIFTL(G_MOVEWORD, 24, 8) | _SHIFTL((offset), 8, 16) | _SHIFTL((index), 0, 8); \
    _g->words.w1 = (unsigned int)(data); } while (0)

#define gSPSegment(pkt, segment, base) gMoveWd(pkt, G_MW_SEGMENT, (segment) * 4, base)
#define gSPFogFactor(pkt, fm, fo) gMoveWd(pkt, G_MW_FOG, G_MWO_FOG, (_SHIFTL(fm, 16, 16) | _SHIFTL(fo, 0, 16)))
#define gSPFogPosition(pkt, min, max) gSPFogFactor(pkt, (128000 / ((max) - (min))), \
    ((500 - (min)) * 256 / ((max) - (min))))

#define gSPDisplayList(pkt, dl) do { Gfx *_g = (Gfx *)(pkt); \
    _g->words.w0 = _SHIFTL(G_DL, 24, 8) | _SHIFTL(0, 16, 8); _g->words.w1 = (unsigned int)(dl); } while (0)
#define gSPBranchList(pkt, dl) do { Gfx *_g = (Gfx *)(pkt); \
    _g->words.w0 = _SHIFTL(G_DL, 24, 8) | _SHIFTL(1, 16, 8); _g->words.w1 = (unsigned int)(dl); } while (0)
#define gSPEndDisplayList(pkt) gDPNoParam(pkt, G_ENDDL)

/* texture rectangle: three words (rect, s/t, ds/dt). pkt is evaluated three times, as on N64. */
#define gSPTextureRectangle(pkt, xl, yl, xh, yh, tile, s, t, dsdx, dtdy) do { \
    { Gfx *_g = (Gfx *)(pkt); \
      _g->words.w0 = _SHIFTL(G_TEXRECT, 24, 8) | _SHIFTL((xh), 12, 12) | _SHIFTL((yh), 0, 12); \
      _g->words.w1 = _SHIFTL((tile), 24, 3) | _SHIFTL((xl), 12, 12) | _SHIFTL((yl), 0, 12); } \
    gImmp1(pkt, G_RDPHALF_1, (_SHIFTL((s), 16, 16) | _SHIFTL((t), 0, 16))); \
    gImmp1(pkt, G_RDPHALF_2, (_SHIFTL((dsdx), 16, 16) | _SHIFTL((dtdy), 0, 16))); } while (0)

/* ---------------------------------------------------------------- RDP */

#define gDPPipeSync(pkt) gDPNoParam(pkt, G_RDPPIPESYNC)
#define gDPLoadSync(pkt) gDPNoParam(pkt, G_RDPLOADSYNC)
#define gDPTileSync(pkt) gDPNoParam(pkt, G_RDPTILESYNC)
#define gDPFullSync(pkt) gDPNoParam(pkt, G_RDPFULLSYNC)
#define gDPNoOp(pkt)     gDPNoParam(pkt, G_NOOP)

#define gSPSetOtherMode(pkt, cmd, sft, len, data) do { Gfx *_g = (Gfx *)(pkt); \
    _g->words.w0 = _SHIFTL(cmd, 24, 8) | _SHIFTL(sft, 8, 8) | _SHIFTL(len, 0, 8); _g->words.w1 = (unsigned int)(data); } while (0)

#define gDPSetCycleType(pkt, type)    gSPSetOtherMode(pkt, G_SETOTHERMODE_H, G_MDSFT_CYCLETYPE, 2, type)
#define gDPSetTexturePersp(pkt, type) gSPSetOtherMode(pkt, G_SETOTHERMODE_H, G_MDSFT_TEXTPERSP, 1, type)
#define gDPSetTextureLOD(pkt, type)   gSPSetOtherMode(pkt, G_SETOTHERMODE_H, G_MDSFT_TEXTLOD, 1, type)
#define gDPSetTextureLUT(pkt, type)   gSPSetOtherMode(pkt, G_SETOTHERMODE_H, G_MDSFT_TEXTLUT, 2, type)
#define gDPSetTextureFilter(pkt, type) gSPSetOtherMode(pkt, G_SETOTHERMODE_H, G_MDSFT_TEXTFILT, 2, type)
#define gDPSetAlphaCompare(pkt, type) gSPSetOtherMode(pkt, G_SETOTHERMODE_L, G_MDSFT_ALPHACOMPARE, 2, type)
#define gDPSetRenderMode(pkt, c0, c1) gSPSetOtherMode(pkt, G_SETOTHERMODE_L, G_MDSFT_RENDERMODE, 29, (c0) | (c1))

#define gSetImage(pkt, cmd, fmt, siz, width, i) do { Gfx *_g = (Gfx *)(pkt); \
    _g->words.w0 = _SHIFTL(cmd, 24, 8) | _SHIFTL(fmt, 21, 3) | _SHIFTL(siz, 19, 2) | _SHIFTL((width) - 1, 0, 12); \
    _g->words.w1 = (unsigned int)(i); } while (0)
#define gDPSetColorImage(pkt, f, s, w, i)   gSetImage(pkt, G_SETCIMG, f, s, w, i)
#define gDPSetTextureImage(pkt, f, s, w, i) gSetImage(pkt, G_SETTIMG, f, s, w, i)

#define GCCc0w0(saRGB0, mRGB0, saA0, mA0) \
    (_SHIFTL((saRGB0), 20, 4) | _SHIFTL((mRGB0), 15, 5) | _SHIFTL((saA0), 12, 3) | _SHIFTL((mA0), 9, 3))
#define GCCc1w0(saRGB1, mRGB1) (_SHIFTL((saRGB1), 5, 4) | _SHIFTL((mRGB1), 0, 5))
#define GCCc0w1(sbRGB0, aRGB0, sbA0, aA0) \
    (_SHIFTL((sbRGB0), 28, 4) | _SHIFTL((aRGB0), 15, 3) | _SHIFTL((sbA0), 12, 3) | _SHIFTL((aA0), 9, 3))
#define GCCc1w1(sbRGB1, saA1, mA1, aRGB1, sbA1, aA1) \
    (_SHIFTL((sbRGB1), 24, 4) | _SHIFTL((saA1), 21, 3) | _SHIFTL((mA1), 18, 3) | _SHIFTL((aRGB1), 6, 3) | \
     _SHIFTL((sbA1), 3, 3) | _SHIFTL((aA1), 0, 3))

#define gDPSetCombineLERP(pkt, a0, b0, c0, d0, Aa0, Ab0, Ac0, Ad0, a1, b1, c1, d1, Aa1, Ab1, Ac1, Ad1) do { \
    Gfx *_g = (Gfx *)(pkt); \
    _g->words.w0 = _SHIFTL(G_SETCOMBINE, 24, 8) | \
        _SHIFTL(GCCc0w0(G_CCMUX_##a0, G_CCMUX_##c0, G_ACMUX_##Aa0, G_ACMUX_##Ac0) | \
                GCCc1w0(G_CCMUX_##a1, G_CCMUX_##c1), 0, 24); \
    _g->words.w1 = (unsigned int)(GCCc0w1(G_CCMUX_##b0, G_CCMUX_##d0, G_ACMUX_##Ab0, G_ACMUX_##Ad0) | \
                                  GCCc1w1(G_CCMUX_##b1, G_ACMUX_##Aa1, G_ACMUX_##Ac1, G_CCMUX_##d1, \
                                          G_ACMUX_##Ab1, G_ACMUX_##Ad1)); } while (0)
#define gDPSetCombineMode(pkt, a, b) gDPSetCombineLERP(pkt, a, b)

#define gDPSetColor(pkt, c, d) do { Gfx *_g = (Gfx *)(pkt); _g->words.w0 = _SHIFTL(c, 24, 8); \
    _g->words.w1 = (unsigned int)(d); } while (0)
#define DPRGBColor(pkt, cmd, r, g, b, a) gDPSetColor(pkt, cmd, \
    (_SHIFTL(r, 24, 8) | _SHIFTL(g, 16, 8) | _SHIFTL(b, 8, 8) | _SHIFTL(a, 0, 8)))
#define gDPSetEnvColor(pkt, r, g, b, a)   DPRGBColor(pkt, G_SETENVCOLOR, r, g, b, a)
#define gDPSetBlendColor(pkt, r, g, b, a) DPRGBColor(pkt, G_SETBLENDCOLOR, r, g, b, a)
#define gDPSetFogColor(pkt, r, g, b, a)   DPRGBColor(pkt, G_SETFOGCOLOR, r, g, b, a)
#define gDPSetFillColor(pkt, d)           gDPSetColor(pkt, G_SETFILLCOLOR, (d))
#define gDPSetPrimColor(pkt, m, l, r, g, b, a) do { Gfx *_g = (Gfx *)(pkt); \
    _g->words.w0 = _SHIFTL(G_SETPRIMCOLOR, 24, 8) | _SHIFTL(m, 8, 8) | _SHIFTL(l, 0, 8); \
    _g->words.w1 = _SHIFTL(r, 24, 8) | _SHIFTL(g, 16, 8) | _SHIFTL(b, 8, 8) | _SHIFTL(a, 0, 8); } while (0)

#define gDPFillRectangle(pkt, ulx, uly, lrx, lry) do { Gfx *_g = (Gfx *)(pkt); \
    _g->words.w0 = _SHIFTL(G_FILLRECT, 24, 8) | _SHIFTL((lrx), 14, 10) | _SHIFTL((lry), 2, 10); \
    _g->words.w1 = _SHIFTL((ulx), 14, 10) | _SHIFTL((uly), 2, 10); } while (0)

#define gDPSetScissor(pkt, mode, ulx, uly, lrx, lry) do { Gfx *_g = (Gfx *)(pkt); \
    _g->words.w0 = _SHIFTL(G_SETSCISSOR, 24, 8) | _SHIFTL((int)(ulx) * 4, 12, 12) | _SHIFTL((int)(uly) * 4, 0, 12); \
    _g->words.w1 = _SHIFTL(mode, 24, 2) | _SHIFTL((int)(lrx) * 4, 12, 12) | _SHIFTL((int)(lry) * 4, 0, 12); } while (0)

#define gDPSetTile(pkt, fmt, siz, line, tmem, tile, palette, cmt, maskt, shiftt, cms, masks, shifts) do { \
    Gfx *_g = (Gfx *)(pkt); \
    _g->words.w0 = _SHIFTL(G_SETTILE, 24, 8) | _SHIFTL(fmt, 21, 3) | _SHIFTL(siz, 19, 2) | _SHIFTL(line, 9, 9) | \
                   _SHIFTL(tmem, 0, 9); \
    _g->words.w1 = _SHIFTL(tile, 24, 3) | _SHIFTL(palette, 20, 4) | _SHIFTL(cmt, 18, 2) | _SHIFTL(maskt, 14, 4) | \
                   _SHIFTL(shiftt, 10, 4) | _SHIFTL(cms, 8, 2) | _SHIFTL(masks, 4, 4) | _SHIFTL(shifts, 0, 4); } while (0)

#define gDPLoadTileGeneric(pkt, c, tile, uls, ult, lrs, lrt) do { Gfx *_g = (Gfx *)(pkt); \
    _g->words.w0 = _SHIFTL(c, 24, 8) | _SHIFTL(uls, 12, 12) | _SHIFTL(ult, 0, 12); \
    _g->words.w1 = _SHIFTL(tile, 24, 3) | _SHIFTL(lrs, 12, 12) | _SHIFTL(lrt, 0, 12); } while (0)
#define gDPSetTileSize(pkt, t, uls, ult, lrs, lrt) gDPLoadTileGeneric(pkt, G_SETTILESIZE, t, uls, ult, lrs, lrt)
#define gDPLoadTile(pkt, t, uls, ult, lrs, lrt)    gDPLoadTileGeneric(pkt, G_LOADTILE, t, uls, ult, lrs, lrt)

#define gDPLoadBlock(pkt, tile, uls, ult, lrs, dxt) do { Gfx *_g = (Gfx *)(pkt); \
    _g->words.w0 = _SHIFTL(G_LOADBLOCK, 24, 8) | _SHIFTL(uls, 12, 12) | _SHIFTL(ult, 0, 12); \
    _g->words.w1 = _SHIFTL(tile, 24, 3) | _SHIFTL(lrs, 12, 12) | _SHIFTL(dxt, 0, 12); } while (0)

#define gDPLoadTLUTCmd(pkt, tile, num) do { Gfx *_g = (Gfx *)(pkt); \
    _g->words.w0 = _SHIFTL(G_LOADTLUT, 24, 8); _g->words.w1 = _SHIFTL((tile), 24, 3) | _SHIFTL((num), 14, 10); } while (0)

#endif /* _GBI_H_ */
