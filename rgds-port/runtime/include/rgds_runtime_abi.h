#ifndef RGDS_RUNTIME_ABI_H
#define RGDS_RUNTIME_ABI_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define RGDS_RUNTIME_ABI_VERSION_MAJOR 2u
#define RGDS_RUNTIME_ABI_VERSION_MINOR 1u
#define RGDS_RUNTIME_ABI_VERSION_PATCH 0u

#define RGDS_RUNTIME_ABI_PACK_VERSION(maj, min, pat) \
    ((((uint32_t)(maj) & 0xFFu) << 16) |             \
     (((uint32_t)(min) & 0xFFu) << 8) |              \
     ((uint32_t)(pat) & 0xFFu))

#define RGDS_RUNTIME_ABI_VERSION_GET_MAJOR(v) (((uint32_t)(v) >> 16) & 0xFFu)
#define RGDS_RUNTIME_ABI_VERSION_GET_MINOR(v) (((uint32_t)(v) >> 8) & 0xFFu)
#define RGDS_RUNTIME_ABI_VERSION_GET_PATCH(v) ((uint32_t)(v) & 0xFFu)

#define RGDS_RUNTIME_ABI_VERSION                        \
    RGDS_RUNTIME_ABI_PACK_VERSION(                      \
        RGDS_RUNTIME_ABI_VERSION_MAJOR,                 \
        RGDS_RUNTIME_ABI_VERSION_MINOR,                 \
        RGDS_RUNTIME_ABI_VERSION_PATCH)

#define RGDS_RUNTIME_ABI_MAGIC     UINT32_C(0x52474453) /* "RGDS" */
#define RGDS_GAME_DESCRIPTOR_MAGIC UINT32_C(0x52474447) /* "RGDG" */

typedef enum rgds_status_e {
    RGDS_OK = 0,
    RGDS_ERR_INVALID_ARG = -1,
    RGDS_ERR_ABI_MISMATCH = -2,
    RGDS_ERR_BAD_STATE = -3,
    RGDS_ERR_ALREADY_INIT = -4,
    RGDS_ERR_SUBSYSTEM_FAIL = -5,
    RGDS_ERR_DEPENDENCY_CYCLE = -6,
    RGDS_ERR_RESOURCE_LIMIT = -7,
    RGDS_ERR_OOM = -8,
    RGDS_ERR_UNIMPLEMENTED = -9,
    RGDS_ERR_GAME_FAULT = -10
} rgds_status_t;

typedef enum rgds_lifecycle_state_e {
    RGDS_STATE_UNINITIALIZED = 0,
    RGDS_STATE_INITIALIZING = 1,
    RGDS_STATE_READY = 2,
    RGDS_STATE_RUNNING = 3,
    RGDS_STATE_SUSPENDED = 4,
    RGDS_STATE_SHUTTING_DOWN = 5,
    RGDS_STATE_STOPPED = 6,
    RGDS_STATE_FAULTED = 7
} rgds_lifecycle_state_t;

enum {
    RGDS_GAME_FLAG_NONE = 0u,
    RGDS_GAME_FLAG_USES_FLASHRAM = (1u << 0),
    RGDS_GAME_FLAG_USES_SRAM = (1u << 1),
    RGDS_GAME_FLAG_DUAL_SCREEN = (1u << 2)
};

typedef struct rgds_game_descriptor_s {
    uint32_t magic;
    uint32_t struct_size;
    uint32_t abi_version;
    uint32_t flags;
    const char* title_id;
    const char* title_name;
    void (*main_entry)(void* arg);
    void* main_arg;
    rgds_status_t (*pre_main)(void* user_ctx);
    rgds_status_t (*post_main)(void* user_ctx);
    rgds_status_t (*on_suspend)(void* user_ctx);
    rgds_status_t (*on_resume)(void* user_ctx);
    void (*on_shutdown)(void* user_ctx);
    void* user_ctx;
} rgds_game_descriptor_t;

typedef enum rgds_subsystem_id_e {
    RGDS_SUBSYS_CORE = 0,        /* P2.2: memory, DMA, VROM, threads, timers, events */
    RGDS_SUBSYS_ASSET_RECON = 1, /* P2.3: asset reconstruction / VROM mapping */
    RGDS_SUBSYS_VIDEO = 2,       /* P2.4: video / rgds64 */
    RGDS_SUBSYS_AUDIO = 3,       /* P2.5: audio synthesis / AI */
    RGDS_SUBSYS_INPUT = 4,       /* P2.6: input / dual-screen / touch */
    RGDS_SUBSYS_SAVE = 5,        /* P2.7: SRAM + FlashRAM persistence */
    RGDS_SUBSYS_MENU = 6,        /* P2.8: menu / overlay */
    RGDS_SUBSYS_PERF = 7,        /* P2.9: perf / pacing */
    RGDS_SUBSYS_COUNT = 8
} rgds_subsystem_id_t;

/* Subsystem interface vtables: every unimplemented slot remains NULL. */

typedef struct rgds_core_vtable_s {
    uint32_t abi_version;
    uint32_t struct_size;
    void* (*alloc_low_arena)(size_t bytes, size_t align);
    void (*free_low_arena)(void* ptr);
    rgds_status_t (*pump_events)(void* impl_ctx);
    uint64_t (*monotonic_ns)(void* impl_ctx);
} rgds_core_vtable_t;

typedef struct rgds_asset_recon_vtable_s {
    uint32_t abi_version;
    uint32_t struct_size;
    rgds_status_t (*mount_vrom)(void* impl_ctx, const char* path);
    rgds_status_t (*resolve_segment)(void* impl_ctx, uint32_t vrom_addr, void* dst, size_t bytes);
} rgds_asset_recon_vtable_t;

typedef struct rgds_video_vtable_s {
    uint32_t abi_version;
    uint32_t struct_size;
    rgds_status_t (*run_graphics_task)(void* impl_ctx, void* ostask);
    rgds_status_t (*swap_buffers)(void* impl_ctx, void* fb);
} rgds_video_vtable_t;

typedef struct rgds_audio_vtable_s {
    uint32_t abi_version;
    uint32_t struct_size;
    rgds_status_t (*run_audio_task)(void* impl_ctx, void* ostask);
    int32_t (*set_rate)(void* impl_ctx, uint32_t rate);
    rgds_status_t (*queued_frames)(void* impl_ctx, uint32_t* out_frames);
    rgds_status_t (*submit_pcm)(void* impl_ctx, const int16_t* pcm, uint32_t frames);
} rgds_audio_vtable_t;

typedef struct rgds_input_vtable_s {
    uint32_t abi_version;
    uint32_t struct_size;
    rgds_status_t (*poll)(void* impl_ctx);
    rgds_status_t (*read_touch)(void* impl_ctx, int32_t* out_x, int32_t* out_y, int32_t* out_pressed);
} rgds_input_vtable_t;

typedef struct rgds_save_vtable_s {
    uint32_t abi_version;
    uint32_t struct_size;
    rgds_status_t (*sram_transfer)(void* impl_ctx, void* iomesg, int32_t direction);
    rgds_status_t (*flash_open)(void* impl_ctx);
    rgds_status_t (*flash_read)(void* impl_ctx, uint32_t offset, void* dst, size_t bytes);
    rgds_status_t (*flash_write_atomic)(void* impl_ctx, uint32_t offset, const void* src, size_t bytes);
    rgds_status_t (*flash_erase)(void* impl_ctx, uint32_t offset, size_t bytes);
} rgds_save_vtable_t;

typedef struct rgds_menu_vtable_s {
    uint32_t abi_version;
    uint32_t struct_size;
    rgds_status_t (*render_overlay)(void* impl_ctx);
    rgds_status_t (*handle_event)(void* impl_ctx, uint32_t event_id);
} rgds_menu_vtable_t;

typedef struct rgds_perf_vtable_s {
    uint32_t abi_version;
    uint32_t struct_size;
    rgds_status_t (*begin_frame)(void* impl_ctx);
    rgds_status_t (*end_frame)(void* impl_ctx);
} rgds_perf_vtable_t;

typedef struct rgds_subsystem_desc_s {
    rgds_subsystem_id_t id;
    const char* name;
    uint32_t abi_version;
    uint32_t struct_size;
    uint32_t dep_count;
    rgds_subsystem_id_t deps[RGDS_SUBSYS_COUNT];
    rgds_status_t (*init)(void* impl_ctx, void* runtime_ctx);
    void (*shutdown)(void* impl_ctx, void* runtime_ctx);
    rgds_status_t (*suspend)(void* impl_ctx, void* runtime_ctx);
    rgds_status_t (*resume)(void* impl_ctx, void* runtime_ctx);
    void* impl_ctx;
    const void* vtable;
} rgds_subsystem_desc_t;

#ifdef __cplusplus
}
#endif

#endif /* RGDS_RUNTIME_ABI_H */
