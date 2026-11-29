
/* in_main.c -- intermission */

#include "doomdef.h"
#include "st_main.h"
#include "r_local.h"

extern int nextmap;

#define T_NULL	    ""

#define MI_TXT01	"Staging Area"
#define MI_TXT02	"The Terraformer"
#define MI_TXT03	"Main Engineering"
#define MI_TXT04	"Holding Area"
#define MI_TXT05	"Tech Center"
#define MI_TXT06	"Alpha Quadrant"
#define MI_TXT07	"Research Lab"
#define MI_TXT08	"Final Outpost"
#define MI_TXT09	"Even Simpler"
#define MI_TXT10	"The Bleeding"
#define MI_TXT11	"Terror Core"
#define MI_TXT12	"Altar of Pain"
#define MI_TXT13	"Dark Citadel"
#define MI_TXT14	"Eye of the Storm"
#define MI_TXT15	"Dark Entries"
#define MI_TXT16	"Blood Keep"
#define MI_TXT17	"Watch Your Step"
#define MI_TXT18	"Spawned Fear"
#define MI_TXT19	"The Spiral"
#define MI_TXT20	"Breakdown"
#define MI_TXT21	"Pitfalls"
#define MI_TXT22	"Burnt Offerings"
#define MI_TXT23	"Unholy Temple"
#define MI_TXT24	"No Escape"
#define MI_TXT25	"Cat And Mouse"
#define MI_TXT26	"HardCore"
#define MI_TXT27	"Playground"
#define MI_TXT28	"The Absolution"
#define MI_TXT29	"Outpost Omega"
#define MI_TXT30	"The Lair"
#define MI_TXT31	"In The Void"
#define MI_TXT32	"Hectic"
#define MI_TXT33	"TITLE"

mapinfo_t MapInfo[] = //8005A478
{
    {T_NULL , 0},
    {MI_TXT01 , 96},
    {MI_TXT02 , 97},
    {MI_TXT03 , 105},
    {MI_TXT04 , 104},
    {MI_TXT05 , 101},
    {MI_TXT06 , 107},
    {MI_TXT07 , 108},
    {MI_TXT08 , 110},
    {MI_TXT09 , 95},
    {MI_TXT10 , 98},
    {MI_TXT11 , 99},
    {MI_TXT12 , 102},
    {MI_TXT13 , 93},
    {MI_TXT14 , 106},
    {MI_TXT15 , 111},
    {MI_TXT16 , 97},
    {MI_TXT17 , 103},
    {MI_TXT18 , 94},
    {MI_TXT19 , 100},
    {MI_TXT20 , 112},
    {MI_TXT21 , 109},
    {MI_TXT22 , 101},
    {MI_TXT23 , 108},
    {MI_TXT24 , 98},
    {MI_TXT25 , 97},
    {MI_TXT26 , 98},
    {MI_TXT27 , 94},
    {MI_TXT28 , 99},
    {MI_TXT29 , 101},
    {MI_TXT30 , 102},
    {MI_TXT31 , 103},
    {MI_TXT32 , 104},
    {MI_TXT33 , 115},
    {T_NULL , 0}
};

typedef struct pstats_s
{
	int		killpercent;
	int		itempercent;
	int		secretpercent;
} pstats_t;

int			killvalue, itemvalue, secretvalue; // 800633B8, 800633BC, 800633C0
pstats_t	pstats; // 800633C4

// used to accelerate or skip a stage
int acceleratestage; // 800633B0
int nextstage;       // 800633B4

char timetext[16];  // 800633D0
int start_time;     // 80063390
int end_time;       // 80063394

/* [MP] passwords only exist for the original campaign in single player */
static boolean IN_UsePassword(void)
{
    return !MP_ACTIVE() && (gamemap < LASTLEVEL) && (nextmap >= 2) && (nextmap < LASTLEVEL);
}

/* [MP] coop: the team's combined totals */
static int IN_Sum(int which)
{
    int p, sum = 0;
    for (p = 0; p < MAXPLAYERS; p++)
    {
        if (!playeringame[p])
            continue;
        sum += (which == 0) ? players[p].killcount : (which == 1) ? players[p].itemcount : players[p].secretcount;
    }
    return sum;
}

/* [MP] Multiplayer tally: the count-up runs on the players' own scores, and its sounds follow what is shown.
   Deathmatch: every player's frags (one stage). Co-op: each player's kill, item and secret percentages (three
   stages). in_value[stage][p] is what is drawn (-1 = not shown yet), in_target the final score. */
#define IN_STAGES   3
static int in_target[IN_STAGES][MAXPLAYERS];
static int in_value[IN_STAGES][MAXPLAYERS];
static int in_order[MAXPLAYERS], in_count;

static int IN_Percent(int count, int total)
{
    return total ? (count * 100) / total : 100;
}

static void IN_StartMP(void)
{
    int i, p;

    in_count = MP_ScoreOrder(in_order); /* deathmatch: final frags, leader first */
    for (i = 0; i < IN_STAGES; i++)
    {
        for (p = 0; p < MAXPLAYERS; p++)
        {
            in_value[i][p] = -1;
            in_target[i][p] = 0;
        }
    }
    for (p = 0; p < MAXPLAYERS; p++)
    {
        if (!playeringame[p])
            continue;
        if (MP_DM())
            in_target[0][p] = MP_CTF() ? mp_captures[p] : players[p].frags;    /* CTF: captures */
        else
        {
            in_target[0][p] = IN_Percent(players[p].killcount, totalkills);
            in_target[1][p] = IN_Percent(players[p].itemcount, totalitems);
            in_target[2][p] = IN_Percent(players[p].secretcount, totalsecret);
        }
    }
}

/* show every value of a stage in full */
static void IN_FinishStage(int stage)
{
    int p;
    for (p = 0; p < MAXPLAYERS; p++)
        in_value[stage][p] = in_target[stage][p];
}

/* one tic of counting a stage: frags one at a time (they may be negative), percentages 4 at a time like the
   original; returns true while anything is still counting */
static boolean IN_CountStage(int stage)
{
    int p, v, t, step;
    boolean counting = false;

    step = MP_DM() ? 1 : 4;
    for (p = 0; p < MAXPLAYERS; p++)
    {
        if (!playeringame[p])
            continue;
        t = in_target[stage][p];
        v = in_value[stage][p];
        if (v == -1)
            v = 0;
        if (v < t)
        {
            v += step;
            if (v > t) v = t;
        }
        else if (v > t)
        {
            v -= step;
            if (v < t) v = t;
        }
        in_value[stage][p] = v;
        if (v != t)
            counting = true;
    }
    return counting;
}

void IN_Start(void) // 80004AF0
{
	int time;

    if (MP_ACTIVE())
        IN_StartMP();

    killvalue = itemvalue = secretvalue = -1;

    if (totalkills)
        pstats.killpercent = (IN_Sum(0) * 100) / totalkills;
    else
        pstats.killpercent = 100;

    if (totalitems)
        pstats.itempercent = (IN_Sum(1) * 100) / totalitems;
    else
        pstats.itempercent = 100;

    if (totalsecret)
        pstats.secretpercent = (IN_Sum(2) * 100) / totalsecret;
    else
        pstats.secretpercent = 100;

    time = (unsigned int)(end_time - start_time) / 60;

    if ((time / 60) < 60) {
        sprintf(timetext, "%2.2d:%2.2d", (time / 60), (time % 60));
    }
    else {
        D_memmove(timetext, "--:--");
    }

    nextstage = 0;
	acceleratestage = 0;
	last_ticon = 0;
	text_alpha = 255;

    if (IN_UsePassword())
	{
		M_EncodePassword(Passwordbuff);
        CurPasswordSlot = 16;
	}

	S_StartMusic(114);
}

void IN_Stop(void) // 80004DB0
{
	S_StopMusic();

#ifndef SAVEGAMES /* [3DS] no Controller Pak: the pause menu saves games */
    if (IN_UsePassword())
    {
        if (EnableExpPak) {
            MiniLoop(M_SavePakStart,M_SavePakStop,M_SavePakTicker,M_SavePakDrawer);
        }
    }
#endif

    I_WIPE_FadeOutScreen();
}

int IN_Ticker(void) // 80004E24
{
	boolean state;
	int buttons, oldbuttons;

    buttons = ticbuttons[0] & 0xffff0000;
    oldbuttons = oldticbuttons[0] & 0xffff0000;

    /* [MP] any human player can advance */
    if (MP_ACTIVE())
    {
        int p;
        for (p = 1; p < MAXPLAYERS; p++)
        {
            if (playeringame[p] && !playerisbot[p] && (ticbuttons[p] & ~oldticbuttons[p] & 0xffff0000))
            {
                buttons = ticbuttons[p] & 0xffff0000;
                oldbuttons = oldticbuttons[p] & 0xffff0000;
            }
        }
    }

    if ((buttons != oldbuttons) && (buttons & (PAD_A|PAD_B|PAD_START|ALL_TRIG|ALL_CBUTTONS)))
    {
        acceleratestage++;
        if (acceleratestage == 1 && MP_ACTIVE())
        {
            /* [MP] show every score at once */
            int i;
            for (i = 0; i < IN_STAGES; i++)
                IN_FinishStage(i);
            nextstage = 5;
            last_ticon = 0;
            S_StartSound(NULL, sfx_explode);
        }
        else if (acceleratestage == 1)
        {
            killvalue = pstats.killpercent;
            itemvalue = pstats.itempercent;
            secretvalue = pstats.secretpercent;
            nextstage = 5;
            last_ticon = 0;
            S_StartSound(NULL, sfx_explode);
        }
        else if (acceleratestage >= 2)
        {
            S_StartSound(NULL, sfx_explode);
            return ga_exit;
        }
    }

    if (last_ticon)
    {
        if ((ticon - last_ticon) <= 90) // 3 * TICRATE
            return ga_nothing;
    }

    state = false;

    if (MP_ACTIVE())
    {
        /* [MP] deathmatch: stage 1 frags; co-op: stages 1-3 kills, items, secrets (per player) */
        switch (nextstage)
        {
        case 0:
            S_StartSound(NULL, sfx_explode);
            nextstage = 1;
            break;
        case 1:
        case 2:
        case 3:
            if (IN_CountStage(nextstage - 1))
                state = true;
            else
            {
                S_StartSound(NULL, sfx_explode);
                last_ticon = ticon;
                nextstage = (MP_DM() || nextstage == 3) ? 4 : nextstage + 1;
            }
            break;
        case 4:
            S_StartSound(NULL, sfx_explode);
            last_ticon = ticon;
            nextstage = 5;
            break;
        }
        goto tallied;
    }

    switch(nextstage)
    {
        case 0:
            S_StartSound(NULL, sfx_explode);
            nextstage = 1;
            break;

        case 1: // kills
            killvalue += 4;
            if (killvalue > pstats.killpercent)
            {
                S_StartSound(NULL, sfx_explode);
                killvalue = pstats.killpercent;
                last_ticon = ticon;
                nextstage = 2;
            }
            else {
                state = true;
            }
            break;

        case 2: // item
            itemvalue += 4;
            if (itemvalue > pstats.itempercent)
            {
                S_StartSound(NULL, sfx_explode);
                itemvalue = pstats.itempercent;
                last_ticon = ticon;
                nextstage = 3;
            }
            else {
                state = true;
            }
            break;

        case 3: // secret
            secretvalue += 4;
            if (secretvalue > pstats.secretpercent)
            {
                S_StartSound(NULL, sfx_explode);
                secretvalue = pstats.secretpercent;
                last_ticon = ticon;
                nextstage = 4;
            }
            else {
                state = true;
            }
            break;

        case 4:
            S_StartSound(NULL, sfx_explode);
            last_ticon = ticon;
            nextstage = 5;
            break;
    }

tallied:
    if (!state && (acceleratestage == 0))
    {
        if (nextstage == 5) {
            acceleratestage = 1;
        }
    }

    // Play Sound sfx_pistol
    if (!(gametic & 3) && state)
    {
        S_StartSound(NULL, sfx_pistol);
    }

	return ga_nothing;
}

/* [MP] big-font text right-aligned at x */
static void IN_StringRight(int x, int y, char *text, int color)
{
    ST_DrawString(x - (SCREEN_WD - 2 * ST_GetCenterTextX((byte *)text)), y, text, color);
}

/* [MP] Multiplayer results: one row per player, the name in the player's colour. Deathmatch: frags, leader first
   (the order of the final scores). Co-op: kill, item and secret percentages. Numbers appear as they are counted. */
#define IN_ROWY(i)  (72 + (i) * 16)
#define IN_TROWY(i) (72 + (i) * 14)    /* Team Deathmatch: up to 8 rows (teams and their players) */
static int in_rows;                     /* rows drawn: "Entering" goes below them */

/* [MP] Team Deathmatch results: each team ("Red Team" and the team's frags, as counted so far), then its
   players ("Player 1" and their frags). Teams best first, players by frags. */
static void IN_DrawTeams(void)
{
    int teams[NUMTEAMS], nt, k, i, p, t, sum, shown, row = 0;
    int red = PACKRGBA(192, 0, 0, text_alpha);
    int white = PACKRGBA(255, 255, 255, text_alpha);
    int grey = PACKRGBA(160, 160, 160, text_alpha);
    char buf[16];

    ST_DrawString(40, 54, "Team", red);
    IN_StringRight(280, 54, MP_CTF() ? "Captures" : "Frags", red);

    nt = MP_TeamOrder(teams);
    for (k = 0; k < nt; k++)
    {
        t = teams[k];
        for (sum = 0, shown = 0, i = 0; i < in_count; i++)
        {
            p = in_order[i];
            if (MP_Team(p) == t && in_value[0][p] != -1)
            {
                sum += in_value[0][p];
                shown = 1;
            }
        }
        ST_DrawString(40, IN_TROWY(row), mp_teamnames[t], text_alpha | MP_TeamColor(t));
        if (shown)
        {
            sprintf(buf, "%d", sum);
            IN_StringRight(280, IN_TROWY(row), buf, white);
        }
        row++;
        for (i = 0; i < in_count; i++)
        {
            p = in_order[i];
            if (MP_Team(p) != t)
                continue;
            ST_DrawString(60, IN_TROWY(row), MP_PlayerName(p), grey);
            if (in_value[0][p] != -1)
            {
                sprintf(buf, "%d", in_value[0][p]);
                IN_StringRight(260, IN_TROWY(row), buf, grey);
            }
            row++;
        }
    }
    in_rows = row;
}

static void IN_DrawPlayers(void)
{
    int i, p, s, x;
    int red = PACKRGBA(192, 0, 0, text_alpha);
    int white = PACKRGBA(255, 255, 255, text_alpha);
    int grey = PACKRGBA(144, 144, 144, text_alpha);
    static int colx[IN_STAGES] = { 158, 222, 300 };
    char buf[16];

    if (nextstage < 1)
        return;

    in_rows = in_count;
    if (MP_TEAMS())
    {
        IN_DrawTeams();
        return;
    }

    if (MP_DM())
    {
        ST_DrawString(40, 54, "Player", red);
        IN_StringRight(280, 54, "Frags", red);
    }
    else
    {
        ST_DrawString(24, 54, "Player", red);
        IN_StringRight(colx[0], 54, "Kills", red);
        IN_StringRight(colx[1], 54, "Items", red);
        IN_StringRight(colx[2], 54, "Secret", red);
    }

    for (i = 0; i < in_count; i++)
    {
        p = in_order[i];
        x = MP_DM() ? 40 : 24;
        ST_DrawString(x, IN_ROWY(i), mp_colornames[p], text_alpha | mp_textcolors[p]);
        if (playerisbot[p] && MP_DM()) /* co-op: no room beside the three columns */
            ST_DrawString(x + (SCREEN_WD - 2 * ST_GetCenterTextX((byte *)mp_colornames[p])) + 10, IN_ROWY(i), "bot", grey);

        if (MP_DM())
        {
            if (in_value[0][p] == -1)
                continue;
            sprintf(buf, "%d", in_value[0][p]);
            IN_StringRight(280, IN_ROWY(i), buf, white);
            continue;
        }
        for (s = 0; s < IN_STAGES; s++)
        {
            if (in_value[s][p] == -1)
                continue;
            sprintf(buf, "%d%%", in_value[s][p]);
            IN_StringRight(colx[s], IN_ROWY(i), buf, white);
        }
    }
}

void IN_Drawer(void) // 80005164
{
	int i, c;
	char password[32];
	char *pbuff;

	I_ClearFrame();

	gDPPipeSync(GFX1++);
	gDPSetCycleType(GFX1++, G_CYC_FILL);
	gDPSetRenderMode(GFX1++, G_RM_NOOP, G_RM_NOOP2);
	gDPSetColorImage(GFX1++, G_IM_FMT_RGBA, G_IM_SIZ_32b, SCREEN_WD, OS_K0_TO_PHYSICAL(cfb[vid_side]));
	// Fill borders with black
    gDPSetFillColor(GFX1++, GPACK_RGBA5551(0,0,0,0) << 16 | GPACK_RGBA5551(0,0,0,0)) ;
    gDPFillRectangle(GFX1++, 0, 0, SCREEN_WD-1, SCREEN_HT-1);

	R_STEREOMARK(RS_BACKDROP);
	M_DrawBackground(63, 25, 128, "EVIL");
	R_STEREOMARK(RS_SCREEN);

	ST_DrawString(-1, 20, MP_MapName(gamemap), PACKRGBA(255, 255, 255, text_alpha));

	ST_DrawString(-1, 36, "Finished", PACKRGBA(255, 255, 255, text_alpha));

    if (MP_ACTIVE())
    {
        IN_DrawPlayers(); /* [MP] the players' own scores instead of the single player tally */
    }
    else
    {

    if ((nextstage > 0) && (killvalue > -1))
    {
        ST_DrawString(57, 60, "Kills", PACKRGBA(192, 0, 0, text_alpha));
        ST_DrawString(248, 60, "%", PACKRGBA(192, 0, 0, text_alpha));
        ST_DrawNumber(210, 60, killvalue, 1, PACKRGBA(192, 0, 0, text_alpha));
    }

    if ((nextstage > 1) && (itemvalue > -1))
    {
        ST_DrawString(57, 78, "Items", PACKRGBA(192, 0, 0, text_alpha));
        ST_DrawString(248, 78, "%", PACKRGBA(192, 0, 0, text_alpha));
        ST_DrawNumber(210, 78, itemvalue, 1, PACKRGBA(192, 0, 0, text_alpha));
    }

    if ((nextstage > 2) && (secretvalue > -1))
    {
        ST_DrawString(57, 99, "Secrets", PACKRGBA(192, 0, 0, text_alpha));
        ST_DrawString(248, 99, "%", PACKRGBA(192, 0, 0, text_alpha));
        ST_DrawNumber(210, 99, secretvalue, 1, PACKRGBA(192, 0, 0, text_alpha));
    }

    }

    if ((nextstage > 3) && MP_COOP())
    {
        /* [MP] below the player rows */
        ST_DrawString(24, IN_ROWY(in_count) + 6, "Time", PACKRGBA(192, 0, 0, text_alpha));
        IN_StringRight(228, IN_ROWY(in_count) + 6, timetext, PACKRGBA(192, 0, 0, text_alpha));
    }
    else if ((nextstage > 3) && !MP_ACTIVE())
    {
        ST_DrawString(57, 120, "Time", PACKRGBA(192, 0, 0, text_alpha));
        ST_DrawString(210, 120, timetext, PACKRGBA(192, 0, 0, text_alpha));
    }

	if ((nextstage > 4) && ((nextmap < LASTLEVEL) || MP_ACTIVE() || (gamemap >= LASTLEVEL)))
	{
        int ey = MP_ACTIVE() ? 168 : 145; /* [MP] clear of four player rows */
        if (MP_TEAMS() && IN_TROWY(in_rows) + 4 > ey)
            ey = IN_TROWY(in_rows) + 4;   /* below the team rows */
        ST_DrawString(-1, ey, "Entering", PACKRGBA(255, 255, 255, text_alpha));
        ST_DrawString(-1, ey + 16, MP_MapName(nextmap), PACKRGBA(255, 255, 255, text_alpha));
	}

	if ((nextstage > 4) && IN_UsePassword())
	{
        ST_DrawString(-1, 187, "Password", PACKRGBA(255, 255, 255, text_alpha));

        pbuff = password;
		for (i = 0; i < 16; i++)
		{
            c = i & 3;
            if ((i < 0) && (c != 0)) {
                c -= 4;
            }
            if (c == 0) {
                *pbuff++ = ' ';
            }

			*pbuff++ = passwordChar[Passwordbuff[i]];
		}
		*pbuff = 0;

		ST_DrawString(-1, 203, password, PACKRGBA(255, 255, 255, text_alpha));
	}

	I_DrawFrame();
}
