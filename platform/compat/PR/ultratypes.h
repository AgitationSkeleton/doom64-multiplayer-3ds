/* Clean-room N64 basic types for the Xbox/host build of Doom 64 splitscreen.
   Written from the public type list (u8..f64); no SDK file is copied. 32-bit targets only:
   the game stores pointers in 32-bit display-list words. */
#ifndef _ULTRATYPES_H_
#define _ULTRATYPES_H_

typedef unsigned char       u8;
typedef unsigned short      u16;
typedef unsigned long       u32;
typedef unsigned long long  u64;
typedef signed char         s8;
typedef short               s16;
typedef long                s32;
typedef long long           s64;

typedef volatile unsigned char      vu8;
typedef volatile unsigned short     vu16;
typedef volatile unsigned long      vu32;
typedef volatile unsigned long long vu64;
typedef volatile signed char        vs8;
typedef volatile short              vs16;
typedef volatile long               vs32;
typedef volatile long long          vs64;

typedef float  f32;
typedef double f64;

#ifndef NULL
#define NULL 0
#endif
#ifndef TRUE
#define TRUE 1
#endif
#ifndef FALSE
#define FALSE 0
#endif

typedef char __ultratypes_ptr_must_be_32bit[(sizeof(void *) == 4) ? 1 : -1];

#endif
