#include "rgds_dma_vrom.h"
#include "rgds_memory.h"
#include "rgds_runtime.h"

#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

typedef struct mock_dma_queue_s {
    uint32_t count;
    uintptr_t msgs[8];
    int32_t fail_next;
} mock_dma_queue_t;

static int32_t mock_dma_notify(void* queue, uintptr_t msg, void* user_ctx) {
    mock_dma_queue_t* q = (mock_dma_queue_t*)queue;
    uint32_t* call_count = (uint32_t*)user_ctx;
    if (call_count != NULL) {
        (*call_count)++;
    }
    if (q == NULL || q->fail_next || q->count >= 8u) {
        return -1;
    }
    q->msgs[q->count++] = msg;
    return 0;
}

typedef struct mock_reconstructor_ctx_s {
    uint32_t calls;
    uint8_t fill_byte;
} mock_reconstructor_ctx_t;

static rgds_status_t mock_vrom_reconstruct(
    void* user_ctx,
    uint64_t vrom_addr,
    void* dst,
    size_t size) {
    (void)vrom_addr;
    mock_reconstructor_ctx_t* rctx = (mock_reconstructor_ctx_t*)user_ctx;
    rctx->calls++;
    memset(dst, rctx->fill_byte, size);
    return RGDS_OK;
}

static void test_memory_and_addressing(void) {
    rgds_runtime_ctx_t* ctx = rgds_runtime_create();
    assert(ctx != NULL);

    /* Init & negative controls */
    assert(rgds_memory_init(NULL) == RGDS_ERR_INVALID_ARG);
    assert(!rgds_memory_is_initialized(ctx));
    assert(rgds_memory_init(ctx) == RGDS_OK);
    assert(rgds_memory_is_initialized(ctx));
    assert(rgds_memory_init(ctx) == RGDS_ERR_ALREADY_INIT);

    /* Low-address arena creation */
    rgds_arena_t* arena = NULL;
    assert(rgds_arena_create(ctx, "gbi_arena", 4096u, &arena) == RGDS_OK);
    assert(arena != NULL);
    assert(rgds_runtime_resource_count(ctx) == 1u);

    uintptr_t base_addr = (uintptr_t)rgds_arena_base(arena);
    assert(base_addr >= RGDS_LOW_ADDR_MIN);
    assert(base_addr + 4096u <= RGDS_LOW_ADDR_MAX);
    assert(rgds_arena_capacity(arena) == 4096u);
    assert(rgds_arena_used(arena) == 0u);
    assert(rgds_arena_remaining(arena) == 4096u);

    /* GBI word conversion on arena pointers */
    uint32_t w1 = 0u;
    assert(rgds_addr_to_gbi_word(rgds_arena_base(arena), &w1) == RGDS_OK);
    assert((uintptr_t)w1 == base_addr);

    void* roundtrip = NULL;
    assert(rgds_gbi_word_to_addr(w1, &roundtrip) == RGDS_OK);
    assert(roundtrip == rgds_arena_base(arena));

    /* Reject invalid GBI conversions (never blind truncation) */
    assert(rgds_addr_to_gbi_word(NULL, &w1) == RGDS_ERR_INVALID_ARG);
    assert(rgds_addr_to_gbi_word((const void*)(uintptr_t)0x0FFFFFFFu, &w1) == RGDS_ERR_INVALID_ARG);
    assert(rgds_addr_to_gbi_word((const void*)(uintptr_t)0x80000000u, &w1) == RGDS_ERR_INVALID_ARG);
    assert(rgds_addr_to_gbi_word((const void*)(uintptr_t)UINT64_C(0x100000000), &w1) == RGDS_ERR_INVALID_ARG);
    assert(rgds_addr_to_gbi_word((const void*)(uintptr_t)0x10000000u, &w1) == RGDS_OK);
    assert(w1 == 0x10000000u);
    assert(rgds_gbi_word_to_addr(0x0FFFFFFFu, &roundtrip) == RGDS_ERR_INVALID_ARG);
    assert(rgds_gbi_word_to_addr(0x80000000u, &roundtrip) == RGDS_ERR_INVALID_ARG);

    /* Sub-allocator alignment, overflow, OOM, interior-pointer checks */
    void* p0 = rgds_arena_alloc(arena, 12u, 0u);
    assert(p0 != NULL);
    assert(((uintptr_t)p0 & 7u) == 0u);

    void* p1 = rgds_arena_alloc(arena, 5u, 4u); /* rounded up to >= 8 */
    assert(p1 != NULL);
    assert(((uintptr_t)p1 & 7u) == 0u);

    void* p2 = rgds_arena_alloc(arena, 32u, 64u);
    assert(p2 != NULL);
    assert(((uintptr_t)p2 & 63u) == 0u);

    /* Non-power-of-two & zero-size rejection */
    void* bad_ptr = NULL;
    assert(rgds_arena_alloc_checked(arena, 16u, 3u, &bad_ptr) == RGDS_ERR_INVALID_ARG);
    assert(rgds_arena_alloc_checked(arena, 0u, 8u, &bad_ptr) == RGDS_ERR_INVALID_ARG);

    /* SIZE_MAX wrap protection & OOM */
    size_t used_before = rgds_arena_used(arena);
    assert(rgds_arena_alloc_checked(arena, SIZE_MAX, 8u, &bad_ptr) == RGDS_ERR_OOM);
    assert(rgds_arena_alloc_checked(arena, 8192u, 8u, &bad_ptr) == RGDS_ERR_OOM);
    assert(rgds_arena_used(arena) == used_before);

    /* Bounds & interior-pointer checks */
    assert(rgds_arena_contains(arena, p2, 32u));
    assert(rgds_arena_in_used_range(arena, p2, 32u));
    assert(!rgds_arena_contains(arena, (const uint8_t*)rgds_arena_base(arena) - 1, 1u));
    assert(!rgds_arena_contains(arena, rgds_arena_base(arena), 4097u));
    assert(!rgds_arena_contains(arena, p2, SIZE_MAX));
    assert(!rgds_arena_in_used_range(arena, (const uint8_t*)rgds_arena_base(arena) + used_before, 1u));

    /* Reset & standalone low-arena helper */
    rgds_arena_reset(arena);
    assert(rgds_arena_used(arena) == 0u);

    void* standalone = rgds_memory_alloc_low_arena(1024u, 256u);
    assert(standalone != NULL);
    assert(((uintptr_t)standalone & 255u) == 0u);
    assert(rgds_addr_to_gbi_word(standalone, &w1) == RGDS_OK);
    rgds_memory_free_low_arena(standalone);

    /* Typed address wrappers */
    rgds_seg_addr_t seg_addr = {0};
    assert(rgds_seg_addr_make(16u, 0u, &seg_addr) == RGDS_ERR_INVALID_ARG);
    assert(rgds_seg_addr_make(4u, 0x01000000u, &seg_addr) == RGDS_ERR_INVALID_ARG);
    assert(rgds_seg_addr_make(4u, 0x00001020u, &seg_addr) == RGDS_OK);
    assert(rgds_seg_addr_id(seg_addr) == 4u);
    assert(rgds_seg_addr_offset(seg_addr) == 0x00001020u);

    rgds_phys_addr_t phys_addr = {0};
    assert(rgds_phys_addr_make(0x10000000u, &phys_addr) == RGDS_ERR_INVALID_ARG);
    assert(rgds_phys_addr_make(0x00400000u, &phys_addr) == RGDS_OK);

    rgds_vrom_addr_t vrom_addr = {0};
    assert(rgds_vrom_addr_make(UINT64_C(0x12345678), &vrom_addr) == RGDS_OK);
    assert(vrom_addr.offset == UINT64_C(0x12345678));

    /* 16-entry N64 segment table */
    void* seg4_mem = rgds_arena_alloc(arena, 2048u, 16u);
    assert(seg4_mem != NULL);
    assert(rgds_seg_set(ctx, 16u, seg4_mem, 2048u) == RGDS_ERR_INVALID_ARG);
    assert(rgds_seg_set(ctx, 4u, seg4_mem, 2048u) == RGDS_OK);

    void* resolved = NULL;
    rgds_seg_addr_t seg4_ok = {0};
    assert(rgds_seg_addr_make(4u, 128u, &seg4_ok) == RGDS_OK);
    assert(rgds_seg_resolve(ctx, seg4_ok, 64u, &resolved) == RGDS_OK);
    assert(resolved == (uint8_t*)seg4_mem + 128u);
    assert(rgds_seg_resolve_word(ctx, 0x04000080u, 64u, &resolved) == RGDS_OK);
    assert(resolved == (uint8_t*)seg4_mem + 128u);

    /* Out-of-bounds & unmapped segment rejections */
    assert(rgds_seg_resolve_word(ctx, 0x04000800u, 1u, &resolved) == RGDS_ERR_INVALID_ARG);
    assert(rgds_seg_resolve_word(ctx, 0x05000000u, 4u, &resolved) == RGDS_ERR_BAD_STATE);
    assert(rgds_seg_clear(ctx, 4u) == RGDS_OK);
    assert(rgds_seg_resolve(ctx, seg4_ok, 4u, &resolved) == RGDS_ERR_BAD_STATE);

    /* Second arena left for LIFO cleanup on runtime_destroy */
    rgds_arena_t* arena2 = NULL;
    assert(rgds_arena_create(ctx, "arena2", 4096u, &arena2) == RGDS_OK);
    assert(rgds_runtime_resource_count(ctx) == 2u);

    rgds_memory_shutdown(ctx);
    rgds_runtime_destroy(ctx); /* LIFO cleans up arena2 then arena */
}

static void test_dma_and_vrom(void) {
    rgds_runtime_ctx_t* ctx = rgds_runtime_create();
    assert(ctx != NULL);

    assert(rgds_dma_vrom_init(NULL) == RGDS_ERR_INVALID_ARG);
    assert(rgds_dma_vrom_init(ctx) == RGDS_OK);
    assert(rgds_dma_vrom_init(ctx) == RGDS_ERR_ALREADY_INIT);

    static const uint8_t k_scene_bytes[32] = {
        0x10, 0x11, 0x12, 0x13, 0x14, 0x15, 0x16, 0x17,
        0x18, 0x19, 0x1A, 0x1B, 0x1C, 0x1D, 0x1E, 0x1F,
        0x20, 0x21, 0x22, 0x23, 0x24, 0x25, 0x26, 0x27,
        0x28, 0x29, 0x2A, 0x2B, 0x2C, 0x2D, 0x2E, 0x2F
    };

    /* Register reconstructed and unreconstructed VROM entries */
    rgds_vrom_entry_t table[2] = {
        {
            .name = "scene_01",
            .vrom_start = UINT64_C(0x00100000),
            .vrom_end = UINT64_C(0x00100020),
            .backing_ptr = k_scene_bytes,
            .reconstructed = true,
            .provenance_digest = UINT64_C(0xCAFEBABE12345678),
            .provenance_size = sizeof(k_scene_bytes)
        },
        {
            .name = "unreconstructed_actor",
            .vrom_start = UINT64_C(0x00200000),
            .vrom_end = UINT64_C(0x00200100),
            .backing_ptr = NULL,
            .reconstructed = false,
            .provenance_digest = 0u,
            .provenance_size = 0u
        }
    };
    assert(rgds_vrom_register_table(ctx, table, 2u) == RGDS_OK);
    assert(rgds_vrom_entry_count(ctx) == 2u);

    /* Reject overlapping & invalid VROM entries */
    rgds_vrom_entry_t overlap = {
        .name = "overlap",
        .vrom_start = UINT64_C(0x00100010),
        .vrom_end = UINT64_C(0x00100040),
        .backing_ptr = k_scene_bytes,
        .reconstructed = true,
        .provenance_digest = 1u,
        .provenance_size = 0x30u
    };
    assert(rgds_vrom_register_entry(ctx, &overlap) == RGDS_ERR_INVALID_ARG);

    rgds_vrom_entry_t bad_prov = {
        .name = "bad_prov",
        .vrom_start = UINT64_C(0x00300000),
        .vrom_end = UINT64_C(0x00300020),
        .backing_ptr = k_scene_bytes,
        .reconstructed = true,
        .provenance_digest = 1u,
        .provenance_size = 16u /* mismatch */
    };
    assert(rgds_vrom_register_entry(ctx, &bad_prov) == RGDS_ERR_INVALID_ARG);

    /* Positive VROM resolve & read */
    const void* ptr = NULL;
    assert(rgds_vrom_resolve(ctx, UINT64_C(0x00100000), 16u, 8u, &ptr) == RGDS_OK);
    assert(ptr == k_scene_bytes);

    /* Negative VROM resolve: unaligned, missing, overflow, unreconstructed */
    assert(rgds_vrom_resolve(ctx, UINT64_C(0x00100004), 8u, 8u, &ptr) == RGDS_ERR_INVALID_ARG);
    assert(rgds_vrom_resolve(ctx, UINT64_C(0x00100010), 32u, 4u, &ptr) == RGDS_ERR_INVALID_ARG);
    assert(rgds_vrom_resolve(ctx, UINT64_MAX - 4u, 16u, 4u, &ptr) == RGDS_ERR_INVALID_ARG);
    assert(rgds_vrom_resolve(ctx, UINT64_C(0x00200000), 16u, 4u, &ptr) == RGDS_ERR_UNIMPLEMENTED);

    /* Unreconstructed VROM read must fail & never fabricate content */
    uint8_t buf[16];
    memset(buf, 0xA5, sizeof(buf));
    assert(rgds_vrom_read(ctx, UINT64_C(0x00200000), buf, sizeof(buf)) == RGDS_ERR_UNIMPLEMENTED);
    for (size_t i = 0u; i < sizeof(buf); ++i) {
        assert(buf[i] == 0xA5u);
    }

    /* P2.3 reconstructor hook binding */
    mock_reconstructor_ctx_t rctx = {.calls = 0u, .fill_byte = 0x5Au};
    assert(rgds_vrom_bind_reconstructor(ctx, mock_vrom_reconstruct, &rctx) == RGDS_OK);
    assert(rgds_vrom_read(ctx, UINT64_C(0x00200000), buf, sizeof(buf)) == RGDS_OK);
    assert(rctx.calls == 1u);
    for (size_t i = 0u; i < sizeof(buf); ++i) {
        assert(buf[i] == 0x5Au);
    }
    assert(rgds_vrom_bind_reconstructor(ctx, NULL, NULL) == RGDS_OK);
    assert(rgds_vrom_read(ctx, UINT64_C(0x00200000), buf, sizeof(buf)) == RGDS_ERR_UNIMPLEMENTED);

    /* Overlay statics snapshot & reset */
    uint8_t ovl_data[8] = {1u, 2u, 3u, 4u, 5u, 6u, 7u, 8u};
    uint8_t ovl_bss[8] = {0u};
    const uintptr_t ovl_key = (uintptr_t)0x00400000u;
    rgds_overlay_static_entry_t ovl = {
        .key = ovl_key,
        .name = "ovl_player",
        .vrom_start = UINT64_C(0x00400000),
        .vrom_end = UINT64_C(0x00401000),
        .data_ptr = ovl_data,
        .data_size = sizeof(ovl_data),
        .bss_ptr = ovl_bss,
        .bss_size = sizeof(ovl_bss)
    };
    assert(rgds_overlay_statics_register(ctx, &ovl) == RGDS_OK);
    assert(rgds_overlay_statics_count(ctx) == 1u);

    /* Mutate and re-register: must NOT overwrite clean snapshot */
    memset(ovl_data, 0x55, sizeof(ovl_data));
    memset(ovl_bss, 0x77, sizeof(ovl_bss));
    assert(rgds_overlay_statics_register(ctx, &ovl) == RGDS_OK);
    assert(rgds_overlay_statics_reset(ctx, ovl_key) == RGDS_OK);
    for (size_t i = 0u; i < sizeof(ovl_data); ++i) {
        assert(ovl_data[i] == (uint8_t)(i + 1u));
        assert(ovl_bss[i] == 0u);
    }
    assert(rgds_overlay_statics_reset(ctx, (uintptr_t)0x99999999u) == RGDS_ERR_INVALID_ARG);

    /* DMA transfer + completion notification */
    mock_dma_queue_t q = {0};
    uint32_t notify_calls = 0u;
    assert(rgds_dma_transfer(ctx, UINT64_C(0x00100008), buf, 16u, &q, 0x1122u) == RGDS_ERR_BAD_STATE);

    assert(rgds_dma_set_notify_callback(ctx, mock_dma_notify, &notify_calls) == RGDS_OK);
    assert(rgds_dma_transfer(ctx, UINT64_C(0x00100008), buf, 16u, &q, 0x1122u) == RGDS_OK);
    assert(memcmp(buf, k_scene_bytes + 8, 16u) == 0);
    assert(notify_calls == 1u);
    assert(q.count == 1u);
    assert(q.msgs[0] == 0x1122u);

    /* Failed DMA must NOT post completion */
    assert(rgds_dma_transfer(ctx, UINT64_C(0x00200000), buf, 16u, &q, 0x3344u) == RGDS_ERR_UNIMPLEMENTED);
    assert(notify_calls == 1u);
    assert(q.count == 1u);

    /* Queue-full / callback failure propagates error */
    q.fail_next = 1;
    assert(rgds_dma_transfer(ctx, UINT64_C(0x00100000), buf, 8u, &q, 0x5566u) == RGDS_ERR_SUBSYSTEM_FAIL);
    assert(notify_calls == 2u);

    rgds_dma_vrom_shutdown(ctx);
    rgds_runtime_destroy(ctx);
}

int main(void) {
    test_memory_and_addressing();
    test_dma_and_vrom();
    printf("test_p2_2_memory_dma: ALL PASSED\n");
    return 0;
}
