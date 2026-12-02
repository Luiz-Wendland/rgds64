#ifndef OOT_LOCAL_CAPTURE_H
#define OOT_LOCAL_CAPTURE_H
#include "gfx_priv.h"
#include <stddef.h>
#include <stdint.h>

#define OOT_CAPTURE_BASE 0x80000000u
#define OOT_CAPTURE_SPAN (16u<<20)
#define OOT_CAPTURE_PAGE 4096u

/* Trusted local OOTCAP1 only: the file loader bounds allocations and page
 * addresses; the donor display-list interpreter is not a sandbox. */
typedef struct {
    uint32_t address;
    uint8_t bytes[OOT_CAPTURE_PAGE];
} oot_capture_page;
typedef struct {
    GxCapState state;
    uint32_t dl,end,count;
    oot_capture_page *pages;
} oot_capture;
int oot_capture_read(const char *path,oot_capture *out);
void oot_capture_free(oot_capture *capture);
void *oot_capture_map(void);
void oot_capture_unmap(void *memory);
/* Reset private guest RAM to zero, then install captured pages. The same
 * fixed mapping is reused; omitted pages never inherit prior task data. */
int oot_capture_restore(void *memory,const oot_capture *capture);
/* Writes private guest pages and serialized donor state, not resident GPU images. */
int oot_capture_snapshot_at(int dirfd,const void *memory,uint32_t dl,uint32_t end,const GxCapState *state);
#endif
