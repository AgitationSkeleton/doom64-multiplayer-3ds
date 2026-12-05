/* mp_main.h -- [MP] splitscreen multiplayer state (Doom 64 splitscreen mod) */
#ifndef MP_MAIN_H
#define MP_MAIN_H

#define MAXDMSTARTS     32
#define MAXMPMAPS       100     /* map numbers 0..99 (MAPnn lumps) */
#define MAXMPEPISODES   12

/* dmflags.monsters */
enum
{
    MPMON_DEFAULT,      /* off in deathmatch, on in coop */
    MPMON_BOTH,         /* on in both */
    MPMON_NONE          /* off in both */
};

/* mpsettings.mutator (mp_mutator.c) */
enum { MU_NONE, MU_ITEMRANDOM, MU_FULLRANDOM, MU_INSTAGIB, MU_ROCKETS, MU_SSG, MU_SLAPPERS, NUMMUTATORS };

/* mpsettings.team[] */
enum { TEAM_RED, TEAM_BLUE, TEAM_GREEN, TEAM_AQUA, NUMTEAMS };

/* mpsettings.itemrespawn / weaponstay: which game modes the rule applies in (bits) */
#define MPRULE_OFF      0
#define MPRULE_DM       1
#define MPRULE_COOP     2
#define MPRULE_BOTH     3

typedef struct
{
    int mode;           /* gt_coop or gt_deathmatch (menu choice) */
    int numplayers;     /* human players 2..4 */
    int bots;           /* 0 = off */
    int botskill;       /* 0..3 */
    int itemrespawn;    /* MPRULE_*: picked-up items come back (default deathmatch only, as PSX Doom) */
    int weaponstay;     /* MPRULE_*: placed weapons stay when picked up (default both; PSX: always in co-op) */
    int powerupsrespawn;/* where items respawn, powerups too, except invulnerability and invisibility (as PSX
                           Doom's deathmatch); default off */
    int monsters;       /* MPMON_* */
    int friendlyfire;   /* coop only, default on */
    int fraglimit;      /* 0 = none */
    int timelimit;      /* minutes, 0 = none */
    int skill;
    int episode;
    int map;
    int preset[MAXPLAYERS]; /* control preset (DefaultConfiguration index) per player */
    int split2;         /* 2 players: 0 = horizontal (top/bottom), 1 = vertical (side by side) */
    int dmexit;         /* deathmatch: exits end the level (default on). Off: exit switches, exit lines and macros
                           that would end the level do nothing. Keep last: i_settings.c migrates older saves by
                           copying everything before it */
    int suicidefrags;   /* deathmatch: a death not caused by another player (own rocket, slime, crusher, barrel,
                           monster...) costs the victim a frag (default on). Off: frags don't change */
    /* deathmatch on the original Doom 64 maps (menu group "Doom 64 maps"), all default on */
    int dmweapons;      /* extra deathmatch-only weapons and their ammo added to the maps */
    int dmpowerups;     /* extra deathmatch-only powerups added to the maps */
    int dmtriggerfix;   /* neutralise one-way triggers that seal off parts of the maps (p_dmfix.c) */
    /* settings v6 (i_settings.c copies everything before itemrespawntime from a v5 save) */
    int itemrespawntime;/* seconds before a picked-up item respawns: 10, 15, 30 (default; PSX Doom), 60 or 120 */
    int coopkeepkeys;   /* co-op: a player keeps their keys and demon artifacts on respawn (default on;
                           PsyDoom's CoopPreserveKeys) */
    /* settings v7 (i_settings.c copies everything before parallelmacros from a v6 save) */
    int parallelmacros; /* Parallel Scripts: several level scripts (macros) can run at once (p_macros.c); off = the
                           original one at a time. Both modes, default on */
    int playercollision;/* MPRULE_*: players block each other (default both; off = they pass through) */
    int spawnfarthest;  /* deathmatch: (re)spawn at the start farthest from every living opponent (default off:
                           random start) */
    int unmakerlevel;   /* deathmatch: demon artifacts every player carries, 0-3 (the Unmaker's upgrades: rapid fire,
                           double beam, triple beam). Default 0, the plain Unmaker (deathmatch spawns no artifacts) */
    /* settings v8 (i_settings.c copies everything before teamplay from a v7 save) */
    int teamplay;       /* Team Deathmatch: the menu's third game mode; the game runs as deathmatch with teams */
    int team[MAXPLAYERS]; /* TEAM_* per player slot (bots by their slot too); default red, blue, red, blue */
    /* settings v9 (i_settings.c copies everything before mutator from a v8 save) */
    int mutator;        /* MU_*: Mutator DM flag, deathmatch and co-op (mp_mutator.c). Default MU_NONE */
    /* settings v10 (i_settings.c copies everything before ctf from a v9 save) */
    int ctf;            /* Capture the Flag: the menu's fourth game mode (with teamplay; red and blue only) */
    int capturelimit;   /* CTF: captures that end the level, 0 = none; default 5 */
    /* settings v11 (i_settings.c copies everything before spawnprotect from a v10 save) */
    int spawnprotect;   /* Spawn Protection DM flag: seconds of invulnerability after every (re)spawn, 0-10, both
                           modes; it ends early when the player fires. Default 0 (off) */
} mpsettings_t;

typedef struct
{
    char name[32];
    int  music;         /* MapInfo-style music sequence */
    int  next;
    int  secret;
    int  valid;
} mpmapinfo_t;

typedef struct
{
    char name[24];
    int  first, last;
    int  flags;         /* 1 = dm, 2 = coop, 3 = both */
} mpepisode_t;

extern mpsettings_t mpsettings;
extern mpmapinfo_t  mpmaps[MAXMPMAPS];
extern mpepisode_t  mpepisodes[MAXMPEPISODES];
extern int          nummpepisodes;

extern boolean  playerisbot[MAXPLAYERS];
extern int      numhumans;          /* human players in the current game (1 in single player) */
extern int      menuplayer;         /* pad that owns menus (who paused) */
extern int      mp_viewnum;         /* view currently being drawn */
extern int      mp_viewproj;        /* its projection: 0 normal, 1 wide, 2 tall (the 2-player vertical split) */
extern int      mp_localplayer;     /* [LOCAL] -1: every human is on this machine (N64). >= 0: networked port, this
                                       machine shows only that player (one view, its HUD, sound and flash) */
extern player_t *mp_viewplayer;     /* player of the view being drawn */
extern mapthing_t deathmatchstarts[MAXDMSTARTS];
extern int      numdmstarts;
extern boolean  playerstartset[MAXPLAYERS];
extern int      mp_levelstarttic;   /* for time limit */
extern int      mp_showfps;
extern boolean  mp_inlevel;
int     MP_CoopArtifacts(void);             /* co-op: the demon keys anyone has found this game */
void    MP_CoopShare(player_t *player, int card, int artflag, const char *what);
                                            /* co-op: one player's new key (card >= 0) or demon key (artflag) to all */
void    MP_CoopRestore(player_t *p);        /* co-op spawn: the game's demon keys back */
void    MP_WrapText(char *out, int outsize, const char *in, int maxchars);   /* word-wrap for the message line */
void    MP_SpawnProtect(player_t *p);       /* Spawn Protection: invulnerable for a while after a (re)spawn */
void    MP_SpawnProtectEnd(player_t *p, boolean keeppower);   /* firing ends it; a sphere's power is kept */
boolean MP_MessageLocked(player_t *pl);    /* a CTF announcement or a killfeed line holds the message line */
void    MP_Obituary(mobj_t *target, mobj_t *inflictor, mobj_t *source, int damage);
                                            /* the killfeed: a player's death, to every player's message line */
extern int      mp_fragwinner;      /* -1 or player who hit the frag limit */
extern mobj_t   emptymobj;
void    MP_TexRect(int x1, int y1, int x2, int y2, int tile, int s, int t, int dsdx, int dtdy, int mode);

/* current viewport, in 320x240 screen pixels */
extern int vp_x, vp_y, vp_w, vp_h;

#define MP_ACTIVE()     (netgame != gt_single)
#define MP_DM()         (netgame == gt_deathmatch)
#define MP_COOP()       (netgame == gt_coop)
/* Team Deathmatch: a deathmatch game with mpsettings.teamplay */
#define MP_TEAMS()      (MP_DM() && mpsettings.teamplay)
/* Capture the Flag (mp_ctf.c): Team Deathmatch with mpsettings.ctf */
#define MP_CTF()        (MP_TEAMS() && mpsettings.ctf)
/* colour codes inside message text (ST_Message): red team, blue team, back to the text's own colour */
#define MSG_RED         1
#define MSG_BLUE        2
#define MSG_WHITE       3
#define MSG_PLAYER(p)   (4 + (p))   /* 4..7: that player's colour (their team's in team modes; killfeed names) */
#define MSG_ISCODE(c)   ((c) >= MSG_RED && (c) <= MSG_PLAYER(3))
/* Player Collision DM flag (mpsettings.playercollision, MPRULE_*): do players block each other in this game? */
#define MP_PLAYERCOLLIDE() (!MP_ACTIVE() || (mpsettings.playercollision & (MP_DM() ? MPRULE_DM : MPRULE_COOP)))
#define PLAYERNUM(p)    ((int)((p) - players))
#define MP_ISHUMAN(p)   (playeringame[PLAYERNUM(p)] && !playerisbot[PLAYERNUM(p)])

/* mp_main.c */
void    MP_InitMapInfo(void);
char   *MP_MapName(int map);
int     MP_MapMusic(int map);
int     MP_NextMap(int map, boolean secret);
void    MP_SetupGame(void);             /* called before G_InitNew for multiplayer */
void    MP_ClearGame(void);             /* back to single player */
void    MP_LevelStart(void);
boolean MP_SpawnThingFilter(mapthing_t *mthing, int mobjtype);  /* false = don't spawn */
void    MP_SpawnPlayers(void);
void    MP_PlayerReborn(int playernum);
void    MP_ItemPickedUp(mobj_t *special);
void    MP_Ticker(void);
boolean MP_WeaponStay(void);
boolean MP_RuleActive(int rule);       /* MPRULE_* value applies to the current game mode */
int     MP_ItemRespawnTime(void);       /* Item Respawn Time, seconds */
void    P_ClearDeadPlayers(void);       /* p_inter.c: new level, forget the player corpse queue */
extern boolean mp_spawnstomp;           /* P_KillMobj: a spawn stomp is killing; no frag changes */
mobj_t *MP_SoundListener(mobj_t *origin);
int     MP_NumViews(void);
player_t *MP_LocalPlayer(void);     /* [LOCAL] the player this machine shows in a single view */
void    MP_SetViewport(int view);
void    MP_ResetViewport(void);
void    MP_DrawHud(player_t *player);
void    MP_DrawDividers(void);
int     MP_PaletteLump(mobj_t *thing, int baselump);

/* engine functions used across files */
void    P_SpawnPlayerAt(int playernum, mapthing_t *spot);
void    G_PlayerFinishLevel(int player);
void    P_Telefrag(mobj_t *thing, fixed_t x, fixed_t y);
void    MP_Telefrag(mobj_t *thing);

/* i_debuglog.c: USB debug log (make DEBUG_USB=1) */
#ifdef USB_DEBUG
void    I_DebugInit(void);
void    I_DebugLog(const char *fmt, ...);
void    I_DebugFrame(int vbls, int tics);
#else
#define I_DebugInit()           ((void)0)
#define I_DebugLog(...)         ((void)0)
#define I_DebugFrame(v, t)      ((void)0)
#endif

/* [MP] Per-player options (pause menu): this machine's local splitscreen humans each have their own stick
   sensitivity, brightness and sound volume, saved in EEPROM. Single player, demos, attract bot matches and the
   networked ports' single local view ([LOCAL], mp_localplayer >= 0) keep the global Options values. */
#ifdef MENU_TOUCH
#define MP_PERPLAYER()  0   /* [3DS] one player per console: the ordinary pause menu, on the touch screen */
#else
#define MP_PERPLAYER()  (MP_ACTIVE() && !mp_attract && mp_localplayer < 0 && !demoplayback)
#endif
extern int mp_sensitivity[MAXPLAYERS];  /* 0..100, like M_SENSITIVITY */
extern int mp_brightness[MAXPLAYERS];   /* 0..100, like brightness */
extern int mp_sfxvolume[MAXPLAYERS];    /* 0..100, like SfxVolume */
boolean MP_ExitsAllowed(void);          /* false: deathmatch with Allow DM Exit off */
int     MP_Sensitivity(int p);          /* stick sensitivity player p uses */
int     MP_SfxVolume(int p);            /* sound volume player p hears (0..100) */
void    MP_ApplyPreset(int p);          /* point BT_DATA[p] at mpsettings.preset[p]'s layout (mid-game change) */
void    MP_GetViewRect(int view, int *x, int *y, int *w, int *h);
int     MP_ViewLightFactor(player_t *pl);   /* light factor (100 = normal) for a player's view */
void    MP_UseViewLights(player_t *pl);     /* draw this view with its player's brightness (swaps 'lights') */
void    MP_RestoreLights(void);
void    MP_ResetLightTables(void);
void    MP_TestExitWarp(void);              /* TEST_EXITWARP builds only */          /* new level: per-view light tables are gone with PU_LEVEL */
extern int mp_lightserial;                  /* bumped whenever the shared light table changes */
extern int mp_soundowner;                   /* player whose volume a listener-less sound uses, -1 = none */

/* m_multi.c: per-player multiplayer pause menu */
void    M_MPPauseStart(int p);
int     M_MPPauseTicker(void);
void    M_MPPauseDrawer(void);
extern boolean mp_pausemenu;                /* the multiplayer pause menu is open */
extern char *mp_colornames[MAXPLAYERS];     /* "Green", "Red", "Aqua", "Blue" */
extern int  mp_textcolors[MAXPLAYERS];      /* text colours for them (| alpha) */
/* Mutators (mp_mutator.c) */
extern char *mu_names[NUMMUTATORS];
int     MU_Mutator(void);                   /* MU_* in effect (MU_NONE in single player) */
void    MU_NewGame(void);                   /* G_InitNew */
int     MU_MapThingType(mapthing_t *mthing);/* P_SpawnMapThing: doomednum to spawn instead, -1 = nothing */
int     MU_RespawnType(int type);           /* an item respawning: what it comes back as */
void    MU_LevelSetup(void);                /* P_SpawnPlayer, before the players: Full Randomizer */
void    MU_PlayerLoadout(player_t *p);      /* P_SpawnPlayerAt */
void    MU_PlayerThink(player_t *p);        /* P_PlayerThink: infinite ammo */
int     MU_InfiniteAmmo(void);              /* the ammo type that never runs out, or -1 */
int     MU_Damage(mobj_t *target, mobj_t *source, int damage);  /* P_DamageMobj: Instagib */

/* Capture the Flag (mp_ctf.c) */
extern int mp_captures[MAXPLAYERS];         /* captures per player this level */
void    CTF_LevelSetup(void);               /* P_SpawnPlayer, before the players */
boolean CTF_Touch(mobj_t *special, mobj_t *toucher);   /* P_TouchSpecialThing: true for a flag */
void    CTF_PlayerDied(player_t *pl);       /* P_KillMobj: drop the flag */
void    CTF_Ticker(void);                   /* MP_Ticker */
boolean CTF_IsFlag(mobj_t *mo);
boolean CTF_Useless(mobj_t *special, mobj_t *toucher);  /* P_UselessSpecial: touching this flag does nothing */
int     CTF_Carrying(int p);                /* team of the flag p carries, or -1 */
boolean CTF_StartTeamOk(int start, int p);  /* may p spawn at deathmatch start 'start'? */
void    CTF_MapOverrides(void);            /* per-map CTF item changes, before the randomizer */
boolean CTF_MessageLocked(player_t *pl);    /* a CTF announcement holds the message line */
int     CTF_FlagValue(int p, mobj_t *mo);   /* bots: worth of a flag to p */
int     CTF_CarriedFlagLump(int p);         /* HUD: sprite lump of the flag p carries, or -1 */
void    ST_DrawSpriteLump(int lump, int x, int y, int alpha);  /* st_main.c: a sprite at half size on the HUD */

/* Team Deathmatch (m_multi.c) */
extern char *mp_teamnames[NUMTEAMS];        /* "Red Team", ... */
extern char *mp_teamshort[NUMTEAMS];        /* "Red", ... */
int     MP_Team(int p);                     /* team of player slot p */
int     MP_TeamPalette(int team);           /* PALPLAYn of a team */
int     MP_TeamColor(int team);             /* text colour (| alpha) */
int     MP_TeamScore(int team);             /* frags of the team's players in the game */
boolean MP_TeamInGame(int team);
int     MP_TeamOrder(int *teams);           /* teams with players, best first; returns how many */
boolean MP_Teammates(int a, int b);         /* two different players on the same side (co-op, or one team) */
char    *MP_PlayerName(int p);              /* "Green"... ; Team Deathmatch "Player 1"... */
int     MP_PlayerColor(int p);              /* text colour of that name (| alpha) */
int     MP_ScoreOrder(int *order);          /* players in game, deathmatch sorted by frags; returns the count */
void    M_MessageRight(int x, int y, char *text, int color);

#ifdef XPAD
#define MP_NUMPRESETS 8             /* Default 1-5, Modern 1 (5), Modern 2 (6), Xbox (7: the Xbox pad's own layout) */
#define MP_PRESET_XBOX 7
#else
#define MP_NUMPRESETS 7             /* Default 1-5, Modern 1 (5), Modern 2 (6) */
#endif
int     MP_Preset(int p);
boolean MP_IsModern(int p);
extern int mp_autorun[MAXPLAYERS];   /* multiplayer slots (Modern 1's R toggle) */
extern int sp_autorun;               /* single player: kept apart from multiplayer player 1 */
extern boolean mp_indemo;
extern boolean mp_attract;           /* attract-mode bot match running (d_attract.c) */
int     D_RunBotMatch(char *demoname, int demomap);            /* attract-mode game running (recorded demo): never saves settings */

/* i_settings.c: settings in cartridge EEPROM */
void    I_LoadSettings(void);
void    I_SaveSettings(void);

/* m_multi.c */
int     M_MultiplayerMenu(void);
extern boolean mp_startgame;

/* b_bot.c */
void    B_InitLevel(void);
int     B_BuildButtons(int playernum);
int     B_DebugRoute(int playernum);
int     B_DamagePercent(mobj_t *source);

#endif
