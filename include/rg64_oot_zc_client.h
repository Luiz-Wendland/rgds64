#ifndef RG64_OOT_ZC_CLIENT_H
#define RG64_OOT_ZC_CLIENT_H
#include "rg64_oot_zc_wire.h"
/* Map actual guest RAM at BASE before the game initializes it. The returned
 * fd is CLOEXEC; parent owns the fd and mapping. Never overwrite a mapping. */
int rg64_zc_map_ram(uint32_t bytes);
/* Opt-in: remap an explicitly page-isolated, writable, non-executable
 * guest static region to the SAME memfd at its guest offset. Only before
 * game threads or worker can access the region. Caller must establish
 * isolation with its linker script; never pass arbitrary process memory.
 * Returns 1 on success; failure is fatal to this experimental session. */
int rg64_zc_share_static(int fd,uint32_t address,uint32_t bytes);
typedef struct rg64_zc rg64_zc;
/* The rest of the 16 MiB range can contain the ARM32 ELF's static assets:
 * mirror its readable mappings once and update changed writable pages only.
 * The shared RAM itself is NEVER snapshotted or copied back. */
rg64_zc *rg64_zc_open(const char *absolute_worker,int fd,uint32_t shared_bytes,uint32_t end,int window);
int rg64_zc_task(rg64_zc *z,uint32_t dl,rg64_zc_reply *reply);
/* Optional actual intermediate geometry for the SAME canonical task.
 * p1/p2 are step 1/3 and 2/3 respectively. No native pointers cross IPC.
 * Only mode 1 + exactly one step, or mode 2 + both steps, is accepted. */
int rg64_zc_task_fi(rg64_zc *z,uint32_t dl,unsigned mode,const rg64_fi_packet *p1,
                    const rg64_fi_packet *p2,rg64_zc_reply *reply);
void rg64_zc_ui(rg64_zc *z,uint32_t state);
int rg64_zc_sync_color(rg64_zc *z,uint32_t addr,uint32_t bytes);
int rg64_zc_invalidate(rg64_zc *z,uint32_t addr,uint32_t bytes);
int rg64_zc_depth(rg64_zc *z,uint32_t addr,int x,int y,uint32_t *word);
int rg64_zc_depth_many(rg64_zc *z,uint32_t addr,const int xy[][2],unsigned count,uint32_t *words);
/* Nonblocking VI notification. Zero address means black. */
void rg64_zc_vi(rg64_zc *z,uint32_t address);
/* Synchronous present used by tests, NOT the VI callback. */
int rg64_zc_present(rg64_zc *z,uint32_t address);
int rg64_zc_stats(rg64_zc *z,rg64_zc_reply *reply,uint64_t *static_copied);
int rg64_zc_failed(rg64_zc *z);
/* Stop and reap the helper without freeing memory used by concurrent VI
 * readers. Close/free only after all parent callers are quiescent. */
void rg64_zc_stop(rg64_zc *z);
void rg64_zc_close(rg64_zc *z);
#endif
