/* t_rules.c -- [MP] test harness for the PSX-parity multiplayer rules. Built only with
 *   make -f Makefile.gcc EXTRA_DEFS=-DTEST_RULES=1   (co-op scenario: telefrag, respawn spot, keys, kill credit,
 *                                                     MTF_MULTI, item respawn / weapons stay)
 *   make -f Makefile.gcc EXTRA_DEFS=-DTEST_RULES=2   (deathmatch scenario: player corpse cap, spawn stomp)
 *   make -f Makefile.gcc EXTRA_DEFS=-DTEST_RULES=3   (co-op on MAP03: the stacked delivery spot, held keys)
 *   make -f Makefile.gcc EXTRA_DEFS=-DTEST_RULES=4   (CTF, forced on a deathmatch game: items moved off the bases)
 * It is #included by mp_main.c; the results go to mp_test[] (AutoDrive: watch mp_test+4*n).
 */

int mp_test[64];
extern int mp_deadplayers, mp_corpsesremoved;

static void T_Move(mobj_t *mo, fixed_t x, fixed_t y)
{
    P_UnsetThingPosition(mo);
    mo->x = x;
    mo->y = y;
    P_SetThingPosition(mo);
    mo->floorz = mo->subsector->sector->floorheight;
    mo->z = mo->floorz;
}

static boolean T_InList(mobj_t *mo)
{
    mobj_t *it;
    for (it = mobjhead.next; it != &mobjhead; it = it->next)
        if (it == mo)
            return true;
    return false;
}

static int T_Count(int type, fixed_t x, fixed_t y)
{
    mobj_t *it;
    int n = 0;
    for (it = mobjhead.next; it != &mobjhead; it = it->next)
        if (it->type == type && P_AproxDistance(it->x - x, it->y - y) < 4 * FRACUNIT)
            n++;
    return n;
}

static void T_Touch(int type, mobj_t *toucher)
{
    mobj_t *mo = P_SpawnMobj(toucher->x, toucher->y, ONFLOORZ, type);
    mo->z = toucher->z;
    P_TouchSpecialThing(mo, toucher);
}

/* called from MP_LevelStart, before the map's things spawn */
static void T_LevelSetup(void)
{
    mpsettings.monsters = MPMON_NONE;   /* nothing else interferes */
#if TEST_RULES == 1
    mpsettings.friendlyfire = false;
#endif
#if TEST_RULES == 4
    mpsettings.teamplay = true;
    mpsettings.ctf = true;
#endif
}

#if TEST_RULES == 1
static fixed_t t_ix, t_iy;

static void T_Ticker(int t)
{
    player_t *p1 = &players[0], *p2 = &players[1];
    mobj_t *mo;
    mapthing_t mt;

    if (t == 10)
    {
        mp_test[0] = 0x1111;
        mp_test[1] = (playerstarts[0].x << 16) | (playerstarts[0].y & 0xffff);
        mp_test[2] = (playerstarts[1].x << 16) | (playerstarts[1].y & 0xffff);
    }
    /* 1b. invulnerable partner telefragged: survives and stays solid + shootable */
    if (t == 70)
    {
        p2->powers[pw_invulnerability] = 10 * TICRATE;
        p1->mo->flags &= ~MF_SHOOTABLE;
        P_Telefrag(p1->mo, p2->mo->x, p2->mo->y);
        p1->mo->flags |= MF_SHOOTABLE;
        mp_test[5] = p2->health;
        mp_test[6] = p2->mo->flags & (MF_SOLID | MF_SHOOTABLE);
        mp_test[7] = (MF_SOLID | MF_SHOOTABLE);
        p2->powers[pw_invulnerability] = 0;
    }
    /* 1c. plain telefrag of the partner with friendly fire off: killed (PsyDoom), not left alive and non-solid */
    if (t == 80)
    {
        mp_test[35] = p1->frags;
        mp_test[37] = ((p1->mo->x >> FRACBITS) << 16) | ((p2->mo->x >> FRACBITS) & 0xffff);
        /* player 1 stands right beside the partner, so keep it out of its own telefrag (a real teleporter
           arrives from elsewhere) */
        p1->mo->flags &= ~MF_SHOOTABLE;
        P_Telefrag(p1->mo, p2->mo->x, p2->mo->y);
        p1->mo->flags |= MF_SHOOTABLE;
        mp_test[36] = p1->mo->health;
        mp_test[8] = p2->mo->health;
        mp_test[9] = p2->playerstate;
        mp_test[10] = p1->frags;    /* telefrag of a teammate counts like any player kill */
    }
    if (t == 120)
        p2->playerstate = PST_REBORN;   /* as pressing Use on the death screen */

    /* 2. player 2 stands on player 1's start; player 1 (holding the blue card and an artifact) dies and respawns */
    if (t == 150)
    {
        T_Move(p2->mo, playerstarts[0].x << FRACBITS, playerstarts[0].y << FRACBITS);
        p1->cards[it_bluecard] = true;
        p1->artifacts = 1;
        P_DamageMobj(p1->mo, NULL, NULL, 10000);
    }
    if (t == 180)
        p1->playerstate = PST_REBORN;
    if (t == 182)
    {
        mp_test[11] = ((p1->mo->x >> FRACBITS) << 16) | ((p1->mo->y >> FRACBITS) & 0xffff);
        mp_test[12] = ((p2->mo->x >> FRACBITS) << 16) | ((p2->mo->y >> FRACBITS) & 0xffff);
        mp_test[13] = p1->cards[it_bluecard];
        mp_test[14] = p1->artifacts;
        mp_test[15] = p2->mo->health;   /* not stomped */
    }

    /* 3. coop kill credit: a monster after player 2 dies to the world -> player 2 */
    if (t == 200)
    {
        mp_test[16] = (p1->killcount << 16) | p2->killcount;
        mo = P_SpawnMobj(p2->mo->x + 200 * FRACUNIT, p2->mo->y, ONFLOORZ, MT_POSSESSED1);
        mo->target = p2->mo;
        P_DamageMobj(mo, NULL, NULL, 1000);
        mo = P_SpawnMobj(p2->mo->x + 200 * FRACUNIT, p2->mo->y + 60 * FRACUNIT, ONFLOORZ, MT_POSSESSED1);
        mo->target = p2->mo;
        P_DamageMobj(mo, NULL, NULL, 1000);
        mp_test[17] = (p1->killcount << 16) | p2->killcount;
        mo = P_SpawnMobj(p2->mo->x + 200 * FRACUNIT, p2->mo->y - 60 * FRACUNIT, ONFLOORZ, MT_POSSESSED1);
        mo->target = NULL;
        P_DamageMobj(mo, NULL, NULL, 1000);
        mp_test[18] = (p1->killcount << 16) | p2->killcount;    /* +1 to someone */
    }

    /* 1a. barrel exploded by player 1 next to player 2, friendly fire off: still hurts player 2 (PsyDoom).
       Player 1 is invulnerable for it, so only the partner is in question. */
    if (t == 186)
    {
        p1->powers[pw_invulnerability] = 60;
        mo = P_SpawnMobj((p1->mo->x + p2->mo->x) / 2, (p1->mo->y + p2->mo->y) / 2, ONFLOORZ, MT_PROP_BARREL);
        mp_test[3] = p2->health;
        mp_test[32] = p1->frags;
        P_DamageMobj(mo, p1->mo, p1->mo, 100);
    }
    if (t == 225)
    {
        mp_test[4] = p2->health;
        mp_test[33] = p1->health;
        mp_test[34] = p1->frags;
        p1->powers[pw_invulnerability] = 0;
        if (p2->playerstate == PST_DEAD)
            p2->playerstate = PST_REBORN;
    }

    /* 4. MTF_MULTI: a multiplayer-only medikit spawns in co-op, not in single player */
    if (t == 220)
    {
        D_memset(&mt, 0, sizeof(mt));
        mt.x = p1->mo->x >> FRACBITS;
        mt.y = (p1->mo->y >> FRACBITS) + 300;
        mt.type = 2012;     /* medikit */
        mt.options = MTF_EASY | MTF_NORMAL | MTF_HARD | MTF_MULTI;
        mp_test[19] = P_SpawnMapThing(&mt) != NULL;
        netgame = gt_single;
        mp_test[20] = P_SpawnMapThing(&mt) != NULL;
        mt.options &= ~MTF_MULTI;
        mp_test[21] = P_SpawnMapThing(&mt) != NULL;   /* control: a normal thing still spawns in single player */
        netgame = gt_coop;
    }

    /* 6. items in co-op with the defaults: Item Respawn = Deathmatch, Weapons Stay = Both */
    if (t == 240)
    {
        t_ix = p1->mo->x;
        t_iy = p1->mo->y;
        T_Touch(MT_ITEM_BONUSARMOR, p1->mo);
        T_Touch(MT_WEAP_SHOTGUN, p1->mo);
        mp_test[22] = T_Count(MT_WEAP_SHOTGUN, t_ix, t_iy);   /* weapon stayed: 1 */
        mp_test[23] = MP_ItemRespawnTime();
    }
    if (t == 240 + 32 * TICRATE)
    {
        mp_test[24] = T_Count(MT_ITEM_BONUSARMOR, t_ix, t_iy);    /* no co-op item respawn: 0 */
        /* now Item Respawn = Both, Powerups Respawn on */
        mpsettings.itemrespawn = MPRULE_BOTH;
        mpsettings.powerupsrespawn = true;
        mpsettings.weaponstay = MPRULE_DM;
        T_Touch(MT_AMMO_CLIP, p1->mo);
        T_Touch(MT_ITEM_SOULSPHERE, p1->mo);
        T_Touch(MT_ITEM_INVULSPHERE, p1->mo);
        T_Touch(MT_ITEM_INVISSPHERE, p1->mo);
        T_Touch(MT_ITEM_ARMOR1, p1->mo);
        mp_test[25] = T_Count(MT_WEAP_SHOTGUN, t_ix, t_iy);   /* still the one from before */
        mo = P_SpawnMobj(t_ix, t_iy, ONFLOORZ, MT_WEAP_SHOTGUN);
        mo->z = p1->mo->z;
        P_TouchSpecialThing(mo, p1->mo);
    }
    if (t == 241 + 32 * TICRATE)
        mp_test[26] = T_Count(MT_WEAP_SHOTGUN, t_ix, t_iy);   /* Weapons Stay = DM: this one was taken (1 left) */
    if (t == 240 + 50 * TICRATE)
    {
        mp_test[27] = T_Count(MT_AMMO_CLIP, t_ix, t_iy) | (T_Count(MT_ITEM_ARMOR1, t_ix, t_iy) << 4);  /* 18 s later: not yet (0) */
    }
    if (t == 240 + 64 * TICRATE)
    {
        mp_test[28] = T_Count(MT_AMMO_CLIP, t_ix, t_iy) | (T_Count(MT_ITEM_ARMOR1, t_ix, t_iy) << 4);
        mp_test[29] = T_Count(MT_ITEM_SOULSPHERE, t_ix, t_iy) | (T_Count(MT_ITEM_INVULSPHERE, t_ix, t_iy) << 4) |
                      (T_Count(MT_ITEM_INVISSPHERE, t_ix, t_iy) << 8);
        /* Item Respawn Time 120 s */
        mpsettings.itemrespawntime = 120;
        T_Touch(MT_ITEM_BONUSHEALTH, p1->mo);
    }
    if (t == 240 + 160 * TICRATE)
        mp_test[30] = T_Count(MT_ITEM_BONUSHEALTH, t_ix, t_iy);   /* 96 s later: not yet */
    if (t == 240 + 190 * TICRATE)
    {
        mp_test[31] = T_Count(MT_ITEM_BONUSHEALTH, t_ix, t_iy);   /* 126 s later: back */
        mp_test[0] = 0x2222;   /* done */
    }
}
#endif

#if TEST_RULES == 2
static int t_deadtic[MAXPLAYERS];

static void T_Ticker(int t)
{
    int p, n, v, s, i;
    mobj_t *it;
    player_t *pl;

    if (t == 10)
        mp_test[0] = 0x1111;

    /* respawn dead players after a second (humans don't press anything) */
    for (p = 0; p < MAXPLAYERS; p++)
    {
        pl = &players[p];
        if (!playeringame[p])
            continue;
        if (pl->playerstate == PST_DEAD)
        {
            if (t_deadtic[p] == 0)
                t_deadtic[p] = t;
            else if (t - t_deadtic[p] > TICRATE)
            {
                pl->playerstate = PST_REBORN;
                t_deadtic[p] = 0;
            }
        }
    }

    /* every 12 tics another player kills a live one (sets attacker, targets, frags) */
    if (t > 60 && (t % 12) == 0 && mp_test[1] < 60)
    {
        v = P_Random() & 3;
        for (i = 0; i < MAXPLAYERS && players[v].playerstate != PST_LIVE; i++)
            v = (v + 1) & 3;
        s = (v + 1 + (P_Random() % 3)) & 3;
        if (players[v].playerstate == PST_LIVE && players[v].mo->health > 0)
        {
            P_DamageMobj(players[v].mo, players[s].mo, players[s].mo, 10000);
            mp_test[1]++;
        }
    }

    /* spawn stomp: one start left, a live player on it, a dead player respawns there */
    if (t == 1000)
    {
        for (v = 0; v < MAXPLAYERS && players[v].playerstate != PST_LIVE; v++)
            ;
        s = (v + 1) & 3;
        mp_test[44] = numdmstarts;
        mp_test[45] = (v << 4) | s;
        numdmstarts = 1;
        T_Move(players[v].mo, deathmatchstarts[0].x << FRACBITS, deathmatchstarts[0].y << FRACBITS);
        if (players[s].playerstate == PST_LIVE)
            P_DamageMobj(players[s].mo, NULL, NULL, 10000);   /* world kill (its own -1 frag happens here) */
        for (p = 0; p < MAXPLAYERS; p++)
            mp_test[40 + p] = players[p].frags;
        players[s].playerstate = PST_REBORN;
        t_deadtic[s] = 0;
    }
    if (t == 1005)
    {
        v = mp_test[45] >> 4;
        s = mp_test[45] & 15;
        for (p = 0; p < MAXPLAYERS; p++)
            mp_test[46 + p] = players[p].frags;     /* unchanged by the stomp */
        mp_test[50] = players[v].mo->health;        /* <= 0: stomped */
        mp_test[51] = ((players[s].mo->x >> FRACBITS) << 16) | ((players[s].mo->y >> FRACBITS) & 0xffff);
        mp_test[52] = (deathmatchstarts[0].x << 16) | (deathmatchstarts[0].y & 0xffff);
        numdmstarts = mp_test[44];
    }

    if ((t % 30) == 0)
    {
        /* corpses lying around, and references to mobjs no longer in the list */
        n = 0; v = 0;
        for (it = mobjhead.next; it != &mobjhead; it = it->next)
        {
            if (it->type == MT_PLAYER && it->player == NULL)
                n++;
            if (it->target && !T_InList(it->target))
                v++;
            if (it->tracer && !T_InList(it->tracer))
                v++;
        }
        for (p = 0; p < MAXPLAYERS; p++)
            if (players[p].attacker && !T_InList(players[p].attacker))
                v++;
        mp_test[2] = n;
        mp_test[3] = mp_deadplayers;
        mp_test[4] = mp_corpsesremoved;
        if (v > mp_test[5])
            mp_test[5] = v;     /* worst dangling count seen */
        if (n > mp_test[6])
            mp_test[6] = n;     /* most detached corpses seen */
    }
}
#endif

#if TEST_RULES == 3
/* MAP03's delivery spot, (0, -1088): the blue key (tid 16), the rocket launcher (tid 54, which also fires tag 54 when
   picked up), the soul sphere (114) and the red key (129) all spawn there by script. Player 1 stands on the spot
   and shuffles a unit either way each tic, as walking over it does. */
static void T_Shuffle(mobj_t *mo, int t)
{
    P_TryMove(mo, (((t & 1) ? 1 : -1) * FRACUNIT), -1088 * FRACUNIT);
}

static void T_Ticker(int t)
{
    player_t *p1 = &players[0], *p2 = &players[1];
    mobj_t *mo;
    int n;

    if (t == 10)
    {
        mp_test[0] = 0x3333;
        mp_test[1] = gamemap;
        mp_test[2] = EV_SpawnMobjTemplate(16);
        T_Move(p1->mo, 0, -1088 * FRACUNIT);
    }
    if (t > 60 && t < 120)
        T_Shuffle(p1->mo, t);
    if (t == 120)
    {
        mp_test[3] = p1->cards[it_bluecard];
        mp_test[4] = p2->cards[it_bluecard];            /* co-op share */
        mp_test[5] = EV_SpawnMobjTemplate(54);          /* the launcher, on top of the key that stays */
    }
    if (t > 170 && t < 230)
        T_Shuffle(p1->mo, t);
    if (t == 230)
    {
        mp_test[6] = p1->weaponowned[wp_missile];
        n = 0;
        for (mo = mobjhead.next; mo != &mobjhead; mo = mo->next)
            if (mo->type == MT_WEAP_LAUNCHER && (mo->flags & MF_TRIGTOUCH))
                n++;
        mp_test[7] = n;                                  /* 0: its pickup trigger ran */
        mp_test[8] = p1->health;
        mp_test[9] = EV_SpawnMobjTemplate(114) | (EV_SpawnMobjTemplate(129) << 1);
    }
    if (t > 280 && t < 340)
        T_Shuffle(p1->mo, t);
    if (t == 340)
    {
        mp_test[10] = p1->health;                       /* soul sphere: +100 */
        mp_test[11] = p1->cards[it_redcard];
        mp_test[12] = p2->cards[it_redcard];
    }
    /* standing on the held keys: no pickup flash */
    if (t > 340 && t < 460)
    {
        T_Shuffle(p1->mo, t);
        if (t > 380 && p1->bonuscount > mp_test[13])
            mp_test[13] = p1->bonuscount;               /* 0 */
    }
    if (t == 460)
        mp_test[14] = 0x600d;
}
#endif

#if TEST_RULES == 4
/* CTF on a deathmatch map: nothing special within 40 units of either base, and each flag can be taken */
static void T_Ticker(int t)
{
    mobj_t *mo, *flag[2] = { NULL, NULL };
    int i, d, best;

    if (t == 10)
    {
        mp_test[0] = 0x4444;
        mp_test[1] = gamemap;
        mp_test[2] = MP_CTF();
        /* the flags are the demon keys lying on the floor; the nearest other item to each */
        for (mo = mobjhead.next; mo != &mobjhead; mo = mo->next)
            if (CTF_IsFlag(mo))
                flag[mo->type == MT_ITEM_ARTIFACT2] = mo;
        for (i = 0; i < 2; i++)
        {
            best = 0x7fff;
            if (!flag[i])
                continue;
            for (mo = mobjhead.next; mo != &mobjhead; mo = mo->next)
            {
                if (mo == flag[i] || !(mo->flags & MF_SPECIAL))
                    continue;
                d = P_AproxDistance(mo->x - flag[i]->x, mo->y - flag[i]->y) >> FRACBITS;
                if (d < best)
                    best = d;
            }
            mp_test[3 + i] = best;                       /* >= 40 */
            mp_test[5 + i] = ((flag[i]->x >> FRACBITS) << 16) | ((flag[i]->y >> FRACBITS) & 0xffff);
        }
        /* player 1 walks onto the other team's flag */
        i = MP_Team(0) ^ 1;
        if (flag[i])
        {
            /* player 2 (the other team) may stand on that base: out of the way first, to player 1's spot */
            T_Move(players[1].mo, players[0].mo->x, players[0].mo->y);
            T_Move(players[0].mo, flag[i]->x - 2 * FRACUNIT, flag[i]->y);
            P_TryMove(players[0].mo, flag[i]->x, flag[i]->y);
        }
    }
    if (t == 20)
        mp_test[7] = CTF_Carrying(0) | 0x100;           /* 0x100 + the other team: taken */
    if (t == 30)
        mp_test[8] = 0x600d;
}
#endif

