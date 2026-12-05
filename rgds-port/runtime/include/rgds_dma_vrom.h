#ifndef RGDS_DMA_VROM_H
#define RGDS_DMA_VROM_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "rgds_runtime.h"

#ifdef __cplusplus
extern "C" {
#endif

#define RGDS_VROM_MAX_ENTRIES 4096u
#define RGDS_OVERLAY_MAX_ENTRIES 1024u
/* Bounded above the MM n64-us filelist (1552) and overlay census (574 actors
 * + 32 effects); no allocation proportional to untrusted ROM header counts. */

typedef struct rgds_vrom_entry_s {
    const char* name;
    uint64_t vrom_start;
    uint64_t vrom_end;
    const void* backing_ptr;
    bool reconstructed;
    uint64_t provenance_digest;
    size_t provenance_size;
} rgds_vrom_entry_t;

typedef struct rgds_overlay_static_entry_s {
    uintptr_t key;
    const char* name;
    uint64_t vrom_start;
    uint64_t vrom_end;
    void* data_ptr;
    size_t data_size;
    void* bss_ptr;
    size_t bss_size;
} rgds_overlay_static_entry_t;

/* P2.3 reconstruction hook interface */
typedef rgds_status_t (*rgds_vrom_reconstruct_fn)(
    void* user_ctx,
    uint64_t vrom_addr,
    void* dst,
    size_t size);

/* DMA completion notification callback (matches scheduler mesg_send signature) */
typedef int32_t (*rgds_dma_notify_fn)(void* queue, uintptr_t msg, void* user_ctx);

/* Lifecycle */
rgds_status_t rgds_dma_vrom_init(rgds_runtime_ctx_t* ctx);
void rgds_dma_vrom_shutdown(rgds_runtime_ctx_t* ctx);
bool rgds_dma_vrom_is_initialized(const rgds_runtime_ctx_t* ctx);

/* PortDma_Init-style VROM backing table registration */
rgds_status_t rgds_vrom_register_entry(
    rgds_runtime_ctx_t* ctx,
    const rgds_vrom_entry_t* entry);
rgds_status_t rgds_vrom_register_table(
    rgds_runtime_ctx_t* ctx,
    const rgds_vrom_entry_t* entries,
    size_t count);
size_t rgds_vrom_entry_count(const rgds_runtime_ctx_t* ctx);

/* Safe VROM segment resolution & read */
rgds_status_t rgds_vrom_resolve(
    const rgds_runtime_ctx_t* ctx,
    uint64_t vrom_addr,
    size_t size,
    size_t required_align,
    const void** out_ptr);
rgds_status_t rgds_vrom_read(
    const rgds_runtime_ctx_t* ctx,
    uint64_t vrom_addr,
    void* dst,
    size_t size);

/* P2.3 reconstruction hook binding */
rgds_status_t rgds_vrom_bind_reconstructor(
    rgds_runtime_ctx_t* ctx,
    rgds_vrom_reconstruct_fn fn,
    void* user_ctx);

/* PortOverlayStatics_Init-style static overlay registration & reset */
rgds_status_t rgds_overlay_statics_register(
    rgds_runtime_ctx_t* ctx,
    const rgds_overlay_static_entry_t* entry);
rgds_status_t rgds_overlay_statics_register_table(
    rgds_runtime_ctx_t* ctx,
    const rgds_overlay_static_entry_t* entries,
    size_t count);
rgds_status_t rgds_overlay_statics_reset(
    rgds_runtime_ctx_t* ctx,
    uintptr_t key);
size_t rgds_overlay_statics_count(const rgds_runtime_ctx_t* ctx);

/* DMA transfer & completion notification */
rgds_status_t rgds_dma_set_notify_callback(
    rgds_runtime_ctx_t* ctx,
    rgds_dma_notify_fn fn,
    void* user_ctx);
rgds_status_t rgds_dma_transfer(
    rgds_runtime_ctx_t* ctx,
    uint64_t vrom_addr,
    void* dst,
    size_t size,
    void* notify_queue,
    uintptr_t notify_msg);

#ifdef __cplusplus
}
#endif

#endif /* RGDS_DMA_VROM_H */
