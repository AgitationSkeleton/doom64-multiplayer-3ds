/* Clean-room subset of the libultra graphics utilities used by Doom 64 (guFrustum only). */
#ifndef _GU_H_
#define _GU_H_
#include "ultratypes.h"
#include "gbi.h"
void guFrustum(Mtx *m, float l, float r, float b, float t, float n, float f, float scale);
void guFrustumF(float mf[4][4], float l, float r, float b, float t, float n, float f, float scale);
void guMtxF2L(float mf[4][4], Mtx *m);
#endif
