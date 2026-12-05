#include "rgds_memory.h"

#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>

#define RGDS_LOW_ARENA_SLOTS 64u

struct rgds_arena_s {
    rgds_runtime_ctx_t* ctx;
    void* base;
    size_t capacity;
    size_t map_size;
    size_t used;
    int registered;
};

typedef struct rgds_seg_slot_s {
    int mapped;
    void* base;
    size_t size;
} rgds_seg_slot_t;

typedef struct rgds_standalone_block_s {
    int in_use;
    void* map_base;
    size_t map_size;
    void* user_ptr;
} rgds_standalone_block_t;

typedef struct rgds_memory_state_s {
    int initialized;
    rgds_runtime_ctx_t* ctx;
    size_t page_size;
    rgds_seg_slot_t segments[RGDS_N64_SEG_COUNT];
    rgds_standalone_block_t standalone[RGDS_LOW_ARENA_SLOTS];
} rgds_memory_state_t;

static rgds_memory_state_t g_mem = {0};

static size_t rgds_query_page_size(void) {
    long ps = sysconf(_SC_PAGESIZE);
    if (ps <= 0) {
        return 4096u;
    }
    return (size_t)ps;
}

static int rgds_is_power_of_two(size_t v) {
    return v != 0u && (v & (v - 1u)) == 0u;
}

static rgds_status_t rgds_align_up_size(size_t value, size_t align, size_t* out_aligned) {
    if (out_aligned == NULL || !rgds_is_power_of_two(align)) {
        return RGDS_ERR_INVALID_ARG;
    }
    size_t mask = align - 1u;
    if (value > SIZE_MAX - mask) {
        return RGDS_ERR_OOM;
    }
    *out_aligned = (value + mask) & ~mask;
    return RGDS_OK;
}

static int rgds_ptr_in_low_window(const void* ptr, size_t size) {
    if (ptr == NULL || size == 0u) {
        return 0;
    }
    uintptr_t start = (uintptr_t)ptr;
    if ((uint64_t)start < RGDS_LOW_ADDR_MIN || (uint64_t)start >= RGDS_LOW_ADDR_MAX) {
        return 0;
    }
    if ((uint64_t)size > RGDS_LOW_ADDR_MAX - (uint64_t)start) {
        return 0;
    }
    return 1;
}

static rgds_status_t rgds_mmap_low_window(size_t map_size, void** out_base) {
    static const uintptr_t k_hints[] = {
        (uintptr_t)0x20000000u,
        (uintptr_t)0x30000000u,
        (uintptr_t)0x40000000u,
        (uintptr_t)0x50000000u,
        (uintptr_t)0x60000000u,
        (uintptr_t)0x18000000u,
        (uintptr_t)0x28000000u,
        (uintptr_t)0x38000000u,
        (uintptr_t)0x48000000u,
        (uintptr_t)0x58000000u,
        (uintptr_t)0x68000000u,
        (uintptr_t)0x70000000u,
        (uintptr_t)0x14000000u,
        (uintptr_t)0x12000000u
    };

    if (out_base == NULL || map_size == 0u) {
        return RGDS_ERR_INVALID_ARG;
    }
    *out_base = NULL;

    if ((uint64_t)map_size > (RGDS_LOW_ADDR_MAX - RGDS_LOW_ADDR_MIN)) {
        return RGDS_ERR_OOM;
    }

    for (size_t i = 0u; i < sizeof(k_hints) / sizeof(k_hints[0]); ++i) {
        void* p = mmap(
            (void*)k_hints[i],
            map_size,
            PROT_READ | PROT_WRITE,
            MAP_PRIVATE | MAP_ANONYMOUS,
            -1,
            0);
        if (p == MAP_FAILED) {
            continue;
        }
        if (rgds_ptr_in_low_window(p, map_size)) {
            *out_base = p;
            return RGDS_OK;
        }
        munmap(p, map_size);
    }

    return RGDS_ERR_OOM;
}

static void rgds_arena_free_internal(rgds_arena_t* arena) {
    if (arena == NULL) {
        return;
    }
    if (arena->base != NULL && arena->map_size > 0u) {
        munmap(arena->base, arena->map_size);
        arena->base = NULL;
        arena->map_size = 0u;
    }
    free(arena);
}

static void rgds_arena_resource_cleanup(void* resource, void* owner_ctx) {
    (void)owner_ctx;
    rgds_arena_t* arena = (rgds_arena_t*)resource;
    if (arena == NULL) {
        return;
    }
    arena->registered = 0;
    arena->ctx = NULL;
    rgds_arena_free_internal(arena);
}

rgds_status_t rgds_memory_init(rgds_runtime_ctx_t* ctx) {
    if (ctx == NULL) {
        return RGDS_ERR_INVALID_ARG;
    }
    if (g_mem.initialized) {
        return RGDS_ERR_ALREADY_INIT;
    }

    memset(&g_mem, 0, sizeof(g_mem));
    g_mem.page_size = rgds_query_page_size();
    g_mem.ctx = ctx;
    g_mem.initialized = 1;
    return RGDS_OK;
}

void rgds_memory_shutdown(rgds_runtime_ctx_t* ctx) {
    if (!g_mem.initialized) {
        return;
    }
    if (ctx != NULL && g_mem.ctx != ctx) {
        return;
    }

    for (size_t i = 0u; i < RGDS_LOW_ARENA_SLOTS; ++i) {
        if (g_mem.standalone[i].in_use) {
            munmap(g_mem.standalone[i].map_base, g_mem.standalone[i].map_size);
            g_mem.standalone[i] = (rgds_standalone_block_t){0};
        }
    }

    memset(&g_mem, 0, sizeof(g_mem));
}

bool rgds_memory_is_initialized(const rgds_runtime_ctx_t* ctx) {
    if (!g_mem.initialized) {
        return false;
    }
    if (ctx != NULL && g_mem.ctx != ctx) {
        return false;
    }
    return true;
}

rgds_status_t rgds_arena_create(
    rgds_runtime_ctx_t* ctx,
    const char* tag,
    size_t capacity_bytes,
    rgds_arena_t** out_arena) {
    if (out_arena == NULL) {
        return RGDS_ERR_INVALID_ARG;
    }
    *out_arena = NULL;

    if (ctx == NULL || capacity_bytes == 0u) {
        return RGDS_ERR_INVALID_ARG;
    }
    if (!rgds_memory_is_initialized(ctx)) {
        return RGDS_ERR_BAD_STATE;
    }

    size_t map_size = 0u;
    rgds_status_t st = rgds_align_up_size(capacity_bytes, g_mem.page_size, &map_size);
    if (st != RGDS_OK) {
        return st;
    }

    void* base = NULL;
    st = rgds_mmap_low_window(map_size, &base);
    if (st != RGDS_OK) {
        return st;
    }

    rgds_arena_t* arena = (rgds_arena_t*)calloc(1u, sizeof(*arena));
    if (arena == NULL) {
        munmap(base, map_size);
        return RGDS_ERR_OOM;
    }

    arena->ctx = ctx;
    arena->base = base;
    arena->capacity = capacity_bytes;
    arena->map_size = map_size;
    arena->used = 0u;
    arena->registered = 0;

    st = rgds_runtime_register_resource(
        ctx,
        (tag != NULL && tag[0] != '\0') ? tag : "rgds_arena",
        arena,
        rgds_arena_resource_cleanup,
        ctx);
    if (st != RGDS_OK) {
        rgds_arena_free_internal(arena);
        return st;
    }

    arena->registered = 1;
    *out_arena = arena;
    return RGDS_OK;
}

void rgds_arena_destroy(rgds_arena_t* arena) {
    if (arena == NULL) {
        return;
    }
    if (arena->registered && arena->ctx != NULL) {
        rgds_runtime_ctx_t* ctx = arena->ctx;
        arena->registered = 0;
        arena->ctx = NULL;
        (void)rgds_runtime_release_resource(ctx, arena);
    }
    rgds_arena_free_internal(arena);
}

rgds_status_t rgds_arena_alloc_checked(
    rgds_arena_t* arena,
    size_t size,
    size_t align,
    void** out_ptr) {
    if (out_ptr == NULL) {
        return RGDS_ERR_INVALID_ARG;
    }
    *out_ptr = NULL;

    if (arena == NULL || arena->base == NULL || size == 0u) {
        return RGDS_ERR_INVALID_ARG;
    }

    size_t eff_align = (align == 0u) ? RGDS_ARENA_MIN_ALIGN : align;
    if (!rgds_is_power_of_two(eff_align)) {
        return RGDS_ERR_INVALID_ARG;
    }
    if (eff_align < RGDS_ARENA_MIN_ALIGN) {
        eff_align = RGDS_ARENA_MIN_ALIGN;
    }

    size_t aligned_off = 0u;
    rgds_status_t st = rgds_align_up_size(arena->used, eff_align, &aligned_off);
    if (st != RGDS_OK) {
        return RGDS_ERR_OOM;
    }
    if (aligned_off > arena->capacity || size > (arena->capacity - aligned_off)) {
        return RGDS_ERR_OOM;
    }

    void* ptr = (uint8_t*)arena->base + aligned_off;
    if (!rgds_ptr_in_low_window(ptr, size)) {
        return RGDS_ERR_BAD_STATE;
    }

    arena->used = aligned_off + size;
    *out_ptr = ptr;
    return RGDS_OK;
}

void* rgds_arena_alloc(rgds_arena_t* arena, size_t size, size_t align) {
    void* ptr = NULL;
    if (rgds_arena_alloc_checked(arena, size, align, &ptr) != RGDS_OK) {
        return NULL;
    }
    return ptr;
}

void rgds_arena_reset(rgds_arena_t* arena) {
    if (arena == NULL) {
        return;
    }
    arena->used = 0u;
}

void* rgds_arena_base(const rgds_arena_t* arena) {
    return (arena != NULL) ? arena->base : NULL;
}

size_t rgds_arena_capacity(const rgds_arena_t* arena) {
    return (arena != NULL) ? arena->capacity : 0u;
}

size_t rgds_arena_used(const rgds_arena_t* arena) {
    return (arena != NULL) ? arena->used : 0u;
}

size_t rgds_arena_remaining(const rgds_arena_t* arena) {
    if (arena == NULL || arena->used > arena->capacity) {
        return 0u;
    }
    return arena->capacity - arena->used;
}

bool rgds_arena_contains(const rgds_arena_t* arena, const void* ptr, size_t size) {
    if (arena == NULL || arena->base == NULL || ptr == NULL) {
        return false;
    }
    uintptr_t base_addr = (uintptr_t)arena->base;
    uintptr_t p_addr = (uintptr_t)ptr;
    if (p_addr < base_addr) {
        return false;
    }
    size_t offset = (size_t)(p_addr - base_addr);
    if (offset > arena->capacity) {
        return false;
    }
    return size <= (arena->capacity - offset);
}

bool rgds_arena_in_used_range(const rgds_arena_t* arena, const void* ptr, size_t size) {
    if (arena == NULL || arena->base == NULL || ptr == NULL) {
        return false;
    }
    uintptr_t base_addr = (uintptr_t)arena->base;
    uintptr_t p_addr = (uintptr_t)ptr;
    if (p_addr < base_addr) {
        return false;
    }
    size_t offset = (size_t)(p_addr - base_addr);
    if (offset > arena->used) {
        return false;
    }
    return size <= (arena->used - offset);
}

void* rgds_memory_alloc_low_arena(size_t bytes, size_t align) {
    if (!g_mem.initialized || bytes == 0u) {
        return NULL;
    }

    size_t eff_align = (align == 0u) ? RGDS_ARENA_MIN_ALIGN : align;
    if (!rgds_is_power_of_two(eff_align)) {
        return NULL;
    }
    if (eff_align < RGDS_ARENA_MIN_ALIGN) {
        eff_align = RGDS_ARENA_MIN_ALIGN;
    }

    size_t slot_idx = RGDS_LOW_ARENA_SLOTS;
    for (size_t i = 0u; i < RGDS_LOW_ARENA_SLOTS; ++i) {
        if (!g_mem.standalone[i].in_use) {
            slot_idx = i;
            break;
        }
    }
    if (slot_idx == RGDS_LOW_ARENA_SLOTS) {
        return NULL;
    }

    size_t extra = (eff_align > g_mem.page_size) ? eff_align : 0u;
    if (bytes > SIZE_MAX - extra) {
        return NULL;
    }
    size_t map_size = 0u;
    if (rgds_align_up_size(bytes + extra, g_mem.page_size, &map_size) != RGDS_OK) {
        return NULL;
    }

    void* base = NULL;
    if (rgds_mmap_low_window(map_size, &base) != RGDS_OK) {
        return NULL;
    }

    uintptr_t base_addr = (uintptr_t)base;
    uintptr_t mask = (uintptr_t)(eff_align - 1u);
    uintptr_t aligned_addr = (base_addr + mask) & ~mask;
    void* user_ptr = (void*)aligned_addr;

    if (!rgds_ptr_in_low_window(user_ptr, bytes)) {
        munmap(base, map_size);
        return NULL;
    }

    g_mem.standalone[slot_idx].in_use = 1;
    g_mem.standalone[slot_idx].map_base = base;
    g_mem.standalone[slot_idx].map_size = map_size;
    g_mem.standalone[slot_idx].user_ptr = user_ptr;
    return user_ptr;
}

void rgds_memory_free_low_arena(void* ptr) {
    if (!g_mem.initialized || ptr == NULL) {
        return;
    }
    for (size_t i = 0u; i < RGDS_LOW_ARENA_SLOTS; ++i) {
        if (g_mem.standalone[i].in_use && g_mem.standalone[i].user_ptr == ptr) {
            munmap(g_mem.standalone[i].map_base, g_mem.standalone[i].map_size);
            g_mem.standalone[i] = (rgds_standalone_block_t){0};
            return;
        }
    }
}

rgds_status_t rgds_seg_addr_make(uint8_t seg_id, uint32_t offset, rgds_seg_addr_t* out_addr) {
    if (out_addr == NULL) {
        return RGDS_ERR_INVALID_ARG;
    }
    out_addr->raw = 0u;
    if (seg_id >= RGDS_N64_SEG_COUNT || offset > RGDS_N64_SEG_OFFSET_MASK) {
        return RGDS_ERR_INVALID_ARG;
    }
    out_addr->raw = (((uint32_t)seg_id) << 24) | offset;
    return RGDS_OK;
}

uint8_t rgds_seg_addr_id(rgds_seg_addr_t addr) {
    return (uint8_t)((addr.raw >> 24) & 0xFFu);
}

uint32_t rgds_seg_addr_offset(rgds_seg_addr_t addr) {
    return addr.raw & RGDS_N64_SEG_OFFSET_MASK;
}

rgds_status_t rgds_phys_addr_make(uint32_t raw_addr, rgds_phys_addr_t* out_addr) {
    if (out_addr == NULL) {
        return RGDS_ERR_INVALID_ARG;
    }
    out_addr->raw = 0u;
    if (raw_addr > RGDS_N64_PHYS_ADDR_MAX) {
        return RGDS_ERR_INVALID_ARG;
    }
    out_addr->raw = raw_addr;
    return RGDS_OK;
}

rgds_status_t rgds_vrom_addr_make(uint64_t offset, rgds_vrom_addr_t* out_addr) {
    if (out_addr == NULL) {
        return RGDS_ERR_INVALID_ARG;
    }
    out_addr->offset = offset;
    return RGDS_OK;
}

rgds_status_t rgds_addr_to_gbi_word(const void* ptr, uint32_t* out_w1) {
    if (out_w1 == NULL) {
        return RGDS_ERR_INVALID_ARG;
    }
    *out_w1 = 0u;
    if (ptr == NULL) {
        return RGDS_ERR_INVALID_ARG;
    }

    uintptr_t v = (uintptr_t)ptr;
    if ((uint64_t)v < RGDS_LOW_ADDR_MIN || (uint64_t)v >= RGDS_LOW_ADDR_MAX) {
        return RGDS_ERR_INVALID_ARG;
    }

    *out_w1 = (uint32_t)v;
    return RGDS_OK;
}

rgds_status_t rgds_gbi_word_to_addr(uint32_t w1, void** out_ptr) {
    if (out_ptr == NULL) {
        return RGDS_ERR_INVALID_ARG;
    }
    *out_ptr = NULL;
    if ((uint64_t)w1 < RGDS_LOW_ADDR_MIN || (uint64_t)w1 >= RGDS_LOW_ADDR_MAX) {
        return RGDS_ERR_INVALID_ARG;
    }
    *out_ptr = (void*)(uintptr_t)w1;
    return RGDS_OK;
}

rgds_status_t rgds_seg_set(rgds_runtime_ctx_t* ctx, uint8_t seg_id, void* base, size_t size) {
    if (!rgds_memory_is_initialized(ctx)) {
        return RGDS_ERR_BAD_STATE;
    }
    if (seg_id >= RGDS_N64_SEG_COUNT || base == NULL || size == 0u) {
        return RGDS_ERR_INVALID_ARG;
    }
    if (size > (size_t)RGDS_N64_SEG_OFFSET_MASK + 1u) {
        return RGDS_ERR_INVALID_ARG;
    }
    g_mem.segments[seg_id].mapped = 1;
    g_mem.segments[seg_id].base = base;
    g_mem.segments[seg_id].size = size;
    return RGDS_OK;
}

rgds_status_t rgds_seg_clear(rgds_runtime_ctx_t* ctx, uint8_t seg_id) {
    if (!rgds_memory_is_initialized(ctx)) {
        return RGDS_ERR_BAD_STATE;
    }
    if (seg_id >= RGDS_N64_SEG_COUNT) {
        return RGDS_ERR_INVALID_ARG;
    }
    g_mem.segments[seg_id] = (rgds_seg_slot_t){0};
    return RGDS_OK;
}

rgds_status_t rgds_seg_get(
    const rgds_runtime_ctx_t* ctx,
    uint8_t seg_id,
    void** out_base,
    size_t* out_size) {
    if (!rgds_memory_is_initialized(ctx)) {
        return RGDS_ERR_BAD_STATE;
    }
    if (seg_id >= RGDS_N64_SEG_COUNT) {
        return RGDS_ERR_INVALID_ARG;
    }
    if (!g_mem.segments[seg_id].mapped) {
        return RGDS_ERR_BAD_STATE;
    }
    if (out_base != NULL) {
        *out_base = g_mem.segments[seg_id].base;
    }
    if (out_size != NULL) {
        *out_size = g_mem.segments[seg_id].size;
    }
    return RGDS_OK;
}

rgds_status_t rgds_seg_resolve(
    const rgds_runtime_ctx_t* ctx,
    rgds_seg_addr_t seg_addr,
    size_t access_bytes,
    void** out_ptr) {
    if (out_ptr == NULL) {
        return RGDS_ERR_INVALID_ARG;
    }
    *out_ptr = NULL;

    if (!rgds_memory_is_initialized(ctx)) {
        return RGDS_ERR_BAD_STATE;
    }
    uint8_t seg_id = rgds_seg_addr_id(seg_addr);
    if (seg_id >= RGDS_N64_SEG_COUNT) {
        return RGDS_ERR_INVALID_ARG;
    }
    const rgds_seg_slot_t* slot = &g_mem.segments[seg_id];
    if (!slot->mapped || slot->base == NULL) {
        return RGDS_ERR_BAD_STATE;
    }

    size_t offset = (size_t)rgds_seg_addr_offset(seg_addr);
    if (offset > slot->size || access_bytes > (slot->size - offset)) {
        return RGDS_ERR_INVALID_ARG;
    }

    *out_ptr = (uint8_t*)slot->base + offset;
    return RGDS_OK;
}

rgds_status_t rgds_seg_resolve_word(
    const rgds_runtime_ctx_t* ctx,
    uint32_t raw_seg_addr,
    size_t access_bytes,
    void** out_ptr) {
    if (out_ptr == NULL) {
        return RGDS_ERR_INVALID_ARG;
    }
    *out_ptr = NULL;

    uint32_t seg_id = (raw_seg_addr >> 24) & 0xFFu;
    if (seg_id >= RGDS_N64_SEG_COUNT) {
        return RGDS_ERR_INVALID_ARG;
    }
    rgds_seg_addr_t addr = {raw_seg_addr};
    return rgds_seg_resolve(ctx, addr, access_bytes, out_ptr);
}
