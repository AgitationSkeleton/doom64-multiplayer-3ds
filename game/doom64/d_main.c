/* D_main.c  */

#include "i_main.h"
#include "doomdef.h"
#include "p_spec.h"
#include "r_local.h"

int gamevbls;		            // 80063130 /* may not really be vbls in multiplayer */
int gametic;		            // 80063134
int ticsinframe;                // 80063138 /* how many tics since last drawer */
int ticon;			            // 8006313C
int lastticon;                  // 80063140
int vblsinframe[MAXPLAYERS];	// 80063144 /* range from 4 to 8 */
int ticbuttons[MAXPLAYERS];		// 80063148
int oldticbuttons[MAXPLAYERS];	// 8006314C

#ifdef XPAD
int ticxpad[MAXPLAYERS];    // [XPAD] extended pad state for this tic (see doomdef.h)
#endif

buttons_t   *BT_DATA[MAXPLAYERS];// 800A559C

extern boolean run_hectic_demo;

void D_DoomMain(void) // 800027C0
{
    int exit;

    I_Init();
    Z_Init();
    W_Init();
    R_Init();
    ST_Init();

    gamevbls = 0;
    gametic = 0;
    ticsinframe = 0;
    ticon = 0;
    D_memset(ticbuttons, 0, sizeof(ticbuttons));
    D_memset(oldticbuttons, 0, sizeof(oldticbuttons));

    MP_InitMapInfo(); // [MP] map names/music/episodes (MPINFO lump)
    I_DebugInit();    // [MP] USB debug log (DEBUG_USB builds only)
    I_LoadSettings(); // [MP] settings from the cartridge EEPROM
#ifdef PAD_FIXEDLAYOUT
    M_FixedPadLayout(); // [3DS] the platform's own control schemes produce Default 1 pad words
#endif

#ifdef MENU_NETLOBBY
    /* [3DS] a network session started from the menu restarts the game: no logos or title map, straight to the menu */
    if (!I_NetFreshSession())
#endif
    D_SplashScreen();

    while(true)
    {
#ifdef MENU_NETLOBBY
        if (I_NetFreshSession())
            exit = ga_exit;
        else
#endif
        exit = D_TitleMap();

        if(exit != ga_exit)
        {
            exit = D_RunBotMatch("DEMO1LMP", 3); // [MP] live bot match (stock demo without the Expansion Pak)
            if(exit != ga_exit)
            {
                exit = D_RunBotMatch("DEMO2LMP", 9); // [MP] live bot match (stock demo without the Expansion Pak)
                if(exit != ga_exit)
                {
                    exit = D_RunBotMatch("DEMO3LMP", 17); // [MP] live bot match (stock demo without the Expansion Pak)
                    if(exit != ga_exit)
                    {
                        if(run_hectic_demo)
                        {
                            run_hectic_demo = false;
                            exit = D_RunDemo("DEMO4LMP", sk_medium, 32);
                        }

                        if(exit != ga_exit)
                        {
                            exit = D_Credits();

                            if(exit != ga_exit)
                            {
                                continue;
                            }
                        }
                    }
                }
            }
        }

        do {
            exit = M_RunTitle();
        } while(exit != ga_timeout);
    }
}

/*
===============
=
= M_Random
=
= Returns a 0-255 number
=
===============
*/

unsigned char rndtable[256] = { // 8005A190
	0,   8, 109, 220, 222, 241, 149, 107,  75, 248, 254, 140,  16,  66 ,
	74,  21, 211,  47,  80, 242, 154,  27, 205, 128, 161,  89,  77,  36 ,
	95, 110,  85,  48, 212, 140, 211, 249,  22,  79, 200,  50,  28, 188 ,
	52, 140, 202, 120,  68, 145,  62,  70, 184, 190,  91, 197, 152, 224 ,
	149, 104,  25, 178, 252, 182, 202, 182, 141, 197,   4,  81, 181, 242 ,
	145,  42,  39, 227, 156, 198, 225, 193, 219,  93, 122, 175, 249,   0 ,
	175, 143,  70, 239,  46, 246, 163,  53, 163, 109, 168, 135,   2, 235 ,
	25,  92,  20, 145, 138,  77,  69, 166,  78, 176, 173, 212, 166, 113 ,
	94, 161,  41,  50, 239,  49, 111, 164,  70,  60,   2,  37, 171,  75 ,
	136, 156,  11,  56,  42, 146, 138, 229,  73, 146,  77,  61,  98, 196 ,
	135, 106,  63, 197, 195,  86,  96, 203, 113, 101, 170, 247, 181, 113 ,
	80, 250, 108,   7, 255, 237, 129, 226,  79, 107, 112, 166, 103, 241 ,
	24, 223, 239, 120, 198,  58,  60,  82, 128,   3, 184,  66, 143, 224 ,
	145, 224,  81, 206, 163,  45,  63,  90, 168, 114,  59,  33, 159,  95 ,
	28, 139, 123,  98, 125, 196,  15,  70, 194, 253,  54,  14, 109, 226 ,
	71,  17, 161,  93, 186,  87, 244, 138,  20,  52, 123, 251,  26,  36 ,
	17,  46,  52, 231, 232,  76,  31, 221,  84,  37, 216, 165, 212, 106 ,
	197, 242,  98,  43,  39, 175, 254, 145, 190,  84, 118, 222, 187, 136 ,
	120, 163, 236, 249
};

int	rndindex = 0;   // 8005A18C
int prndindex = 0;  // 8005A188

int P_Random(void) // 80002928
{
	prndindex = (prndindex + 1) & 0xff;
	return rndtable[prndindex];
}

int M_Random(void) // 80002954
{
	rndindex = (rndindex + 1) & 0xff;
	return rndtable[rndindex];
}

void M_ClearRandom(void) // 80002980
{
	rndindex = prndindex = 0;
}

/*
===============
=
= MiniLoop
=
===============
*/

/* [MP] Max world tics run per drawn frame. Keeps the simulation at a full 30 Hz while rendering
   runs slower (4 splitscreen views), without spiralling after a long hitch. */
#define MAXCATCHUPTICS  4

/* [LOCKSTEP] Set by a networked platform (3DS local wireless). When set, the platform decides how many tics run
   in each frame (the tics whose input every console has agreed on, 0..MAXCATCHUPTICS), and ticon advances by
   exactly 2 per tic instead of by the vblanks a frame took. ticon then has the same value at the same tic on
   every console, whatever each one's frame rate is (menus, intermission and the player code read it).
   lockstep_halftic: the frame is drawn half way to the next tic (60 fps interpolation). NULL on N64. */
int (*I_LockstepTics)(void) = NULL;
int lockstep_halftic = 0;

int MiniLoop(void(*start)(void), void(*stop)(),
             int(*ticker)(void), void(*drawer)(void)) // 80002998
{
	int		exit;
	int		buttons;
	int		frametics, tic, p;
	int		zerotics, zerotic;

	gameaction = ga_nothing;
	gamevbls = 0;
	gametic = 0;
	ticon = 0;
	ticsinframe = 0;

	/* */
	/* setup (cache graphics, etc) */
	/* */
	if(start != NULL)
        start();

	drawsync1 = 0;
	drawsync2 = vsync;

	exit = ga_nothing;

	/* [DEMO] The original loop runs one tic per drawn frame with vblsinframe = drawsync1, which is still 0
	   on the first two frames (the vblank thread has not reported a finished frame yet). Those two frames
	   read a demo word each but neither moves the player nor runs the world (gametic does not advance).
	   Demos were recorded that way, so playback must repeat it or the world runs 2 tics ahead of the input. */
	zerotics = (demoplayback || demorecording) ? 2 : 0;

	while (true)
	{
		if (I_LockstepTics)
		{
			/* [LOCKSTEP] ticon advances inside the tic loop below */
			frametics = I_LockstepTics();
			if (frametics < 0)
				frametics = 0;
		}
		else
		{
		/* how many 30 Hz tics have elapsed since the last frame */
		ticon += drawsync1;
		frametics = (ticon >> 1) - ticsinframe;
		ticsinframe = (ticon >> 1);

#ifdef R_INTERP
		if ((frametics < 1) && !r_interp) /* [R_INTERP] when drawing faster than 30 Hz a frame may run no tic */
			frametics = 1;
		if (frametics < 0)
			frametics = 0;
#else
		if (frametics < 1)
			frametics = 1;
#endif
		}
		if (frametics > MAXCATCHUPTICS)
			frametics = MAXCATCHUPTICS;

		for (tic = 0; tic < frametics; tic++)
		{
			/* one tic is always 2 vblanks */
			zerotic = (zerotics > 0);
			for (p = 0; p < MAXPLAYERS; p++)
				vblsinframe[p] = zerotic ? 0 : 2;

			if (I_LockstepTics)
			{
				ticon += 2; /* [LOCKSTEP] */
				ticsinframe = ticon >> 1;
			}

			// get buttons for next tic
			for (p = 0; p < MAXPLAYERS; p++)
			{
				oldticbuttons[p] = ticbuttons[p];

				if (playerisbot[p] && playeringame[p])
					ticbuttons[p] = mp_inlevel ? B_BuildButtons(p) : 0;
				else
					ticbuttons[p] = I_GetPadData(p);
#ifdef XPAD
				ticxpad[p] = (playerisbot[p] && playeringame[p]) ? 0 : I_GetPadExtra(p);
#endif
			}

			buttons = ticbuttons[0];

			//Read|Write demos
			if (demorecording || demoplayback)
			{
				if (demoplayback)
				{
					if (buttons & (ALL_JPAD|ALL_BUTTONS))
					{
						exit = ga_exit;
						break;
					}

					buttons = *demobuffer++;
					ticbuttons[0] = buttons;
#ifdef XPAD
					ticxpad[0] = 0; /* demos hold N64 pad words only */
#endif
				}

				if (demorecording)
				{
					*demobuffer++ = buttons;
				}

				if ((buttons & PAD_START) || ((((int)demobuffer - (int)demo_p) >> 2) >= 4000))
				{
					exit = ga_exitdemo;
					break;
				}
			}

			if (zerotic)
				zerotics--; /* [DEMO] no world tic, like the original's first frames */
			else
				gametic += 1;

			if (disabledrawing == false)
			{
				exit = ticker();
				if (exit != ga_nothing)
					break;
			}

			gamevbls = gametic;
		}

		if (exit != ga_nothing)
			break;

		vblsinframe[0] = drawsync1;

		/* drawers animate on 'gamevbls < gametic' (a tic passed since the last frame) */
		gamevbls = gametic - 1;
#ifdef R_INTERP
		r_interpticked = (frametics > 0);
		if (!r_interpticked)
			gamevbls = gametic; /* no tic passed: nothing animates this frame */
		/* odd vblank count = drawn half way to the next tic (vblanks are 60 Hz, tics 30 Hz) */
		r_interpfrac = r_interp ? ((ticon - (ticsinframe << 1)) * (FRACUNIT / 2)) : FRACUNIT;
		if (I_LockstepTics && r_interp)
			r_interpfrac = lockstep_halftic ? (FRACUNIT / 2) : 0; /* [LOCKSTEP] */
#else
		if (I_LockstepTics && (frametics == 0))
			gamevbls = gametic; /* [LOCKSTEP] no tic passed: nothing animates this frame */
#endif

		if (disabledrawing == false)
			drawer();

		if (mp_inlevel)
			I_DebugFrame(drawsync1, frametics);

		gamevbls = gametic;
	}

	I_GetScreenGrab();

	if(stop != NULL)
        stop(exit);

	for (p = 0; p < MAXPLAYERS; p++)
		oldticbuttons[p] = ticbuttons[p];

	return exit;
}
