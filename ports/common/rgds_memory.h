#ifndef RGDS_MEMORY_H
#define RGDS_MEMORY_H
#include <stdint.h>
#include <stddef.h>

enum { RGDS_MEM_READ=1, RGDS_MEM_WRITE=2 };
enum { RGDS_MEM_REGIONS=128 };
typedef struct {uintptr_t start,end;unsigned access;} RgdsRegion;
typedef struct {size_t count;RgdsRegion ranges[RGDS_MEM_REGIONS];} RgdsMemory;
/* Linux fixed private mapping, never replaces an existing mapping. */
void *rgds_memory_map(uintptr_t address,size_t bytes);
/* Snapshot the actual readable/writable mappings inside [start,end).
 * Caller owns the lifetime: do not unmap, mprotect, or replace guest
 * mappings while a renderer uses this snapshot. Not a sandbox for
 * untrusted nested Fast3D pointers. */
int rgds_memory_snapshot(RgdsMemory *m,uintptr_t start,uintptr_t end);
int rgds_memory_contains(const RgdsMemory *m,uintptr_t address,size_t bytes,unsigned access);
#endif
