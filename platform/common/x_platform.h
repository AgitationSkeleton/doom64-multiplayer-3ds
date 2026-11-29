/* x_platform.h - internal interfaces of the shared platform layer */
#ifndef X_PLATFORM_H
#define X_PLATFORM_H

#include <ultra64.h>

int  x_load_data(void);                 /* x_ultra.c */
int  x_swap_wmd(unsigned char *wmd, int size);   /* x_wess_swap.c */
int  x_swap_wsd(unsigned char *wsd, int size);
extern int x_wmd_size, x_wsd_size, x_wdd_size;

void gbi_init(void);                    /* gbi_interp.c */
void gbi_run(Gfx *dl);
void gbi_stats(int *tris, int *draws);

void x_pak_init(void);                  /* x_pak.c */
void x_eeprom_flush(void);              /* x_pak.c: write eeprom.bin if a settings save changed it */

void plat_present(void);                /* target: show the frame just drawn by the backend */
int  plat_audio_enabled(void);          /* target: 1 if the synth should run */

#endif
