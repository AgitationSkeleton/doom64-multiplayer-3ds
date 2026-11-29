/* Force-included before every game file (-include platform_prefix.h) on the Xbox and host builds. */
#ifndef PLATFORM_PREFIX_H
#define PLATFORM_PREFIX_H

/* The game's own doom64/stdarg.h is a PSX-style va_list. Use the compiler's instead: both guard on _STDARG_H. */
#include <stdarg.h>
#ifndef _STDARG_H
#define _STDARG_H
#endif

/* [3DS] ARM EABI's va_list is a struct, but the game passes it to D_vsprintf(..., int *argptr) (st_main.c).
   For game files built with GAME_VA_PTR, va_list becomes the pointer to the saved arguments, which on ARM are
   contiguous words, exactly what D_vsprintf walks. */
#if defined(__arm__) && defined(GAME_VA_PTR)
#undef va_start
#undef va_end
typedef char *d64_va_list;
#define va_list d64_va_list
#define va_start(ap, last) do { __builtin_va_list d64_v_; __builtin_va_start(d64_v_, last); (ap) = (char *)d64_v_.__ap; } while (0)
#define va_end(ap) ((void)0)
#endif

/* Library functions the game calls without a prototype. Implicit int declarations would corrupt float
   returns on x86, so declare them here. */
float sqrtf(float);
float sinf(float);
float cosf(float);
int   abs(int);
int   sprintf(char *, const char *, ...);

#endif
