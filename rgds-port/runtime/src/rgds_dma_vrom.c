#include "rgds_dma_vrom.h"

#include <stdlib.h>
#include <string.h>

typedef struct rgds_overlay_slot_s {
    int in_use;
    rgds_overlay_static_entry_t entry;
    void* data_snapshot;
} rgds_overlay_slot_t;

typedef struct rgds_dma_vrom_state_s {
    int initialized;
    rgds_runtime_ctx_t* ctx;

    rgds_vrom_entry_t vrom_entries[RGDS_VROM_MAX_ENTRIES];
    size_t vrom_count;

    rgds_overlay_slot_t overlays[RGDS_OVERLAY_MAX_ENTRIES];
    size_t overlay_count;

    rgds_vrom_reconstruct_fn reconstructor;
    void* reconstructor_ctx;

    rgds_dma_notify_fn notify_fn;
    void* notify_ctx;
} rgds_dma_vrom_state_t;

static rgds_dma_vrom_state_t g_dma = {0};

static int rgds_is_power_of_two(size_t v) {
    return v != 0u && (v & (v - 1u)) == 0u;
}

static const rgds_vrom_entry_t* rgds_vrom_find_covering(
    uint64_t vrom_addr,
    size_t size) {
    if (size == 0u || vrom_addr > UINT64_MAX - (uint64_t)size) {
        return NULL;
    }
    uint64_t req_end = vrom_addr + (uint64_t)size;
    for (size_t i = 0u; i < g_dma.vrom_count; ++i) {
        const rgds_vrom_entry_t* e = &g_dma.vrom_entries[i];
        if (vrom_addr >= e->vrom_start && req_end <= e->vrom_end) {
            return e;
        }
    }
    return NULL;
}

static rgds_status_t rgds_vrom_validate_provenance(const rgds_vrom_entry_t* e) {
    uint64_t span = e->vrom_end - e->vrom_start;
    if (e->backing_ptr == NULL || e->provenance_digest == 0u ||
        span > UINTPTR_MAX - (uintptr_t)e->backing_ptr) {
        return RGDS_ERR_BAD_STATE;
    }
    if ((uint64_t)e->provenance_size != span) {
        return RGDS_ERR_BAD_STATE;
    }
    return RGDS_OK;
}

rgds_status_t rgds_dma_vrom_init(rgds_runtime_ctx_t* ctx) {
    if (ctx == NULL) {
        return RGDS_ERR_INVALID_ARG;
    }
    if (g_dma.initialized) {
        return RGDS_ERR_ALREADY_INIT;
    }
    memset(&g_dma, 0, sizeof(g_dma));
    g_dma.ctx = ctx;
    g_dma.initialized = 1;
    return RGDS_OK;
}

void rgds_dma_vrom_shutdown(rgds_runtime_ctx_t* ctx) {
    if (!g_dma.initialized) {
        return;
    }
    if (ctx != NULL && g_dma.ctx != ctx) {
        return;
    }

    for (size_t i = 0u; i < g_dma.overlay_count; ++i) {
        if (g_dma.overlays[i].data_snapshot != NULL) {
            free(g_dma.overlays[i].data_snapshot);
            g_dma.overlays[i].data_snapshot = NULL;
        }
    }

    memset(&g_dma, 0, sizeof(g_dma));
}

bool rgds_dma_vrom_is_initialized(const rgds_runtime_ctx_t* ctx) {
    if (!g_dma.initialized) {
        return false;
    }
    if (ctx != NULL && g_dma.ctx != ctx) {
        return false;
    }
    return true;
}

rgds_status_t rgds_vrom_register_entry(
    rgds_runtime_ctx_t* ctx,
    const rgds_vrom_entry_t* entry) {
    if (!rgds_dma_vrom_is_initialized(ctx)) {
        return RGDS_ERR_BAD_STATE;
    }
    if (entry == NULL || entry->name == NULL || entry->name[0] == '\0') {
        return RGDS_ERR_INVALID_ARG;
    }
    if (entry->vrom_end <= entry->vrom_start) {
        return RGDS_ERR_INVALID_ARG;
    }
    if (entry->reconstructed) {
        if (rgds_vrom_validate_provenance(entry) != RGDS_OK) {
            return RGDS_ERR_INVALID_ARG;
        }
    }
    if (g_dma.vrom_count >= RGDS_VROM_MAX_ENTRIES) {
        return RGDS_ERR_RESOURCE_LIMIT;
    }

    for (size_t i = 0u; i < g_dma.vrom_count; ++i) {
        const rgds_vrom_entry_t* cur = &g_dma.vrom_entries[i];
        if (entry->vrom_start < cur->vrom_end && cur->vrom_start < entry->vrom_end) {
            return RGDS_ERR_INVALID_ARG;
        }
    }

    g_dma.vrom_entries[g_dma.vrom_count++] = *entry;
    return RGDS_OK;
}

rgds_status_t rgds_vrom_register_table(
    rgds_runtime_ctx_t* ctx,
    const rgds_vrom_entry_t* entries,
    size_t count) {
    if (!rgds_dma_vrom_is_initialized(ctx)) {
        return RGDS_ERR_BAD_STATE;
    }
    if (count == 0u) {
        return RGDS_OK;
    }
    if (entries == NULL) {
        return RGDS_ERR_INVALID_ARG;
    }
    const size_t before = g_dma.vrom_count;
    if (count > RGDS_VROM_MAX_ENTRIES - before) {
        return RGDS_ERR_RESOURCE_LIMIT;
    }
    for (size_t i = 0u; i < count; ++i) {
        rgds_status_t st = rgds_vrom_register_entry(ctx, &entries[i]);
        if (st != RGDS_OK) {
            memset(&g_dma.vrom_entries[before], 0,
                   (g_dma.vrom_count - before) * sizeof(g_dma.vrom_entries[0]));
            g_dma.vrom_count = before;
            return st;
        }
    }
    return RGDS_OK;
}

size_t rgds_vrom_entry_count(const rgds_runtime_ctx_t* ctx) {
    if (!rgds_dma_vrom_is_initialized(ctx)) {
        return 0u;
    }
    return g_dma.vrom_count;
}

rgds_status_t rgds_vrom_resolve(
    const rgds_runtime_ctx_t* ctx,
    uint64_t vrom_addr,
    size_t size,
    size_t required_align,
    const void** out_ptr) {
    if (out_ptr == NULL) {
        return RGDS_ERR_INVALID_ARG;
    }
    *out_ptr = NULL;

    if (!rgds_dma_vrom_is_initialized(ctx)) {
        return RGDS_ERR_BAD_STATE;
    }
    if (size == 0u || vrom_addr > UINT64_MAX - (uint64_t)size) {
        return RGDS_ERR_INVALID_ARG;
    }
    if (required_align != 0u) {
        if (!rgds_is_power_of_two(required_align)) {
            return RGDS_ERR_INVALID_ARG;
        }
        if ((vrom_addr & (uint64_t)(required_align - 1u)) != 0u) {
            return RGDS_ERR_INVALID_ARG;
        }
    }

    const rgds_vrom_entry_t* e = rgds_vrom_find_covering(vrom_addr, size);
    if (e == NULL) {
        return RGDS_ERR_INVALID_ARG;
    }
    if (!e->reconstructed) {
        return RGDS_ERR_UNIMPLEMENTED;
    }

    rgds_status_t st = rgds_vrom_validate_provenance(e);
    if (st != RGDS_OK) {
        return st;
    }

    uint64_t offset = vrom_addr - e->vrom_start;
    if (offset > (uint64_t)SIZE_MAX) {
        return RGDS_ERR_INVALID_ARG;
    }
    const void* ptr = (const uint8_t*)e->backing_ptr + (size_t)offset;
    if (required_align > 1u && (((uintptr_t)ptr & (uintptr_t)(required_align - 1u)) != 0u)) {
        return RGDS_ERR_INVALID_ARG;
    }

    *out_ptr = ptr;
    return RGDS_OK;
}

rgds_status_t rgds_vrom_read(
    const rgds_runtime_ctx_t* ctx,
    uint64_t vrom_addr,
    void* dst,
    size_t size) {
    if (!rgds_dma_vrom_is_initialized(ctx)) {
        return RGDS_ERR_BAD_STATE;
    }
    if (dst == NULL || size == 0u || vrom_addr > UINT64_MAX - (uint64_t)size) {
        return RGDS_ERR_INVALID_ARG;
    }

    const rgds_vrom_entry_t* e = rgds_vrom_find_covering(vrom_addr, size);
    if (e == NULL) {
        return RGDS_ERR_INVALID_ARG;
    }

    if (!e->reconstructed) {
        if (g_dma.reconstructor != NULL) {
            return g_dma.reconstructor(g_dma.reconstructor_ctx, vrom_addr, dst, size);
        }
        return RGDS_ERR_UNIMPLEMENTED;
    }

    rgds_status_t st = rgds_vrom_validate_provenance(e);
    if (st != RGDS_OK) {
        return st;
    }

    uint64_t offset = vrom_addr - e->vrom_start;
    if (offset > (uint64_t)SIZE_MAX) {
        return RGDS_ERR_INVALID_ARG;
    }

    memcpy(dst, (const uint8_t*)e->backing_ptr + (size_t)offset, size);
    return RGDS_OK;
}

rgds_status_t rgds_vrom_bind_reconstructor(
    rgds_runtime_ctx_t* ctx,
    rgds_vrom_reconstruct_fn fn,
    void* user_ctx) {
    if (!rgds_dma_vrom_is_initialized(ctx)) {
        return RGDS_ERR_BAD_STATE;
    }
    g_dma.reconstructor = fn;
    g_dma.reconstructor_ctx = (fn != NULL) ? user_ctx : NULL;
    return RGDS_OK;
}

rgds_status_t rgds_overlay_statics_register(
    rgds_runtime_ctx_t* ctx,
    const rgds_overlay_static_entry_t* entry) {
    if (!rgds_dma_vrom_is_initialized(ctx)) {
        return RGDS_ERR_BAD_STATE;
    }
    if (entry == NULL || entry->name == NULL || entry->name[0] == '\0') {
        return RGDS_ERR_INVALID_ARG;
    }
    if (entry->vrom_end <= entry->vrom_start) {
        return RGDS_ERR_INVALID_ARG;
    }
    if (entry->data_size > 0u && entry->data_ptr == NULL) {
        return RGDS_ERR_INVALID_ARG;
    }
    if (entry->bss_size > 0u && entry->bss_ptr == NULL) {
        return RGDS_ERR_INVALID_ARG;
    }

    /*
     * Idempotent re-registration: if this overlay key is already registered,
     * preserve the original clean .data snapshot rather than capturing mutated state.
     */
    for (size_t i = 0u; i < g_dma.overlay_count; ++i) {
        if (g_dma.overlays[i].in_use && g_dma.overlays[i].entry.key == entry->key) {
            const rgds_overlay_static_entry_t* old = &g_dma.overlays[i].entry;
            if (strcmp(old->name, entry->name) != 0 ||
                old->vrom_start != entry->vrom_start || old->vrom_end != entry->vrom_end ||
                old->data_ptr != entry->data_ptr || old->data_size != entry->data_size ||
                old->bss_ptr != entry->bss_ptr || old->bss_size != entry->bss_size) {
                return RGDS_ERR_INVALID_ARG;
            }
            return RGDS_OK;
        }
    }

    if (g_dma.overlay_count >= RGDS_OVERLAY_MAX_ENTRIES) {
        return RGDS_ERR_RESOURCE_LIMIT;
    }

    void* snapshot = NULL;
    if (entry->data_size > 0u) {
        snapshot = malloc(entry->data_size);
        if (snapshot == NULL) {
            return RGDS_ERR_OOM;
        }
        memcpy(snapshot, entry->data_ptr, entry->data_size);
    }

    rgds_overlay_slot_t* slot = &g_dma.overlays[g_dma.overlay_count++];
    slot->in_use = 1;
    slot->entry = *entry;
    slot->data_snapshot = snapshot;
    return RGDS_OK;
}

rgds_status_t rgds_overlay_statics_register_table(
    rgds_runtime_ctx_t* ctx,
    const rgds_overlay_static_entry_t* entries,
    size_t count) {
    if (!rgds_dma_vrom_is_initialized(ctx)) {
        return RGDS_ERR_BAD_STATE;
    }
    if (count == 0u) {
        return RGDS_OK;
    }
    if (entries == NULL) {
        return RGDS_ERR_INVALID_ARG;
    }
    const size_t before = g_dma.overlay_count;
    if (count > RGDS_OVERLAY_MAX_ENTRIES) {
        return RGDS_ERR_RESOURCE_LIMIT;
    }
    for (size_t i = 0u; i < count; ++i) {
        rgds_status_t st = rgds_overlay_statics_register(ctx, &entries[i]);
        if (st != RGDS_OK) {
            while (g_dma.overlay_count > before) {
                rgds_overlay_slot_t* slot = &g_dma.overlays[--g_dma.overlay_count];
                free(slot->data_snapshot);
                *slot = (rgds_overlay_slot_t){0};
            }
            return st;
        }
    }
    return RGDS_OK;
}

rgds_status_t rgds_overlay_statics_reset(
    rgds_runtime_ctx_t* ctx,
    uintptr_t key) {
    if (!rgds_dma_vrom_is_initialized(ctx)) {
        return RGDS_ERR_BAD_STATE;
    }

    for (size_t i = 0u; i < g_dma.overlay_count; ++i) {
        rgds_overlay_slot_t* slot = &g_dma.overlays[i];
        if (slot->in_use && slot->entry.key == key) {
            if (slot->entry.data_size > 0u) {
                memcpy(slot->entry.data_ptr, slot->data_snapshot, slot->entry.data_size);
            }
            if (slot->entry.bss_size > 0u) {
                memset(slot->entry.bss_ptr, 0, slot->entry.bss_size);
            }
            return RGDS_OK;
        }
    }

    return RGDS_ERR_INVALID_ARG;
}

size_t rgds_overlay_statics_count(const rgds_runtime_ctx_t* ctx) {
    if (!rgds_dma_vrom_is_initialized(ctx)) {
        return 0u;
    }
    return g_dma.overlay_count;
}

rgds_status_t rgds_dma_set_notify_callback(
    rgds_runtime_ctx_t* ctx,
    rgds_dma_notify_fn fn,
    void* user_ctx) {
    if (!rgds_dma_vrom_is_initialized(ctx)) {
        return RGDS_ERR_BAD_STATE;
    }
    g_dma.notify_fn = fn;
    g_dma.notify_ctx = (fn != NULL) ? user_ctx : NULL;
    return RGDS_OK;
}

rgds_status_t rgds_dma_transfer(
    rgds_runtime_ctx_t* ctx,
    uint64_t vrom_addr,
    void* dst,
    size_t size,
    void* notify_queue,
    uintptr_t notify_msg) {
    if (!rgds_dma_vrom_is_initialized(ctx)) {
        return RGDS_ERR_BAD_STATE;
    }
    if (notify_queue != NULL && g_dma.notify_fn == NULL) {
        return RGDS_ERR_BAD_STATE;
    }

    rgds_status_t st = rgds_vrom_read(ctx, vrom_addr, dst, size);
    if (st != RGDS_OK) {
        return st;
    }

    if (notify_queue != NULL) {
        int32_t rc = g_dma.notify_fn(notify_queue, notify_msg, g_dma.notify_ctx);
        if (rc != 0) {
            return RGDS_ERR_SUBSYSTEM_FAIL;
        }
    }

    return RGDS_OK;
}
