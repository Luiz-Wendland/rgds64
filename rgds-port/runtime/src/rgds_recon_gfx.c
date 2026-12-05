#include "rgds_recon_gfx.h"
#include "rgds_memory.h"

#include <string.h>

static uint16_t rgds_read_be16(const uint8_t* p) {
    return (uint16_t)(((uint16_t)p[0] << 8) | (uint16_t)p[1]);
}

static uint32_t rgds_read_be32(const uint8_t* p) {
    return ((uint32_t)p[0] << 24) |
           ((uint32_t)p[1] << 16) |
           ((uint32_t)p[2] << 8) |
           (uint32_t)p[3];
}

static void rgds_write_u16(uint8_t* p, uint16_t v) {
    memcpy(p, &v, sizeof(v));
}

static void rgds_write_i16(uint8_t* p, int16_t v) {
    memcpy(p, &v, sizeof(v));
}

static void rgds_write_u32(uint8_t* p, uint32_t v) {
    memcpy(p, &v, sizeof(v));
}

static int16_t rgds_u16_to_s16(uint16_t u) {
    int16_t s = 0;
    memcpy(&s, &u, sizeof(s));
    return s;
}

static bool rgds_gbi_op_has_seg_ptr(uint8_t op) {
    return op == RGDS_GBI_G_VTX ||
           op == RGDS_GBI_G_MTX ||
           op == RGDS_GBI_G_DL ||
           op == RGDS_GBI_G_SETTIMG;
}

size_t rgds_gfx_texture_align(uint32_t offset, size_t size_bytes) {
    if ((size_bytes % 8u) == 0u && (offset % 8u) == 0u) {
        return 8u;
    }
    return 4u;
}

rgds_status_t rgds_gfx_reconstruct_texture(
    const rgds_gfx_texture_desc_t* desc,
    const void* src,
    size_t src_bytes,
    void* dst,
    size_t dst_capacity,
    size_t* out_bytes_written,
    size_t* out_align) {
    if (desc == NULL || src == NULL || dst == NULL || desc->size_bytes == 0u) {
        return RGDS_ERR_INVALID_ARG;
    }
    if (src_bytes < desc->size_bytes) {
        return RGDS_ERR_INVALID_ARG;
    }
    if (dst_capacity < desc->size_bytes) {
        return RGDS_ERR_RESOURCE_LIMIT;
    }

    size_t align = rgds_gfx_texture_align(desc->offset, desc->size_bytes);
    if ((desc->size_bytes % align) != 0u || ((size_t)desc->offset % align) != 0u) {
        return RGDS_ERR_INVALID_ARG;
    }

    const uint8_t* s = (const uint8_t*)src;
    uint8_t* d = (uint8_t*)dst;

    switch (desc->format) {
        case RGDS_TEX_FMT_RGBA16:
        case RGDS_TEX_FMT_IA16: {
            if ((desc->size_bytes % 2u) != 0u) {
                return RGDS_ERR_INVALID_ARG;
            }
            for (size_t i = 0u; i < desc->size_bytes; i += 2u) {
                uint16_t w = rgds_read_be16(s + i);
                rgds_write_u16(d + i, w);
            }
            break;
        }
        case RGDS_TEX_FMT_RGBA32: {
            if ((desc->size_bytes % 4u) != 0u) {
                return RGDS_ERR_INVALID_ARG;
            }
            for (size_t i = 0u; i < desc->size_bytes; i += 4u) {
                uint32_t w = rgds_read_be32(s + i);
                rgds_write_u32(d + i, w);
            }
            break;
        }
        case RGDS_TEX_FMT_CI4:
        case RGDS_TEX_FMT_CI8: {
            if (!desc->has_tlut) {
                return RGDS_ERR_BAD_STATE;
            }
            memmove(d, s, desc->size_bytes);
            break;
        }
        case RGDS_TEX_FMT_IA4:
        case RGDS_TEX_FMT_IA8:
        case RGDS_TEX_FMT_I4:
        case RGDS_TEX_FMT_I8: {
            memmove(d, s, desc->size_bytes);
            break;
        }
        default:
            return RGDS_ERR_INVALID_ARG;
    }

    if (out_bytes_written != NULL) {
        *out_bytes_written = desc->size_bytes;
    }
    if (out_align != NULL) {
        *out_align = align;
    }
    return RGDS_OK;
}

rgds_status_t rgds_gfx_reconstruct_vtx(
    const void* src,
    size_t src_bytes,
    void* dst,
    size_t dst_capacity,
    size_t* out_count) {
    if (src == NULL || dst == NULL || src_bytes == 0u || (src_bytes % RGDS_GFX_VTX_SIZE) != 0u) {
        return RGDS_ERR_INVALID_ARG;
    }
    if (dst_capacity < src_bytes) {
        return RGDS_ERR_RESOURCE_LIMIT;
    }

    const uint8_t* s = (const uint8_t*)src;
    uint8_t* d = (uint8_t*)dst;
    size_t count = src_bytes / RGDS_GFX_VTX_SIZE;

    for (size_t i = 0u; i < count; ++i) {
        size_t off = i * RGDS_GFX_VTX_SIZE;
        int16_t x = rgds_u16_to_s16(rgds_read_be16(s + off + 0u));
        int16_t y = rgds_u16_to_s16(rgds_read_be16(s + off + 2u));
        int16_t z = rgds_u16_to_s16(rgds_read_be16(s + off + 4u));
        uint16_t flag = rgds_read_be16(s + off + 6u);
        int16_t tc_s = rgds_u16_to_s16(rgds_read_be16(s + off + 8u));
        int16_t tc_t = rgds_u16_to_s16(rgds_read_be16(s + off + 10u));
        uint8_t r = s[off + 12u];
        uint8_t g = s[off + 13u];
        uint8_t b = s[off + 14u];
        uint8_t a = s[off + 15u];

        rgds_write_i16(d + off + 0u, x);
        rgds_write_i16(d + off + 2u, y);
        rgds_write_i16(d + off + 4u, z);
        rgds_write_u16(d + off + 6u, flag);
        rgds_write_i16(d + off + 8u, tc_s);
        rgds_write_i16(d + off + 10u, tc_t);
        d[off + 12u] = r;
        d[off + 13u] = g;
        d[off + 14u] = b;
        d[off + 15u] = a;
    }

    if (out_count != NULL) {
        *out_count = count;
    }
    return RGDS_OK;
}

rgds_status_t rgds_gfx_reconstruct_mtx(
    const void* src,
    size_t src_bytes,
    void* dst,
    size_t dst_capacity,
    size_t* out_count) {
    if (src == NULL || dst == NULL || src_bytes == 0u || (src_bytes % RGDS_GFX_MTX_SIZE) != 0u) {
        return RGDS_ERR_INVALID_ARG;
    }
    if (dst_capacity < src_bytes) {
        return RGDS_ERR_RESOURCE_LIMIT;
    }

    const uint8_t* s = (const uint8_t*)src;
    uint8_t* d = (uint8_t*)dst;
    size_t word_count = src_bytes / 4u;

    for (size_t i = 0u; i < word_count; ++i) {
        uint32_t w = rgds_read_be32(s + i * 4u);
        rgds_write_u32(d + i * 4u, w);
    }

    if (out_count != NULL) {
        *out_count = src_bytes / RGDS_GFX_MTX_SIZE;
    }
    return RGDS_OK;
}

rgds_status_t rgds_gfx_reconstruct_dlist(
    const void* src,
    size_t max_src_bytes,
    void* dst,
    size_t dst_capacity,
    rgds_gfx_seg_resolve_fn resolver,
    void* user_ctx,
    size_t* out_bytes_written,
    size_t* out_reloc_count) {
    if (src == NULL || dst == NULL || max_src_bytes < RGDS_GFX_CMD_SIZE) {
        return RGDS_ERR_INVALID_ARG;
    }

    const uint8_t* s = (const uint8_t*)src;
    uint8_t* d = (uint8_t*)dst;
    size_t pos = 0u;
    size_t relocs = 0u;

    while (pos + RGDS_GFX_CMD_SIZE <= max_src_bytes) {
        if (pos + RGDS_GFX_CMD_SIZE > dst_capacity) {
            return RGDS_ERR_RESOURCE_LIMIT;
        }

        uint32_t w0 = rgds_read_be32(s + pos);
        uint32_t w1 = rgds_read_be32(s + pos + 4u);
        uint8_t op = (uint8_t)((w0 >> 24) & 0xFFu);

        if (rgds_gbi_op_has_seg_ptr(op)) {
            uint8_t seg_id = (uint8_t)((w1 >> 24) & 0xFFu);
            if (seg_id >= 0x01u && seg_id <= 0x0Fu) {
                if (resolver == NULL) {
                    return RGDS_ERR_INVALID_ARG;
                }
                void* resolved = NULL;
                rgds_status_t st = resolver(user_ctx, w1, &resolved);
                if (st != RGDS_OK) {
                    return st;
                }
                uint32_t reloc_w1 = 0u;
                st = rgds_addr_to_gbi_word(resolved, &reloc_w1);
                if (st != RGDS_OK) {
                    return st;
                }
                w1 = reloc_w1;
                relocs++;
            }
        }

        rgds_write_u32(d + pos, w0);
        rgds_write_u32(d + pos + 4u, w1);
        pos += RGDS_GFX_CMD_SIZE;

        if (op == RGDS_GBI_G_ENDDL) {
            if (out_bytes_written != NULL) {
                *out_bytes_written = pos;
            }
            if (out_reloc_count != NULL) {
                *out_reloc_count = relocs;
            }
            return RGDS_OK;
        }
    }

    /* Fail closed: reached max_src_bytes (or truncated trailing command) without G_ENDDL. */
    return RGDS_ERR_BAD_STATE;
}
