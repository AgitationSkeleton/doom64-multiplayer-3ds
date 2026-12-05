/* i_settings.c -- [MP] settings saved in cartridge EEPROM (EverDrive X7: ROM header "ED" + EEPROM 4K).
 *
 * Saves the multiplayer setup (mode, players, DM flags, bots, limits, episode/map, split, presets),
 * player 1's button bindings and preset, stick sensitivity, volumes, brightness, display options,
 * autorun, the FPS counter, and each multiplayer player's own sensitivity, brightness and sound volume
 * (pause menu). Doom 64's own game saves still use the Controller Pak. Layout v6: 276 bytes (v5: 268,
 * v2-v4: 200).
 */

#include "doomdef.h"

extern OSMesgQueue sys_msgque_joy;
extern s32 ControllerPakStatus;
extern s32 gamepad_system_busy;
extern int ActualConfiguration[13];
extern int ConfgNumb, M_SENSITIVITY, SfxVolume, MusVolume, brightness, Display_X, Display_Y;
extern boolean enable_messages, enable_statusbar;
extern int mp_autorun[MAXPLAYERS];
extern int DefaultConfiguration[MP_NUMPRESETS][13];
static u32 S_ChecksumLen(void *s, int len);

#define SETTINGS_MAGIC   0x44363453  /* 'D64S' */
#define SETTINGS_VERSION 11  /* 2: + sp_autorun (single-player autorun kept apart from MP player 1)
                                3: same layout; the default preset became Modern 2 (see the migration below)
                                4: same layout; multiplayer player 1 also defaults to Modern 2, not Options
                                5: + mpsettings.dmexit, suicidefrags, dmweapons, dmpowerups, dmtriggerfix
                                     (DM flags, at the end of mpsettings_t),
                                   + per-player sensitivity, brightness, sound volume (pause menu)
                                6: + mpsettings.itemrespawntime, coopkeepkeys (end of mpsettings_t);
                                   itemrespawn and weaponstay become MPRULE_* (off / DM / co-op / both)
                                7: + mpsettings.parallelmacros, playercollision, spawnfarthest, unmakerlevel
                                     (end of mpsettings_t)
                                8: + mpsettings.teamplay, team[] (Team Deathmatch)
                                9: + mpsettings.mutator
                               10: + mpsettings.ctf, capturelimit (Capture the Flag)
                               11: + mpsettings.spawnprotect (Spawn Protection) */
#define EEP_BYTES        512         /* EEPROM 4K */

typedef struct
{
    u32          magic;
    u16          version;
    u16          size;
    mpsettings_t mp;
    int          bindings[13];
    int          confignum;
    int          sensitivity;
    int          sfxvolume, musvolume, brightness;
    int          display_x, display_y;
    int          messages, statusbar;
    int          showfps;
    int          autorun[MAXPLAYERS];
    int          sp_autorun;     /* v2 */
    int          mp_sensitivity[MAXPLAYERS];     /* v5 */
    int          mp_brightness[MAXPLAYERS];      /* v5 */
    int          mp_sfxvolume[MAXPLAYERS];       /* v5 */
    u32          checksum;
} settings_t;

/* version 9: mpsettings_t ended at mutator; otherwise today's layout */
#define MPSETTINGS_V9_SIZE ((int)(long)&((mpsettings_t *)0)->ctf)
typedef struct
{
    u32          magic;
    u16          version;
    u16          size;
    u8           mp[MPSETTINGS_V9_SIZE];
    int          bindings[13];
    int          confignum;
    int          sensitivity;
    int          sfxvolume, musvolume, brightness;
    int          display_x, display_y;
    int          messages, statusbar;
    int          showfps;
    int          autorun[MAXPLAYERS];
    int          sp_autorun;
    int          mp_sensitivity[MAXPLAYERS];
    int          mp_brightness[MAXPLAYERS];
    int          mp_sfxvolume[MAXPLAYERS];
    u32          checksum;
} settings_v9_t;

/* version 8: mpsettings_t ended at team[]; otherwise today's layout */
#define MPSETTINGS_V8_SIZE ((int)(long)&((mpsettings_t *)0)->mutator)
typedef struct
{
    u32          magic;
    u16          version;
    u16          size;
    u8           mp[MPSETTINGS_V8_SIZE];
    int          bindings[13];
    int          confignum;
    int          sensitivity;
    int          sfxvolume, musvolume, brightness;
    int          display_x, display_y;
    int          messages, statusbar;
    int          showfps;
    int          autorun[MAXPLAYERS];
    int          sp_autorun;
    int          mp_sensitivity[MAXPLAYERS];
    int          mp_brightness[MAXPLAYERS];
    int          mp_sfxvolume[MAXPLAYERS];
    u32          checksum;
} settings_v8_t;

/* version 7: mpsettings_t ended at unmakerlevel; otherwise today's layout */
#define MPSETTINGS_V7_SIZE ((int)(long)&((mpsettings_t *)0)->teamplay)
typedef struct
{
    u32          magic;
    u16          version;
    u16          size;
    u8           mp[MPSETTINGS_V7_SIZE];
    int          bindings[13];
    int          confignum;
    int          sensitivity;
    int          sfxvolume, musvolume, brightness;
    int          display_x, display_y;
    int          messages, statusbar;
    int          showfps;
    int          autorun[MAXPLAYERS];
    int          sp_autorun;
    int          mp_sensitivity[MAXPLAYERS];
    int          mp_brightness[MAXPLAYERS];
    int          mp_sfxvolume[MAXPLAYERS];
    u32          checksum;
} settings_v7_t;

/* version 6: mpsettings_t ended at coopkeepkeys; otherwise today's layout */
#define MPSETTINGS_V6_SIZE ((int)(long)&((mpsettings_t *)0)->parallelmacros)
typedef struct
{
    u32          magic;
    u16          version;
    u16          size;
    u8           mp[MPSETTINGS_V6_SIZE];
    int          bindings[13];
    int          confignum;
    int          sensitivity;
    int          sfxvolume, musvolume, brightness;
    int          display_x, display_y;
    int          messages, statusbar;
    int          showfps;
    int          autorun[MAXPLAYERS];
    int          sp_autorun;
    int          mp_sensitivity[MAXPLAYERS];
    int          mp_brightness[MAXPLAYERS];
    int          mp_sfxvolume[MAXPLAYERS];
    u32          checksum;
} settings_v6_t;

/* version 5: mpsettings_t ended at dmtriggerfix; otherwise today's layout */
#define MPSETTINGS_V5_SIZE ((int)(long)&((mpsettings_t *)0)->itemrespawntime)
typedef struct
{
    u32          magic;
    u16          version;
    u16          size;
    u8           mp[MPSETTINGS_V5_SIZE];
    int          bindings[13];
    int          confignum;
    int          sensitivity;
    int          sfxvolume, musvolume, brightness;
    int          display_x, display_y;
    int          messages, statusbar;
    int          showfps;
    int          autorun[MAXPLAYERS];
    int          sp_autorun;
    int          mp_sensitivity[MAXPLAYERS];
    int          mp_brightness[MAXPLAYERS];
    int          mp_sfxvolume[MAXPLAYERS];
    u32          checksum;
} settings_v5_t;

/* versions 2-4: mpsettings_t ended at split2 (no dmexit / suicidefrags) and there were no per-player options */
#define MPSETTINGS_V4_SIZE ((int)(long)&((mpsettings_t *)0)->dmexit)
typedef struct
{
    u32          magic;
    u16          version;
    u16          size;
    u8           mp[MPSETTINGS_V4_SIZE];
    int          bindings[13];
    int          confignum;
    int          sensitivity;
    int          sfxvolume, musvolume, brightness;
    int          display_x, display_y;
    int          messages, statusbar;
    int          showfps;
    int          autorun[MAXPLAYERS];
    int          sp_autorun;
    u32          checksum;
} settings_v4_t;

/* version 1 had no sp_autorun either: same layout up to autorun[], then the checksum */
#define SETTINGS_V1_SIZE (sizeof(settings_v4_t) - sizeof(int))

static u64 eep_image[EEP_BYTES / 8];    /* what the EEPROM currently holds (8-byte blocks) */
static boolean eep_present = false;

static u32 S_ChecksumLen(void *s, int len)
{
    u8 *b = (u8 *)s;
    u32 sum = 0x1234567;
    int i;
    for (i = 0; i < len; i++)
        sum = (sum << 5) + (sum >> 27) + b[i];
    return sum;
}

static u32 S_Checksum(settings_t *s)
{
    return S_ChecksumLen(s, (int)((u8 *)&s->checksum - (u8 *)s));
}

static void S_LockSI(void)
{
    ControllerPakStatus = 0;
    while (gamepad_system_busy != 0)
        osYieldThread();
}

static void S_UnlockSI(void)
{
    ControllerPakStatus = 1;
}

static int S_Clamp100(int v)
{
    return (v < 0) ? 0 : (v > 100) ? 100 : v;
}

static boolean I_MigrateSettings(settings_t *s);

/* Version 5 -> today's layout: mpsettings_t gained itemrespawntime and coopkeepkeys at its end (I_MigrateToV6
   sets them). */
static boolean I_MigrateV5(settings_t *s)
{
    settings_v5_t o;
    int p;

    D_memcpy(&o, s, sizeof(o));
    if (o.size != sizeof(settings_v5_t) ||
        o.checksum != S_ChecksumLen(&o, (int)((u8 *)&o.checksum - (u8 *)&o)))
        return false;

    D_memset(s, 0, sizeof(settings_t));
    s->magic = o.magic;
    s->version = SETTINGS_VERSION;
    s->size = sizeof(settings_t);
    D_memcpy(&s->mp, o.mp, MPSETTINGS_V5_SIZE);
    D_memcpy(s->bindings, o.bindings, sizeof(s->bindings));
    s->confignum = o.confignum;
    s->sensitivity = o.sensitivity;
    s->sfxvolume = o.sfxvolume;
    s->musvolume = o.musvolume;
    s->brightness = o.brightness;
    s->display_x = o.display_x;
    s->display_y = o.display_y;
    s->messages = o.messages;
    s->statusbar = o.statusbar;
    s->showfps = o.showfps;
    for (p = 0; p < MAXPLAYERS; p++)
    {
        s->autorun[p] = o.autorun[p];
        s->mp_sensitivity[p] = o.mp_sensitivity[p];
        s->mp_brightness[p] = o.mp_brightness[p];
        s->mp_sfxvolume[p] = o.mp_sfxvolume[p];
    }
    s->sp_autorun = o.sp_autorun;
    return true;
}

/* Version 6 -> today's layout: mpsettings_t gained parallelmacros and playercollision at its end (I_MigrateToV7
   sets them). */
static boolean I_MigrateV6(settings_t *s)
{
    settings_v6_t o;
    int p;

    D_memcpy(&o, s, sizeof(o));
    if (o.size != sizeof(settings_v6_t) ||
        o.checksum != S_ChecksumLen(&o, (int)((u8 *)&o.checksum - (u8 *)&o)))
        return false;

    D_memset(s, 0, sizeof(settings_t));
    s->magic = o.magic;
    s->version = SETTINGS_VERSION;
    s->size = sizeof(settings_t);
    D_memcpy(&s->mp, o.mp, MPSETTINGS_V6_SIZE);
    D_memcpy(s->bindings, o.bindings, sizeof(s->bindings));
    s->confignum = o.confignum;
    s->sensitivity = o.sensitivity;
    s->sfxvolume = o.sfxvolume;
    s->musvolume = o.musvolume;
    s->brightness = o.brightness;
    s->display_x = o.display_x;
    s->display_y = o.display_y;
    s->messages = o.messages;
    s->statusbar = o.statusbar;
    s->showfps = o.showfps;
    for (p = 0; p < MAXPLAYERS; p++)
    {
        s->autorun[p] = o.autorun[p];
        s->mp_sensitivity[p] = o.mp_sensitivity[p];
        s->mp_brightness[p] = o.mp_brightness[p];
        s->mp_sfxvolume[p] = o.mp_sfxvolume[p];
    }
    s->sp_autorun = o.sp_autorun;
    return true;
}

/* Version 7 -> today's layout: mpsettings_t gained teamplay and team[] at its end (I_MigrateToV8 sets them). */
static boolean I_MigrateV7(settings_t *s)
{
    settings_v7_t o;
    int p;

    D_memcpy(&o, s, sizeof(o));
    if (o.size != sizeof(settings_v7_t) ||
        o.checksum != S_ChecksumLen(&o, (int)((u8 *)&o.checksum - (u8 *)&o)))
        return false;

    D_memset(s, 0, sizeof(settings_t));
    s->magic = o.magic;
    s->version = SETTINGS_VERSION;
    s->size = sizeof(settings_t);
    D_memcpy(&s->mp, o.mp, MPSETTINGS_V7_SIZE);
    D_memcpy(s->bindings, o.bindings, sizeof(s->bindings));
    s->confignum = o.confignum;
    s->sensitivity = o.sensitivity;
    s->sfxvolume = o.sfxvolume;
    s->musvolume = o.musvolume;
    s->brightness = o.brightness;
    s->display_x = o.display_x;
    s->display_y = o.display_y;
    s->messages = o.messages;
    s->statusbar = o.statusbar;
    s->showfps = o.showfps;
    for (p = 0; p < MAXPLAYERS; p++)
    {
        s->autorun[p] = o.autorun[p];
        s->mp_sensitivity[p] = o.mp_sensitivity[p];
        s->mp_brightness[p] = o.mp_brightness[p];
        s->mp_sfxvolume[p] = o.mp_sfxvolume[p];
    }
    s->sp_autorun = o.sp_autorun;
    return true;
}

/* Version 8 -> today's layout: mpsettings_t gained mutator at its end (I_MigrateToV9 sets it). */
static boolean I_MigrateV8(settings_t *s)
{
    settings_v8_t o;
    int p;

    D_memcpy(&o, s, sizeof(o));
    if (o.size != sizeof(settings_v8_t) ||
        o.checksum != S_ChecksumLen(&o, (int)((u8 *)&o.checksum - (u8 *)&o)))
        return false;

    D_memset(s, 0, sizeof(settings_t));
    s->magic = o.magic;
    s->version = SETTINGS_VERSION;
    s->size = sizeof(settings_t);
    D_memcpy(&s->mp, o.mp, MPSETTINGS_V8_SIZE);
    D_memcpy(s->bindings, o.bindings, sizeof(s->bindings));
    s->confignum = o.confignum;
    s->sensitivity = o.sensitivity;
    s->sfxvolume = o.sfxvolume;
    s->musvolume = o.musvolume;
    s->brightness = o.brightness;
    s->display_x = o.display_x;
    s->display_y = o.display_y;
    s->messages = o.messages;
    s->statusbar = o.statusbar;
    s->showfps = o.showfps;
    for (p = 0; p < MAXPLAYERS; p++)
    {
        s->autorun[p] = o.autorun[p];
        s->mp_sensitivity[p] = o.mp_sensitivity[p];
        s->mp_brightness[p] = o.mp_brightness[p];
        s->mp_sfxvolume[p] = o.mp_sfxvolume[p];
    }
    s->sp_autorun = o.sp_autorun;
    return true;
}

/* Version 9 -> today's layout: mpsettings_t gained ctf and capturelimit at its end (I_MigrateToV10 sets them). */
static boolean I_MigrateV9(settings_t *s)
{
    settings_v9_t o;
    int p;

    D_memcpy(&o, s, sizeof(o));
    if (o.size != sizeof(settings_v9_t) ||
        o.checksum != S_ChecksumLen(&o, (int)((u8 *)&o.checksum - (u8 *)&o)))
        return false;

    D_memset(s, 0, sizeof(settings_t));
    s->magic = o.magic;
    s->version = SETTINGS_VERSION;
    s->size = sizeof(settings_t);
    D_memcpy(&s->mp, o.mp, MPSETTINGS_V9_SIZE);
    D_memcpy(s->bindings, o.bindings, sizeof(s->bindings));
    s->confignum = o.confignum;
    s->sensitivity = o.sensitivity;
    s->sfxvolume = o.sfxvolume;
    s->musvolume = o.musvolume;
    s->brightness = o.brightness;
    s->display_x = o.display_x;
    s->display_y = o.display_y;
    s->messages = o.messages;
    s->statusbar = o.statusbar;
    s->showfps = o.showfps;
    for (p = 0; p < MAXPLAYERS; p++)
    {
        s->autorun[p] = o.autorun[p];
        s->mp_sensitivity[p] = o.mp_sensitivity[p];
        s->mp_brightness[p] = o.mp_brightness[p];
        s->mp_sfxvolume[p] = o.mp_sfxvolume[p];
    }
    s->sp_autorun = o.sp_autorun;
    return true;
}

/* Versions 1-5 -> 6. v1-v4 are widened by I_MigrateSettings, v5 by I_MigrateV5; then the v6 rules: Item Respawn
   and Weapons Stay were on/off and are now off / deathmatch / co-op / both. Weapons Stay on -> both (it already
   applied in both modes); Item Respawn on -> deathmatch only, PSX Doom's rule and the new default (the old flag
   also respawned items in co-op, which the parity review counted as a bug). Item Respawn Time starts at 30 s
   (what it always was) and Coop Keep Keys on. Powerups Respawn keeps its value (it now leaves out invulnerability
   and invisibility). */
static boolean I_MigrateToV6(settings_t *s)
{
    int oldver = s->version;

    if (oldver == 5)
    {
        if (!I_MigrateV5(s))
            return false;
    }
    else if (!I_MigrateSettings(s))
        return false;

    s->mp.weaponstay = s->mp.weaponstay ? MPRULE_BOTH : MPRULE_OFF;
    s->mp.itemrespawn = s->mp.itemrespawn ? MPRULE_DM : MPRULE_OFF;
    s->mp.itemrespawntime = 30;
    s->mp.coopkeepkeys = true;
    s->version = SETTINGS_VERSION;
    s->checksum = S_Checksum(s);
    I_DebugLog("[d64ss] settings: migrated v%d to v%d", oldver, SETTINGS_VERSION);
    return true;
}

/* Versions 1-6 -> 7: Parallel Scripts and Player Collision (both new DM flags) start at their defaults. */
static boolean I_MigrateToV7(settings_t *s)
{
    int oldver = s->version;

    if (oldver == 6)
    {
        if (!I_MigrateV6(s))
            return false;
    }
    else if (!I_MigrateToV6(s))
        return false;

    s->mp.parallelmacros = true;
    s->mp.playercollision = MPRULE_BOTH;
    s->mp.spawnfarthest = false;
    s->mp.unmakerlevel = 0;
    s->version = SETTINGS_VERSION;
    s->checksum = S_Checksum(s);
    I_DebugLog("[d64ss] settings: migrated v%d to v%d", oldver, SETTINGS_VERSION);
    return true;
}

/* Versions 1-7 -> 8: Team Deathmatch off, teams red, blue, red, blue. */
static boolean I_MigrateToV8(settings_t *s)
{
    int oldver = s->version;

    if (oldver == 7)
    {
        if (!I_MigrateV7(s))
            return false;
    }
    else if (!I_MigrateToV7(s))
        return false;

    s->mp.teamplay = false;
    s->mp.team[0] = s->mp.team[2] = TEAM_RED;
    s->mp.team[1] = s->mp.team[3] = TEAM_BLUE;
    s->version = SETTINGS_VERSION;
    s->checksum = S_Checksum(s);
    I_DebugLog("[d64ss] settings: migrated v%d to v%d", oldver, SETTINGS_VERSION);
    return true;
}

/* Versions 1-8 -> 9: no mutator. */
static boolean I_MigrateToV9(settings_t *s)
{
    int oldver = s->version;

    if (oldver == 8)
    {
        if (!I_MigrateV8(s))
            return false;
    }
    else if (!I_MigrateToV8(s))
        return false;

    s->mp.mutator = MU_NONE;
    s->version = SETTINGS_VERSION;
    s->checksum = S_Checksum(s);
    I_DebugLog("[d64ss] settings: migrated v%d to v%d", oldver, SETTINGS_VERSION);
    return true;
}

/* Versions 1-9 -> 10: Capture the Flag off, capture limit 5. */
static boolean I_MigrateToV10(settings_t *s)
{
    int oldver = s->version;

    if (oldver == 9)
    {
        if (!I_MigrateV9(s))
            return false;
    }
    else if (!I_MigrateToV9(s))
        return false;

    s->mp.ctf = false;
    s->mp.capturelimit = 5;
    s->version = SETTINGS_VERSION;
    s->checksum = S_Checksum(s);
    I_DebugLog("[d64ss] settings: migrated v%d to v%d", oldver, SETTINGS_VERSION);
    return true;
}

/* Version 10 -> today's layout: mpsettings_t gained spawnprotect at its end. A v10 record is today's with
   mpsettings_t cut before spawnprotect: the header, the shorter mpsettings_t, then the same tail (checksum last). */
#define MPSETTINGS_V10_SIZE ((int)(long)&((mpsettings_t *)0)->spawnprotect)
static boolean I_MigrateV10(settings_t *s)
{
    static settings_t o;
    int head = (int)((u8 *)&s->mp - (u8 *)s);
    int tail = (int)sizeof(settings_t) - head - (int)sizeof(mpsettings_t);   /* includes the checksum */
    int oldsize = head + MPSETTINGS_V10_SIZE + tail;
    u8 *src = (u8 *)&o, *dst = (u8 *)s;
    u32 sum;

    D_memcpy(&o, s, sizeof(o));
    D_memcpy(&sum, src + oldsize - 4, 4);
    if (o.size != oldsize || sum != S_ChecksumLen(&o, oldsize - 4))
        return false;
    D_memset(s, 0, sizeof(settings_t));
    D_memcpy(dst, src, head);
    D_memcpy(dst + head, src + head, MPSETTINGS_V10_SIZE);
    D_memcpy(dst + head + sizeof(mpsettings_t), src + head + MPSETTINGS_V10_SIZE, tail - 4);
    s->size = sizeof(settings_t);
    return true;
}

/* Versions 1-10 -> 11: Spawn Protection off. */
static boolean I_MigrateToV11(settings_t *s)
{
    int oldver = s->version;

    if (oldver == 10)
    {
        if (!I_MigrateV10(s))
            return false;
    }
    else if (!I_MigrateToV10(s))
        return false;

    s->mp.spawnprotect = 0;
    s->version = SETTINGS_VERSION;
    s->checksum = S_Checksum(s);
    I_DebugLog("[d64ss] settings: migrated v%d to v%d", oldver, SETTINGS_VERSION);
    return true;
}

/* Versions 1-4 -> today's layout, in the work copy: check the old record, run the old migrations on it, then widen
   it. New v5 fields: the DM flags Allow DM Exit and Suicides Subtract Frags start on (their defaults); each player's
   sensitivity, brightness and sound volume start from the global Options values, which is what multiplayer used
   before. The v6 fields are set by I_MigrateToV6. */
static boolean I_MigrateSettings(settings_t *s)
{
    settings_v4_t o;
    int i, p, same, oldver = s->version;

    D_memcpy(&o, s, sizeof(o));
    if (oldver == 1)
    {
        if (o.size != SETTINGS_V1_SIZE ||
            *(u32 *)((u8 *)&o + SETTINGS_V1_SIZE - 4) != S_ChecksumLen((settings_t *)&o, SETTINGS_V1_SIZE - 4))
            return false;
        o.sp_autorun = o.autorun[0]; /* v1 shared player 1's autorun with single player */
    }
    else if (o.size != sizeof(settings_v4_t) ||
             o.checksum != S_ChecksumLen((settings_t *)&o, (int)((u8 *)&o.checksum - (u8 *)&o)))
        return false;

    /* widen: mpsettings gains its last fields, then the per-player options follow sp_autorun */
    D_memset(s, 0, sizeof(settings_t));
    s->magic = o.magic;
    s->version = SETTINGS_VERSION;
    s->size = sizeof(settings_t);
    D_memcpy(&s->mp, o.mp, MPSETTINGS_V4_SIZE);
    s->mp.dmexit = true;
    s->mp.suicidefrags = true;
    s->mp.dmweapons = true;
    s->mp.dmpowerups = true;
    s->mp.dmtriggerfix = true;
    D_memcpy(s->bindings, o.bindings, sizeof(s->bindings));
    s->confignum = o.confignum;
    s->sensitivity = o.sensitivity;
    s->sfxvolume = o.sfxvolume;
    s->musvolume = o.musvolume;
    s->brightness = o.brightness;
    s->display_x = o.display_x;
    s->display_y = o.display_y;
    s->messages = o.messages;
    s->statusbar = o.statusbar;
    s->showfps = o.showfps;
    for (p = 0; p < MAXPLAYERS; p++)
    {
        s->autorun[p] = o.autorun[p];
        s->mp_sensitivity[p] = o.sensitivity;
        s->mp_brightness[p] = o.brightness;
        s->mp_sfxvolume[p] = o.sfxvolume;
    }
    s->sp_autorun = o.sp_autorun;

    /* v1/v2 -> v3: Modern 2 is now the default for every player. Move only what was still on the old default
       (player 1's pad on an untouched Default 1, players 2-4 on preset 0); deliberate choices stay. */
    if (oldver < 3)
    {
        same = (s->confignum == 0);
        for (i = 0; i < 13 && same; i++)
            same = (s->bindings[i] == DefaultConfiguration[0][i]);
        if (same)
        {
            s->confignum = 6;
            D_memcpy(s->bindings, DefaultConfiguration[6], sizeof(s->bindings));
        }
        for (p = 1; p < MAXPLAYERS; p++)
            if (s->mp.preset[p] == 0)
                s->mp.preset[p] = 6;
    }
    /* v1-v3 -> v4: multiplayer player 1 defaulted to 'Options controls'; now Modern 2 like players 2-4. It
       follows Options again as soon as the Control Pad menu changes the layout. */
    if (oldver < 4 && s->mp.preset[0] == 0)
        s->mp.preset[0] = 6;

    return true;
}

/* the record in the work copy is today's layout (migrated if it was older) and intact */
static boolean S_ValidRecord(settings_t *s)
{
    int oldver;

    if (s->magic != SETTINGS_MAGIC)
        return false;
    oldver = s->version;
    if (oldver == SETTINGS_VERSION)
        return s->size == sizeof(settings_t) && s->checksum == S_Checksum(s);
    if (oldver >= 1 && oldver < SETTINGS_VERSION)
        return I_MigrateToV11(s);
    return false;
}

/* today's settings into a record (no checksum) */
static void S_Fill(settings_t *s)
{
    int i;

    D_memset(s, 0, sizeof(settings_t));
    s->magic = SETTINGS_MAGIC;
    s->version = SETTINGS_VERSION;
    s->size = sizeof(settings_t);
    s->mp = mpsettings;
    D_memcpy(s->bindings, ActualConfiguration, sizeof(s->bindings));
    s->confignum = ConfgNumb;
    s->sensitivity = M_SENSITIVITY;
    s->sfxvolume = SfxVolume;
    s->musvolume = MusVolume;
    s->brightness = brightness;
    s->display_x = Display_X;
    s->display_y = Display_Y;
    s->messages = enable_messages;
    s->statusbar = enable_statusbar;
    s->showfps = mp_showfps;
    for (i = 0; i < MAXPLAYERS; i++)
        s->autorun[i] = mp_autorun[i];
    s->sp_autorun = sp_autorun;
    for (i = 0; i < MAXPLAYERS; i++)
    {
        s->mp_sensitivity[i] = mp_sensitivity[i];
        s->mp_brightness[i] = mp_brightness[i];
        s->mp_sfxvolume[i] = mp_sfxvolume[i];
    }
}

#ifdef MENU_NETLOBBY
/* [3DS] Wireless sessions: every console must run the same simulation, so the multiplayer setup and bindings stay
   at their defaults (the host's menu choices then drive them, and are never saved on the guests). A player's own
   options only change what their console draws, plays and sends (sensitivity and autorun are applied to the pad
   words before they go out, c_input.c), so each console loads and saves those as usual. net_base is the record as
   saved (or the defaults when there is none); a session save changes only the personal fields in it. */
static settings_t net_base;

static void I_LoadPersonal(settings_t *s)
{
    if (!s)
    {
        S_Fill(&net_base);    /* the defaults */
        return;
    }
    net_base = *s;
    M_SENSITIVITY = S_Clamp100(s->sensitivity);
    SfxVolume = S_Clamp100(s->sfxvolume);
    MusVolume = S_Clamp100(s->musvolume);
    brightness = S_Clamp100(s->brightness);
    Display_X = s->display_x;
    Display_Y = s->display_y;
    enable_messages = s->messages != 0;
    enable_statusbar = s->statusbar != 0;
    mp_showfps = s->showfps != 0;
    sp_autorun = s->sp_autorun != 0;
    if (mp_localplayer >= 0 && mp_localplayer < MAXPLAYERS)
        mp_autorun[mp_localplayer] = s->autorun[0] != 0;   /* player 1's, as in a Bot Match */
    S_SetSoundVolume(SfxVolume);
    S_SetMusicVolume(MusVolume);
    I_DebugLog("[d64ss] settings: personal options loaded (wireless session)");
}

static void I_FillPersonal(settings_t *s)
{
    *s = net_base;
    s->sensitivity = M_SENSITIVITY;
    s->sfxvolume = SfxVolume;
    s->musvolume = MusVolume;
    s->brightness = brightness;
    s->display_x = Display_X;
    s->display_y = Display_Y;
    s->messages = enable_messages;
    s->statusbar = enable_statusbar;
    s->showfps = mp_showfps;
    s->sp_autorun = sp_autorun;
    if (mp_localplayer >= 0 && mp_localplayer < MAXPLAYERS)
        s->autorun[0] = mp_autorun[mp_localplayer];
}
#endif

void I_LoadSettings(void)
{
    u64 img[EEP_BYTES / 8];             /* work copy: eep_image must keep mirroring the EEPROM for I_SaveSettings */
    settings_t *s = (settings_t *)img;
    int i;

    if (sizeof(settings_t) > EEP_BYTES)
        return;

    S_LockSI();
    eep_present = (osEepromProbe(&sys_msgque_joy) == EEPROM_TYPE_4K) || (osEepromProbe(&sys_msgque_joy) == EEPROM_TYPE_16K);
    if (eep_present)
        osEepromLongRead(&sys_msgque_joy, 0, (u8 *)eep_image, EEP_BYTES);
    S_UnlockSI();

    I_DebugLog("[d64ss] settings: eeprom %s", eep_present ? "present" : "absent");
    D_memcpy(img, eep_image, sizeof(img));

#ifdef MENU_NETLOBBY
    if (I_NetSession())
    {
        I_LoadPersonal(eep_present && S_ValidRecord(s) ? s : NULL);
        return;
    }
#endif
    if (!eep_present || !S_ValidRecord(s))
        return;

    mpsettings = s->mp;
    mpsettings.itemrespawn &= MPRULE_BOTH;
    mpsettings.weaponstay &= MPRULE_BOTH;
    mpsettings.playercollision &= MPRULE_BOTH;
    mpsettings.parallelmacros = mpsettings.parallelmacros != 0;
    mpsettings.spawnfarthest = mpsettings.spawnfarthest != 0;
    if (mpsettings.unmakerlevel < 0 || mpsettings.unmakerlevel > 3)
        mpsettings.unmakerlevel = 0;
    mpsettings.teamplay = mpsettings.teamplay != 0;
    if (mpsettings.mutator < 0 || mpsettings.mutator >= NUMMUTATORS)
        mpsettings.mutator = MU_NONE;
    mpsettings.ctf = mpsettings.ctf != 0;
    if (mpsettings.capturelimit < 0 || mpsettings.capturelimit > 100)
        mpsettings.capturelimit = 5;
    if (mpsettings.spawnprotect < 0 || mpsettings.spawnprotect > 10)
        mpsettings.spawnprotect = 0;
    for (i = 0; i < MAXPLAYERS; i++)
        mpsettings.team[i] &= 3;
    if (mpsettings.itemrespawntime != 10 && mpsettings.itemrespawntime != 15 &&
        mpsettings.itemrespawntime != 60 && mpsettings.itemrespawntime != 120)
        mpsettings.itemrespawntime = 30;
    D_memcpy(ActualConfiguration, s->bindings, sizeof(ActualConfiguration));
    ConfgNumb = (s->confignum >= 0 && s->confignum < MP_NUMPRESETS) ? s->confignum : 0;
    M_SENSITIVITY = s->sensitivity;
    SfxVolume = s->sfxvolume;
    MusVolume = s->musvolume;
    brightness = s->brightness;
    Display_X = s->display_x;
    Display_Y = s->display_y;
    enable_messages = s->messages;
    enable_statusbar = s->statusbar;
    mp_showfps = s->showfps;
    for (i = 0; i < MAXPLAYERS; i++)
    {
        mp_autorun[i] = s->autorun[i];
        mp_sensitivity[i] = S_Clamp100(s->mp_sensitivity[i]);
        mp_brightness[i] = S_Clamp100(s->mp_brightness[i]);
        mp_sfxvolume[i] = S_Clamp100(s->mp_sfxvolume[i]);
    }
    sp_autorun = s->sp_autorun;

#ifdef XPAD
    /* [Xbox] settings saved before the Xbox preset existed hold Modern 2, the N64 default, which does not fit the
       Xbox pad: an untouched Modern 2 (and multiplayer slots on it) becomes the Xbox preset */
    for (i = 0; i < 13 && ActualConfiguration[i] == DefaultConfiguration[6][i]; i++) ;
    if (ConfgNumb == 6 && i == 13)
    {
        ConfgNumb = MP_PRESET_XBOX;
        D_memcpy(ActualConfiguration, DefaultConfiguration[MP_PRESET_XBOX], sizeof(ActualConfiguration));
    }
    for (i = 0; i < MAXPLAYERS; i++)
        if (mpsettings.preset[i] == 6)
            mpsettings.preset[i] = MP_PRESET_XBOX;
#endif

    S_SetSoundVolume(SfxVolume);
    S_SetMusicVolume(MusVolume);
    I_DebugLog("[d64ss] settings: loaded");
}

void I_SaveSettings(void)
{
    u64 img[EEP_BYTES / 8];
    settings_t *s = (settings_t *)img;
    int i, written = 0;

    if (!eep_present || sizeof(settings_t) > EEP_BYTES)
        return;
    if (mp_indemo)
        return; /* a demo has its own key config loaded: never save it as the player's */

    D_memset(img, 0, sizeof(img));
#ifdef MENU_NETLOBBY
    if (I_NetSession())
        I_FillPersonal(s);
    else
#endif
    S_Fill(s);
    s->checksum = S_Checksum(s);

    /* EEPROM writes take ~15 ms per 8-byte block: only rewrite blocks that changed */
    S_LockSI();
    for (i = 0; i < (int)((sizeof(settings_t) + 7) / 8); i++)
    {
        if (img[i] != eep_image[i])
        {
            osEepromWrite(&sys_msgque_joy, (u8)i, (u8 *)&img[i]);
            eep_image[i] = img[i];
            written++;
        }
    }
    S_UnlockSI();

    if (written)
        I_DebugLog("[d64ss] settings: saved (%d blocks)", written);
}
