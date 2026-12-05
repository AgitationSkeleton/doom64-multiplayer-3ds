/* P_inter.c */


#include "doomdef.h"
#include "p_local.h"
#include "st_main.h"

#define	BONUSADD		4

/* a weapon is found with two clip loads, a big item has five clip loads */
int		maxammo[NUMAMMO] = {200, 50, 300, 50}; // 8005AD40
int		clipammo[NUMAMMO] = {10, 4, 20, 1}; // 8005AD50

/*
===============================================================================

							GET STUFF

===============================================================================
*/

/*
===================
=
= P_GiveAmmo
=
= Num is the number of clip loads, not the individual count (0= 1/2 clip)
= Returns false if the ammo can't be picked up at all
===================
*/

boolean P_GiveAmmo (player_t *player, ammotype_t ammo, int num) // 800143E0
{
	int		oldammo;

	if (ammo == am_noammo)
		return false;

	if (ammo > NUMAMMO)
		I_Error ("P_GiveAmmo: bad type %i", ammo);

	if ( player->ammo[ammo] == player->maxammo[ammo]  )
		return false;

	if (num)
		num *= clipammo[ammo];
	else
    {
        //num = clipammo[ammo]/2;
		num = clipammo[ammo];
		if(!(num >= 0))
        {
            num = num + 1;
        }

        num = num/2;
    }

    #if ENABLE_NIGHTMARE == 1 // Like PC Doom / Doom 64 EX
    if (gameskill == sk_baby || gameskill == sk_nightmare)
		num <<= 1;			/* give double ammo in trainer mode */
    #else
    if (gameskill == sk_baby)
		num <<= 1;			/* give double ammo in trainer mode */
    #endif // ENABLE_NIGHTMARE

	oldammo = player->ammo[ammo];
	player->ammo[ammo] += num;
	if (player->ammo[ammo] > player->maxammo[ammo])
		player->ammo[ammo] = player->maxammo[ammo];

	if (oldammo)
		return true;		/* don't change up weapons, player was lower on */
							/* purpose */

	switch (ammo)
	{
	case am_clip:
		if (player->readyweapon == wp_fist)
		{
			if (player->weaponowned[wp_chaingun])
				player->pendingweapon = wp_chaingun;
			else
				player->pendingweapon = wp_pistol;
		}
		break;
	case am_shell:
		if (player->readyweapon == wp_fist || player->readyweapon == wp_pistol)
		{
			if (player->weaponowned[wp_shotgun])
				player->pendingweapon = wp_shotgun;
		}
		break;
	case am_cell:
		if (player->readyweapon == wp_fist || player->readyweapon == wp_pistol)
		{
			if (player->weaponowned[wp_plasma])
				player->pendingweapon = wp_plasma;
		}
		break;
	case am_misl:
		if (player->readyweapon == wp_fist)
		{
			if (player->weaponowned[wp_missile])
				player->pendingweapon = wp_missile;
		}
	default:
		break;
	}

	return true;
}


/*
===================
=
= P_GiveWeapon
=
= The weapon name may have a MF_DROPPED flag ored in
===================
*/

boolean mp_keepspecial = false; /* [MP] set when a touched item must stay in the world */

boolean P_GiveWeapon (player_t *player, weapontype_t weapon, boolean dropped) // 800145C0
{
	boolean		gaveammo, gaveweapon;

	/* [MP] weapon stay: take the weapon once, leave it for everyone else */
	if (MP_WeaponStay() && !dropped)
	{
		if (player->weaponowned[weapon])
			return false;

		player->weaponowned[weapon] = true;
		player->pendingweapon = weapon;

		if (weaponinfo[weapon].ammo != am_noammo)
			P_GiveAmmo(player, weaponinfo[weapon].ammo, MP_DM() ? 5 : 2);

		mp_keepspecial = true;
		return true;
	}

	if (weaponinfo[weapon].ammo != am_noammo)
	{	/* give one clip with a dropped weapon, two clips with a found weapon */
		if (dropped)
			gaveammo = P_GiveAmmo (player, weaponinfo[weapon].ammo, 1);
		else
			gaveammo = P_GiveAmmo (player, weaponinfo[weapon].ammo, 2);
	}
	else
		gaveammo = false;

	if (player->weaponowned[weapon])
		gaveweapon = false;
	else
	{
		gaveweapon = true;
		player->weaponowned[weapon] = true;
		player->pendingweapon = weapon;
	}

	return gaveweapon || gaveammo;
}



/*
===================
=
= P_GiveBody
=
= Returns false if the body isn't needed at all
===================
*/

boolean P_GiveBody (player_t *player, int num) // 80014680
{
	if (player->health >= MAXHEALTH)
		return false;

	player->health += num;
	if (player->health > MAXHEALTH)
		player->health = MAXHEALTH;
	player->mo->health = player->health;

	return true;
}


/*
===================
=
= P_GiveArmor
=
= Returns false if the armor is worse than the current armor
===================
*/

boolean P_GiveArmor (player_t *player, int armortype) // 800146C8
{
	int		hits;

	hits = armortype*100;
	if (player->armorpoints >= hits)
		return false;		/* don't pick up */

	player->armortype = armortype;
	player->armorpoints = hits;

	return true;
}


/*
===================
=
= P_GiveCard
=
===================
*/

void P_GiveCard (player_t *player, card_t card) // 80014704
{
	if (player->cards[card])
		return;
	player->bonuscount = BONUSADD;
	player->cards[card] = true;
}


/*
===================
=
= P_GivePower
=
===================
*/

boolean P_GivePower (player_t *player, powertype_t power) // 8001472C
{
	switch (power)
	{
	case pw_invulnerability:
		player->powers[power] = INVULNTICS;
		MP_SpawnProtectEnd(player, true); /* [MP] the sphere's power, not Spawn Protection's */
		return true;
	case pw_invisibility:
		player->powers[power] = INVISTICS;
		player->mo->flags |= MF_SHADOW;
		return true;
	case pw_infrared:
		player->powers[power] = INFRATICS;
        infraredFactor = 300;
        P_RefreshBrightness();
		return true;
	case pw_ironfeet:
		player->powers[power] = IRONTICS;
		return true;
	case pw_strength:
		P_GiveBody(player, 100);
		player->powers[power] = STRTICS;
		return true;
	default:
		break;
	}
    //pw_allmap
	if (player->powers[power])
		return false;		/* already got it */

	player->powers[power] = 1;
	return true;
}

/*
==================
=
= P_TouchSpecialThing
=
==================
*/

int ArtifactLookupTable[8] = {0, 1, 1, 2, 1, 2, 2, 3}; // 8005AD60

/*
==================
=
= P_UselessSpecial
=
= [MP] True for an item that this player can touch without anything happening: one that stays in the world (keys
= in every multiplayer mode, weapons with Weapon Stay) and that they already have, a Capture the Flag flag that does
= nothing for them, or one out of reach. Doom 64 picks up one item per move, the last one PIT_CheckThing meets, so
= such an item lying on top of others hid them for good: MAP03's delivery spot (blue key, rocket launcher, soul
= sphere and red key all on one point) never gave out the red key, and flags on weapons could not be taken. Touched
= every tic, a held key also flashed the screen until it was solid yellow.
=
==================
*/

boolean P_UselessSpecial(player_t *player, mobj_t *special)
{
	int w;
	fixed_t delta;

	if (!MP_ACTIVE() || !player || !player->mo)
		return false;

	delta = special->z - player->mo->z;
	if (delta > player->mo->height || delta < -8*FRACUNIT)
		return true;

	if (CTF_IsFlag(special))
		return CTF_Useless(special, player->mo);

	switch (special->type)
	{
	case MT_ITEM_BLUECARDKEY:    return player->cards[it_bluecard];
	case MT_ITEM_REDCARDKEY:     return player->cards[it_redcard];
	case MT_ITEM_YELLOWCARDKEY:  return player->cards[it_yellowcard];
	case MT_ITEM_BLUESKULLKEY:   return player->cards[it_blueskull];
	case MT_ITEM_REDSKULLKEY:    return player->cards[it_redskull];
	case MT_ITEM_YELLOWSKULLKEY: return player->cards[it_yellowskull];

	/* as P_TouchSpecialThing passes 'dropped' to P_GiveWeapon */
	case MT_WEAP_BFG:      w = wp_bfg; break;
	case MT_WEAP_CHAINSAW: w = wp_chainsaw; break;
	case MT_WEAP_LAUNCHER: w = wp_missile; break;
	case MT_WEAP_PLASMA:   w = wp_plasma; break;
	case MT_WEAP_LCARBINE: w = wp_laser; break;
	case MT_WEAP_CHAINGUN: if (special->flags & MF_DROPPED) return false; w = wp_chaingun; break;
	case MT_WEAP_SHOTGUN:  if (special->flags & MF_DROPPED) return false; w = wp_shotgun; break;
	case MT_WEAP_SSHOTGUN: if (special->flags & MF_DROPPED) return false; w = wp_supershotgun; break;
	default:
		return false;
	}

	return MP_WeaponStay() && player->weaponowned[w];
}

/* [MP] run an item's pickup trigger (MTF_ONTOUCH) */
static void P_TouchTrigger(mobj_t *special, mobj_t *toucher)
{
	if (!P_ActivateLineByTag(special->tid, toucher))
	{
		macroqueue[macroidx1].activator = toucher;
		macroqueue[macroidx1].tag = special->tid;
		macroidx1 = (macroidx1 + 1) & 3;
	}
}

void P_TouchSpecialThing (mobj_t *special, mobj_t *toucher) // 80014810
{
	player_t	*player;
	int			i;
	fixed_t		delta;
	int			sound;
	char        *message;
	int         artflag;

	delta = special->z - toucher->z;
	if (delta > toucher->height || delta < -8*FRACUNIT)
		return;			/* out of reach */

	sound = sfx_itemup;
	player = toucher->player;
	mp_keepspecial = false;
	if (toucher->health <= 0)
		return;						/* can happen with a sliding player corpse */

	if (P_UselessSpecial(player, special))
		return;						/* [MP] a key or weapon they already have that stays for others, and the like */

	if (CTF_IsFlag(special) && CTF_Touch(special, toucher))
		return;						/* [MP] Capture the Flag: flags are not demon keys (mp_ctf.c) */

    message = NULL;

	switch (special->type)
	{

    /* */
    /* bonus items */
    /* */
	case MT_ITEM_BONUSHEALTH:
		player->health+=2;		/* can go over 100% */
		if (player->health > 200)
			player->health = 200;
		player->mo->health = player->health;
		message = "You pick up a health bonus.";
		break;
	case MT_ITEM_BONUSARMOR:
		player->armorpoints+=2;		/* can go over 100% */
		if (player->armorpoints > 200)
			player->armorpoints = 200;
		if (!player->armortype)
			player->armortype = 1;
		message = "You pick up an armor bonus.";
		break;
	case MT_ITEM_SOULSPHERE:
		player->health += 100;
		if (player->health > 200)
			player->health = 200;
		player->mo->health = player->health;
		message = "Supercharge!";
		sound = sfx_powerup;
		break;
	case MT_ITEM_MEGASPHERE:
		player->health = 200;
		player->mo->health = 200;
		P_GiveArmor(player, 2);
		message = "Mega Sphere!";
		sound = sfx_powerup;
		break;

    /* */
    /* ammo */
    /* */
	case MT_AMMO_CLIP:
		if (special->flags & MF_DROPPED)
		{
			if (!P_GiveAmmo (player,am_clip,0))
				return;
		}
		else
		{
			if (!P_GiveAmmo (player,am_clip,1))
				return;
		}
		message = "Picked up a clip.";
		break;
	case MT_AMMO_CLIPBOX:
		if (!P_GiveAmmo (player, am_clip,5))
			return;
		message = "Picked up a box of bullets.";
		break;
	case MT_AMMO_ROCKET:
		if (!P_GiveAmmo (player, am_misl,1))
			return;
		message = "Picked up a rocket.";
		break;
	case MT_AMMO_ROCKETBOX:
		if (!P_GiveAmmo (player, am_misl,5))
			return;
		message = "Picked up a box of rockets.";
		break;
	case MT_AMMO_CELL:
		if (!P_GiveAmmo (player, am_cell,1))
			return;
		message = "Picked up an energy cell.";
		break;
	case MT_AMMO_CELLPACK:
		if (!P_GiveAmmo (player, am_cell,5))
			return;
		message = "Picked up an energy cell pack.";
		break;
	case MT_AMMO_SHELL:
		if (!P_GiveAmmo (player, am_shell,1))
			return;
        #if ENABLE_NIGHTMARE == 1
        if (gameskill == sk_baby || gameskill == sk_nightmare)
            message = "Picked up 8 shotgun shells.";
        else
            message = "Picked up 4 shotgun shells.";
        #else
        if (gameskill == sk_baby)
            message = "Picked up 8 shotgun shells.";
        else
            message = "Picked up 4 shotgun shells.";
        #endif // ENABLE_NIGHTMARE
		break;
	case MT_AMMO_SHELLBOX:
		if (!P_GiveAmmo (player, am_shell,5))
			return;
		message = "Picked up a box of shells.";
		break;
	case MT_AMMO_BACKPACK:
		if (!player->backpack)
		{
			for (i=0 ; i<NUMAMMO ; i++)
				player->maxammo[i] *= 2;
			player->backpack = true;
		}
		for (i=0 ; i<NUMAMMO ; i++)
			P_GiveAmmo (player, i, 1);
		message = "You got the backpack!";
		break;


	/* */
	/* weapons */
	/* */
	case MT_WEAP_BFG:
		if (!P_GiveWeapon (player, wp_bfg, false) )
			return;
		message = "You got the BFG9000!  Oh, yes.";
		sound = sfx_sgcock;
		break;
	case MT_WEAP_CHAINGUN:
		if (!P_GiveWeapon (player, wp_chaingun, special->flags&MF_DROPPED) )
			return;
		message = "You got the chaingun!";
		sound = sfx_sgcock;
		break;
	case MT_WEAP_CHAINSAW:
		if (!P_GiveWeapon (player, wp_chainsaw, false) )
			return;
		message = "A chainsaw!  Find some meat!";
		sound = sfx_sgcock;
		break;
	case MT_WEAP_LAUNCHER:
		if (!P_GiveWeapon (player, wp_missile, false) )
			return;
		message = "You got the rocket launcher!";
		sound = sfx_sgcock;
		break;
	case MT_WEAP_PLASMA:
		if (!P_GiveWeapon (player, wp_plasma, false) )
			return;
		message = "You got the plasma gun!";
		sound = sfx_sgcock;
		break;
	case MT_WEAP_SHOTGUN:
		if (!P_GiveWeapon (player, wp_shotgun, special->flags&MF_DROPPED ) )
			return;
		message = "You got the shotgun!";
		sound = sfx_sgcock;
		break;
	case MT_WEAP_SSHOTGUN:
		if (!P_GiveWeapon(player, wp_supershotgun, special->flags&MF_DROPPED))
			return;
		message = "You got the super shotgun!";
		sound = sfx_sgcock;
		break;
    case MT_WEAP_LCARBINE:
		if (!P_GiveWeapon(player, wp_laser, false))
			return;
		message = "What the !@#%* is this!";
		sound = sfx_sgcock;
		break;

		/* */
		/* armor */
		/* */
	case MT_ITEM_ARMOR1:
		if (!P_GiveArmor(player, 1))
			return;
		message = "You pick up the armor.";
		break;

	case MT_ITEM_ARMOR2:
		if (!P_GiveArmor(player, 2))
			return;
		message = "You got the MegaArmor!";
		break;

    /* */
    /* cards */
    /* leave cards for everyone */
    /* */
	case MT_ITEM_BLUECARDKEY:
		mp_keepspecial = MP_ACTIVE(); /* [MP] keys stay for everyone */
		if (!player->cards[it_bluecard])
		{
			message = "You pick up a blue keycard.";
			MP_CoopShare(player, it_bluecard, 0, "picked up a blue keycard"); /* [MP] co-op: everyone's */
		}
		P_GiveCard(player, it_bluecard);
		break;
    case MT_ITEM_REDCARDKEY:
		mp_keepspecial = MP_ACTIVE();
		if (!player->cards[it_redcard])
		{
			message = "You pick up a red keycard.";
			MP_CoopShare(player, it_redcard, 0, "picked up a red keycard"); /* [MP] co-op: everyone's */
		}
		P_GiveCard(player, it_redcard);
		break;
	case MT_ITEM_YELLOWCARDKEY:
		mp_keepspecial = MP_ACTIVE();
		if (!player->cards[it_yellowcard])
		{
			message = "You pick up a yellow keycard.";
			MP_CoopShare(player, it_yellowcard, 0, "picked up a yellow keycard"); /* [MP] co-op: everyone's */
		}
		P_GiveCard(player, it_yellowcard);
		break;
	case MT_ITEM_BLUESKULLKEY:
		mp_keepspecial = MP_ACTIVE();
		if (!player->cards[it_blueskull])
		{
			message = "You pick up a blue skull key.";
			MP_CoopShare(player, it_blueskull, 0, "picked up a blue skull key"); /* [MP] co-op: everyone's */
		}
		P_GiveCard(player, it_blueskull);
		break;
    case MT_ITEM_REDSKULLKEY:
		mp_keepspecial = MP_ACTIVE();
		if (!player->cards[it_redskull])
		{
			message = "You pick up a red skull key.";
			MP_CoopShare(player, it_redskull, 0, "picked up a red skull key"); /* [MP] co-op: everyone's */
		}
		P_GiveCard(player, it_redskull);
		break;
	case MT_ITEM_YELLOWSKULLKEY:
		mp_keepspecial = MP_ACTIVE();
		if (!player->cards[it_yellowskull])
		{
			message = "You pick up a yellow skull key.";
			MP_CoopShare(player, it_yellowskull, 0, "picked up a yellow skull key"); /* [MP] co-op: everyone's */
		}
		P_GiveCard(player, it_yellowskull);
		break;

    /* */
    /* heals */
    /* */
	case MT_ITEM_STIMPACK:
		if (!P_GiveBody(player, 10))
			return;
		message = "You pick up a stimpack.";
		break;
	case MT_ITEM_MEDKIT:
		if (!P_GiveBody(player, 25))
			return;
		if (player->health < 25)
			message = "You pick up a medikit that you REALLY need!";
		else
			message = "You pick up a medikit.";
		break;

    /* */
    /* power ups */
    /* */
	case MT_ITEM_INVULSPHERE:
		P_GivePower(player, pw_invulnerability);
		message = "Invulnerability!";
		sound = sfx_powerup;
		break;
	case MT_ITEM_BERSERK:
		P_GivePower(player, pw_strength);
		message = "Berserk!";
		if (player->readyweapon != wp_fist)
			player->pendingweapon = wp_fist;
		sound = sfx_powerup;
		break;
	case MT_ITEM_INVISSPHERE:
		P_GivePower(player, pw_invisibility);
		message = "Partial Invisibility!";
		sound = sfx_powerup;
		break;
	case MT_ITEM_RADSPHERE:
		P_GivePower(player, pw_ironfeet);
		message = "Radiation Shielding Suit";
		sound = sfx_powerup;
		break;
	case MT_ITEM_AUTOMAP:
		if (!P_GivePower(player, pw_allmap))
			return;
		message = "Computer Area Map";
		sound = sfx_powerup;
		break;
	case MT_ITEM_PVIS:
		P_GivePower(player, pw_infrared);
		message = "Light Amplification Goggles";
		sound = sfx_powerup;
		break;

    /* */
    /* artifacts */
    /* */
    case MT_ITEM_ARTIFACT1:
    case MT_ITEM_ARTIFACT2:
    case MT_ITEM_ARTIFACT3:

        artflag = 1 << ((special->type + 7) & 0x1f);

        if ((player->artifacts & artflag))
            return;

        player->artifacts |= artflag;
        MP_CoopShare(player, -1, artflag, "found a demon key"); /* [MP] co-op: everyone's, for the whole game */

        if (ArtifactLookupTable[player->artifacts] == 1) /* ART_FAST */
            message = "You have a feeling that\nit wasn't to be touched...";
        else if (ArtifactLookupTable[player->artifacts] == 2) /* ART_TRIPLE */
            message = "Whatever it is, it doesn't\nbelong in this world...";
        else /* ART_DOUBLE */
            message = "It must do something...";

        sound = sfx_powerup;
		break;

    /* */
    /* fake item */
    /* */
    case MT_FAKEITEM:
        goto runtrigger;
        break;

	default:
		I_Error("P_SpecialThing: Unknown gettable thing"); // Restored
		break;
	}

    if (message && !MP_MessageLocked(player)) /* [MP] a CTF announcement or a killfeed line takes precedence */
    {
        player->message = message;
        player->messagetic = MSGTICS;
    }

	if (special->flags & MF_COUNTITEM)
		player->itemcount++;

    if (special->flags & MF_COUNTSECRET)
        player->secretcount++;

	if (mp_keepspecial)
	{
		/* [MP] weapon stay / shared keys: the item stays. Its pickup trigger runs once, for whoever takes it first,
		   as it would have in single player (MAP03's rocket launcher brings the soul sphere and the red key; MAP01's
		   blue key opens the way on); it never ran at all before. */
		mp_keepspecial = false;
		player->bonuscount += BONUSADD;
		if (MP_ISHUMAN(player))
		{
			mp_soundowner = PLAYERNUM(player); /* [MP] at that player's volume */
			S_StartSound(NULL, sound);
			mp_soundowner = -1;
		}
		if (special->flags & MF_TRIGTOUCH)
		{
			special->flags &= ~MF_TRIGTOUCH;
			P_TouchTrigger(special, toucher);
		}
		return;
	}

	if (MP_ACTIVE())
		MP_ItemPickedUp(special); /* [MP] queue item respawn */

	P_RemoveMobj (special);
	player->bonuscount += BONUSADD;

	if (MP_ISHUMAN(player))
	{
		mp_soundowner = PLAYERNUM(player); /* [MP] at that player's volume */
		S_StartSound(NULL, sound);
		mp_soundowner = -1;
	}

	if(special->flags & MF_TRIGTOUCH)
    {
    runtrigger:
        P_TouchTrigger(special, toucher);
    }
}

/*
==============
=
= KillMobj
=
==============
*/
extern int deathmocktics; // 800A56A0

/*
==============
=
= [MP] player corpse cap
=
= PSX Doom keeps at most MAX_DEAD_PLAYERS dead player bodies (P_KillMobj), removing the oldest. RE has no weak
= pointers, so before a corpse is freed everything that may still point at it is moved to that player's current
= body: players' attacker, monsters' and missiles' target and tracer; the camera and its sound sequences are
= dropped. Bots re-check their enemy and goal against the mobj list every tic (B_StillValid), and a corpse is
= never either.
==============
*/
#define MAX_DEAD_PLAYERS 32

static mobj_t *deadplayers[MAX_DEAD_PLAYERS];
static int deadplayeridx;
int mp_deadplayers;      /* player corpses lying around (test harness watch) */
int mp_corpsesremoved;   /* removed by the cap this level (test harness watch) */

void P_ClearDeadPlayers(void)
{
	int i;

	for (i = 0; i < MAX_DEAD_PLAYERS; i++)
		deadplayers[i] = NULL;
	deadplayeridx = 0;
	mp_deadplayers = 0;
	mp_corpsesremoved = 0;
}

static boolean P_IsDetachedCorpse(mobj_t *mo)
{
	mobj_t *it;

	/* it may have been freed by something else (a fade-out macro): only trust it if it is still in the list */
	for (it = mobjhead.next; it != &mobjhead; it = it->next)
	{
		if (it == mo)
			return mo->type == MT_PLAYER && mo->player == NULL && mo->health <= 0;
	}
	return false;
}

static void P_ForgetMobj(mobj_t *mo)
{
	mobj_t *it, *now;
	int p;

	/* References move to the same player's current body (mobj palette = player number), not NULL: a missile's
	   target is dereferenced unchecked (PB_CheckThing), and the shooter keeps the credit for its hits. */
	p = mo->palette;
	now = (p >= 0 && p < MAXPLAYERS && playeringame[p]) ? players[p].mo : NULL;
	if (now == mo || now == &emptymobj)
		now = NULL;

	for (p = 0; p < MAXPLAYERS; p++)
	{
		if (players[p].attacker == mo)
			players[p].attacker = now;
	}
	for (it = mobjhead.next; it != &mobjhead; it = it->next)
	{
		if (it->target == mo)
			it->target = now;
		if (it->tracer == mo)
			it->tracer = now;
	}
	if (cameratarget == mo)
		cameratarget = players[0].mo;
	S_StopSound(mo, 0);
}

static void P_QueueDeadPlayer(mobj_t *corpse)
{
	mobj_t *old;
	int slot = deadplayeridx % MAX_DEAD_PLAYERS;

	if (deadplayeridx >= MAX_DEAD_PLAYERS)
	{
		old = deadplayers[slot];
		/* a body still attached to its player (who has not respawned yet) is left alone */
		if (old && P_IsDetachedCorpse(old))
		{
			P_ForgetMobj(old);
			P_RemoveMobj(old);
			mp_corpsesremoved++;
		}
	}
	deadplayers[slot] = corpse;
	deadplayeridx++;
	mp_deadplayers = (deadplayeridx < MAX_DEAD_PLAYERS) ? deadplayeridx : MAX_DEAD_PLAYERS;
}

/* [MP] Barrel penalties don't stack: one barrel blast (and the barrels it sets off, which all belong to whoever
   shot the first) costs its owner at most one frag, however many teammates it kills and whether or not it kills
   the owner too. A blast's penalties are counted within MP_BARRELWINDOW of the first. */
#define MP_BARRELWINDOW TICRATE
static mobj_t   *mp_killinflictor;              /* P_DamageMobj -> P_KillMobj: what did the damage */
static int      mp_barrelpenalty[MAXPLAYERS];   /* gametic + 1 of the owner's last barrel penalty */

static boolean MP_BarrelPenaltyDone(player_t *owner)
{
    int p = PLAYERNUM(owner), last = mp_barrelpenalty[p] - 1;

    if (!mp_killinflictor || mp_killinflictor->type != MT_PROP_BARREL)
        return false;
    if (last >= 0 && gametic >= last && gametic - last < MP_BARRELWINDOW)
        return true;
    mp_barrelpenalty[p] = gametic + 1;
    return false;
}

void P_KillMobj (mobj_t *source, mobj_t *target) // 80015080
{
	mobjtype_t		item;
	mobj_t			*mo;
	boolean         forceXdeath;

	target->flags &= ~(MF_SHOOTABLE|MF_FLOAT|MF_SKULLFLY);

	if (target->type != MT_SKULL)
		target->flags |= MF_GRAVITY;

	target->flags |= MF_CORPSE|MF_DROPOFF;
	target->height >>= 2;

	forceXdeath = false;    //New PsxDoom / Doom64

	if (target->player)
		CTF_PlayerDied(target->player); /* [MP] Capture the Flag: drop the flag */

	if (target->player && mp_spawnstomp)
	{	/* [MP] deathmatch spawn stomp (every start was occupied): nobody's fault, no frag changes */
	}
	else if (target->player)
	{	/* a frag of one sort or another */
		if (!source || !source->player || source->player == target->player)
		{	/* killed self somehow (or the world, or a monster did) */
			/* [MP] deathmatch flag Suicides Subtract Frags (default on); frags may go negative */
			if ((!MP_DM() || mpsettings.suicidefrags) &&
				!(MP_DM() && source && source->player && MP_BarrelPenaltyDone(source->player)))
				target->player->frags--;
			//if (target->player->frags < 0)
				//target->player->frags = 0;
		}
		else if (MP_TEAMS() && MP_Teammates(PLAYERNUM(source->player), PLAYERNUM(target->player)))
		{	/* [MP] Team Deathmatch: killed a teammate, the killer loses a frag (once per barrel blast) */
			if (!MP_BarrelPenaltyDone(source->player))
				source->player->frags--;
		}
		else
		{	/* killed by other player */
			source->player->frags++;
		}

		/* else just killed by a monster */
	}
	else if (source && source->player && (target->flags & MF_COUNTKILL) )
	{	/* a deliberate kill by a player */
		source->player->killcount++;		/* count for intermission */
	}
	else if (!MP_ACTIVE() && (target->flags & MF_COUNTKILL) )
		players[0].killcount++;			/* count all monster deaths, even */
										/* those caused by other monsters */
	else if (MP_COOP() && (target->flags & MF_COUNTKILL))
	{	/* [MP] PsyDoom: credit the player the monster was after (most likely the one responsible), else a
		   random player in the game. Deathmatch leaves such kills uncredited, as PsyDoom does. */
		if (target->target && target->target->player)
			target->target->player->killcount++;
		else
		{
			int p, n = 0, pick;

			for (p = 0; p < MAXPLAYERS; p++)
				if (playeringame[p]) n++;
			pick = (n > 0) ? (P_Random() % n) : 0;
			for (p = 0; p < MAXPLAYERS; p++)
			{
				if (playeringame[p] && pick-- == 0)
				{
					players[p].killcount++;
					break;
				}
			}
		}
	}

	if (target->player)
	{
		target->flags &= ~MF_SOLID;
		target->player->playerstate = PST_DEAD;
		P_DropWeapon (target->player);
		if (target->health < -50)
		{
		    forceXdeath = true; //Force the player to the state of Xdeath

			S_StartSound (target, sfx_slop);
		}
		else
			S_StartSound (target, sfx_plrdie);

        deathmocktics = ticon;

		if (MP_ACTIVE())
			P_QueueDeadPlayer(target); /* [MP] at most 32 player corpses (PSX) */
	}

	if (forceXdeath || (target->health < -target->info->spawnhealth) && target->info->xdeathstate)
		P_SetMobjState (target, target->info->xdeathstate);
	else
		P_SetMobjState (target, target->info->deathstate);

	target->tics -= P_Random()&1;
	if (target->tics < 1)
		target->tics = 1;

	/* */
	/* drop stuff */
	/* */
	switch (target->type)
	{
	case MT_POSSESSED1: //MT_POSSESSED:
		item = MT_AMMO_CLIP; //MT_CLIP;
		break;
	case MT_POSSESSED2: //MT_SHOTGUY:
		item = MT_WEAP_SHOTGUN; //MT_SHOTGUN;
		break;
	/*case MT_CHAINGUY:
		item = MT_WEAP_CHAINGUN; //MT_CHAINGUN;
		break;*/
	default:
		return;
	}

	mo = P_SpawnMobj (target->x,target->y,ONFLOORZ, item);
	mo->flags |= MF_DROPPED;		/* special versions of items */
}



/*
=================
=
= P_DamageMobj
=
= Damages both enemies and players
= inflictor is the thing that caused the damage
= 		creature or missile, can be NULL (slime, etc)
= source is the thing to target after taking damage
=		creature or NULL
= Source and inflictor are the same for melee attacks
= source can be null for barrel explosions and other environmental stuff
==================
*/

void P_DamageMobj (mobj_t *target, mobj_t *inflictor, mobj_t *source, int damage) // 800152DC
{
	unsigned	ang, an;
	int			saved;
	player_t	*player;
	fixed_t		thrust;
	int			obitdamage = damage; /* [MP] killfeed: the damage as dealt (telefrags are 10000) */

	if (!(target->flags & MF_SHOOTABLE))
		return;						/* shouldn't happen... */

	if (target->health <= 0)
		return;

	if (target->flags & MF_SKULLFLY)
	{
		target->momx = target->momy = target->momz = 0;
	}

	player = target->player;

	/* [MP] coop friendly fire off: players can't hurt each other, except by telefrag and barrel explosions (as
	   PsyDoom: those still kill, so a teleporting player never ends up inside a teammate) */
	if (player && (MP_COOP() || MP_TEAMS()) && !mpsettings.friendlyfire &&
		source && source->player && MP_Teammates(PLAYERNUM(source->player), PLAYERNUM(player)) &&
		damage <= 9000 && !(inflictor && inflictor->type == MT_PROP_BARREL))
		return;

	if (player && gameskill == sk_baby)
		damage >>= 1;				/* take half damage in trainer mode */

	/* [MP] bots deal reduced damage on lower bot skills (telefrags still kill) */
	if (MP_ACTIVE() && source && source->player && damage <= 9000)
	{
		int pct = B_DamagePercent(source);
		if (pct < 100)
		{
			damage = (damage * pct) / 100;
			if (damage < 1)
				damage = 1;
		}
	}

	/* */
	/* kick away unless using the chainsaw */
	/* */
	if (inflictor && (!source || !source->player || source->player->readyweapon != wp_chainsaw))
	{
		ang = R_PointToAngle2 (inflictor->x, inflictor->y, target->x, target->y);

		thrust = (damage * ((FRACUNIT >> 2) * 100)) / target->info->mass;

		/* make fall forwards sometimes */
		if ( (damage < 40) && (damage > target->health) && (target->z - inflictor->z > (64*FRACUNIT)) && (P_Random ()&1))
		{
			ang += ANG180;
			thrust *= 4;
		}

		an = ang >> ANGLETOFINESHIFT;
		thrust >>= 16;
		target->momx += thrust * finecosine[an];
		target->momy += thrust * finesine[an];

		// [psx/d64]: clamp thrust for players only
		if (target->player)
		{
            if (target->momx > MAXMOVE)
                target->momx = MAXMOVE;
            else if (target->momx < -MAXMOVE)
                target->momx = -MAXMOVE;

            if (target->momy > MAXMOVE)
                target->momy = MAXMOVE;
            else if (target->momy < -MAXMOVE)
                target->momy = -MAXMOVE;
		}
	}

	/* [MP] Mutator Instagib: any hit from a player kills and gibs (after the knockback, so bodies don't fly) */
	damage = MU_Damage(target, source, damage);

	/* */
	/* player specific */
	/* */
	if (player)
	{
		if ((player->cheats&CF_GODMODE) || player->powers[pw_invulnerability])
			return;

		if (player->armortype)
		{
			if (player->armortype == 1)
				saved = damage/3;
			else
				saved = damage/2;
			if (player->armorpoints <= saved)
			{	/* armor is used up */
				saved = player->armorpoints;
				player->armortype = 0;
			}
			player->armorpoints -= saved;
			damage -= saved;
		}
		S_StartSound (target,sfx_plrpain);
		player->health -= damage;		/* mirror mobj health here for Dave */
		if (player->health < 0)
			player->health = 0;
		player->attacker = source;

        player->damagecount += (damage/*>>1*/);	/* add damage after armor / invuln */
	}

	/* */
	/* do the damage */
	/* */
	target->health -= damage;
	if (target->health <= 0)
	{
		mp_killinflictor = inflictor; /* [MP] barrel penalties */
		if (target->player)
			MP_Obituary(target, inflictor, source, obitdamage); /* [MP] killfeed (before CTF's flag drop) */
		P_KillMobj (source, target);
		mp_killinflictor = NULL;
		return;
	}

	if ( (P_Random () < target->info->painchance) && !(target->flags&MF_SKULLFLY) )
	{
		target->flags |= MF_JUSTHIT;		/* fight back! */
		if(target->info->painstate)
            P_SetMobjState (target, target->info->painstate);
	}

	target->reactiontime = 0;		/* we're awake now...	 */
	if (!target->threshold && source && (source->flags & MF_SHOOTABLE) && !(target->flags & MF_NOINFIGHTING))
	{	/* if not intent on another player, chase after this one */
		target->target = source;
		target->threshold = BASETHRESHOLD;
		if (target->state == &states[target->info->spawnstate] && target->info->seestate != S_000)
        {
			P_SetMobjState (target, target->info->seestate);
        }
	}
}

