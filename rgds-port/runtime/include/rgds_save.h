#ifndef RGDS_SAVE_H
#define RGDS_SAVE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "rgds_port_hooks.h"
#include "rgds_runtime.h"

#ifdef __cplusplus
extern "C" {
#endif

/* --------------------------------------------------------------------------
 * Hardware / donor save geometry constants
 * -------------------------------------------------------------------------- */
#define RGDS_SAVE_SRAM_BASE         UINT32_C(0x08000000)
#define RGDS_SAVE_SRAM_SIZE         0x8000u  /* 32 KiB */

#define RGDS_SAVE_FLASH_BASE        UINT32_C(0x08000000)
#define RGDS_SAVE_FLASH_SIZE        0x20000u /* 128 KiB */
#define RGDS_SAVE_FLASH_PAGE_SIZE   128u     /* FLASH_BLOCK_SIZE */
#define RGDS_SAVE_FLASH_SECTOR_SIZE 0x4000u  /* 16 KiB (128 pages) */

#define RGDS_SAVE_ENVELOPE_MAGIC    UINT32_C(0x52475356) /* "RGSV" */
#define RGDS_SAVE_ENVELOPE_VERSION  1u

#define RGDS_SAVE_AUTOSAVE_PERIOD_TICKS   2400u /* 120s at 20 Hz */
#define RGDS_SAVE_AUTOSAVE_COOLDOWN_TICKS 100u  /* 5s minimum between event saves */

#define RGDS_SAVE_PATH_MAX          512u

/* Standalone-safe N64 PI I/O constants and OSIoMesg completion */
#ifndef OS_READ
#define OS_READ 0
#endif
#ifndef OS_WRITE
#define OS_WRITE 1
#endif

#if !defined(PR_OS_PI_H) && !defined(ULTRA64_PI_H) && !defined(RGDS_SAVE_OS_IO_MESG_DEFINED)
#define RGDS_SAVE_OS_IO_MESG_DEFINED 1
struct OSIoMesg {
    struct {
        uint16_t type;
        uint8_t pri;
        uint8_t status;
        void* retQueue;
    } hdr;
    void* dramAddr;
    uintptr_t devAddr;
    size_t size;
    void* piHandle;
};
#endif

/* --------------------------------------------------------------------------
 * Autosave gate & state (reused from oot-rgds-wt-unified/port/rgds_autosave.h)
 * -------------------------------------------------------------------------- */
typedef enum rgds_autosave_reason_e {
    RGDS_SAVE_AUTOSAVE_NONE = 0,
    RGDS_SAVE_AUTOSAVE_PERIODIC = 1,
    RGDS_SAVE_AUTOSAVE_EVENT = 2,
    RGDS_SAVE_AUTOSAVE_EXIT = 3
} rgds_autosave_reason_t;

typedef struct rgds_autosave_gate_s {
    uint8_t enabled;
    uint8_t game_mode;     /* 0 == normal gameplay */
    uint8_t file_num;      /* 0..2 valid */
    uint8_t has_player;
    uint8_t in_cutscene;
    uint8_t in_transition;
    uint8_t is_paused;
    uint8_t in_dialogue;
    uint8_t temp_state;    /* minigame / temporary override */
    uint8_t loaded_ok;     /* valid save header & active play serial */
    int16_t health;
    uint16_t entrance_index;
    uint8_t scene_id;
} rgds_autosave_gate_t;

typedef struct rgds_autosave_state_s {
    uint64_t ticks_since_save;
    uint64_t total_saves;
    uint32_t period_ticks;
    uint32_t cooldown_ticks;
} rgds_autosave_state_t;

/* --------------------------------------------------------------------------
 * Fault-injection testing hooks (reused from RGDS_AUTOSAVE_TESTING)
 * -------------------------------------------------------------------------- */
typedef enum rgds_save_fault_point_e {
    RGDS_SAVE_FAULT_NONE = 0,
    RGDS_SAVE_FAULT_CREATE = 1,
    RGDS_SAVE_FAULT_PARTIAL_WRITE = 2,
    RGDS_SAVE_FAULT_FILE_FSYNC = 3,
    RGDS_SAVE_FAULT_RENAME = 4,
    RGDS_SAVE_FAULT_DIR_SYNC = 5
} rgds_save_fault_point_t;

typedef struct rgds_save_config_s {
    const char* save_dir;
    const char* title_id;
    bool auto_flush_on_sram_write;
} rgds_save_config_t;

typedef struct rgds_save_stats_s {
    uint64_t sram_reads;
    uint64_t sram_writes;
    uint64_t flash_reads;
    uint64_t flash_writes;
    uint64_t flash_erases;
    uint64_t flushes;
    uint64_t recoveries;
    uint64_t mirror_failures; /* durable envelope OK, raw export failed */
    bool sram_dirty;
    bool flash_open;
    bool suspended;
} rgds_save_stats_t;

/* --------------------------------------------------------------------------
 * Subsystem lifecycle & configuration
 * -------------------------------------------------------------------------- */
rgds_status_t rgds_save_subsystem_register(rgds_runtime_ctx_t* ctx);
const rgds_subsystem_desc_t* rgds_save_subsystem_descriptor(void);

rgds_status_t rgds_save_configure(const rgds_save_config_t* cfg);
rgds_status_t rgds_save_flush(void);
rgds_status_t rgds_save_get_stats(rgds_save_stats_t* out_stats);

/* --------------------------------------------------------------------------
 * PortRgds_* save hook implementations
 * -------------------------------------------------------------------------- */
s32 rgds_save_sram_transfer(OSIoMesg* m, s32 dir);
s32 rgds_save_flash_open(void);
s32 rgds_save_flash_read(u32 offset, void* dst, size_t bytes);
s32 rgds_save_flash_write_atomic(u32 offset, const void* src, size_t bytes);
s32 rgds_save_flash_erase(u32 offset, size_t bytes);

/* --------------------------------------------------------------------------
 * Integrity, atomic I/O, autosave gate, and config persistence
 * -------------------------------------------------------------------------- */
uint32_t rgds_save_crc32(const void* data, size_t len);

rgds_status_t rgds_save_atomic_write_raw(const char* path, const void* data, size_t len);
rgds_status_t rgds_save_atomic_write_envelope(
    const char* path,
    uint32_t tag,
    const void* payload,
    size_t payload_len);
rgds_status_t rgds_save_read_envelope(
    const char* path,
    uint32_t expected_tag,
    void* out_payload,
    size_t max_len,
    size_t* out_len,
    bool* out_recovered_from_bak);

void rgds_save_autosave_init(rgds_autosave_state_t* st);
int rgds_save_autosave_is_safe(const rgds_autosave_gate_t* g);
rgds_autosave_reason_t rgds_save_autosave_tick(
    rgds_autosave_state_t* st,
    const rgds_autosave_gate_t* g,
    int event_pending,
    int exiting);
rgds_status_t rgds_save_autosave_write(
    const char* dir,
    const uint8_t* sram,
    size_t len);

rgds_status_t rgds_save_config_write(
    const char* dir,
    const void* cfg_blob,
    size_t len);
rgds_status_t rgds_save_config_read(
    const char* dir,
    void* out_blob,
    size_t max_len,
    size_t* out_len,
    bool* out_recovered_from_bak);

/* Fault-injection control */
void rgds_save_test_fail(rgds_save_fault_point_t point, unsigned occurrence);

#ifdef __cplusplus
}
#endif

#endif /* RGDS_SAVE_H */
