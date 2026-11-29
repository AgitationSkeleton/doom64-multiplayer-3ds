/* r_main.c */

#include "doomdef.h"
#include "r_local.h"
#include "st_main.h"

/*===================================== */

/* */
/* subsectors */
/* */
//subsector_t		*vissubsectors[MAXVISSSEC], **lastvissubsector;

/* */
/* walls */
/* */
//viswall_t	viswalls[MAXWALLCMDS], *lastwallcmd;

/* */
/* planes */
/* */
//visplane_t	visplanes[MAXVISPLANES], *lastvisplane;

/* */
/* sprites */
/* */
//vissprite_t	vissprites[MAXVISSPRITES], *lastsprite_p, *vissprite_p;

/* */
/* openings / misc refresh memory */
/* */
//unsigned short	openings[MAXOPENINGS], *lastopening;


/*===================================== */

fixed_t		viewx, viewy, viewz;    // 800A6890, 800A6894, 800A6898
angle_t		viewangle;              // 800A689C
fixed_t		viewcos, viewsin;       // 800A68A0,
player_t	*viewplayer;            // 800A688C, 800a68a4

int			validcount;		/* increment every time a check is made */ // 800A6900
//int			framecount;		    /* incremented every frame */

/* */
/* sky mapping */
/* */
boolean     rendersky; // 800A68A8

#ifdef WIDEVIEW
byte        solidcols[400];                     /* [3DS] one per screen column: 400 in widescreen */
#else
byte        solidcols[320];                     // 800A6348
#endif
subsector_t *solidsubsectors[MAXSUBSECTORS];	// 800A6488  /* List of valid ranges to scan through */
subsector_t **endsubsector;				        // 800A6888    /* Pointer to the first free entry */
int numdrawsubsectors;                          // 800A68AC

vissprite_t	vissprites[MAXVISSPRITES];          // 800A6908
vissprite_t	*visspritehead;                     // 800A8108
int numdrawvissprites;                          // 800A68B0

int globallump;                                 // 800A68f8
int globalcm;                                   // 800A68FC

Mtx R_ProjectionMatrix;                         // 800A68B8
/*Mtx R_ProjectionMatrix =                          // 800A68B8
{
    0x00010000,	0x00000000,
    0x00000001,	0x00000000,
    0x00000000,	0xfffeffff,
    0x00000000,	0xffef0000,
    0x00000000,	0x00000000,
    0x00005555,	0x00000000,
    0x00000000,	0xfeed0000,
    0x00000000,	0xf7610000
};*/

Mtx R_ModelMatrix =                             // 8005b0C8
{
    0x00010000,	0x00000000,
    0x00000001,	0x00000000,
    0x00000000,	0x00010000,
    0x00000000,	0x00000001,
    0x00000000,	0x00000000,
    0x00000000,	0x00000000,
    0x00000000,	0x00000000,
    0x00000000,	0x00000000
};

/* */
/* precalculated math */
/* */
fixed_t*    finecosine = &finesine[FINEANGLES / 4]; // 8005B890

int         infraredFactor; // 800A810C
int         FlashEnvColor;  // 800A8110
fixed_t     quakeviewx;     // 800A8118
fixed_t     quakeviewy;     // 800A8114
mobj_t      *cameratarget;  // 800A5D70
angle_t     camviewpitch;   // 800A811C

fixed_t     scrollfrac;     // 800A812C
sector_t    *frontsector;	// 800A6340

#ifdef R_INTERP
/*
==============================================================================
=
= [R_INTERP] Frame interpolation between simulation tics
=
= R_InterpSave keeps every mobj's, sector's and player view's state at the start of each tic. While a frame is
= drawn between two tics, R_InterpBegin replaces the live values with ones blended between that saved state and
= the current one (by r_interpfrac), and R_InterpEnd puts the live values back, so the simulation never sees them.
= Anything that moved further than R_INTERP_SNAP in one tic (teleport, respawn) is drawn where it is.
=
==============================================================================
*/

int     r_interp = 0;
fixed_t r_interpfrac = FRACUNIT;
int     r_interpticked = 1;
static int r_interptic;
static int r_interpactive;

extern mobj_t mobjhead;

#define R_INTERP_SNAP   (64*FRACUNIT)
#define R_IABS(x)       ((x) < 0 ? -(x) : (x))

static fixed_t R_ILerp(fixed_t from, fixed_t to)
{
    return from + (fixed_t)(((long long)(to - from) * r_interpfrac) >> FRACBITS);
}

static angle_t R_ILerpAngle(angle_t from, angle_t to)
{
    return from + (angle_t)(((long long)(int)(to - from) * r_interpfrac) >> FRACBITS);
}

void R_InterpSave(void)
{
    mobj_t *mo;
    sector_t *sec;
    player_t *pl;
    int i, p;

    r_interptic++;

    for (mo = mobjhead.next; mo != &mobjhead; mo = mo->next)
    {
        mo->ix = mo->x;
        mo->iy = mo->y;
        mo->iz = mo->z;
        mo->iangle = mo->angle;
        mo->itic = r_interptic;
    }

    for (i = 0, sec = sectors; i < numsectors; i++, sec++)
    {
        sec->ifloor = sec->floorheight;
        sec->iceil = sec->ceilingheight;
    }

    for (p = 0, pl = players; p < MAXPLAYERS; p++, pl++)
    {
        pl->iviewz = pl->viewz;
        for (i = 0; i < NUMPSPRITES; i++)
        {
            pl->ipsx[i] = pl->psprites[i].sx;
            pl->ipsy[i] = pl->psprites[i].sy;
        }
    }
}

void R_InterpBegin(void)
{
    mobj_t *mo;
    sector_t *sec;
    player_t *pl;
    int i, p;

    r_interpactive = 0;
    if (!r_interp || (r_interpfrac >= FRACUNIT) || (r_interptic == 0))
        return;
    r_interpactive = 1;

    for (mo = mobjhead.next; mo != &mobjhead; mo = mo->next)
    {
        mo->cx = mo->x;
        mo->cy = mo->y;
        mo->cz = mo->z;
        mo->cangle = mo->angle;

        if (mo->itic != r_interptic)
            continue;
        if ((R_IABS(mo->x - mo->ix) > R_INTERP_SNAP) || (R_IABS(mo->y - mo->iy) > R_INTERP_SNAP) ||
            (R_IABS(mo->z - mo->iz) > R_INTERP_SNAP))
            continue;

        mo->x = R_ILerp(mo->ix, mo->x);
        mo->y = R_ILerp(mo->iy, mo->y);
        mo->z = R_ILerp(mo->iz, mo->z);
        mo->angle = R_ILerpAngle(mo->iangle, mo->angle);
    }

    for (i = 0, sec = sectors; i < numsectors; i++, sec++)
    {
        sec->cfloor = sec->floorheight;
        sec->cceil = sec->ceilingheight;
        sec->floorheight = R_ILerp(sec->ifloor, sec->floorheight);
        sec->ceilingheight = R_ILerp(sec->iceil, sec->ceilingheight);
    }

    for (p = 0, pl = players; p < MAXPLAYERS; p++, pl++)
    {
        pl->cviewz = pl->viewz;
        if (R_IABS(pl->viewz - pl->iviewz) <= R_INTERP_SNAP)
            pl->viewz = R_ILerp(pl->iviewz, pl->viewz);

        for (i = 0; i < NUMPSPRITES; i++)
        {
            pl->cpsx[i] = pl->psprites[i].sx;
            pl->cpsy[i] = pl->psprites[i].sy;
            if ((R_IABS(pl->psprites[i].sx - pl->ipsx[i]) <= R_INTERP_SNAP) &&
                (R_IABS(pl->psprites[i].sy - pl->ipsy[i]) <= R_INTERP_SNAP))
            {
                pl->psprites[i].sx = R_ILerp(pl->ipsx[i], pl->psprites[i].sx);
                pl->psprites[i].sy = R_ILerp(pl->ipsy[i], pl->psprites[i].sy);
            }
        }
    }
}

void R_InterpEnd(void)
{
    mobj_t *mo;
    sector_t *sec;
    player_t *pl;
    int i, p;

    if (!r_interpactive)
        return;
    r_interpactive = 0;

    for (mo = mobjhead.next; mo != &mobjhead; mo = mo->next)
    {
        mo->x = mo->cx;
        mo->y = mo->cy;
        mo->z = mo->cz;
        mo->angle = mo->cangle;
    }

    for (i = 0, sec = sectors; i < numsectors; i++, sec++)
    {
        sec->floorheight = sec->cfloor;
        sec->ceilingheight = sec->cceil;
    }

    for (p = 0, pl = players; p < MAXPLAYERS; p++, pl++)
    {
        pl->viewz = pl->cviewz;
        for (i = 0; i < NUMPSPRITES; i++)
        {
            pl->psprites[i].sx = pl->cpsx[i];
            pl->psprites[i].sy = pl->cpsy[i];
        }
    }
}
#endif /* R_INTERP */

/*============================================================================= */

/*
==============
=
= R_Init
=
==============
*/

Mtx R_ProjectionMatrixWide; // [MP] 2-player 320x120 views: same horizontal FOV, half the vertical
Mtx R_ProjectionMatrixTall; // [MP] 2-player 160x240 views (vertical split): ~74 deg horizontal, 2:3
Mtx R_ProjectionMatrixWS;   // [3DS] widescreen single view, 5:3: ~102 deg horizontal, same vertical FOV
fixed_t r_viewxscale = FRACUNIT; // [3DS] view-space x scale for the BSP tests (0.8 in widescreen)

void R_Init(void) // 800233E0
{
    R_InitData();
    guFrustum(&R_ProjectionMatrix, -8.0f, 8.0f, -6.0f, 6.0f, 8.0f, 3808.0f, 1.0f);
    guFrustum(&R_ProjectionMatrixWide, -8.0f, 8.0f, -3.0f, 3.0f, 8.0f, 3808.0f, 1.0f);
    guFrustum(&R_ProjectionMatrixTall, -6.0f, 6.0f, -9.0f, 9.0f, 8.0f, 3808.0f, 1.0f);
    guFrustum(&R_ProjectionMatrixWS, -10.0f, 10.0f, -6.0f, 6.0f, 8.0f, 3808.0f, 1.0f);

    /*PRINTF_D2(WHITE, 0, 10, "R_ProjectionMatrix[0][0] %x", R_ProjectionMatrix.m[0][0]);
    PRINTF_D2(WHITE, 0, 11, "R_ProjectionMatrix[0][1] %x", R_ProjectionMatrix.m[0][1]);
    PRINTF_D2(WHITE, 0, 12, "R_ProjectionMatrix[0][2] %x", R_ProjectionMatrix.m[0][2]);
    PRINTF_D2(WHITE, 0, 13, "R_ProjectionMatrix[0][3] %x", R_ProjectionMatrix.m[0][3]);
    PRINTF_D2(WHITE, 0, 14, "R_ProjectionMatrix[1][0] %x", R_ProjectionMatrix.m[1][0]);
    PRINTF_D2(WHITE, 0, 15, "R_ProjectionMatrix[1][1] %x", R_ProjectionMatrix.m[1][1]);
    PRINTF_D2(WHITE, 0, 16, "R_ProjectionMatrix[1][2] %x", R_ProjectionMatrix.m[1][2]);
    PRINTF_D2(WHITE, 0, 17, "R_ProjectionMatrix[1][3] %x", R_ProjectionMatrix.m[1][3]);
    PRINTF_D2(WHITE, 0, 18, "R_ProjectionMatrix[2][0] %x", R_ProjectionMatrix.m[2][0]);
    PRINTF_D2(WHITE, 0, 19, "R_ProjectionMatrix[2][1] %x", R_ProjectionMatrix.m[2][1]);
    PRINTF_D2(WHITE, 0, 20, "R_ProjectionMatrix[2][2] %x", R_ProjectionMatrix.m[2][2]);
    PRINTF_D2(WHITE, 0, 21, "R_ProjectionMatrix[2][3] %x", R_ProjectionMatrix.m[2][3]);
    PRINTF_D2(WHITE, 0, 22, "R_ProjectionMatrix[3][0] %x", R_ProjectionMatrix.m[3][0]);
    PRINTF_D2(WHITE, 0, 23, "R_ProjectionMatrix[3][1] %x", R_ProjectionMatrix.m[3][1]);
    PRINTF_D2(WHITE, 0, 24, "R_ProjectionMatrix[3][2] %x", R_ProjectionMatrix.m[3][2]);
    PRINTF_D2(WHITE, 0, 25, "R_ProjectionMatrix[3][3] %x", R_ProjectionMatrix.m[3][3]);
    while(1){}*/
}


/*
==============
=
= R_RenderView
=
==============
*/

void R_RenderPlayerView(void) // 80023448
{
	fixed_t pitch;
	fixed_t Fnear, FnearA, FnearB;
	fixed_t sin, cos;
	mobj_t *cam;

	/* [MP] each splitscreen view renders its own player; a scripted (non-player)
	   camera is shared by every view */
	viewplayer = mp_viewplayer ? mp_viewplayer : &players[0];

#ifdef WIDEVIEW
	R_WIDEMARK(r_viewxscale != FRACUNIT);   /* [3DS] the 3D view (sky, world) fills the widescreen */
#endif

	cam = cameratarget;
	if ((cam == NULL) || (cam->player != NULL))
		cam = viewplayer->mo;

	if (MP_ACTIVE())
		ST_UpdateFlashPlayer(viewplayer);

    if (cam == viewplayer->mo)
    {
        viewz = viewplayer->viewz;
        pitch = viewplayer->recoilpitch >> ANGLETOFINESHIFT;
    }
    else
    {
        viewz = cam->z;
        pitch = camviewpitch >> ANGLETOFINESHIFT;
    }

    viewx = cam->x;
    viewy = cam->y;
    viewz += quakeviewy;

	viewangle = cam->angle + quakeviewx;
	viewcos = finecosine[viewangle >> ANGLETOFINESHIFT];
	viewsin = finesine[viewangle >> ANGLETOFINESHIFT];

	// Phase 1
	R_BSP();

	gDPSetEnvColorD64(GFX1++, FlashEnvColor);

	// Phase 2
	if (rendersky)
    {
        R_STEREOMARK(RS_SKY);
        R_RenderSKY();
        gDPPipeSync(GFX1++);
    }

    gDPSetCycleType(GFX1++, G_CYC_2CYCLE);
    gDPSetTextureLOD(GFX1++, G_TL_TILE);
    gDPSetTextureLUT(GFX1++, G_TT_RGBA16);
    gDPSetTexturePersp(GFX1++, G_TP_PERSP);
    gDPSetAlphaCompare(GFX1++, G_AC_THRESHOLD);
    gDPSetBlendColor(GFX1++, 0, 0, 0, 0);

    gDPSetCombineMode(GFX1++, G_CC_D64COMB07, G_CC_D64COMB08);

    gDPSetRenderMode(GFX1++, G_RM_FOG_SHADE_A, G_RM_TEX_EDGE2);

    FnearA = (1000 - FogNear);
    FnearB = ((0-FogNear) << 8) + 128000;
    Fnear  = (((128000 / FnearA) << 16) | ((FnearB / FnearA) & 0xffff));
    gMoveWd(GFX1++, G_MW_FOG, G_MWO_FOG, Fnear);

    // Apply Fog Color
    gDPSetFogColorD64(GFX1++, FogColor);

    sin = finesine[pitch];
    cos = finecosine[pitch];

    gSPMatrix(GFX1++, OS_K0_TO_PHYSICAL(MTX1), G_MTX_MODELVIEW| G_MTX_LOAD | G_MTX_NOPUSH);
    MTX1->m[0][0] = 0x10000;
    MTX1->m[0][1] = 0;
    MTX1->m[0][2] = ((cos & 0xffff0000) >> 16);
    MTX1->m[0][3] = ((-sin) & 0xffff0000);
    MTX1->m[1][0] = ((sin & 0xffff0000) >> 16);
    MTX1->m[1][1] = (cos & 0xffff0000);
    MTX1->m[1][2] = 0;
    MTX1->m[1][3] = 1;
    MTX1->m[2][0] = 0;
    MTX1->m[2][1] = 0;
    MTX1->m[2][2] = (cos & 0xffff);
    MTX1->m[2][3] = (((-sin) << 16) & 0xffff0000);
    MTX1->m[3][0] = (sin & 0xffff);
    MTX1->m[3][1] = ((cos << 16) & 0xffff0000);
    MTX1->m[3][2] = 0;
    MTX1->m[3][3] = 0;
    MTX1++;

    sin = viewsin;
    cos = viewcos;

    gSPMatrix(GFX1++, OS_K0_TO_PHYSICAL(MTX1), G_MTX_MODELVIEW| G_MTX_MUL | G_MTX_NOPUSH);
    MTX1->m[0][0] = (sin & 0xffff0000);
    MTX1->m[0][1] = ((-cos) & 0xffff0000);
    MTX1->m[0][2] = 1;
    MTX1->m[0][3] = 0;
    MTX1->m[1][0] = (cos & 0xffff0000);
    MTX1->m[1][1] = (sin & 0xffff0000);
    MTX1->m[1][2] = 0;
    MTX1->m[1][3] = 1;
    MTX1->m[2][0] = ((sin << 16) & 0xffff0000);
    MTX1->m[2][1] = (((-cos) << 16) & 0xffff0000);
    MTX1->m[2][2] = 0;
    MTX1->m[2][3] = 0;
    MTX1->m[3][0] = ((cos << 16) & 0xffff0000);
    MTX1->m[3][1] = ((sin << 16) & 0xffff0000);
    MTX1->m[3][2] = 0;
    MTX1->m[3][3] = 0;
    MTX1++;

    gSPMatrix(GFX1++, OS_K0_TO_PHYSICAL(MTX1), G_MTX_MODELVIEW| G_MTX_MUL | G_MTX_NOPUSH);
    MTX1->m[0][0] = 0x10000;
    MTX1->m[0][1] = 0;
    MTX1->m[0][2] = 1;
    MTX1->m[0][3] = 0;
    MTX1->m[1][0] = 0;
    MTX1->m[1][1] = 0x10000;
    MTX1->m[1][2] = ((-viewx) & 0xffff0000) | (((-viewz) >> 16) & 0xffff);
    MTX1->m[1][3] = (viewy & 0xffff0000) | 1;
    MTX1->m[2][0] = 0;
    MTX1->m[2][1] = 0;
    MTX1->m[2][2] = 0;
    MTX1->m[2][3] = 0;
    MTX1->m[3][0] = 0;
    MTX1->m[3][1] = 0;
    MTX1->m[3][2] = (((-viewx) << 16) & 0xffff0000) | ((-viewz) & 0xffff);
    MTX1->m[3][3] = ((viewy << 16) & 0xffff0000);
    MTX1++;

    // Phase 3
    R_STEREOMARK(RS_WORLD);
    R_RenderAll();
    R_STEREOMARK(RS_WEAPON);

#ifdef WIDEVIEW
    R_WIDEMARK(0);                          /* [3DS] the weapon and HUD stay 4:3 */
#endif
    if (cam == viewplayer->mo)
        R_RenderPSprites();
    R_STEREOMARK(RS_SCREEN);
}

/*============================================================================= */

/*
===============================================================================
=
= R_PointOnSide
=
= Returns side 0 (front) or 1 (back)
===============================================================================
*/
int	R_PointOnSide(int x, int y, node_t *node) // 80023B6C
{
	fixed_t	dx, dy;
	fixed_t	left, right;

	if (!node->line.dx)
	{
		if (x <= node->line.x)
			return (node->line.dy > 0);
		return (node->line.dy < 0);
	}
	if (!node->line.dy)
	{
		if (y <= node->line.y)
			return (node->line.dx < 0);
		return (node->line.dx > 0);
	}

	dx = (x - node->line.x);
	dy = (y - node->line.y);

	left = (node->line.dy >> 16) * (dx >> 16);
	right = (dy >> 16) * (node->line.dx >> 16);

	if (right < left)
		return 0;		/* front side */
	return 1;			/* back side */
}

/*
==============
=
= R_PointInSubsector
=
==============
*/

struct subsector_s *R_PointInSubsector(fixed_t x, fixed_t y) // 80023C44
{
	node_t	*node;
	int		side, nodenum;

	if (!numnodes)				/* single subsector is a special case */
		return subsectors;

	nodenum = numnodes - 1;

	while (!(nodenum & NF_SUBSECTOR))
	{
		node = &nodes[nodenum];
		side = R_PointOnSide(x, y, node);
		nodenum = node->children[side];
	}

	return &subsectors[nodenum & ~NF_SUBSECTOR];
}

/*
===============================================================================
=
= R_PointToAngle
=
===============================================================================
*/

extern	angle_t	tantoangle[SLOPERANGE + 1];

int SlopeDiv(unsigned num, unsigned den) // 80023D10
{
	unsigned ans;
	if (den < 512)
		return SLOPERANGE;
	ans = (num << 3) / (den >> 8);
	return ans <= SLOPERANGE ? ans : SLOPERANGE;
}

angle_t R_PointToAngle2(fixed_t x1, fixed_t y1, fixed_t x2, fixed_t y2) // 80023D60
{
	int		x;
	int		y;

	x = x2 - x1;
	y = y2 - y1;

	if ((!x) && (!y))
		return 0;

	if (x >= 0)
	{	/* x >=0 */
		if (y >= 0)
		{	/* y>= 0 */
			if (x>y)
				return tantoangle[SlopeDiv(y, x)];     /* octant 0 */
			else
				return ANG90 - 1 - tantoangle[SlopeDiv(x, y)];  /* octant 1 */
		}
		else
		{	/* y<0 */
			y = -y;
			if (x>y)
				return -tantoangle[SlopeDiv(y, x)];  /* octant 8 */
			else
				return ANG270 + tantoangle[SlopeDiv(x, y)];  /* octant 7 */
		}
	}
	else
	{	/* x<0 */
		x = -x;
		if (y >= 0)
		{	/* y>= 0 */
			if (x>y)
				return ANG180 - 1 - tantoangle[SlopeDiv(y, x)]; /* octant 3 */
			else
				return ANG90 + tantoangle[SlopeDiv(x, y)];  /* octant 2 */
		}
		else
		{	/* y<0 */
			y = -y;
			if (x>y)
				return ANG180 + tantoangle[SlopeDiv(y, x)];  /* octant 4 */
			else
				return ANG270 - 1 - tantoangle[SlopeDiv(x, y)];  /* octant 5 */
		}
	}
}
