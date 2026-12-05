#include "rgds_video.h"

#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define RGDS_VIDEO_BATCH_VTX_CAP 1024u
#define RGDS_VIDEO_MAX_DL_COMMANDS 65536u
#define RGDS_VIDEO_SHADER_CACHE_MASK 0xFFu

typedef struct rgds_headless_renderer_s {
    int width;
    int height;
    uint32_t next_color_id;
    uint32_t next_depth_id;
    uint32_t next_tex_id;
    uint32_t bound_color;
    uint32_t bound_depth;
    int scissor[4];
    int suspended;
    uint64_t submitted_batches;
    uint64_t submitted_vertices;
    uint64_t presented_frames;
    uint64_t swapped_frames;
} rgds_headless_renderer_t;

typedef struct rgds_shader_entry_s {
    uint64_t combine_key;
    uint32_t flags;
    uint64_t last_used;
    uint8_t valid;
} rgds_shader_entry_t;

typedef struct rgds_tex_entry_s {
    uintptr_t timg_addr;
    size_t byte_size;
    uint8_t fmt;
    uint8_t siz;
    uint16_t width;
    uint16_t height;
    uint8_t cms;
    uint8_t cmt;
    uint8_t masks;
    uint8_t maskt;
    uint8_t palette;
    uint32_t backend_tex_id;
    uint64_t last_used;
    uint8_t valid;
} rgds_tex_entry_t;

typedef struct rgds_target_entry_s {
    uint32_t n64_addr;
    uint16_t width;
    uint16_t height;
    uint32_t backend_id;
    uint8_t is_depth;
    uint8_t valid;
} rgds_target_entry_t;

typedef struct rgds_n64_vtx_s {
    int16_t x;
    int16_t y;
    int16_t z;
    uint16_t flag;
    int16_t s;
    int16_t t;
    uint8_t rgba[4];
} rgds_n64_vtx_t;

static struct {
    int initialized;
    int suspended;
    rgds_runtime_ctx_t* ctx;
    pthread_t owner_thread;
    rgds_video_config_t config;
    rgds_video_backend_ops_t backend;
    void* backend_user_ctx;
    void* renderer;

    rgds_rdp_state_t rdp;
    rgds_video_vertex_t vtx_buf[RGDS_VIDEO_MAX_VTX];
    rgds_video_vertex_t batch_vtx[RGDS_VIDEO_BATCH_VTX_CAP];
    size_t batch_vtx_count;
    int batch_has_state;
    rgds_video_draw_state_t batch_state;
    rgds_video_material_desc_t batch_material;

    uint32_t bound_color_id;
    uint32_t bound_depth_id;
    uint32_t rdp_half_1;
    uint32_t rdp_half_2;
    int has_rdp_half_1;

    uint64_t use_tick;
    rgds_shader_entry_t shaders[RGDS_VIDEO_SHADER_CACHE_CAP];
    rgds_tex_entry_t textures[RGDS_VIDEO_TEX_CACHE_CAP];
    rgds_target_entry_t targets[RGDS_VIDEO_TARGET_CAP * 2u];
    rgds_video_stats_t stats;
} g_video;

/* --------------------------------------------------------------------------
 * Built-in headless/software-verified backend (EGL-free / QEMU safe)
 * -------------------------------------------------------------------------- */

static void* headless_attach_current(void* user_ctx, int width, int height) {
    (void)user_ctx;
    if (width <= 0 || height <= 0) {
        return NULL;
    }
    rgds_headless_renderer_t* r = calloc(1u, sizeof(*r));
    if (r == NULL) {
        return NULL;
    }
    r->width = width;
    r->height = height;
    r->next_color_id = 1u;
    r->next_depth_id = 1u;
    r->next_tex_id = 1u;
    r->scissor[2] = width;
    r->scissor[3] = height;
    return r;
}

static void headless_detach_destroy(void* user_ctx, void* renderer) {
    (void)user_ctx;
    free(renderer);
}

static uint32_t headless_color_create(void* user_ctx, void* renderer, int width, int height) {
    (void)user_ctx;
    rgds_headless_renderer_t* r = (rgds_headless_renderer_t*)renderer;
    if (r == NULL || width <= 0 || height <= 0) {
        return 0u;
    }
    return r->next_color_id++;
}

static uint32_t headless_depth_create(void* user_ctx, void* renderer, int width, int height) {
    (void)user_ctx;
    rgds_headless_renderer_t* r = (rgds_headless_renderer_t*)renderer;
    if (r == NULL || width <= 0 || height <= 0) {
        return 0u;
    }
    return r->next_depth_id++;
}

static int headless_color_delete(void* user_ctx, void* renderer, uint32_t color_id) {
    (void)user_ctx;
    (void)renderer;
    return (color_id != 0u) ? 1 : 0;
}

static int headless_depth_delete(void* user_ctx, void* renderer, uint32_t depth_id) {
    (void)user_ctx;
    (void)renderer;
    return (depth_id != 0u) ? 1 : 0;
}

static int headless_bind_target(void* user_ctx, void* renderer, uint32_t color_id, uint32_t depth_id) {
    (void)user_ctx;
    rgds_headless_renderer_t* r = (rgds_headless_renderer_t*)renderer;
    if (r == NULL) {
        return 0;
    }
    r->bound_color = color_id;
    r->bound_depth = depth_id;
    return 1;
}

static int headless_clear_target(void* user_ctx, void* renderer, unsigned mask, const float rgba[4], float depth) {
    (void)user_ctx;
    (void)mask;
    (void)rgba;
    (void)depth;
    return (renderer != NULL) ? 1 : 0;
}

static int headless_scissor(void* user_ctx, void* renderer, int x, int y, int width, int height) {
    (void)user_ctx;
    rgds_headless_renderer_t* r = (rgds_headless_renderer_t*)renderer;
    if (r == NULL || width < 0 || height < 0) {
        return 0;
    }
    r->scissor[0] = x;
    r->scissor[1] = y;
    r->scissor[2] = width;
    r->scissor[3] = height;
    return 1;
}

static uint32_t headless_texture_create(void* user_ctx, void* renderer, int width, int height, const void* rgba) {
    (void)user_ctx;
    (void)rgba;
    rgds_headless_renderer_t* r = (rgds_headless_renderer_t*)renderer;
    if (r == NULL || width <= 0 || height <= 0) {
        return 0u;
    }
    return r->next_tex_id++;
}

static int headless_texture_delete(void* user_ctx, void* renderer, uint32_t tex_id) {
    (void)user_ctx;
    (void)renderer;
    return (tex_id != 0u) ? 1 : 0;
}

static int headless_submit_batch(
    void* user_ctx,
    void* renderer,
    const rgds_video_draw_state_t* state,
    const rgds_video_material_desc_t* material,
    const rgds_video_vertex_t* vertices,
    size_t count) {
    (void)user_ctx;
    (void)state;
    (void)material;
    rgds_headless_renderer_t* r = (rgds_headless_renderer_t*)renderer;
    if (r == NULL || (count > 0u && vertices == NULL)) {
        return 0;
    }
    r->submitted_batches++;
    r->submitted_vertices += count;
    return 1;
}

static int headless_flush(void* user_ctx, void* renderer) {
    (void)user_ctx;
    return (renderer != NULL) ? 1 : 0;
}

static int headless_present_color(
    void* user_ctx,
    void* renderer,
    uint32_t src_color_id,
    int x,
    int y,
    int width,
    int height,
    int linear) {
    (void)user_ctx;
    (void)x;
    (void)y;
    (void)linear;
    rgds_headless_renderer_t* r = (rgds_headless_renderer_t*)renderer;
    if (r == NULL || src_color_id == 0u || width <= 0 || height <= 0) {
        return 0;
    }
    r->presented_frames++;
    return 1;
}

static int headless_swap_buffers(void* user_ctx, void* renderer, void* fb) {
    (void)user_ctx;
    (void)fb;
    rgds_headless_renderer_t* r = (rgds_headless_renderer_t*)renderer;
    if (r == NULL || r->suspended) {
        return 0;
    }
    r->swapped_frames++;
    return 1;
}

static int headless_suspend(void* user_ctx, void* renderer) {
    (void)user_ctx;
    rgds_headless_renderer_t* r = (rgds_headless_renderer_t*)renderer;
    if (r == NULL) {
        return 0;
    }
    r->suspended = 1;
    return 1;
}

static int headless_resume(void* user_ctx, void* renderer) {
    (void)user_ctx;
    rgds_headless_renderer_t* r = (rgds_headless_renderer_t*)renderer;
    if (r == NULL) {
        return 0;
    }
    r->suspended = 0;
    return 1;
}

static const rgds_video_backend_ops_t g_headless_backend = {
    .abi_version = RGDS_RUNTIME_ABI_VERSION,
    .struct_size = sizeof(rgds_video_backend_ops_t),
    .attach_current = headless_attach_current,
    .detach_destroy = headless_detach_destroy,
    .color_create = headless_color_create,
    .depth_create = headless_depth_create,
    .color_delete = headless_color_delete,
    .depth_delete = headless_depth_delete,
    .bind_target = headless_bind_target,
    .clear_target = headless_clear_target,
    .scissor = headless_scissor,
    .texture_create = headless_texture_create,
    .texture_delete = headless_texture_delete,
    .submit_batch = headless_submit_batch,
    .flush = headless_flush,
    .present_color = headless_present_color,
    .swap_buffers = headless_swap_buffers,
    .suspend = headless_suspend,
    .resume = headless_resume
};

/* --------------------------------------------------------------------------
 * Internal helpers: thread ownership, RDP state, caches, batching
 * -------------------------------------------------------------------------- */

static void video_set_error(rgds_status_t err, const char* detail) {
    if (g_video.ctx != NULL) {
        rgds_runtime_set_error(g_video.ctx, err, detail);
    }
}

static int video_check_owner_thread(const char* detail) {
    if (!pthread_equal(pthread_self(), g_video.owner_thread)) {
        g_video.stats.owner_thread_violations++;
        video_set_error(RGDS_ERR_BAD_STATE, detail);
        return 0;
    }
    return 1;
}

static int video_validate_backend(const rgds_video_backend_ops_t* ops) {
    if (ops == NULL) {
        return 0;
    }
    if (ops->abi_version != RGDS_RUNTIME_ABI_VERSION ||
        ops->struct_size != sizeof(rgds_video_backend_ops_t)) {
        return 0;
    }
    if (ops->attach_current == NULL || ops->detach_destroy == NULL ||
        ops->color_create == NULL || ops->depth_create == NULL ||
        ops->color_delete == NULL || ops->depth_delete == NULL ||
        ops->bind_target == NULL || ops->clear_target == NULL ||
        ops->scissor == NULL || ops->texture_create == NULL ||
        ops->texture_delete == NULL || ops->submit_batch == NULL ||
        ops->flush == NULL || ops->present_color == NULL ||
        ops->swap_buffers == NULL) {
        return 0;
    }
    return 1;
}

static void video_reset_rdp_state(void) {
    memset(&g_video.rdp, 0, sizeof(g_video.rdp));
    g_video.rdp.scissor[0] = 0;
    g_video.rdp.scissor[1] = 0;
    g_video.rdp.scissor[2] = g_video.config.width;
    g_video.rdp.scissor[3] = g_video.config.height;
    g_video.rdp.color_image_width = (uint16_t)g_video.config.width;
    g_video.rdp.prim_color[3] = 255u;
    g_video.rdp.env_color[3] = 255u;
    g_video.rdp.fog_color[3] = 255u;
    g_video.rdp.blend_color[3] = 255u;
    g_video.rdp_half_1 = 0u;
    g_video.rdp_half_2 = 0u;
    g_video.has_rdp_half_1 = 0;
}

static void video_sync_derived_rdp_flags(void) {
    uint32_t oml = g_video.rdp.other_mode_l;
    uint32_t omh = g_video.rdp.other_mode_h;
    uint32_t geom = g_video.rdp.geometry_mode;

    g_video.rdp.zmode = (uint8_t)((oml & RGDS_OTHERMODE_L_ZMODE_MASK) >> RGDS_OTHERMODE_L_ZMODE_SHIFT);
    g_video.rdp.alpha_compare = (uint8_t)(oml & RGDS_OTHERMODE_L_AC_MASK);
    g_video.rdp.coverage_times_alpha = (oml & RGDS_OTHERMODE_L_CVG_X_ALPHA) != 0u;
    g_video.rdp.decal_enable = (g_video.rdp.zmode == RGDS_OTHERMODE_L_ZMODE_DEC);
    g_video.rdp.depth_test = ((geom & RGDS_G_ZBUFFER) != 0u) && ((oml & RGDS_OTHERMODE_L_Z_CMP) != 0u);
    g_video.rdp.depth_write = ((geom & RGDS_G_ZBUFFER) != 0u) && ((oml & RGDS_OTHERMODE_L_Z_UPD) != 0u);
    g_video.rdp.blend_enable = ((oml & RGDS_OTHERMODE_L_FORCE_BL) != 0u) ||
                               (g_video.rdp.zmode == RGDS_OTHERMODE_L_ZMODE_XLU);
    g_video.rdp.fog_enable = (geom & RGDS_G_FOG) != 0u;
    g_video.rdp.text_filt = (uint8_t)((omh & RGDS_OTHERMODE_H_TEXTFILT_MASK) >> RGDS_OTHERMODE_H_TEXTFILT_SHIFT);
    g_video.rdp.cycle_type = (uint8_t)((omh & RGDS_OTHERMODE_H_CYCLETIME_MASK) >> RGDS_OTHERMODE_H_CYCLETIME_SHIFT);
}

static uint32_t video_shader_flags_from_rdp(void) {
    uint32_t flags = 0u;
    if (g_video.rdp.texture_on && g_video.rdp.cycle_type < 2u) {
        flags |= (1u << 0);
        if (g_video.rdp.cycle_type == 1u) {
            flags |= (1u << 1);
        }
    }
    if (g_video.rdp.fog_enable) {
        flags |= (1u << 2);
    }
    if (g_video.rdp.blend_enable) {
        flags |= (1u << 3);
    }
    if (g_video.rdp.alpha_compare != 0u) {
        flags |= (1u << 4);
    }
    if (g_video.rdp.coverage_times_alpha) {
        flags |= (1u << 5);
    }
    if (g_video.rdp.decal_enable) {
        flags |= (1u << 6);
    }
    if (g_video.rdp.cycle_type == 1u) {
        flags |= (1u << 7);
    }
    return flags;
}

static void video_touch_shader_cache(void) {
    uint64_t key = ((uint64_t)g_video.rdp.combine_w0 << 32) | (uint64_t)g_video.rdp.combine_w1;
    uint32_t flags = video_shader_flags_from_rdp();
    g_video.use_tick++;

    size_t free_idx = RGDS_VIDEO_SHADER_CACHE_CAP;
    size_t lru_idx = 0u;
    uint64_t lru_tick = UINT64_MAX;

    for (size_t i = 0u; i < RGDS_VIDEO_SHADER_CACHE_CAP; ++i) {
        rgds_shader_entry_t* e = &g_video.shaders[i];
        if (e->valid) {
            if (e->combine_key == key && e->flags == flags) {
                e->last_used = g_video.use_tick;
                g_video.stats.shader_hits++;
                return;
            }
            if (e->last_used < lru_tick) {
                lru_tick = e->last_used;
                lru_idx = i;
            }
        } else if (free_idx == RGDS_VIDEO_SHADER_CACHE_CAP) {
            free_idx = i;
        }
    }

    g_video.stats.shader_misses++;
    size_t dst_idx = free_idx;
    if (dst_idx == RGDS_VIDEO_SHADER_CACHE_CAP) {
        dst_idx = lru_idx;
        g_video.stats.shader_evictions++;
    } else {
        g_video.stats.active_shaders++;
    }
    g_video.shaders[dst_idx] = (rgds_shader_entry_t){
        .combine_key = key,
        .flags = flags,
        .last_used = g_video.use_tick,
        .valid = 1u
    };
}

static size_t video_estimate_tex_bytes(uint8_t siz, uint16_t w, uint16_t h) {
    size_t pixels = (size_t)w * (size_t)h;
    if (pixels == 0u) {
        return 64u;
    }
    switch (siz) {
        case 0u: return (pixels + 1u) / 2u; /* 4-bit */
        case 1u: return pixels;              /* 8-bit */
        case 2u: return pixels * 2u;         /* 16-bit */
        case 3u: return pixels * 4u;         /* 32-bit */
        default: return pixels * 2u;
    }
}

static uint32_t video_resolve_tile_texture(uint8_t tile_idx) {
    if (tile_idx >= RGDS_VIDEO_MAX_TILES) {
        return 0u;
    }
    const rgds_rdp_tile_t* t = &g_video.rdp.tiles[tile_idx];
    if (!t->valid || t->timg_addr == 0u) {
        return 0u;
    }
    uint16_t w = (t->lrs >= t->uls) ? (uint16_t)(((t->lrs - t->uls) >> 2) + 1u) : 32u;
    uint16_t h = (t->lrt >= t->ult) ? (uint16_t)(((t->lrt - t->ult) >> 2) + 1u) : 32u;
    if (w == 0u) w = 32u;
    if (h == 0u) h = 32u;

    g_video.use_tick++;
    size_t free_idx = RGDS_VIDEO_TEX_CACHE_CAP;
    size_t lru_idx = 0u;
    uint64_t lru_tick = UINT64_MAX;

    for (size_t i = 0u; i < RGDS_VIDEO_TEX_CACHE_CAP; ++i) {
        rgds_tex_entry_t* e = &g_video.textures[i];
        if (e->valid) {
            if (e->timg_addr == (uintptr_t)t->timg_addr &&
                e->fmt == t->fmt &&
                e->siz == t->siz &&
                e->width == w &&
                e->height == h &&
                e->cms == t->cms &&
                e->cmt == t->cmt &&
                e->masks == t->masks &&
                e->maskt == t->maskt &&
                e->palette == t->palette) {
                e->last_used = g_video.use_tick;
                g_video.stats.texture_hits++;
                return e->backend_tex_id;
            }
            if (e->last_used < lru_tick) {
                lru_tick = e->last_used;
                lru_idx = i;
            }
        } else if (free_idx == RGDS_VIDEO_TEX_CACHE_CAP) {
            free_idx = i;
        }
    }

    g_video.stats.texture_misses++;
    uint32_t new_id = g_video.backend.texture_create(
        g_video.backend_user_ctx,
        g_video.renderer,
        (int)w,
        (int)h,
        NULL);
    if (new_id == 0u) {
        return 0u;
    }

    size_t dst_idx = free_idx;
    if (dst_idx == RGDS_VIDEO_TEX_CACHE_CAP) {
        dst_idx = lru_idx;
        if (g_video.textures[dst_idx].backend_tex_id != 0u) {
            (void)g_video.backend.texture_delete(
                g_video.backend_user_ctx,
                g_video.renderer,
                g_video.textures[dst_idx].backend_tex_id);
        }
        g_video.stats.texture_evictions++;
    } else {
        g_video.stats.active_textures++;
    }

    g_video.textures[dst_idx] = (rgds_tex_entry_t){
        .timg_addr = (uintptr_t)t->timg_addr,
        .byte_size = video_estimate_tex_bytes(t->siz, w, h),
        .fmt = t->fmt,
        .siz = t->siz,
        .width = w,
        .height = h,
        .cms = t->cms,
        .cmt = t->cmt,
        .masks = t->masks,
        .maskt = t->maskt,
        .palette = t->palette,
        .backend_tex_id = new_id,
        .last_used = g_video.use_tick,
        .valid = 1u
    };
    return new_id;
}

static uint32_t video_get_or_create_target(uint32_t addr, uint16_t width, uint16_t height, uint8_t is_depth) {
    if (width == 0u) {
        width = (uint16_t)g_video.config.width;
    }
    if (height == 0u) {
        height = (uint16_t)g_video.config.height;
    }

    size_t free_idx = RGDS_VIDEO_TARGET_CAP * 2u;
    for (size_t i = 0u; i < RGDS_VIDEO_TARGET_CAP * 2u; ++i) {
        rgds_target_entry_t* e = &g_video.targets[i];
        if (e->valid) {
            if (e->is_depth == is_depth && e->n64_addr == addr &&
                e->width == width && e->height == height) {
                return e->backend_id;
            }
        } else if (free_idx == RGDS_VIDEO_TARGET_CAP * 2u) {
            free_idx = i;
        }
    }

    if (free_idx == RGDS_VIDEO_TARGET_CAP * 2u) {
        return 0u;
    }

    uint32_t id = is_depth
        ? g_video.backend.depth_create(g_video.backend_user_ctx, g_video.renderer, (int)width, (int)height)
        : g_video.backend.color_create(g_video.backend_user_ctx, g_video.renderer, (int)width, (int)height);
    if (id == 0u) {
        return 0u;
    }

    g_video.targets[free_idx] = (rgds_target_entry_t){
        .n64_addr = addr,
        .width = width,
        .height = height,
        .backend_id = id,
        .is_depth = is_depth,
        .valid = 1u
    };
    if (is_depth) {
        g_video.stats.active_depth_targets++;
    } else {
        g_video.stats.active_color_targets++;
    }
    return id;
}

static int video_flush_batch(int is_target_switch) {
    if (g_video.batch_vtx_count == 0u) {
        return 1;
    }
    int ok = g_video.backend.submit_batch(
        g_video.backend_user_ctx,
        g_video.renderer,
        &g_video.batch_state,
        &g_video.batch_material,
        g_video.batch_vtx,
        g_video.batch_vtx_count);
    g_video.batch_vtx_count = 0u;
    g_video.batch_has_state = 0;
    g_video.stats.batch_flushes++;
    if (is_target_switch) {
        g_video.stats.flush_target++;
    } else {
        g_video.stats.flush_state++;
    }
    return ok;
}

static int video_bind_current_targets(void) {
    uint32_t cid = g_video.bound_color_id;
    uint32_t did = g_video.bound_depth_id;
    if (cid == 0u) {
        cid = video_get_or_create_target(
            g_video.rdp.color_image_addr,
            g_video.rdp.color_image_width,
            (uint16_t)g_video.config.height,
            0u);
    }
    if (did == 0u && g_video.rdp.depth_image_addr != 0u) {
        did = video_get_or_create_target(
            g_video.rdp.depth_image_addr,
            g_video.rdp.color_image_width,
            (uint16_t)g_video.config.height,
            1u);
    }
    if (cid != g_video.bound_color_id || did != g_video.bound_depth_id) {
        if (!video_flush_batch(1)) {
            return 0;
        }
        if (!g_video.backend.bind_target(g_video.backend_user_ctx, g_video.renderer, cid, did)) {
            return 0;
        }
        g_video.bound_color_id = cid;
        g_video.bound_depth_id = did;
        if (cid != 0u) {
            g_video.stats.last_color_target_id = cid;
        }
        if (did != 0u) {
            g_video.stats.last_depth_target_id = did;
        }
    }
    return 1;
}

static void video_build_draw_params(rgds_video_draw_state_t* out_state, rgds_video_material_desc_t* out_mat) {
    memset(out_state, 0, sizeof(*out_state));
    memset(out_mat, 0, sizeof(*out_mat));

    out_state->depth_test = g_video.rdp.depth_test ? 1u : 0u;
    out_state->depth_write = g_video.rdp.depth_write ? 1u : 0u;
    out_state->blend = g_video.rdp.blend_enable ? 1u : 0u;
    out_state->texture = g_video.rdp.texture_on ? 1u : 0u;
    out_state->decal = g_video.rdp.decal_enable ? 1u : 0u;
    out_state->fog = g_video.rdp.fog_enable ? 1u : 0u;
    out_state->alpha_compare = (g_video.rdp.alpha_compare != 0u) ? 1u : 0u;
    out_state->coverage_times_alpha = g_video.rdp.coverage_times_alpha ? 1u : 0u;

    out_mat->combine_w0 = g_video.rdp.combine_w0;
    out_mat->combine_w1 = g_video.rdp.combine_w1;
    out_mat->cycles = (g_video.rdp.cycle_type == 1u) ? 2u : 1u;
    memcpy(out_mat->primitive, g_video.rdp.prim_color, 4u);
    memcpy(out_mat->environment, g_video.rdp.env_color, 4u);
    memcpy(out_mat->fog, g_video.rdp.fog_color, 4u);
    memcpy(out_mat->blend, g_video.rdp.blend_color, 4u);
    out_mat->lod_fraction = g_video.rdp.prim_lod_min;
    out_mat->primitive_lod_fraction = g_video.rdp.prim_lod_frac;
    out_mat->alpha_compare = g_video.rdp.alpha_compare;
    out_mat->alpha_threshold = g_video.rdp.blend_color[3];
    out_mat->coverage_times_alpha = g_video.rdp.coverage_times_alpha ? 1u : 0u;

    if (g_video.rdp.texture_on) {
        uint8_t t0 = g_video.rdp.texture_tile;
        uint8_t t1 = (uint8_t)((t0 + 1u) & 7u);
        out_mat->texture0 = video_resolve_tile_texture(t0);
        if (out_mat->cycles == 2u) {
            out_mat->texture1 = video_resolve_tile_texture(t1);
        }
        uint8_t mode = (g_video.rdp.text_filt != 0u) ? 2u : 1u;
        for (uint8_t k = 0u; k < 2u; ++k) {
            const rgds_rdp_tile_t* rt = &g_video.rdp.tiles[(k == 0u) ? t0 : t1];
            out_mat->tile[k] = (rgds_video_tile_desc_t){
                .mode = mode,
                .cms = rt->cms,
                .cmt = rt->cmt,
                .masks = rt->masks,
                .maskt = rt->maskt,
                .shifts = rt->shifts,
                .shiftt = rt->shiftt,
                .uls = rt->uls,
                .ult = rt->ult,
                .clip_width = (rt->lrs >= rt->uls) ? (uint16_t)(((rt->lrs - rt->uls) >> 2) + 1u) : 0u,
                .clip_height = (rt->lrt >= rt->ult) ? (uint16_t)(((rt->lrt - rt->ult) >> 2) + 1u) : 0u
            };
        }
    }
}

static int video_queue_vertices(const rgds_video_vertex_t* verts, size_t count) {
    if (!video_bind_current_targets()) {
        return 0;
    }
    video_touch_shader_cache();

    rgds_video_draw_state_t state;
    rgds_video_material_desc_t mat;
    video_build_draw_params(&state, &mat);

    if (g_video.batch_has_state &&
        (memcmp(&g_video.batch_state, &state, sizeof(state)) != 0 ||
         memcmp(&g_video.batch_material, &mat, sizeof(mat)) != 0 ||
         g_video.batch_vtx_count + count > RGDS_VIDEO_BATCH_VTX_CAP)) {
        if (!video_flush_batch(0)) {
            return 0;
        }
    }

    if (!g_video.batch_has_state) {
        g_video.batch_state = state;
        g_video.batch_material = mat;
        g_video.batch_has_state = 1;
    }

    if (count > RGDS_VIDEO_BATCH_VTX_CAP) {
        return g_video.backend.submit_batch(
            g_video.backend_user_ctx,
            g_video.renderer,
            &state,
            &mat,
            verts,
            count);
    }

    memcpy(&g_video.batch_vtx[g_video.batch_vtx_count], verts, count * sizeof(rgds_video_vertex_t));
    g_video.batch_vtx_count += count;
    return 1;
}

static int video_emit_tri(uint8_t i0, uint8_t i1, uint8_t i2) {
    if (i0 >= RGDS_VIDEO_MAX_VTX || i1 >= RGDS_VIDEO_MAX_VTX || i2 >= RGDS_VIDEO_MAX_VTX) {
        return 0;
    }
    rgds_video_vertex_t tri[3] = {
        g_video.vtx_buf[i0],
        g_video.vtx_buf[i1],
        g_video.vtx_buf[i2]
    };
    if (!video_queue_vertices(tri, 3u)) {
        return 0;
    }
    g_video.stats.triangles++;
    return 1;
}

static int video_emit_rect(int x0, int y0, int x1, int y1) {
    rgds_video_vertex_t quad[6];
    float fx0 = (float)x0;
    float fy0 = (float)y0;
    float fx1 = (float)x1;
    float fy1 = (float)y1;
    for (size_t i = 0u; i < 6u; ++i) {
        memset(&quad[i], 0, sizeof(quad[i]));
        quad[i].position[2] = 0.0f;
        quad[i].position[3] = 1.0f;
        memcpy(quad[i].rgba, g_video.rdp.prim_color, 4u);
    }
    quad[0].position[0] = fx0; quad[0].position[1] = fy0; quad[0].uv[0] = 0.0f; quad[0].uv[1] = 0.0f;
    quad[1].position[0] = fx1; quad[1].position[1] = fy0; quad[1].uv[0] = 1.0f; quad[1].uv[1] = 0.0f;
    quad[2].position[0] = fx1; quad[2].position[1] = fy1; quad[2].uv[0] = 1.0f; quad[2].uv[1] = 1.0f;
    quad[3].position[0] = fx0; quad[3].position[1] = fy0; quad[3].uv[0] = 0.0f; quad[3].uv[1] = 0.0f;
    quad[4].position[0] = fx1; quad[4].position[1] = fy1; quad[4].uv[0] = 1.0f; quad[4].uv[1] = 1.0f;
    quad[5].position[0] = fx0; quad[5].position[1] = fy1; quad[5].uv[0] = 0.0f; quad[5].uv[1] = 1.0f;

    if (!video_queue_vertices(quad, 6u)) {
        return 0;
    }
    g_video.stats.rectangles++;
    return 1;
}

static void video_apply_othermode(uint32_t* target, uint32_t w0, uint32_t w1) {
    uint32_t len = (w0 & 0xFFu) + 1u;
    uint32_t raw_shift = (w0 >> 8) & 0xFFu;
    uint32_t shift = (raw_shift + len <= 32u) ? (32u - raw_shift - len) : 0u;
    uint32_t mask = (len >= 32u) ? 0xFFFFFFFFu : (((1u << len) - 1u) << shift);
    *target = (*target & ~mask) | (w1 & mask);
    video_sync_derived_rdp_flags();
}

static int video_exec_dl(const rgds_gbi_cmd_t* dl, size_t max_cmds) {
    typedef struct {
        const rgds_gbi_cmd_t* pc;
        size_t remaining;
    } dl_frame_t;

    dl_frame_t stack[RGDS_VIDEO_MAX_DL_DEPTH];
    size_t sp = 0u;
    const rgds_gbi_cmd_t* pc = dl;
    size_t remaining = max_cmds;
    uint64_t executed = 0u;

    while (pc != NULL && remaining > 0u) {
        if (executed >= RGDS_VIDEO_MAX_DL_COMMANDS) {
            return 0;
        }
        uint32_t w0 = pc->w0;
        uint32_t w1 = pc->w1;
        uint8_t op = (uint8_t)(w0 >> 24);
        pc++;
        remaining--;
        executed++;
        g_video.stats.dl_commands++;

        switch (op) {
            case RGDS_GBI_NOOP:
            case RGDS_GBI_RDPLOADSYNC:
            case RGDS_GBI_RDPPIPESYNC:
            case RGDS_GBI_RDPTILESYNC:
            case RGDS_GBI_RDPFULLSYNC:
                break;

            case RGDS_GBI_MTX:
            case RGDS_GBI_POPMTX:
            case RGDS_GBI_MOVEMEM:
            case RGDS_GBI_MODIFYVTX:
            case RGDS_GBI_CULLDL:
            case RGDS_GBI_BRANCH_Z:
                /* Observable geometry state is unsupported in this diagnostic decoder. */
                return 0;

            case RGDS_GBI_VTX: {
                uint32_t n = (w0 >> 12) & 0xFFu;
                uint32_t end = (w0 >> 1) & 0x7Fu;
                if (n == 0u || end < n || end > RGDS_VIDEO_MAX_VTX || w1 == 0u) {
                    return 0;
                }
                uint32_t v0 = end - n;
                const rgds_n64_vtx_t* src = (const rgds_n64_vtx_t*)(uintptr_t)w1;
                for (uint32_t i = 0u; i < n; ++i) {
                    rgds_video_vertex_t* dst = &g_video.vtx_buf[v0 + i];
                    dst->position[0] = (float)src[i].x;
                    dst->position[1] = (float)src[i].y;
                    dst->position[2] = (float)src[i].z;
                    dst->position[3] = 1.0f;
                    dst->uv[0] = (float)src[i].s / 32.0f;
                    dst->uv[1] = (float)src[i].t / 32.0f;
                    memcpy(dst->rgba, src[i].rgba, 4u);
                }
                break;
            }

            case RGDS_GBI_TRI1: {
                uint8_t v0 = (uint8_t)(((w0 >> 16) & 0xFFu) >> 1);
                uint8_t v1 = (uint8_t)(((w0 >> 8) & 0xFFu) >> 1);
                uint8_t v2 = (uint8_t)((w0 & 0xFFu) >> 1);
                if (!video_emit_tri(v0, v1, v2)) {
                    return 0;
                }
                break;
            }

            case RGDS_GBI_TRI2: {
                uint8_t a0 = (uint8_t)(((w0 >> 16) & 0xFFu) >> 1);
                uint8_t a1 = (uint8_t)(((w0 >> 8) & 0xFFu) >> 1);
                uint8_t a2 = (uint8_t)((w0 & 0xFFu) >> 1);
                uint8_t b0 = (uint8_t)(((w1 >> 16) & 0xFFu) >> 1);
                uint8_t b1 = (uint8_t)(((w1 >> 8) & 0xFFu) >> 1);
                uint8_t b2 = (uint8_t)((w1 & 0xFFu) >> 1);
                if (!video_emit_tri(a0, a1, a2) || !video_emit_tri(b0, b1, b2)) {
                    return 0;
                }
                break;
            }

            case RGDS_GBI_TEXTURE:
                g_video.rdp.texture_level = (uint8_t)((w0 >> 11) & 0x07u);
                g_video.rdp.texture_tile = (uint8_t)((w0 >> 8) & 0x07u);
                g_video.rdp.texture_on = ((w0 & 0xFFu) != 0u);
                g_video.rdp.texture_scale_s = (uint16_t)((w1 >> 16) & 0xFFFFu);
                g_video.rdp.texture_scale_t = (uint16_t)(w1 & 0xFFFFu);
                break;

            case RGDS_GBI_GEOMETRYMODE: {
                uint32_t clear_mask = w0 & 0x00FFFFFFu;
                g_video.rdp.geometry_mode = (g_video.rdp.geometry_mode & clear_mask) | w1;
                video_sync_derived_rdp_flags();
                break;
            }

            case RGDS_GBI_MOVEWORD: {
                uint8_t idx = (uint8_t)((w0 >> 16) & 0xFFu);
                if (idx == RGDS_G_MW_FOG) {
                    g_video.rdp.fog_mul = (int16_t)((w1 >> 16) & 0xFFFFu);
                    g_video.rdp.fog_offset = (int16_t)(w1 & 0xFFFFu);
                }
                break;
            }

            case RGDS_GBI_SETOTHERMODE_L:
                video_apply_othermode(&g_video.rdp.other_mode_l, w0, w1);
                break;

            case RGDS_GBI_SETOTHERMODE_H:
                video_apply_othermode(&g_video.rdp.other_mode_h, w0, w1);
                break;

            case RGDS_GBI_SETCOMBINE:
                g_video.rdp.combine_w0 = w0 & 0x00FFFFFFu;
                g_video.rdp.combine_w1 = w1;
                break;

            case RGDS_GBI_SETPRIMCOLOR:
                g_video.rdp.prim_lod_min = (uint8_t)((w0 >> 8) & 0xFFu);
                g_video.rdp.prim_lod_frac = (uint8_t)(w0 & 0xFFu);
                g_video.rdp.prim_color[0] = (uint8_t)((w1 >> 24) & 0xFFu);
                g_video.rdp.prim_color[1] = (uint8_t)((w1 >> 16) & 0xFFu);
                g_video.rdp.prim_color[2] = (uint8_t)((w1 >> 8) & 0xFFu);
                g_video.rdp.prim_color[3] = (uint8_t)(w1 & 0xFFu);
                break;

            case RGDS_GBI_SETENVCOLOR:
                g_video.rdp.env_color[0] = (uint8_t)((w1 >> 24) & 0xFFu);
                g_video.rdp.env_color[1] = (uint8_t)((w1 >> 16) & 0xFFu);
                g_video.rdp.env_color[2] = (uint8_t)((w1 >> 8) & 0xFFu);
                g_video.rdp.env_color[3] = (uint8_t)(w1 & 0xFFu);
                break;

            case RGDS_GBI_SETFOGCOLOR:
                g_video.rdp.fog_color[0] = (uint8_t)((w1 >> 24) & 0xFFu);
                g_video.rdp.fog_color[1] = (uint8_t)((w1 >> 16) & 0xFFu);
                g_video.rdp.fog_color[2] = (uint8_t)((w1 >> 8) & 0xFFu);
                g_video.rdp.fog_color[3] = (uint8_t)(w1 & 0xFFu);
                break;

            case RGDS_GBI_SETBLENDCOLOR:
                g_video.rdp.blend_color[0] = (uint8_t)((w1 >> 24) & 0xFFu);
                g_video.rdp.blend_color[1] = (uint8_t)((w1 >> 16) & 0xFFu);
                g_video.rdp.blend_color[2] = (uint8_t)((w1 >> 8) & 0xFFu);
                g_video.rdp.blend_color[3] = (uint8_t)(w1 & 0xFFu);
                break;

            case RGDS_GBI_SETFILLCOLOR:
                g_video.rdp.fill_color = w1;
                break;

            case RGDS_GBI_SETTIMG:
                g_video.rdp.current_timg_fmt = (uint8_t)((w0 >> 21) & 0x07u);
                g_video.rdp.current_timg_siz = (uint8_t)((w0 >> 19) & 0x03u);
                g_video.rdp.current_timg_width = (uint16_t)((w0 & 0x0FFFu) + 1u);
                g_video.rdp.current_timg_addr = w1;
                break;

            case RGDS_GBI_SETTILE: {
                uint8_t tile = (uint8_t)((w1 >> 24) & 0x07u);
                rgds_rdp_tile_t* t = &g_video.rdp.tiles[tile];
                t->fmt = (uint8_t)((w0 >> 21) & 0x07u);
                t->siz = (uint8_t)((w0 >> 19) & 0x03u);
                t->line = (uint16_t)((w0 >> 9) & 0x1FFu);
                t->tmem = (uint16_t)(w0 & 0x1FFu);
                t->palette = (uint8_t)((w1 >> 20) & 0x0Fu);
                t->cmt = (uint8_t)((w1 >> 18) & 0x03u);
                t->maskt = (uint8_t)((w1 >> 14) & 0x0Fu);
                t->shiftt = (uint8_t)((w1 >> 10) & 0x0Fu);
                t->cms = (uint8_t)((w1 >> 8) & 0x03u);
                t->masks = (uint8_t)((w1 >> 4) & 0x0Fu);
                t->shifts = (uint8_t)(w1 & 0x0Fu);
                t->valid = 1u;
                break;
            }

            case RGDS_GBI_SETTILESIZE: {
                uint8_t tile = (uint8_t)((w1 >> 24) & 0x07u);
                rgds_rdp_tile_t* t = &g_video.rdp.tiles[tile];
                t->uls = (uint16_t)((w0 >> 12) & 0x0FFFu);
                t->ult = (uint16_t)(w0 & 0x0FFFu);
                t->lrs = (uint16_t)((w1 >> 12) & 0x0FFFu);
                t->lrt = (uint16_t)(w1 & 0x0FFFu);
                t->valid = 1u;
                break;
            }

            case RGDS_GBI_LOADTILE:
            case RGDS_GBI_LOADBLOCK:
            case RGDS_GBI_LOADTLUT: {
                uint8_t tile = (uint8_t)((w1 >> 24) & 0x07u);
                rgds_rdp_tile_t* t = &g_video.rdp.tiles[tile];
                t->timg_addr = g_video.rdp.current_timg_addr;
                t->timg_width = g_video.rdp.current_timg_width;
                t->timg_fmt = g_video.rdp.current_timg_fmt;
                t->timg_siz = g_video.rdp.current_timg_siz;
                t->uls = (uint16_t)((w0 >> 12) & 0x0FFFu);
                t->ult = (uint16_t)(w0 & 0x0FFFu);
                t->lrs = (uint16_t)((w1 >> 12) & 0x0FFFu);
                t->lrt = (uint16_t)(w1 & 0x0FFFu);
                t->valid = 1u;
                break;
            }

            case RGDS_GBI_SETCIMG:
                g_video.rdp.color_image_fmt = (uint8_t)((w0 >> 21) & 0x07u);
                g_video.rdp.color_image_siz = (uint8_t)((w0 >> 19) & 0x03u);
                g_video.rdp.color_image_width = (uint16_t)((w0 & 0x0FFFu) + 1u);
                g_video.rdp.color_image_addr = w1;
                g_video.bound_color_id = video_get_or_create_target(
                    g_video.rdp.color_image_addr,
                    g_video.rdp.color_image_width,
                    (uint16_t)g_video.config.height,
                    0u);
                if (g_video.bound_color_id == 0u) {
                    return 0;
                }
                if (!video_flush_batch(1)) {
                    return 0;
                }
                if (!g_video.backend.bind_target(
                        g_video.backend_user_ctx,
                        g_video.renderer,
                        g_video.bound_color_id,
                        g_video.bound_depth_id)) {
                    return 0;
                }
                g_video.stats.last_color_target_id = g_video.bound_color_id;
                break;

            case RGDS_GBI_SETZIMG:
                g_video.rdp.depth_image_addr = w1;
                g_video.bound_depth_id = video_get_or_create_target(
                    g_video.rdp.depth_image_addr,
                    g_video.rdp.color_image_width,
                    (uint16_t)g_video.config.height,
                    1u);
                if (g_video.bound_depth_id == 0u) {
                    return 0;
                }
                if (!video_flush_batch(1)) {
                    return 0;
                }
                if (!g_video.backend.bind_target(
                        g_video.backend_user_ctx,
                        g_video.renderer,
                        g_video.bound_color_id,
                        g_video.bound_depth_id)) {
                    return 0;
                }
                g_video.stats.last_depth_target_id = g_video.bound_depth_id;
                break;

            case RGDS_GBI_SETSCISSOR: {
                int x0 = (int)((w0 >> 14) & 0x3FFu);
                int y0 = (int)((w0 >> 2) & 0x3FFu);
                int x1 = (int)((w1 >> 14) & 0x3FFu);
                int y1 = (int)((w1 >> 2) & 0x3FFu);
                if (x1 < x0) x1 = x0;
                if (y1 < y0) y1 = y0;
                g_video.rdp.scissor[0] = x0;
                g_video.rdp.scissor[1] = y0;
                g_video.rdp.scissor[2] = x1;
                g_video.rdp.scissor[3] = y1;
                if (!video_flush_batch(0)) {
                    return 0;
                }
                if (!g_video.backend.scissor(
                        g_video.backend_user_ctx,
                        g_video.renderer,
                        x0,
                        y0,
                        x1 - x0,
                        y1 - y0)) {
                    return 0;
                }
                break;
            }

            case RGDS_GBI_FILLRECT: {
                int lrx = (int)((w0 >> 14) & 0x3FFu);
                int lry = (int)((w0 >> 2) & 0x3FFu);
                int ulx = (int)((w1 >> 14) & 0x3FFu);
                int uly = (int)((w1 >> 2) & 0x3FFu);
                if (!video_emit_rect(ulx, uly, lrx, lry)) {
                    return 0;
                }
                break;
            }

            case RGDS_GBI_TEXRECT: {
                int lrx = (int)((w0 >> 14) & 0x3FFu);
                int lry = (int)((w0 >> 2) & 0x3FFu);
                int ulx = (int)((w1 >> 14) & 0x3FFu);
                int uly = (int)((w1 >> 2) & 0x3FFu);
                g_video.rdp.texture_tile = (uint8_t)((w1 >> 24) & 0x07u);
                if (!video_emit_rect(ulx, uly, lrx, lry)) {
                    return 0;
                }
                break;
            }

            case RGDS_GBI_RDPHALF_1:
                g_video.rdp_half_1 = w1;
                g_video.has_rdp_half_1 = 1;
                break;

            case RGDS_GBI_RDPHALF_2:
                g_video.rdp_half_2 = w1;
                break;

            case RGDS_GBI_DL: {
                uint8_t branch = (uint8_t)((w0 >> 16) & 0xFFu);
                if (w1 == 0u) {
                    return 0;
                }
                const rgds_gbi_cmd_t* target_dl = (const rgds_gbi_cmd_t*)(uintptr_t)w1;
                if (branch != 0u) {
                    pc = target_dl;
                    remaining = RGDS_VIDEO_MAX_DL_COMMANDS;
                } else {
                    if (sp >= RGDS_VIDEO_MAX_DL_DEPTH) {
                        return 0;
                    }
                    stack[sp++] = (dl_frame_t){ .pc = pc, .remaining = remaining };
                    pc = target_dl;
                    remaining = RGDS_VIDEO_MAX_DL_COMMANDS;
                }
                break;
            }

            case RGDS_GBI_ENDDL:
                if (sp == 0u) {
                    pc = NULL;
                    remaining = 0u;
                } else {
                    sp--;
                    pc = stack[sp].pc;
                    remaining = stack[sp].remaining;
                }
                break;

            default:
                return 0;
        }
    }

    /* A bounded list exhausted without its root ENDDL did not complete. */
    if (pc != NULL || sp != 0u || !video_flush_batch(0)) {
        return 0;
    }
    return g_video.backend.flush(g_video.backend_user_ctx, g_video.renderer);
}

/* --------------------------------------------------------------------------
 * Public Lifecycle, Task Execution, Swap, and Subsystem Integration
 * -------------------------------------------------------------------------- */

rgds_status_t rgds_video_init_with_config(rgds_runtime_ctx_t* ctx, const rgds_video_config_t* cfg) {
    if (g_video.initialized) {
        return RGDS_ERR_ALREADY_INIT;
    }

    /* Production must use the real donor interpreter and RGDS64 adapter. */
    if (cfg == NULL || !cfg->diagnostic_only) {
        if (ctx != NULL) {
            rgds_runtime_set_error(ctx, RGDS_ERR_UNIMPLEMENTED, "real RGDS64 video adapter not connected");
        }
        return RGDS_ERR_UNIMPLEMENTED;
    }

    rgds_video_config_t effective = {
        .width = RGDS_VIDEO_DEFAULT_WIDTH,
        .height = RGDS_VIDEO_DEFAULT_HEIGHT,
        .linear_present = 0,
        .backend = &g_headless_backend,
        .backend_user_ctx = NULL,
        .diagnostic_only = 1
    };

    if (cfg != NULL) {
        if (cfg->width > 0) effective.width = cfg->width;
        if (cfg->height > 0) effective.height = cfg->height;
        effective.linear_present = cfg->linear_present ? 1 : 0;
        if (cfg->backend != NULL) {
            if (!video_validate_backend(cfg->backend)) {
                if (ctx != NULL) {
                    rgds_runtime_set_error(ctx, RGDS_ERR_INVALID_ARG, "invalid video backend ops");
                }
                return RGDS_ERR_INVALID_ARG;
            }
            effective.backend = cfg->backend;
            effective.backend_user_ctx = cfg->backend_user_ctx;
        }
    }

    memset(&g_video, 0, sizeof(g_video));
    g_video.ctx = ctx;
    g_video.owner_thread = pthread_self();
    g_video.config = effective;
    g_video.backend = *effective.backend;
    g_video.backend_user_ctx = effective.backend_user_ctx;

    g_video.renderer = g_video.backend.attach_current(
        g_video.backend_user_ctx,
        g_video.config.width,
        g_video.config.height);
    if (g_video.renderer == NULL) {
        if (ctx != NULL) {
            rgds_runtime_set_error(ctx, RGDS_ERR_SUBSYSTEM_FAIL, "video attach_current failed");
        }
        memset(&g_video, 0, sizeof(g_video));
        return RGDS_ERR_SUBSYSTEM_FAIL;
    }

    video_reset_rdp_state();
    g_video.initialized = 1;
    g_video.suspended = 0;

    if (ctx != NULL) {
        rgds_port_hooks_t hooks = {0};
        if (rgds_runtime_get_hooks(ctx, &hooks) != RGDS_OK) {
            memset(&hooks, 0, sizeof(hooks));
            hooks.abi_version = RGDS_RUNTIME_ABI_VERSION;
            hooks.struct_size = sizeof(rgds_port_hooks_t);
        }
        hooks.run_graphics_task = rgds_video_run_graphics_task;
        rgds_status_t st = rgds_runtime_bind_hooks(ctx, &hooks);
        if (st != RGDS_OK) {
            g_video.backend.detach_destroy(g_video.backend_user_ctx, g_video.renderer);
            memset(&g_video, 0, sizeof(g_video));
            return st;
        }
    }

    return RGDS_OK;
}

rgds_status_t rgds_video_init(rgds_runtime_ctx_t* ctx) {
    return rgds_video_init_with_config(ctx, NULL);
}

void rgds_video_shutdown(rgds_runtime_ctx_t* ctx) {
    if (!g_video.initialized) {
        return;
    }
    if (!video_check_owner_thread("rgds_video_shutdown called from non-owner thread")) {
        return;
    }

    for (size_t i = 0u; i < RGDS_VIDEO_TEX_CACHE_CAP; ++i) {
        if (g_video.textures[i].valid && g_video.textures[i].backend_tex_id != 0u) {
            (void)g_video.backend.texture_delete(
                g_video.backend_user_ctx,
                g_video.renderer,
                g_video.textures[i].backend_tex_id);
        }
    }
    for (size_t i = 0u; i < RGDS_VIDEO_TARGET_CAP * 2u; ++i) {
        if (g_video.targets[i].valid && g_video.targets[i].backend_id != 0u) {
            if (g_video.targets[i].is_depth) {
                (void)g_video.backend.depth_delete(
                    g_video.backend_user_ctx,
                    g_video.renderer,
                    g_video.targets[i].backend_id);
            } else {
                (void)g_video.backend.color_delete(
                    g_video.backend_user_ctx,
                    g_video.renderer,
                    g_video.targets[i].backend_id);
            }
        }
    }

    if (g_video.renderer != NULL) {
        g_video.backend.detach_destroy(g_video.backend_user_ctx, g_video.renderer);
    }

    rgds_runtime_ctx_t* target_ctx = (ctx != NULL) ? ctx : g_video.ctx;
    if (target_ctx != NULL) {
        rgds_port_hooks_t hooks = {0};
        if (rgds_runtime_get_hooks(target_ctx, &hooks) == RGDS_OK &&
            hooks.run_graphics_task == rgds_video_run_graphics_task) {
            hooks.run_graphics_task = NULL;
            (void)rgds_runtime_bind_hooks(target_ctx, &hooks);
        }
    }

    memset(&g_video, 0, sizeof(g_video));
}

rgds_status_t rgds_video_suspend(rgds_runtime_ctx_t* ctx) {
    (void)ctx;
    if (!g_video.initialized) {
        return RGDS_ERR_BAD_STATE;
    }
    if (!video_check_owner_thread("rgds_video_suspend called from non-owner thread")) {
        return RGDS_ERR_BAD_STATE;
    }
    if (g_video.suspended) {
        return RGDS_OK;
    }
    if (g_video.backend.suspend != NULL &&
        !g_video.backend.suspend(g_video.backend_user_ctx, g_video.renderer)) {
        video_set_error(RGDS_ERR_SUBSYSTEM_FAIL, "video backend suspend failed");
        return RGDS_ERR_SUBSYSTEM_FAIL;
    }
    g_video.suspended = 1;
    g_video.stats.suspend_count++;
    return RGDS_OK;
}

rgds_status_t rgds_video_resume(rgds_runtime_ctx_t* ctx) {
    (void)ctx;
    if (!g_video.initialized) {
        return RGDS_ERR_BAD_STATE;
    }
    if (!video_check_owner_thread("rgds_video_resume called from non-owner thread")) {
        return RGDS_ERR_BAD_STATE;
    }
    if (!g_video.suspended) {
        return RGDS_OK;
    }
    if (g_video.backend.resume != NULL &&
        !g_video.backend.resume(g_video.backend_user_ctx, g_video.renderer)) {
        video_set_error(RGDS_ERR_SUBSYSTEM_FAIL, "video backend resume failed");
        return RGDS_ERR_SUBSYSTEM_FAIL;
    }
    g_video.suspended = 0;
    g_video.stats.resume_count++;
    return RGDS_OK;
}

s32 rgds_video_run_graphics_task(OSTask* t) {
    if (!g_video.initialized || g_video.suspended) {
        return -1;
    }
    if (!video_check_owner_thread("rgds_video_run_graphics_task called from non-owner thread")) {
        g_video.stats.tasks_rejected++;
        return -1;
    }
    if (t == NULL || t->t.type != M_GFXTASK || t->t.data_ptr == NULL) {
        g_video.stats.tasks_rejected++;
        video_set_error(RGDS_ERR_INVALID_ARG, "invalid OSTask for M_GFXTASK");
        return -1;
    }
    if (t->t.data_size != 0u && (t->t.data_size % sizeof(rgds_gbi_cmd_t)) != 0u) {
        g_video.stats.tasks_rejected++;
        video_set_error(RGDS_ERR_INVALID_ARG, "unaligned GBI display list size");
        return -1;
    }

    size_t max_cmds = (t->t.data_size != 0u)
        ? ((size_t)t->t.data_size / sizeof(rgds_gbi_cmd_t))
        : RGDS_VIDEO_MAX_DL_COMMANDS;

    if (!video_exec_dl((const rgds_gbi_cmd_t*)t->t.data_ptr, max_cmds)) {
        g_video.stats.tasks_rejected++;
        video_set_error(RGDS_ERR_SUBSYSTEM_FAIL, "GBI display list execution failed");
        return -1;
    }

    g_video.stats.tasks_executed++;
    return 0;
}

rgds_status_t rgds_video_swap_buffers(void* fb) {
    if (!g_video.initialized || g_video.suspended) {
        return RGDS_ERR_BAD_STATE;
    }
    if (!video_check_owner_thread("rgds_video_swap_buffers called from non-owner thread")) {
        return RGDS_ERR_BAD_STATE;
    }

    if (!video_flush_batch(0) || !g_video.backend.flush(g_video.backend_user_ctx, g_video.renderer)) {
        video_set_error(RGDS_ERR_SUBSYSTEM_FAIL, "video flush before swap failed");
        return RGDS_ERR_SUBSYSTEM_FAIL;
    }

    uint32_t present_id = g_video.bound_color_id;
    if (present_id == 0u) {
        present_id = g_video.stats.last_color_target_id;
    }
    if (present_id == 0u) {
        present_id = video_get_or_create_target(
            g_video.rdp.color_image_addr,
            (uint16_t)g_video.config.width,
            (uint16_t)g_video.config.height,
            0u);
        g_video.bound_color_id = present_id;
    }
    if (present_id == 0u) {
        video_set_error(RGDS_ERR_SUBSYSTEM_FAIL, "no color target to present");
        return RGDS_ERR_SUBSYSTEM_FAIL;
    }

    if (!g_video.backend.present_color(
            g_video.backend_user_ctx,
            g_video.renderer,
            present_id,
            0,
            0,
            g_video.config.width,
            g_video.config.height,
            g_video.config.linear_present)) {
        video_set_error(RGDS_ERR_SUBSYSTEM_FAIL, "present_color failed");
        return RGDS_ERR_SUBSYSTEM_FAIL;
    }

    if (!g_video.backend.swap_buffers(g_video.backend_user_ctx, g_video.renderer, fb)) {
        video_set_error(RGDS_ERR_SUBSYSTEM_FAIL, "swap_buffers failed");
        return RGDS_ERR_SUBSYSTEM_FAIL;
    }

    g_video.stats.swap_count++;
    return RGDS_OK;
}

void rgds_video_invalidate_texture_range(uintptr_t addr, size_t bytes) {
    if (!g_video.initialized || bytes == 0u) {
        return;
    }
    if (!video_check_owner_thread("rgds_video_invalidate_texture_range called from non-owner thread")) {
        return;
    }
    uintptr_t end = (addr + bytes >= addr) ? (addr + bytes) : UINTPTR_MAX;
    for (size_t i = 0u; i < RGDS_VIDEO_TEX_CACHE_CAP; ++i) {
        rgds_tex_entry_t* e = &g_video.textures[i];
        if (!e->valid) {
            continue;
        }
        uintptr_t t_end = (e->timg_addr + e->byte_size >= e->timg_addr)
            ? (e->timg_addr + e->byte_size)
            : UINTPTR_MAX;
        if (e->timg_addr < end && addr < t_end) {
            if (e->backend_tex_id != 0u) {
                (void)g_video.backend.texture_delete(
                    g_video.backend_user_ctx,
                    g_video.renderer,
                    e->backend_tex_id);
            }
            memset(e, 0, sizeof(*e));
            if (g_video.stats.active_textures > 0u) {
                g_video.stats.active_textures--;
            }
            g_video.stats.texture_invalidations++;
        }
    }
}

int rgds_video_is_initialized(void) {
    return g_video.initialized;
}

int rgds_video_is_suspended(void) {
    return g_video.suspended;
}

rgds_status_t rgds_video_get_stats(rgds_video_stats_t* out_stats) {
    if (out_stats == NULL) {
        return RGDS_ERR_INVALID_ARG;
    }
    *out_stats = g_video.stats;
    return RGDS_OK;
}

rgds_status_t rgds_video_get_rdp_state(rgds_rdp_state_t* out_state) {
    if (out_state == NULL) {
        return RGDS_ERR_INVALID_ARG;
    }
    *out_state = g_video.rdp;
    return RGDS_OK;
}

/* --------------------------------------------------------------------------
 * RGDS_SUBSYS_VIDEO vtable & subsystem descriptor
 * -------------------------------------------------------------------------- */

static rgds_status_t video_vtable_run_graphics_task(void* impl_ctx, void* ostask) {
    (void)impl_ctx;
    return (rgds_video_run_graphics_task((OSTask*)ostask) == 0)
        ? RGDS_OK
        : RGDS_ERR_SUBSYSTEM_FAIL;
}

static rgds_status_t video_vtable_swap_buffers(void* impl_ctx, void* fb) {
    (void)impl_ctx;
    return rgds_video_swap_buffers(fb);
}

static const rgds_video_vtable_t g_video_vtable = {
    .abi_version = RGDS_RUNTIME_ABI_VERSION,
    .struct_size = sizeof(rgds_video_vtable_t),
    .run_graphics_task = video_vtable_run_graphics_task,
    .swap_buffers = video_vtable_swap_buffers
};

static rgds_status_t video_subsys_init(void* impl_ctx, void* runtime_ctx) {
    return rgds_video_init_with_config((rgds_runtime_ctx_t*)runtime_ctx,
        (const rgds_video_config_t*)impl_ctx);
}

static void video_subsys_shutdown(void* impl_ctx, void* runtime_ctx) {
    (void)impl_ctx;
    rgds_video_shutdown((rgds_runtime_ctx_t*)runtime_ctx);
}

static rgds_status_t video_subsys_suspend(void* impl_ctx, void* runtime_ctx) {
    (void)impl_ctx;
    return rgds_video_suspend((rgds_runtime_ctx_t*)runtime_ctx);
}

static rgds_status_t video_subsys_resume(void* impl_ctx, void* runtime_ctx) {
    (void)impl_ctx;
    return rgds_video_resume((rgds_runtime_ctx_t*)runtime_ctx);
}

static const rgds_subsystem_desc_t g_video_subsys_desc = {
    .id = RGDS_SUBSYS_VIDEO,
    .name = "video",
    .abi_version = RGDS_RUNTIME_ABI_VERSION,
    .struct_size = sizeof(rgds_subsystem_desc_t),
    .dep_count = 1u,
    .deps = {RGDS_SUBSYS_CORE},
    .init = video_subsys_init,
    .shutdown = video_subsys_shutdown,
    .suspend = video_subsys_suspend,
    .resume = video_subsys_resume,
    .impl_ctx = NULL,
    .vtable = &g_video_vtable
};

const rgds_subsystem_desc_t* rgds_video_subsystem_descriptor(void) {
    return &g_video_subsys_desc;
}

rgds_status_t rgds_video_subsystem_register(rgds_runtime_ctx_t* ctx) {
    if (ctx == NULL) {
        return RGDS_ERR_INVALID_ARG;
    }
    return rgds_runtime_register_subsystem(ctx, &g_video_subsys_desc);
}

rgds_status_t rgds_video_subsystem_register_config(rgds_runtime_ctx_t* ctx, const rgds_video_config_t* cfg) {
    if (ctx == NULL || cfg == NULL || !cfg->diagnostic_only) {
        return RGDS_ERR_INVALID_ARG;
    }
    rgds_subsystem_desc_t desc = g_video_subsys_desc;
    desc.impl_ctx = (void*)cfg;
    return rgds_runtime_register_subsystem(ctx, &desc);
}
