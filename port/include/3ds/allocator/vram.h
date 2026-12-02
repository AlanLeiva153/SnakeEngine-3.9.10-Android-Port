#pragma once
#include <3ds/types.h>
#ifdef __cplusplus
extern "C" {
#endif
typedef enum { VRAM_ALLOC_A = 1, VRAM_ALLOC_B = 2, VRAM_ALLOC_ANY = 3 } vramAllocPos;
void* vramAlloc(size_t size);
void* vramAllocAt(size_t size, int pos);
void* vramMemAlign(size_t size, size_t alignment);
void vramFree(void* mem);
u32 vramSpaceFree(void);
#ifdef __cplusplus
}
#endif
