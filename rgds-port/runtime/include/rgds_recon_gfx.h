#ifndef RGDS_RECON_GFX_H
#define RGDS_RECON_GFX_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "rgds_runtime_abi.h"

#ifdef __cplusplus
extern "C" {
#endif

#define RGDS_GFX_VTX_SIZE 16u
#define RGDS_GFX_VTX_ALIGN 8u
#define RGDS_GFX_MTX_SIZE 64u
#define RGDS_GFX_MTX_ALIGN 8u
#define RGDS_GFX_CMD_SIZE 8u
#define RGDS_GFX_DLIST_ALIGN 8u

/* N64 F3DEX2 / GBI command opcodes relevant to segmented relocation & termination */
#define RGDS_GBI_G_VTX     UINT8_C(0x01)
#define RGDS_GBI_G_MTX     UINT8_C(0xDA)
#define RGDS_GBI_G_DL      UINT8_C(0xDE)
#define RGDS_GBI_G_ENDDL   UINT8_C(0xDF)
#define RGDS_GBI_G_SETTIMG UINT8_C(0xFD)

typedef enum rgds_gfx_tex_fmt_e {
    RGDS_TEX_FMT_RGBA16 = 0,
    RGDS_TEX_FMT_RGBA32 = 1,
    RGDS_TEX_FMT_CI4 = 2,
    RGDS_TEX_FMT_CI8 = 3,
    RGDS_TEX_FMT_IA4 = 4,
    RGDS_TEX_FMT_IA8 = 5,
    RGDS_TEX_FMT_IA16 = 6,
    RGDS_TEX_FMT_I4 = 7,
    RGDS_TEX_FMT_I8 = 8
} rgds_gfx_tex_fmt_t;

typedef struct rgds_gfx_texture_desc_s {
    rgds_gfx_tex_fmt_t format;
    uint32_t offset;
    size_t size_bytes;
    bool has_tlut;
} rgds_gfx_texture_desc_t;

/* Native ARM64 LE Vtx (16B, align 8): <hhhHhhBBBB */
typedef struct rgds_n64_vtx_s {
    int16_t x;
    int16_t y;
    int16_t z;
    uint16_t flag;
    int16_t s;
    int16_t t;
    uint8_t r;
    uint8_t g;
    uint8_t b;
    uint8_t a;
} rgds_n64_vtx_t;

/* Native ARM64 LE Mtx (64B, align 8): <16I (s15.16) */
typedef struct rgds_n64_mtx_s {
    uint32_t words[16];
} rgds_n64_mtx_t;

/* Native ARM64 LE Gfx command (8B, align 8): <II */
typedef struct rgds_n64_gfx_s {
    uint32_t w0;
    uint32_t w1;
} rgds_n64_gfx_t;

#if defined(__STDC_VERSION__) && __STDC_VERSION__ >= 201112L
_Static_assert(sizeof(rgds_n64_vtx_t) == RGDS_GFX_VTX_SIZE, "rgds_n64_vtx_t must be 16 bytes");
_Static_assert(sizeof(rgds_n64_mtx_t) == RGDS_GFX_MTX_SIZE, "rgds_n64_mtx_t must be 64 bytes");
_Static_assert(sizeof(rgds_n64_gfx_t) == RGDS_GFX_CMD_SIZE, "rgds_n64_gfx_t must be 8 bytes");
#endif

/*
 * Callback invoked by rgds_gfx_reconstruct_dlist for segmented references
 * ((w1 >> 24) in 0x01..0x0F) on G_VTX, G_DL, G_MTX, G_SETTIMG.
 * Must return RGDS_OK and set *out_ptr to a native pointer in [0x10000000, 0x80000000).
 */
typedef rgds_status_t (*rgds_gfx_seg_resolve_fn)(
    void* user_ctx,
    uint32_t seg_addr,
    void** out_ptr);

/* For donor-generated u64/u32 arrays: 8 if both offset and size are 8-aligned,
 * otherwise 4. All texel formats use this storage word width; destination
 * must be word-aligned. This is not a logical-order decoded texel buffer. */
size_t rgds_gfx_texture_align(uint32_t offset, size_t size_bytes);

rgds_status_t rgds_gfx_reconstruct_texture(
    const rgds_gfx_texture_desc_t* desc,
    const void* src,
    size_t src_bytes,
    void* dst,
    size_t dst_capacity,
    size_t* out_bytes_written,
    size_t* out_align);

rgds_status_t rgds_gfx_reconstruct_vtx(
    const void* src,
    size_t src_bytes,
    void* dst,
    size_t dst_capacity,
    size_t* out_count);

rgds_status_t rgds_gfx_reconstruct_mtx(
    const void* src,
    size_t src_bytes,
    void* dst,
    size_t dst_capacity,
    size_t* out_count);

rgds_status_t rgds_gfx_reconstruct_dlist(
    const void* src,
    size_t max_src_bytes,
    void* dst,
    size_t dst_capacity,
    rgds_gfx_seg_resolve_fn resolver,
    void* user_ctx,
    size_t* out_bytes_written,
    size_t* out_reloc_count);

#ifdef __cplusplus
}
#endif

#endif /* RGDS_RECON_GFX_H */
