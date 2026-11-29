/* s_sound.c */
#include "doomdef.h"
#include "p_local.h"
#include "r_local.h"

#define AUDIO_HEAP_SIZE	(0x44800)
extern u64 audio_heap[AUDIO_HEAP_SIZE / sizeof(u64)];//80325800

extern char _doom64_wmdSegmentRomStart[], _doom64_wmdSegmentRomEnd[];
extern char _doom64_wsdSegmentRomStart[], _doom64_wsdSegmentRomEnd[];
extern char _doom64_wddSegmentRomStart[], _doom64_wddSegmentRomEnd[];

#define SYS_FRAMES_PER_SEC 30

void S_Error_Callback_Routine(char *errstring, int errnum1, int errnum2) // 80029580
{
    I_Error(errstring, errnum1, errnum2);
}

extern int SfxVolume;
extern int MusVolume;

extern void wess_set_tweaks2(WessTweakAttr *attr);
extern void wess_get_tweaks2(WessTweakAttr *attr);

int snd_heapend; /* [MP] debug: audio heap bytes used */

void S_Init(void) // 80029590
{
	int audioHeapEnd;
	int wmdlength;
	int loaded;
	int modulesize;
	int seqsize, seqtblsize;
	char *moduleptr;
	char *seqptr, *seqtblptr;
	u32 old_ovmemptr;
	void *tempram;

	WessTweakAttr tweak;
	WessConfig wess_config;
	ALHeap sys_aheap;

	//PRINTF_D(WHITE, "S_Init: Start");

	if (AUDIO_HEAP_ISBIG)
		alHeapInit(&sys_aheap, (u8 *)AUDIO_HEAP_BIG_BASE, AUDIO_HEAP_BIG);
	else
		alHeapInit(&sys_aheap, (u8 *)audio_heap, AUDIO_HEAP_SIZE);

	//PRINTF_D(WHITE, "base %x", (int)&sys_aheap.base);
	//PRINTF_D(WHITE, "cur %x", (int)&sys_aheap.cur);
	//PRINTF_D(WHITE, "len %d", sys_aheap.len);
	//PRINTF_D(WHITE, "count %d", sys_aheap.count);

	wess_set_error_callback(S_Error_Callback_Routine);

	/* tweak audio */
	wess_get_tweaks(&tweak);

	tweak.mask = TWEAK_DMA_BUFFERS | TWEAK_DMA_MESSAGES | TWEAK_DMA_BUFFER_LENGTH;
	tweak.dma_buffers = 40;
	tweak.dma_messages = 56;
	tweak.dma_buffer_length = 0x600;
	/* [MP] The stock limits (24 voices, 25 tracks, 26 sequences, shared with the music) are fine for
	   single player, but a 4-player deathmatch asks for far more sounds at once: in a bot match over half
	   of all sound triggers found no free track and were silently dropped, and the surviving high-priority
	   pain grunts stole the voices of everything else. Give the engine room.
	   Needs the Expansion Pak's bigger heap; every voice also needs its own sample DMAs each frame, so the
	   DMA buffers and messages grow with it. */
	if (AUDIO_HEAP_ISBIG)
	{
		tweak.mask |= TWEAK_VOICES | TWEAK_UPDATES | TWEAK_SEQUENCES | TWEAK_TRACKS;
		tweak.voices = 32;
		tweak.updates = 96;
		tweak.sequences = 48;
		tweak.tracks = 48;
		tweak.dma_buffers = 64;
		tweak.dma_messages = 96;
	}
	wess_set_tweaks(&tweak);

	/* init audio */
	wess_config.heap_ptr = &sys_aheap;
	wess_config.outputsamplerate = 22050;
	wess_config.maxACMDSize = 1024 * 3;
	wess_config.wdd_location = _doom64_wddSegmentRomStart;
	wess_config.reverb_id = WESS_REVERB_BIGROOM;
	wess_config.revtbl_ptr = 0;
	wess_config.audioframerate = (f32)SYS_FRAMES_PER_SEC;

	wess_init(&wess_config);

	//PRINTF_D(WHITE, "heap_ptr %x", (int)&wess_config.heap_ptr);
	//PRINTF_D(WHITE, "outputsamplerate %d", wess_config.outputsamplerate);
	//PRINTF_D(WHITE, "maxACMDSize %d", wess_config.maxACMDSize);
	//PRINTF_D(WHITE, "wdd_location %x", (int)&wess_config.wdd_location);
	//PRINTF_D(WHITE, "reverb_id %d", wess_config.reverb_id);
	//PRINTF_D(WHITE, "revtbl_ptr %d", wess_config.revtbl_ptr);
	//PRINTF_D(WHITE, "audioframerate %f", (f32)wess_config.audioframerate);

	// now we load the .wmd image into a temporary ram space
	modulesize = wess_size_module(_doom64_wmdSegmentRomStart);
	modulesize = (modulesize + 15 & ~15);
	moduleptr = alHeapAlloc(&sys_aheap, 1, modulesize);
	//PRINTF_D(WHITE, "modulesize %d", modulesize);
	//PRINTF_D(WHITE, "moduleptr %x", (int)&moduleptr);

	loaded = wess_load_module(_doom64_wmdSegmentRomStart, moduleptr, modulesize);
	//PRINTF_D(WHITE, "loaded %d", loaded);


	seqtblsize = wess_seq_loader_sizeof(wess_get_master_status(), _doom64_wsdSegmentRomStart);
	seqtblsize = (seqtblsize + 15 & ~15);
	seqtblptr = alHeapAlloc(&sys_aheap, 1, seqtblsize);
	//PRINTF_D(WHITE, "seqtblsize %d", seqtblsize);
	//PRINTF_D(WHITE, "seqtblptr %x", (int)&seqtblptr);

	//this call may result in decompression callbacks
	wess_seq_loader_init(wess_get_master_status(), _doom64_wsdSegmentRomStart, NoOpenSeqHandle, seqtblptr, seqtblsize);

	seqsize = wess_seq_range_sizeof(0, wess_seq_loader_count());
	seqtblsize = (seqsize + 15 & ~15);
	seqptr = alHeapAlloc(&sys_aheap, 1, seqsize);

	//PRINTF_D(WHITE, "seqsize %d", seqsize);
	//PRINTF_D(WHITE, "seqptr %x", (int)&seqptr);

	//this call may result in decompression callbacks
	wess_seq_range_load(0, wess_seq_loader_count(), seqptr);

	audioHeapEnd = (int)alHeapAlloc(&sys_aheap, 1, 4) - (int)sys_aheap.base;
	audioHeapEnd += 16;

	//PRINTF_D(WHITE, "audioHeapEnd %x", audioHeapEnd);

	snd_heapend = audioHeapEnd; /* [MP] debug */
	if (audioHeapEnd > (AUDIO_HEAP_ISBIG ? AUDIO_HEAP_BIG : AUDIO_HEAP_SIZE))
		I_Error("S_Init: Audio heap overflow");

	S_SetSoundVolume(SfxVolume);
	S_SetMusicVolume(MusVolume);

	//PRINTF_D(WHITE, "S_Init: End");

	//while(1){}
}

void S_SetSoundVolume(int volume) // 800297A8
{
  wess_master_sfx_vol_set((char)((volume * 85) / 100));
}

void S_SetMusicVolume(int volume) // 800297F4
{
  wess_master_mus_vol_set((char)((volume * 110) / 100));
}

int music_sequence; // 8005b250

void S_StartMusic(int mus_seq) // 8002983C
{
    if (disabledrawing == false)
    {
        wess_seq_trigger(mus_seq);
        music_sequence = mus_seq;
    }
}

void S_StopMusic(void) // 80029878
{
    wess_seq_stop(music_sequence);
    music_sequence = 0;
}

void S_PauseSound(void) // 800298A4
{
    wess_seq_pauseall(YesMute, (REMEMBER_MUSIC|REMEMBER_SNDFX));
}

void S_ResumeSound(void) // 800298C8
{
    wess_seq_restartall(YesVoiceRestart);
}

void S_StopSound(mobj_t *origin,int seqnum) // 800298E8
{
    if (!origin)
        wess_seq_stop(seqnum);
    else
        wess_seq_stoptype((int)origin);
}

void S_StopAll(void) // 8002991C
{
    wess_seq_stopall();
}

#define SND_INACTIVE 0
#define SND_PLAYING 1

int S_SoundStatus(int seqnum) // 8002993C
{
    if (wess_seq_status(seqnum) == SEQUENCE_PLAYING)
        return SND_PLAYING;
    else
        return SND_INACTIVE;
}

/* [MP] Player number of a sound origin, or -1. Doors, lifts and other sector sounds pass the sector's
   degenmobj_t (x, y, z, subsec: 16 bytes) cast to mobj_t, so its 'player' field is unrelated sector memory:
   only a pointer that really lies inside players[] counts. (Reading it unchecked crashed on lift sounds.) */
static int S_OriginPlayer(mobj_t *origin)
{
    player_t *pl;

    if (origin == NULL)
        return -1;
    if ((u32)origin >= (u32)&sectors[0] && (u32)origin < (u32)&sectors[numsectors])
        return -1; /* sector sound origin */
    pl = origin->player;
    if (pl < &players[0] || pl >= &players[MAXPLAYERS])
        return -1;
    return (int)(pl - players);
}

extern int wess_volsteal;

/* [MP] player whose volume a sound without a position uses (pickup sounds set it), -1 = none */
int mp_soundowner = -1;

/* [MP] Volume (0..100) of the player who hears a sound: the listener MP_SoundListener picked (the nearest human),
   the menu owner for menu sounds while paused, the player a pickup sound belongs to, else the loudest human
   setting (sounds everyone hears at full volume: boss deaths, the intermission). */
static int S_ListenerVolume(mobj_t *origin, mobj_t *listener)
{
	int p, v, best;

	if (origin == NULL)
	{
		if (mp_soundowner >= 0)
			return MP_SfxVolume(mp_soundowner);
		if (gamepaused)
			return MP_SfxVolume(menuplayer);
	}
	else
	{
		p = S_OriginPlayer(listener);
		if (p >= 0)
			return MP_SfxVolume(p);
	}

	best = 0;
	for (p = 0; p < MAXPLAYERS; p++)
	{
		if (!playeringame[p] || playerisbot[p])
			continue;
		v = MP_SfxVolume(p);
		if (v > best)
			best = v;
	}
	return best;
}

#define S_PAINGAP   (TICRATE * 3 / 10)  /* [MP] min tics between two pain grunts of one player (0.3 s) */

boolean s_muted = false;   /* [MP] p_dmfix.c: no sounds while it opens the map's gates at level start */

void S_StartSound(mobj_t *origin, int sound_id) // 80029970
{
	int flags;
	int vol;
	int pan;
	TriggerPlayAttr attr;
	mobj_t *listener;

	if (s_muted)
		return;

	/* [MP] One pain grunt per player at a time. The game plays sfx_plrpain on every damage call (each shotgun
	   pellet, chaingun bullet, plasma ball) and again from the pain state, so in deathmatch one blast stacked
	   7-8 grunts from the same player: in a bot match pain was the most frequent sound by far (193 vs 46
	   gunshots in 40 s), far louder than one grunt and hogging the voices. Vanilla single player rarely hits
	   this and keeps its behaviour. */
	if (MP_ACTIVE() && sound_id == sfx_plrpain)
	{
		static int lastpain[MAXPLAYERS];
		int pp = S_OriginPlayer(origin);
		if (pp >= 0)
		{
			if ((unsigned)(gametic - lastpain[pp]) < S_PAINGAP)
				return;
			lastpain[pp] = gametic;
		}
	}

	if (disabledrawing == false)
	{
		/* [MP] in splitscreen, the nearest human player hears the sound */
		listener = MP_ACTIVE() ? MP_SoundListener(origin) : cameratarget;

		if (origin && listener && (origin != listener))
		{
			if (!S_AdjustSoundParams(listener, origin, &vol, &pan))
			{
				return;
			}
		}
		else
		{
			vol = 127;
			pan = 64;
		}

		/* [MP] bots a little quieter than humans at the same distance (they fight right next to you
		   and share the player sounds) */
		if (MP_ACTIVE() && S_OriginPlayer(origin) >= 0 && playerisbot[S_OriginPlayer(origin)])
			vol = (vol * 5) / 6;

		/* [MP] your own pain/death grunts play at full volume with no distance falloff and drowned
		   out the rest of the game: bring them down to the level of a nearby sound */
		if (origin && origin == listener && S_OriginPlayer(origin) >= 0 &&
			(sound_id == sfx_plrpain || sound_id == sfx_plrdie || sound_id == sfx_oof))
			vol = 80;

		/* [MP] each splitscreen player's own sound volume (pause menu) scales what they hear; the master
		   volume runs at full in such a game (MP_SetupGame) */
		if (MP_PERPLAYER())
		{
			vol = (vol * S_ListenerVolume(origin, listener)) / 100;
			if (vol <= 0)
				return;
		}

		attr.mask = (TRIGGER_VOLUME | TRIGGER_PAN | TRIGGER_REVERB);
		attr.volume = (char)vol;
		attr.pan = (char)pan;

		attr.reverb = 0;

		if (origin)
		{
			flags = origin->subsector->sector->flags;

			if (flags & MS_REVERB) {
				attr.reverb = 16;
			}
			else if (flags & MS_REVERBHEAVY) {
				attr.reverb = 32;
			}
		}

		wess_volsteal = MP_ACTIVE(); /* [MP] volume-aware voice stealing in multiplayer (n64cmd.c) */
		wess_seq_trigger_type_special(sound_id, (unsigned long)origin, &attr);
	}
}

#define S_CLIPPING_DIST     (1700)
#define S_MAX_DIST          (127 * S_CLIPPING_DIST)
#define S_CLOSE_DIST        (200)
#define S_ATTENUATOR        (S_CLIPPING_DIST - S_CLOSE_DIST)
#define S_STEREO_SWING      (96)

int S_AdjustSoundParams(mobj_t *listener, mobj_t *origin, int* vol, int* pan) // 80029A48
{
	fixed_t approx_dist;
	angle_t angle;

	approx_dist = P_AproxDistance(listener->x - origin->x, listener->y - origin->y);
	approx_dist >>= FRACBITS;

	if (approx_dist > S_CLIPPING_DIST) {
		return 0;
	}

	if (listener->x != origin->x || listener->y != origin->y)
	{
		/* angle of source to listener */
		angle = R_PointToAngle2(listener->x, listener->y, origin->x, origin->y);

		if (angle <= listener->angle) {
			angle += 0xffffffff;
		}
		angle -= listener->angle;

		/* stereo separation */
		*pan = (128 - ((finesine[angle >> ANGLETOFINESHIFT] * S_STEREO_SWING) >> FRACBITS)) >> 1;
	}
	else
	{
		*pan = 64;
	}

	/* volume calculation */
	if (approx_dist < S_CLOSE_DIST)
	{
		*vol = 127;
	}
	else
	{
		/* distance effect */
		approx_dist = -approx_dist; /* set neg */
		*vol = (((approx_dist << 7) - approx_dist) + S_MAX_DIST) / S_ATTENUATOR;
	}

	return (*vol > 0);
}
