#ifndef RGDS_VIDEO_H
#define RGDS_VIDEO_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "rgds_port_hooks.h"
#include "rgds_runtime.h"
#include "rgds_runtime_abi.h"

#ifdef __cplusplus
extern "C" {
#endif

/*
 * Standalone-safe OSTask / M_GFXTASK layout matching N64/LP64 donor headers
 * when PR_SPTASK_H / ULTRA64_SPTASK_H have not already been included.
 */
#if !defined(PR_SPTASK_H) && !defined(ULTRA64_SPTASK_H)
#ifndef M_NULTASK
#define M_NULTASK 0u
#endif
#ifndef M_GFXTASK
#define M_GFXTASK 1u
#endif
#ifndef M_AUDTASK
#define M_AUDTASK 2u
#endif

typedef struct rgds_ostask_t_s {
    uint32_t type;
    uint32_t flags;
    uint64_t* ucode_boot;
    uint32_t ucode_boot_size;
    uint64_t* ucode;
    uint32_t ucode_size;
    uint64_t* ucode_data;
    uint32_t ucode_data_size;
    uint64_t* dram_stack;
    uint32_t dram_stack_size;
    uint64_t* output_buff;
    uint64_t* output_buff_size;
    uint64_t* data_ptr;
    uint32_t data_size;
    uint64_t* yield_data_ptr;
    uint32_t yield_data_size;
} rgds_ostask_t_t;

struct OSTask {
    rgds_ostask_t_t t;
    long long int force_structure_alignment;
};
#endif

#define RGDS_VIDEO_DEFAULT_WIDTH  320
#define RGDS_VIDEO_DEFAULT_HEIGHT 240
#define RGDS_VIDEO_MAX_TILES      8u
#define RGDS_VIDEO_MAX_VTX        64u
#define RGDS_VIDEO_MAX_DL_DEPTH   18u
#define RGDS_VIDEO_SHADER_CACHE_CAP 128u
#define RGDS_VIDEO_TEX_CACHE_CAP    128u
#define RGDS_VIDEO_TARGET_CAP       16u

/* Generic video backend vtable (separated from N64 GBI/RDP translation).
 * Compatible with rgds64 single-owner-thread EGL/GLES3 model
 * (rg64_attach_current / rg64_present_color) and headless/software verification. */
typedef struct rgds_video_vertex_s {
    float position[4];
    float uv[2];
    uint8_t rgba[4];
} rgds_video_vertex_t;

typedef struct rgds_video_draw_state_s {
    uint32_t depth_test;
    uint32_t depth_write;
    uint32_t blend;
    uint32_t texture;
    uint32_t affine_shade;
    uint32_t decal;
    uint32_t fog;
    uint32_t alpha_compare;
    uint32_t coverage_times_alpha;
} rgds_video_draw_state_t;

typedef struct rgds_video_tile_desc_s {
    uint8_t mode; /* 0=normalized, 1=point, 2=three_point */
    uint8_t cms;
    uint8_t cmt;
    uint8_t masks;
    uint8_t maskt;
    uint8_t shifts;
    uint8_t shiftt;
    uint16_t uls;
    uint16_t ult;
    uint16_t clip_width;
    uint16_t clip_height;
} rgds_video_tile_desc_t;

typedef struct rgds_video_material_desc_s {
    uint32_t combine_w0;
    uint32_t combine_w1;
    uint32_t cycles;
    uint32_t texture0;
    uint32_t texture1;
    uint8_t primitive[4];
    uint8_t environment[4];
    uint8_t fog[4];
    uint8_t blend[4];
    uint8_t lod_fraction;
    uint8_t primitive_lod_fraction;
    uint8_t alpha_compare;
    uint8_t alpha_threshold;
    uint8_t coverage_times_alpha;
    rgds_video_tile_desc_t tile[2];
} rgds_video_material_desc_t;

typedef struct rgds_video_backend_ops_s {
    uint32_t abi_version;
    uint32_t struct_size;
    void* (*attach_current)(void* user_ctx, int width, int height);
    void (*detach_destroy)(void* user_ctx, void* renderer);
    uint32_t (*color_create)(void* user_ctx, void* renderer, int width, int height);
    uint32_t (*depth_create)(void* user_ctx, void* renderer, int width, int height);
    int (*color_delete)(void* user_ctx, void* renderer, uint32_t color_id);
    int (*depth_delete)(void* user_ctx, void* renderer, uint32_t depth_id);
    int (*bind_target)(void* user_ctx, void* renderer, uint32_t color_id, uint32_t depth_id);
    int (*clear_target)(void* user_ctx, void* renderer, unsigned mask, const float rgba[4], float depth);
    int (*scissor)(void* user_ctx, void* renderer, int x, int y, int width, int height);
    uint32_t (*texture_create)(void* user_ctx, void* renderer, int width, int height, const void* rgba);
    int (*texture_delete)(void* user_ctx, void* renderer, uint32_t tex_id);
    int (*submit_batch)(
        void* user_ctx,
        void* renderer,
        const rgds_video_draw_state_t* state,
        const rgds_video_material_desc_t* material,
        const rgds_video_vertex_t* vertices,
        size_t count);
    int (*flush)(void* user_ctx, void* renderer);
    int (*present_color)(
        void* user_ctx,
        void* renderer,
        uint32_t src_color_id,
        int x,
        int y,
        int width,
        int height,
        int linear);
    int (*swap_buffers)(void* user_ctx, void* renderer, void* fb);
    int (*suspend)(void* user_ctx, void* renderer);
    int (*resume)(void* user_ctx, void* renderer);
} rgds_video_backend_ops_t;

typedef struct rgds_video_config_s {
    int width;
    int height;
    int linear_present;
    const rgds_video_backend_ops_t* backend;
    void* backend_user_ctx;
    /* Partial decoder/headless/mock backend are diagnostic fixtures only. */
    int diagnostic_only;
} rgds_video_config_t;

/* N64 RDP / GBI tracked state (for verification, inspection, and batching) */
typedef struct rgds_rdp_tile_s {
    uint8_t fmt;
    uint8_t siz;
    uint16_t line;
    uint16_t tmem;
    uint8_t palette;
    uint8_t cms;
    uint8_t cmt;
    uint8_t masks;
    uint8_t maskt;
    uint8_t shifts;
    uint8_t shiftt;
    uint16_t uls;
    uint16_t ult;
    uint16_t lrs;
    uint16_t lrt;
    uint32_t timg_addr;
    uint16_t timg_width;
    uint8_t timg_fmt;
    uint8_t timg_siz;
    uint8_t valid;
} rgds_rdp_tile_t;

typedef struct rgds_rdp_state_s {
    uint32_t geometry_mode;
    uint32_t other_mode_l;
    uint32_t other_mode_h;
    uint32_t combine_w0;
    uint32_t combine_w1;
    uint8_t prim_color[4];
    uint8_t env_color[4];
    uint8_t fog_color[4];
    uint8_t blend_color[4];
    uint32_t fill_color;
    uint8_t prim_lod_min;
    uint8_t prim_lod_frac;
    int16_t fog_mul;
    int16_t fog_offset;
    uint8_t zmode;
    uint8_t cycle_type;
    uint8_t alpha_compare;
    uint8_t text_filt;
    bool depth_test;
    bool depth_write;
    bool blend_enable;
    bool decal_enable;
    bool fog_enable;
    bool coverage_times_alpha;
    bool texture_on;
    uint8_t texture_tile;
    uint8_t texture_level;
    uint16_t texture_scale_s;
    uint16_t texture_scale_t;
    int scissor[4]; /* x0, y0, x1, y1 */
    uint32_t color_image_addr;
    uint16_t color_image_width;
    uint8_t color_image_fmt;
    uint8_t color_image_siz;
    uint32_t depth_image_addr;
    uint32_t current_timg_addr;
    uint16_t current_timg_width;
    uint8_t current_timg_fmt;
    uint8_t current_timg_siz;
    rgds_rdp_tile_t tiles[RGDS_VIDEO_MAX_TILES];
} rgds_rdp_state_t;

typedef struct rgds_video_stats_s {
    uint64_t tasks_executed;
    uint64_t tasks_rejected;
    uint64_t dl_commands;
    uint64_t triangles;
    uint64_t rectangles;
    uint64_t batch_flushes;
    uint64_t flush_state;
    uint64_t flush_target;
    uint64_t shader_hits;
    uint64_t shader_misses;
    uint64_t shader_evictions;
    uint32_t active_shaders;
    uint64_t texture_hits;
    uint64_t texture_misses;
    uint64_t texture_evictions;
    uint64_t texture_invalidations;
    uint32_t active_textures;
    uint32_t active_color_targets;
    uint32_t active_depth_targets;
    uint64_t swap_count;
    uint64_t suspend_count;
    uint64_t resume_count;
    uint64_t owner_thread_violations;
    uint32_t last_color_target_id;
    uint32_t last_depth_target_id;
} rgds_video_stats_t;

/* N64 F3DEX2 GBI opcodes */
enum {
    RGDS_GBI_NOOP            = 0x00u,
    RGDS_GBI_VTX             = 0x01u,
    RGDS_GBI_MODIFYVTX       = 0x02u,
    RGDS_GBI_CULLDL          = 0x03u,
    RGDS_GBI_BRANCH_Z        = 0x04u,
    RGDS_GBI_TRI1            = 0x05u,
    RGDS_GBI_TRI2            = 0x06u,
    RGDS_GBI_TEXTURE         = 0xD7u,
    RGDS_GBI_POPMTX          = 0xD8u,
    RGDS_GBI_GEOMETRYMODE    = 0xD9u,
    RGDS_GBI_MTX             = 0xDAu,
    RGDS_GBI_MOVEWORD        = 0xDBu,
    RGDS_GBI_MOVEMEM         = 0xDCu,
    RGDS_GBI_DL              = 0xDEu,
    RGDS_GBI_ENDDL           = 0xDFu,
    RGDS_GBI_RDPHALF_1       = 0xE1u,
    RGDS_GBI_SETOTHERMODE_L  = 0xE2u,
    RGDS_GBI_SETOTHERMODE_H  = 0xE3u,
    RGDS_GBI_TEXRECT         = 0xE4u,
    RGDS_GBI_RDPLOADSYNC     = 0xE6u,
    RGDS_GBI_RDPPIPESYNC     = 0xE7u,
    RGDS_GBI_RDPTILESYNC     = 0xE8u,
    RGDS_GBI_RDPFULLSYNC     = 0xE9u,
    RGDS_GBI_SETSCISSOR      = 0xEDu,
    RGDS_GBI_LOADTLUT        = 0xF0u,
    RGDS_GBI_RDPHALF_2       = 0xF1u,
    RGDS_GBI_SETTILESIZE     = 0xF2u,
    RGDS_GBI_LOADBLOCK       = 0xF3u,
    RGDS_GBI_LOADTILE        = 0xF4u,
    RGDS_GBI_SETTILE         = 0xF5u,
    RGDS_GBI_FILLRECT        = 0xF6u,
    RGDS_GBI_SETFILLCOLOR    = 0xF7u,
    RGDS_GBI_SETFOGCOLOR     = 0xF8u,
    RGDS_GBI_SETBLENDCOLOR   = 0xF9u,
    RGDS_GBI_SETPRIMCOLOR    = 0xFAu,
    RGDS_GBI_SETENVCOLOR     = 0xFBu,
    RGDS_GBI_SETCOMBINE      = 0xFCu,
    RGDS_GBI_SETTIMG         = 0xFDu,
    RGDS_GBI_SETZIMG         = 0xFEu,
    RGDS_GBI_SETCIMG         = 0xFFu
};

/* Geometry mode & other mode bitfields */
#define RGDS_G_ZBUFFER           0x00000001u
#define RGDS_G_SHADE             0x00000004u
#define RGDS_G_CULL_FRONT        0x00000200u
#define RGDS_G_CULL_BACK         0x00000400u
#define RGDS_G_FOG               0x00010000u
#define RGDS_G_LIGHTING          0x00020000u

#define RGDS_OTHERMODE_L_AC_MASK     0x00000003u
#define RGDS_OTHERMODE_L_Z_CMP       0x00000010u
#define RGDS_OTHERMODE_L_Z_UPD       0x00000020u
#define RGDS_OTHERMODE_L_ZMODE_SHIFT 10u
#define RGDS_OTHERMODE_L_ZMODE_MASK  (3u << 10u)
#define RGDS_OTHERMODE_L_ZMODE_OPA   0u
#define RGDS_OTHERMODE_L_ZMODE_INTER 1u
#define RGDS_OTHERMODE_L_ZMODE_XLU   2u
#define RGDS_OTHERMODE_L_ZMODE_DEC   3u
#define RGDS_OTHERMODE_L_CVG_X_ALPHA 0x00001000u
#define RGDS_OTHERMODE_L_FORCE_BL    0x00004000u

#define RGDS_OTHERMODE_H_TEXTFILT_SHIFT 12u
#define RGDS_OTHERMODE_H_TEXTFILT_MASK  (3u << 12u)
#define RGDS_OTHERMODE_H_CYCLETIME_SHIFT 20u
#define RGDS_OTHERMODE_H_CYCLETIME_MASK  (3u << 20u)

#define RGDS_G_MW_FOG 0x08u

typedef struct rgds_gbi_cmd_s {
    uint32_t w0;
    uint32_t w1;
} rgds_gbi_cmd_t;

/* Lifecycle & subsystem API */
rgds_status_t rgds_video_init(rgds_runtime_ctx_t* ctx);
rgds_status_t rgds_video_init_with_config(rgds_runtime_ctx_t* ctx, const rgds_video_config_t* cfg);
void rgds_video_shutdown(rgds_runtime_ctx_t* ctx);
rgds_status_t rgds_video_suspend(rgds_runtime_ctx_t* ctx);
rgds_status_t rgds_video_resume(rgds_runtime_ctx_t* ctx);

/* PortRgds_RunGraphicsTask contract: returns 0 on success, -1 on error */
s32 rgds_video_run_graphics_task(OSTask* t);
rgds_status_t rgds_video_swap_buffers(void* fb);

/* Subsystem registration for RGDS_SUBSYS_VIDEO */
rgds_status_t rgds_video_subsystem_register(rgds_runtime_ctx_t* ctx);
/* Config must remain valid until init returns. */
rgds_status_t rgds_video_subsystem_register_config(rgds_runtime_ctx_t* ctx, const rgds_video_config_t* cfg);
const rgds_subsystem_desc_t* rgds_video_subsystem_descriptor(void);

/* Texture/TMEM cache invalidation (e.g. from P2.2 lowmem free/realloc) */
void rgds_video_invalidate_texture_range(uintptr_t addr, size_t bytes);

/* State & diagnostics */
int rgds_video_is_initialized(void);
int rgds_video_is_suspended(void);
rgds_status_t rgds_video_get_stats(rgds_video_stats_t* out_stats);
rgds_status_t rgds_video_get_rdp_state(rgds_rdp_state_t* out_state);

#ifdef __cplusplus
}
#endif

#endif /* RGDS_VIDEO_H */
