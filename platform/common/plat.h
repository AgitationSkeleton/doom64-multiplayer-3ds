/* plat.h - the contract between the shared platform layer (platform/common) and each target
   (platform/host = Windows/OpenGL dev build, platform/xbox = nxdk/NV2A). */
#ifndef PLAT_H
#define PLAT_H

#include <ultra64.h>

/* ---------------------------------------------------------------- provided by each target */

void  plat_init(void);                          /* window/video, input, audio device, logging */
void  plat_shutdown(void);
void  plat_log(const char *fmt, ...);           /* one line, no trailing newline needed */
void  plat_fatal(const char *msg);              /* show/log and stop */

/* Single clock source for everything time related (plan 2.1 clock rule). Microseconds since boot. */
u64   plat_time_us(void);
void  plat_sleep_us(u32 us);                    /* coarse; may return early */

/* Read pads. Fills 4 entries; bit n of *present set if pad n is connected. */
void  plat_read_pads(OSContPad pads[4], u8 *present);

/* Files. Paths are relative to the data folder beside the executable ("DOOM64.WAD") or the save
   folder ("save:pak0.bin"). Returns malloc'd buffer (caller frees) or NULL. */
void *plat_load_file(const char *name, int *size);
int   plat_save_file(const char *name, const void *data, int size);   /* atomic replace, 1 = ok */

/* Recursive lock shared by the game thread (WESS calls) and the audio thread (synth_render). */
void  plat_lock(void);
void  plat_unlock(void);

/* Audio: the target pulls stereo 16-bit frames at plat_audio_rate() from synth_render(). */
int   plat_audio_rate(void);

/* Video output size in pixels and the 4:3 game rectangle inside it. */
void  plat_video_rect(int *out_w, int *out_h, int *gx, int *gy, int *gw, int *gh);

/* [3DS] called by I_DrawFrame after the frame's display list was interpreted: draw any other screen (3DS bottom). */
void  plat_draw_second_screen(void);

/* ---------------------------------------------------------------- provided by platform/common */

void  plat_main(void);                          /* runs the game forever (calls D_DoomMain) */
int   plat_main_load(void);                     /* [3DS] plat_main in two steps: load data (0 = fatal shown) */
void  plat_main_run(void);                      /*       then run (starts the net game if a session runs) */
void  plat_on_restart(void);                    /* [3DS] after a soft restart, before D_DoomMain runs again */
void  x_soft_restart(void);                     /* [3DS] back to boot state and run again (i_platform.c) */
void  x_reset_snapshot(void);                   /* x_reset.c */
int   x_reset_restore(void);
void  synth_render(s16 *stereo, int frames);    /* audio thread entry */
extern volatile int synth_ready;

/* host tooling: dump the next display list (dlview) */
extern int  gbi_dump_next;

#endif
