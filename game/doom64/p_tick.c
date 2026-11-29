#include "doomdef.h"
#include "p_local.h"
#include "st_main.h"

boolean		gamepaused = true; // 800A6270

/*
===============================================================================

								THINKERS

All thinkers should be allocated by Z_Malloc so they can be operated on uniformly.  The actual
structures will vary in size, but the first element must be thinker_t.

Mobjs are similar to thinkers, but kept seperate for more optimal list
processing
===============================================================================
*/

thinker_t	thinkercap;	/* both the head and tail of the thinker list */    //80096378
mobj_t		mobjhead;	/* head and tail of mobj list */                    //800A8C74,
//int		    activethinkers;	/* debug count */
//int		    activemobjs;	/* debug count */

/*
===============
=
= P_InitThinkers
=
===============
*/
#if 0
void P_InitThinkers (void)
{
	thinkercap.prev = thinkercap.next  = &thinkercap;
	mobjhead.next = mobjhead.prev = &mobjhead;
}
#endif // 0

/*
===============
=
= P_AddThinker
=
= Adds a new thinker at the end of the list
=
===============
*/

void P_AddThinker (thinker_t *thinker) // 80021770
{
	thinkercap.prev->next = thinker;
	thinker->next = &thinkercap;
	thinker->prev = thinkercap.prev;
	thinkercap.prev = thinker;
}

/*
===============
=
= P_RemoveThinker
=
= Deallocation is lazy -- it will not actually be freed until its
= thinking turn comes up
=
===============
*/

void P_RemoveThinker (thinker_t *thinker) // 8002179C
{
	thinker->function = (think_t)-1;

    P_MacroThinkerRemoved(thinker); // [D64] New lines ([MP] every macro slot)
}

/*
===============
=
= P_RunThinkers
=
===============
*/

void P_RunThinkers (void) // 800217C8
{
	thinker_t	*currentthinker;

	//activethinkers = 0;

	currentthinker = thinkercap.next;
	if (thinkercap.next != &thinkercap)
    {
        while (currentthinker != &thinkercap)
        {
            if (currentthinker->function == (think_t)-1)
            {	// time to remove it
                currentthinker->next->prev = currentthinker->prev;
                currentthinker->prev->next = currentthinker->next;
                Z_Free (currentthinker);
            }
            else
            {
                if (currentthinker->function)
                {
                    currentthinker->function (currentthinker);
                }
                //activethinkers++;
            }
            currentthinker = currentthinker->next;
        }
	}
}

/*
===================
=
= P_RunMobjLate
=
= Run stuff that doesn't happen every tick
===================
*/
#if 0
void P_RunMobjLate (void)
{
	mobj_t	*mo;
	mobj_t	*next;

	for (mo=mobjhead.next ; mo != &mobjhead ; mo=next)
	{
		next = mo->next;	/* in case mo is removed this time */
		if (mo->latecall)
		{
			mo->latecall(mo);
		}
	}
}
#endif // 0

/*
==============
=
= P_CheckCheats
=
==============
*/

void P_CheckCheats (void) // 8002187C
{
	unsigned int buttons;
	int exit;

	int p;

	if (!gamepaused)
    {
        /* [MP] any human player can pause; that pad then owns the menus */
        for (p = 0; p < MAXPLAYERS; p++)
        {
            if (!playeringame[p] || playerisbot[p])
                continue;
            if ((ticbuttons[p] & PAD_START) && !(oldticbuttons[p] & PAD_START))
                break;
        }

        if (p < MAXPLAYERS)
        {
            menuplayer = p;
            gamepaused = true;
#ifdef SAVEGAMES
            saveg_pausegametic = gametic; /* [3DS] the menus restart gametic: resume (or save) from this tic */
#endif

            S_PauseSound();

            lastticon = ticon;

            if (MP_PERPLAYER())
            {
                /* [MP] the pausing player's own menu in their view, scores in every view */
                M_MPPauseStart(p);
                return;
            }

            MenuCall = M_MenuTitleDrawer;
            MenuItem = Menu_Game;
            cursorpos = 0;

            if (FeaturesUnlocked == false || MP_ACTIVE())
                itemlines = 3;
            else
                itemlines = 4;  // Enable cheat menu
#ifdef SAVEGAMES
            if (P_SaveLoadAllowed())
            {
                /* [3DS] single player: Save Game and Load Game too */
                MenuItem = Menu_GameSave;
                itemlines += 2;
            }
#endif

            MenuIdx = 0;
            text_alpha = 255;
            MenuAnimationTic = 0;
        }

        return;
    }

    exit = mp_pausemenu ? M_MPPauseTicker() : M_MenuTicker();

    if (exit)
    {
        M_MenuClearCall();
        mp_pausemenu = false;
    }

    if (exit == ga_warped) {
        gameaction = ga_warped;
    }
    else if (exit == ga_exitdemo) {
        gameaction = ga_exitdemo;
    }
    else if (exit == ga_restart) {
        gameaction = ga_restart;
    }
    else if (exit == ga_exit)
    {
        gamepaused = false;
        menuplayer = 0; // [MP]
        S_ResumeSound();
        ticon = lastticon;
        ticsinframe = lastticon >> 2;
#ifdef SAVEGAMES
        /* [3DS] the world goes on from the tic after the pause, as after loading a game saved in the menu */
        gametic = saveg_pausegametic + 1;
        gamevbls = gametic - 1;
#endif
    }
}

void G_DoReborn (int playernum);//extern

/*
=================
=
= P_Ticker
=
=================
*/

//extern functions
void P_CheckSights (void);
void P_RunMobjBase (void);

int P_Ticker (void)//80021A00
{
	player_t *pl;

#ifdef R_INTERP
	R_InterpSave(); // [R_INTERP] state at the start of this tic
#endif

	gameaction = ga_nothing;

	//
	// check for pause and cheats
	//
	P_CheckCheats();

#ifdef SAVEGAMES
	if (saveg_loadrequest)
	{
		/* [3DS] leave the level; G_RunGame starts the saved one */
		saveg_loadrequest = 0;
		if (G_LoadPending())
		{
			gameaction = ga_warped;
			return ga_warped;
		}
	}
#endif

	int p;

	if ((!gamepaused) && (gamevbls < gametic))
	{
	    P_RunThinkers();
		P_CheckSights();
		P_RunMobjBase();

		P_UpdateSpecials();
		P_RunMacros();

		ST_Ticker(); // update status bar
#ifdef SAVEGAMES
		saveg_leveltics++; // [3DS] the level time shown in the save slots
#endif

		if (MP_ACTIVE())
            MP_Ticker(); // [MP] item respawns, frag/time limits
	}

	//ST_DebugPrint("%d",Z_FreeMemory (mainzone));

	//
	// run player actions
	//
	for (p = 0; p < MAXPLAYERS; p++)
    {
        if (!playeringame[p])
            continue;

        pl = &players[p];

        if (pl->playerstate == PST_REBORN)
        {
            if (!MP_ACTIVE())
                gameaction = ga_died;
            else if (!gamepaused)
                MP_PlayerReborn(p); // [MP] respawn in place of restarting the level
        }

        AM_Control(pl);
        P_PlayerThink(pl);
    }

	return gameaction; // may have been set to ga_died, ga_completed, or ga_secretexit
}

/*
=============
=
= P_Drawer
=
= draw current display
=============
*/

extern Mtx R_ProjectionMatrix;  // 800A68B8
extern Mtx R_ModelMatrix;       // 8005b0C8

void P_Drawer (void) // 80021AC8
{
	I_ClearFrame();
#ifdef R_INTERP
	R_InterpBegin(); // [R_INTERP] draw between tics
#endif

	gMoveWd(GFX1++, G_MW_CLIP, G_MWO_CLIP_RNX, 1);
	gMoveWd(GFX1++, G_MW_CLIP, G_MWO_CLIP_RNY, 1);
	gMoveWd(GFX1++, G_MW_CLIP, G_MWO_CLIP_RPX, 65535);
	gMoveWd(GFX1++, G_MW_CLIP, G_MWO_CLIP_RPY, 65535);
	gMoveWd(GFX1++, G_MW_PERSPNORM, G_MWO_MATRIX_XX_XY_I, 68);

	// create a projection matrix
#ifdef WIDEVIEW
    {
        /* [3DS] widescreen: the single full-screen view 5:3 (splitscreen views set their own in MP_SetViewport) */
        extern Mtx R_ProjectionMatrixWS;
        boolean ws = (MP_NumViews() <= 1) && I_WideView();
        r_viewxscale = ws ? 0xCCCD : FRACUNIT;
        gSPMatrix(GFX1++, OS_K0_TO_PHYSICAL(ws ? &R_ProjectionMatrixWS : &R_ProjectionMatrix),
                  G_MTX_PROJECTION | G_MTX_LOAD | G_MTX_NOPUSH);
    }
#else
    gSPMatrix(GFX1++, OS_K0_TO_PHYSICAL(&R_ProjectionMatrix), G_MTX_PROJECTION | G_MTX_LOAD | G_MTX_NOPUSH);
#endif

    // create a model matrix
    gSPMatrix(GFX1++, OS_K0_TO_PHYSICAL(&R_ModelMatrix), G_MTX_MODELVIEW | G_MTX_LOAD | G_MTX_NOPUSH);

	if (MP_NumViews() > 1)
	{
		/* [MP] splitscreen: one view per human player */
		int v;

		for (v = 0; v < MP_NumViews(); v++)
		{
			MP_SetViewport(v);
			MP_UseViewLights(mp_viewplayer); /* [MP] this player's brightness */

			if (mp_viewplayer->automapflags & (AF_LINES|AF_SUBSEC))
				AM_Drawer();
			else
				R_RenderPlayerView();

			MP_RestoreLights();

			if (!mp_pausemenu) /* [MP] the pause screen shows the scores in place of the HUD */
				MP_DrawHud(mp_viewplayer);
		}

		MP_ResetViewport();
		MP_DrawDividers();
	}
	else if (MP_LocalPlayer()->automapflags & (AF_LINES|AF_SUBSEC))
    {
        if (mp_localplayer >= 0)
            mp_viewplayer = MP_LocalPlayer(); /* [LOCAL] */
        MP_UseViewLights(MP_LocalPlayer()); /* [MP] one human vs bots: player 1's own brightness */
        AM_Drawer();
        MP_RestoreLights();
        if (mp_localplayer >= 0)
            mp_viewplayer = NULL;
	}
	else
    {
        if (mp_localplayer >= 0)
            mp_viewplayer = MP_LocalPlayer(); /* [LOCAL] */
        MP_UseViewLights(MP_LocalPlayer()); /* [MP] one human vs bots: player 1's own brightness */
		R_RenderPlayerView();
        MP_RestoreLights();
        if (mp_localplayer >= 0)
            mp_viewplayer = NULL;
        //ST_DebugPrint("x %d || y %d", players[0].mo->x >> 16, players[0].mo->y >> 16);

        /* [MP] attract bot matches show no HUD, like the stock demos */
        if (demoplayback == false && !mp_attract)
            ST_Drawer();

        if (MP_DM() && !mp_attract)
        {
            /* [MP] one human (skirmish vs bots): frag count beside the normal status bar */
            /* [MP] above the armor readout, styled like the status bar: grey label, red number */
            /* same see-through grey (alpha 144) and red (alpha 128) as the status bar; hidden with it */
            /* Team Deathmatch: the team's frags, labelled with the team */
            char fragbuf[16];
            int frags = MP_LocalPlayer()->frags;
            if (MP_TEAMS())
                frags = MP_TeamScore(MP_Team(PLAYERNUM(MP_LocalPlayer())));
            if (enable_statusbar)
            {
                if (MP_TEAMS())
                {
                    int t = MP_Team(PLAYERNUM(MP_LocalPlayer())), len = 0;
                    while (mp_teamshort[t][len])
                        len++;
                    /* centred where "FRAGS" is (252 .. 292), in the team's colour */
                    ST_Message(272 - len * 4, 170, mp_teamshort[t], MP_TeamColor(t) | 0x90);
                    /* Capture the Flag: the flag this player carries, above the team name */
                    ST_DrawSpriteLump(CTF_CarriedFlagLump(PLAYERNUM(MP_LocalPlayer())), 262, 148, 220);
                }
                else
                    ST_Message(252, 170, "FRAGS", 0x68686890);
                if (frags >= 0)
                    ST_DrawNumber(271, 182, frags, 0, PACKRGBA(224,0,0,128));
                else
                {
                    sprintf(fragbuf, "%d", frags);
                    ST_Message(262, 186, fragbuf, 0xe0000080);
                }
            }
        }
    }

    if (MenuCall)
    {
        M_DrawOverlay(0, 0, 320, 240, 96);
        if (M_MENUONTOP)
            MenuCall();
#ifdef MENU_TOUCH
        else if (MP_ACTIVE() && !mp_attract)
            M_MPScoreboard();       /* [3DS] the menu is on the touch screen: the scores on the top screen */
#endif
    }

#ifdef R_INTERP
    R_InterpEnd(); // [R_INTERP] the display list is built; give the simulation its real values back
#endif
    I_DrawFrame();
}

extern void T_FadeInBrightness(fadebright_t *fb);
extern int start_time;  // 80063390
extern int end_time;    // 80063394

void P_Start (void) // 80021C50
{
    fadebright_t *fb;

    DrawerStatus = 1;
    mp_inlevel = true; // [MP]

    if (gamemap == 33)  /* Add by default God Mode in player  */
        players[0].cheats |= CF_GODMODE;
    else if (gamemap == 32)  /* Remove by default God Mode in player  */
        players[0].cheats &= ~CF_GODMODE;

	gamepaused = false;
	validcount = 1;

	AM_Start();
	M_ClearRandom();

#ifdef SAVEGAMES
	saveg_leveltics = 0;
	/* [3DS] a saved game: its state replaces the fresh level's (no fade in, no autoactivated specials) */
	if (!(G_LoadPending() && P_LoadGameState()))
	{
#endif
	/* do a nice little fade in effect */
	fb = Z_Malloc(sizeof(*fb), PU_LEVSPEC, 0);
	P_AddThinker(&fb->thinker);
	fb->thinker.function = T_FadeInBrightness;
	fb->factor = 0;

	/* autoactivate line specials */
	P_ActivateLineByTag(999, players[0].mo);

	start_time = ticon;
#ifdef SAVEGAMES
	}
#endif

    MusicID = MP_MapMusic(gamemap)-92;
    S_StartMusic(MP_MapMusic(gamemap)); // [MP] music from the map table (MPINFO)
}

void P_Stop (int exit) // 80021D58
{
    /* [d64] stop plasma buzz */
	S_StopSound(0, sfx_electric);

    end_time = ticon;
    mp_inlevel = false; // [MP]
    mp_pausemenu = false; // [MP]
	gamepaused = false;
	DrawerStatus = 0;

	{
		int p;
		for (p = 0; p < MAXPLAYERS; p++)
			if (playeringame[p])
				G_PlayerFinishLevel(p);
	}

	/* free all tags except the PU_STATIC tag */
	Z_FreeTags(mainzone, ~PU_STATIC); // (PU_LEVEL | PU_LEVSPEC | PU_CACHE)

    if ((gamemap != 33) || (exit == 8))
        S_StopMusic();

    if ((demoplayback) && (exit == 8))
        I_WIPE_FadeOutScreen();
    else
        I_WIPE_MeltScreen();

    S_StopAll();
}

