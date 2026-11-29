
#include <ultra64.h>
#include "i_main.h"

#ifndef MEM_HEAP_SIZE
#define MEM_HEAP_SIZE (0x26B510) // 2.41 MB
#endif
u64 mem_heap[MEM_HEAP_SIZE / sizeof(u64)]; // 800BA2F0
