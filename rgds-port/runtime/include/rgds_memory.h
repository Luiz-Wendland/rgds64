#ifndef RGDS_MEMORY_H
#define RGDS_MEMORY_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "rgds_runtime.h"

#ifdef __cplusplus
extern "C" {
#endif

/*
 * Native low-address window required so 64-bit ARM64 pointers fit safely
 * inside 32-bit N64 GBI display-list words (words.w1) without truncation.
 */
#define RGDS_LOW_ADDR_MIN UINT64_C(0x10000000)
#define RGDS_LOW_ADDR_MAX UINT64_C(0x80000000)

#define RGDS_N64_SEG_COUNT 16u
#define RGDS_N64_SEG_OFFSET_MASK UINT32_C(0x00FFFFFF)
#define RGDS_N64_PHYS_ADDR_MAX UINT32_C(0x0FFFFFFF)
#define RGDS_ARENA_MIN_ALIGN ((size_t)8u)

/* Explicit typed address wrappers */
typedef struct rgds_seg_addr_s {
    uint32_t raw;
} rgds_seg_addr_t;

typedef struct rgds_phys_addr_s {
    uint32_t raw;
} rgds_phys_addr_t;

typedef struct rgds_vrom_addr_s {
    uint64_t offset;
} rgds_vrom_addr_t;

typedef struct rgds_arena_s rgds_arena_t;

/* Lifecycle */
rgds_status_t rgds_memory_init(rgds_runtime_ctx_t* ctx);
void rgds_memory_shutdown(rgds_runtime_ctx_t* ctx);
bool rgds_memory_is_initialized(const rgds_runtime_ctx_t* ctx);

/* Native low-address arena management (strictly within [0x10000000, 0x80000000)) */
rgds_status_t rgds_arena_create(
    rgds_runtime_ctx_t* ctx,
    const char* tag,
    size_t capacity_bytes,
    rgds_arena_t** out_arena);
void rgds_arena_destroy(rgds_arena_t* arena);

void* rgds_arena_alloc(rgds_arena_t* arena, size_t size, size_t align);
rgds_status_t rgds_arena_alloc_checked(
    rgds_arena_t* arena,
    size_t size,
    size_t align,
    void** out_ptr);
void rgds_arena_reset(rgds_arena_t* arena);

void* rgds_arena_base(const rgds_arena_t* arena);
size_t rgds_arena_capacity(const rgds_arena_t* arena);
size_t rgds_arena_used(const rgds_arena_t* arena);
size_t rgds_arena_remaining(const rgds_arena_t* arena);
bool rgds_arena_contains(const rgds_arena_t* arena, const void* ptr, size_t size);
bool rgds_arena_in_used_range(const rgds_arena_t* arena, const void* ptr, size_t size);

/* Core vtable-compatible low-arena helpers */
void* rgds_memory_alloc_low_arena(size_t bytes, size_t align);
void rgds_memory_free_low_arena(void* ptr);

/* Typed address constructors & validators */
rgds_status_t rgds_seg_addr_make(uint8_t seg_id, uint32_t offset, rgds_seg_addr_t* out_addr);
uint8_t rgds_seg_addr_id(rgds_seg_addr_t addr);
uint32_t rgds_seg_addr_offset(rgds_seg_addr_t addr);

rgds_status_t rgds_phys_addr_make(uint32_t raw_addr, rgds_phys_addr_t* out_addr);
rgds_status_t rgds_vrom_addr_make(uint64_t offset, rgds_vrom_addr_t* out_addr);

/* Checked GBI word conversion (never blind u32 truncation) */
rgds_status_t rgds_addr_to_gbi_word(const void* ptr, uint32_t* out_w1);
rgds_status_t rgds_gbi_word_to_addr(uint32_t w1, void** out_ptr);

/* 16-entry N64 segment table */
rgds_status_t rgds_seg_set(rgds_runtime_ctx_t* ctx, uint8_t seg_id, void* base, size_t size);
rgds_status_t rgds_seg_clear(rgds_runtime_ctx_t* ctx, uint8_t seg_id);
rgds_status_t rgds_seg_get(
    const rgds_runtime_ctx_t* ctx,
    uint8_t seg_id,
    void** out_base,
    size_t* out_size);
rgds_status_t rgds_seg_resolve(
    const rgds_runtime_ctx_t* ctx,
    rgds_seg_addr_t seg_addr,
    size_t access_bytes,
    void** out_ptr);
rgds_status_t rgds_seg_resolve_word(
    const rgds_runtime_ctx_t* ctx,
    uint32_t raw_seg_addr,
    size_t access_bytes,
    void** out_ptr);

#ifdef __cplusplus
}
#endif

#endif /* RGDS_MEMORY_H */
