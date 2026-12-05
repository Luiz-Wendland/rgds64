#include "rgds_memory.h"
#include "rgds_recon_gfx.h"
#include "rgds_runtime.h"

#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

typedef struct test_seg_resolver_ctx_s {
    rgds_runtime_ctx_t* rt;
    bool inject_high_ptr;
    bool inject_low_ptr;
} test_seg_resolver_ctx_t;

static rgds_status_t test_resolve_segment(
    void* user_ctx,
    uint32_t seg_addr,
    void** out_ptr) {
    test_seg_resolver_ctx_t* ctx = (test_seg_resolver_ctx_t*)user_ctx;
    if (ctx == NULL || out_ptr == NULL) {
        return RGDS_ERR_INVALID_ARG;
    }
    if (ctx->inject_high_ptr) {
        *out_ptr = (void*)(uintptr_t)UINT64_C(0x80000000);
        return RGDS_OK;
    }
    if (ctx->inject_low_ptr) {
        *out_ptr = (void*)(uintptr_t)UINT64_C(0x0FFFFFF0);
        return RGDS_OK;
    }
    return rgds_seg_resolve_word(ctx->rt, seg_addr, 8u, out_ptr);
}

static void put_be32(uint8_t* p, uint32_t v) {
    p[0] = (uint8_t)((v >> 24) & 0xFFu);
    p[1] = (uint8_t)((v >> 16) & 0xFFu);
    p[2] = (uint8_t)((v >> 8) & 0xFFu);
    p[3] = (uint8_t)(v & 0xFFu);
}

static void test_textures_and_tlut(rgds_arena_t* arena) {
    /* 1. RGBA16 (16-bit swap) with align 8 (offset=0, size=8) */
    const uint8_t rgba16_be[8] = {0x12, 0x34, 0xAB, 0xCD, 0x80, 0x01, 0xFE, 0xDC};
    void* dst_rgba16 = rgds_arena_alloc(arena, 8u, 8u);
    assert(dst_rgba16 != NULL);

    rgds_gfx_texture_desc_t d16 = {
        .format = RGDS_TEX_FMT_RGBA16,
        .offset = 0u,
        .size_bytes = 8u,
        .has_tlut = false
    };
    size_t written = 0u;
    size_t align = 0u;
    assert(rgds_gfx_reconstruct_texture(&d16, rgba16_be, sizeof(rgba16_be), dst_rgba16, 8u, &written, &align) == RGDS_OK);
    assert(written == 8u);
    assert(align == 8u);

    uint16_t words16[4];
    memcpy(words16, dst_rgba16, sizeof(words16));
    assert(words16[0] == 0x1234u);
    assert(words16[1] == 0xABCDu);
    assert(words16[2] == 0x8001u);
    assert(words16[3] == 0xFEDCu);

    /* 2. IA16 (16-bit swap) with align 4 (offset=4, size=4) */
    const uint8_t ia16_be[4] = {0xFF, 0x00, 0x01, 0x7F};
    uint16_t dst_ia16[2] = {0};
    rgds_gfx_texture_desc_t dia16 = {
        .format = RGDS_TEX_FMT_IA16,
        .offset = 4u,
        .size_bytes = 4u,
        .has_tlut = false
    };
    assert(rgds_gfx_reconstruct_texture(&dia16, ia16_be, sizeof(ia16_be), dst_ia16, sizeof(dst_ia16), &written, &align) == RGDS_OK);
    assert(written == 4u);
    assert(align == 4u);
    assert(dst_ia16[0] == 0xFF00u);
    assert(dst_ia16[1] == 0x017Fu);

    /* 3. RGBA32 (32-bit swap) */
    const uint8_t rgba32_be[8] = {0x11, 0x22, 0x33, 0x44, 0xDE, 0xAD, 0xBE, 0xEF};
    void* dst_rgba32 = rgds_arena_alloc(arena, 8u, 8u);
    assert(dst_rgba32 != NULL);

    rgds_gfx_texture_desc_t d32 = {
        .format = RGDS_TEX_FMT_RGBA32,
        .offset = 16u,
        .size_bytes = 8u,
        .has_tlut = false
    };
    assert(rgds_gfx_reconstruct_texture(&d32, rgba32_be, sizeof(rgba32_be), dst_rgba32, 8u, &written, &align) == RGDS_OK);
    assert(written == 8u);
    assert(align == 8u);

    uint32_t words32[2];
    memcpy(words32, dst_rgba32, sizeof(words32));
    assert(words32[0] == 0x11223344u);
    assert(words32[1] == 0xDEADBEEFu);

    /* 4. CI4 / CI8 missing-TLUT rejection & positive control */
    const uint8_t ci_raw[8] = {0x10, 0x32, 0x54, 0x76, 0x98, 0xBA, 0xDC, 0xFE};
    uint8_t dst_ci[8] = {0};

    rgds_gfx_texture_desc_t dci4_bad = {
        .format = RGDS_TEX_FMT_CI4,
        .offset = 0u,
        .size_bytes = 8u,
        .has_tlut = false
    };
    assert(rgds_gfx_reconstruct_texture(&dci4_bad, ci_raw, sizeof(ci_raw), dst_ci, sizeof(dst_ci), NULL, NULL) == RGDS_ERR_BAD_STATE);

    rgds_gfx_texture_desc_t dci8_bad = {
        .format = RGDS_TEX_FMT_CI8,
        .offset = 0u,
        .size_bytes = 8u,
        .has_tlut = false
    };
    assert(rgds_gfx_reconstruct_texture(&dci8_bad, ci_raw, sizeof(ci_raw), dst_ci, sizeof(dst_ci), NULL, NULL) == RGDS_ERR_BAD_STATE);

    rgds_gfx_texture_desc_t dci8_ok = dci8_bad;
    dci8_ok.has_tlut = true;
    assert(rgds_gfx_reconstruct_texture(&dci8_ok, ci_raw, sizeof(ci_raw), dst_ci, sizeof(dst_ci), &written, &align) == RGDS_OK);
    assert(written == 8u);
    assert(align == 8u);
    assert(memcmp(dst_ci, ci_raw, sizeof(ci_raw)) == 0);

    /* 5. Raw byte formats (i4, i8, ia4, ia8) & unaligned rejection */
    const uint8_t raw_i4[4] = {0xA1, 0xB2, 0xC3, 0xD4};
    uint8_t dst_i4[4] = {0};
    rgds_gfx_texture_desc_t di4 = {
        .format = RGDS_TEX_FMT_I4,
        .offset = 4u,
        .size_bytes = 4u,
        .has_tlut = false
    };
    assert(rgds_gfx_reconstruct_texture(&di4, raw_i4, sizeof(raw_i4), dst_i4, sizeof(dst_i4), &written, &align) == RGDS_OK);
    assert(align == 4u);
    assert(memcmp(dst_i4, raw_i4, 4u) == 0);

    rgds_gfx_texture_desc_t dunaligned = {
        .format = RGDS_TEX_FMT_I8,
        .offset = 2u,
        .size_bytes = 4u,
        .has_tlut = false
    };
    assert(rgds_gfx_reconstruct_texture(&dunaligned, raw_i4, sizeof(raw_i4), dst_i4, sizeof(dst_i4), NULL, NULL) == RGDS_ERR_INVALID_ARG);
}

static void test_vtx_and_mtx(rgds_arena_t* arena) {
    /* Vtx golden words: >hhhHhhBBBB -> <hhhHhhBBBB */
    /* x=-10 (0xFFF6), y=256 (0x0100), z=1024 (0x0400), flag=0x1234, s=-32 (0xFFE0), t=512 (0x0200), rgba=(0xAA,0xBB,0xCC,0xFF) */
    const uint8_t vtx_be[16] = {
        0xFF, 0xF6,
        0x01, 0x00,
        0x04, 0x00,
        0x12, 0x34,
        0xFF, 0xE0,
        0x02, 0x00,
        0xAA, 0xBB, 0xCC, 0xFF
    };

    rgds_n64_vtx_t* vtx_out = (rgds_n64_vtx_t*)rgds_arena_alloc(arena, 16u, RGDS_GFX_VTX_ALIGN);
    assert(vtx_out != NULL);

    size_t count = 0u;
    assert(rgds_gfx_reconstruct_vtx(vtx_be, sizeof(vtx_be), vtx_out, 16u, &count) == RGDS_OK);
    assert(count == 1u);
    assert(vtx_out->x == -10);
    assert(vtx_out->y == 256);
    assert(vtx_out->z == 1024);
    assert(vtx_out->flag == 0x1234u);
    assert(vtx_out->s == -32);
    assert(vtx_out->t == 512);
    assert(vtx_out->r == 0xAAu);
    assert(vtx_out->g == 0xBBu);
    assert(vtx_out->b == 0xCCu);
    assert(vtx_out->a == 0xFFu);

    /* Negative controls for Vtx */
    assert(rgds_gfx_reconstruct_vtx(vtx_be, 12u, vtx_out, 16u, NULL) == RGDS_ERR_INVALID_ARG);
    assert(rgds_gfx_reconstruct_vtx(vtx_be, 16u, vtx_out, 8u, NULL) == RGDS_ERR_RESOURCE_LIMIT);

    /* Mtx golden words: >16I -> <16I */
    uint8_t mtx_be[64];
    for (uint32_t i = 0u; i < 16u; ++i) {
        put_be32(mtx_be + i * 4u, 0x10000000u + (i * 0x01020304u));
    }
    rgds_n64_mtx_t* mtx_out = (rgds_n64_mtx_t*)rgds_arena_alloc(arena, 64u, RGDS_GFX_MTX_ALIGN);
    assert(mtx_out != NULL);

    assert(rgds_gfx_reconstruct_mtx(mtx_be, sizeof(mtx_be), mtx_out, 64u, &count) == RGDS_OK);
    assert(count == 1u);
    for (uint32_t i = 0u; i < 16u; ++i) {
        assert(mtx_out->words[i] == (0x10000000u + (i * 0x01020304u)));
    }

    /* Negative controls for Mtx */
    assert(rgds_gfx_reconstruct_mtx(mtx_be, 32u, mtx_out, 64u, NULL) == RGDS_ERR_INVALID_ARG);
    assert(rgds_gfx_reconstruct_mtx(mtx_be, 64u, mtx_out, 32u, NULL) == RGDS_ERR_RESOURCE_LIMIT);
}

static void test_dlist_reconstruction(rgds_runtime_ctx_t* rt, rgds_arena_t* arena) {
    /* Map segments 0x04, 0x05, 0x06 into the low-address arena [0x10000000, 0x80000000) */
    void* seg4 = rgds_arena_alloc(arena, 256u, 8u);
    void* seg5 = rgds_arena_alloc(arena, 256u, 8u);
    void* seg6 = rgds_arena_alloc(arena, 256u, 8u);
    assert(seg4 != NULL && seg5 != NULL && seg6 != NULL);

    assert(rgds_seg_set(rt, 0x04u, seg4, 256u) == RGDS_OK);
    assert(rgds_seg_set(rt, 0x05u, seg5, 256u) == RGDS_OK);
    assert(rgds_seg_set(rt, 0x06u, seg6, 256u) == RGDS_OK);

    /* Build a real BE display list with G_VTX, G_MTX, G_SETTIMG, G_DL, non-relocated cmd, G_ENDDL, plus trailing garbage */
    uint8_t dl_be[7 * 8];
    put_be32(dl_be + 0u, 0x01001000u);  /* G_VTX */
    put_be32(dl_be + 4u, 0x06000020u);  /* seg 0x06 + 0x20 */
    put_be32(dl_be + 8u, 0xDA380000u);  /* G_MTX */
    put_be32(dl_be + 12u, 0x04000040u); /* seg 0x04 + 0x40 */
    put_be32(dl_be + 16u, 0xFD100000u); /* G_SETTIMG */
    put_be32(dl_be + 20u, 0x05000080u); /* seg 0x05 + 0x80 */
    put_be32(dl_be + 24u, 0xDE000000u); /* G_DL */
    put_be32(dl_be + 28u, 0x060000A0u); /* seg 0x06 + 0xA0 */
    put_be32(dl_be + 32u, 0xFC123456u); /* G_SETCOMBINE (non-relocated) */
    put_be32(dl_be + 36u, 0x04000010u); /* looks like seg 0x04, must NOT relocate */
    put_be32(dl_be + 40u, 0xDF000000u); /* G_ENDDL */
    put_be32(dl_be + 44u, 0x00000000u);
    put_be32(dl_be + 48u, 0xDEADBEEFu); /* trailing bytes after G_ENDDL (ignored) */
    put_be32(dl_be + 52u, 0xCAFEBABEu);

    rgds_n64_gfx_t* dl_out = (rgds_n64_gfx_t*)rgds_arena_alloc(arena, sizeof(dl_be), RGDS_GFX_DLIST_ALIGN);
    assert(dl_out != NULL);

    test_seg_resolver_ctx_t rctx = {.rt = rt, .inject_high_ptr = false, .inject_low_ptr = false};
    size_t bytes_written = 0u;
    size_t reloc_count = 0u;
    assert(rgds_gfx_reconstruct_dlist(
               dl_be,
               sizeof(dl_be),
               dl_out,
               sizeof(dl_be),
               test_resolve_segment,
               &rctx,
               &bytes_written,
               &reloc_count) == RGDS_OK);

    /* Must terminate at G_ENDDL (6 commands = 48 bytes), not 56 bytes */
    assert(bytes_written == 48u);
    assert(reloc_count == 4u);

    assert(dl_out[0].w0 == 0x01001000u);
    assert(dl_out[0].w1 == (uint32_t)((uintptr_t)seg6 + 0x20u));
    assert(dl_out[0].w1 >= RGDS_LOW_ADDR_MIN && dl_out[0].w1 < RGDS_LOW_ADDR_MAX);

    assert(dl_out[1].w0 == 0xDA380000u);
    assert(dl_out[1].w1 == (uint32_t)((uintptr_t)seg4 + 0x40u));

    assert(dl_out[2].w0 == 0xFD100000u);
    assert(dl_out[2].w1 == (uint32_t)((uintptr_t)seg5 + 0x80u));

    assert(dl_out[3].w0 == 0xDE000000u);
    assert(dl_out[3].w1 == (uint32_t)((uintptr_t)seg6 + 0xA0u));

    assert(dl_out[4].w0 == 0xFC123456u);
    assert(dl_out[4].w1 == 0x04000010u); /* untouched */

    assert(dl_out[5].w0 == 0xDF000000u);
    assert(dl_out[5].w1 == 0x00000000u);

    /* Negative control 1: unterminated DL (stop before G_ENDDL) */
    assert(rgds_gfx_reconstruct_dlist(
               dl_be,
               40u,
               dl_out,
               sizeof(dl_be),
               test_resolve_segment,
               &rctx,
               NULL,
               NULL) == RGDS_ERR_BAD_STATE);

    /* Negative control 2: truncated trailing command (not a multiple of 8, no G_ENDDL) */
    assert(rgds_gfx_reconstruct_dlist(
               dl_be,
               44u,
               dl_out,
               sizeof(dl_be),
               test_resolve_segment,
               &rctx,
               NULL,
               NULL) == RGDS_ERR_BAD_STATE);

    /* Negative control 3: unresolved segment (segment 0x07 is not mapped) */
    uint8_t dl_unres[16];
    put_be32(dl_unres + 0u, 0xDE000000u);
    put_be32(dl_unres + 4u, 0x07000010u);
    put_be32(dl_unres + 8u, 0xDF000000u);
    put_be32(dl_unres + 12u, 0x00000000u);
    assert(rgds_gfx_reconstruct_dlist(
               dl_unres,
               sizeof(dl_unres),
               dl_out,
               sizeof(dl_be),
               test_resolve_segment,
               &rctx,
               NULL,
               NULL) == RGDS_ERR_BAD_STATE);

    /* Negative control 4: resolved pointer >= 0x80000000 rejected */
    rctx.inject_high_ptr = true;
    assert(rgds_gfx_reconstruct_dlist(
               dl_be,
               sizeof(dl_be),
               dl_out,
               sizeof(dl_be),
               test_resolve_segment,
               &rctx,
               NULL,
               NULL) == RGDS_ERR_INVALID_ARG);

    /* Negative control 5: resolved pointer < 0x10000000 rejected */
    rctx.inject_high_ptr = false;
    rctx.inject_low_ptr = true;
    assert(rgds_gfx_reconstruct_dlist(
               dl_be,
               sizeof(dl_be),
               dl_out,
               sizeof(dl_be),
               test_resolve_segment,
               &rctx,
               NULL,
               NULL) == RGDS_ERR_INVALID_ARG);
}

int main(void) {
    rgds_runtime_ctx_t* rt = rgds_runtime_create();
    assert(rt != NULL);
    assert(rgds_memory_init(rt) == RGDS_OK);

    rgds_arena_t* arena = NULL;
    assert(rgds_arena_create(rt, "p2_3_gfx_arena", 65536u, &arena) == RGDS_OK);
    assert(arena != NULL);

    uintptr_t base = (uintptr_t)rgds_arena_base(arena);
    assert(base >= RGDS_LOW_ADDR_MIN && base + 65536u <= RGDS_LOW_ADDR_MAX);

    test_textures_and_tlut(arena);
    test_vtx_and_mtx(arena);
    test_dlist_reconstruction(rt, arena);

    rgds_memory_shutdown(rt);
    rgds_runtime_destroy(rt);

    printf("test_p2_3_recon_gfx PASS\n");
    return 0;
}
