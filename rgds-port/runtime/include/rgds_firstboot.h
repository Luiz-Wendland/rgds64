#ifndef RGDS_FIRSTBOOT_H
#define RGDS_FIRSTBOOT_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "rgds_dma_vrom.h"
#include "rgds_runtime.h"

#ifdef __cplusplus
extern "C" {
#endif

#define RGDS_FIRSTBOOT_CACHE_MAGIC "RGDSFB1\0"
#define RGDS_FIRSTBOOT_CACHE_MAGIC_LEN 8u
#define RGDS_FIRSTBOOT_CACHE_FORMAT_VERSION 2u
#define RGDS_FIRSTBOOT_MAX_CACHE_SIZE (128u * 1024u * 1024u)
#define RGDS_FIRSTBOOT_ID_MAX 32u
#define RGDS_FIRSTBOOT_SHA256_LEN 32u
#define RGDS_FIRSTBOOT_ROM_HEADER_MIN 0x1000u

typedef enum rgds_rom_format_e {
    RGDS_ROM_FORMAT_UNKNOWN = 0,
    RGDS_ROM_FORMAT_Z64 = 1, /* 0x80 0x37 0x12 0x40 (big-endian native N64) */
    RGDS_ROM_FORMAT_N64 = 2, /* 0x40 0x12 0x37 0x80 (little-endian 32-bit word-swapped) */
    RGDS_ROM_FORMAT_V64 = 3  /* 0x37 0x80 0x40 0x12 (byte-swapped 16-bit) */
} rgds_rom_format_t;

typedef enum rgds_firstboot_stage_e {
    RGDS_FB_STAGE_LOCATE = 0,
    RGDS_FB_STAGE_VALIDATE = 1,
    RGDS_FB_STAGE_CACHE_CHECK = 2,
    RGDS_FB_STAGE_RECONSTRUCT = 3,
    RGDS_FB_STAGE_VERIFY = 4,
    RGDS_FB_STAGE_PUBLISH = 5,
    RGDS_FB_STAGE_SEAL = 6,
    RGDS_FB_STAGE_DONE = 7
} rgds_firstboot_stage_t;

typedef enum rgds_firstboot_cache_status_e {
    RGDS_FB_CACHE_NONE = 0,
    RGDS_FB_CACHE_HIT = 1,
    RGDS_FB_CACHE_REBUILT = 2,
    RGDS_FB_CACHE_INVALIDATED_ROM = 3,
    RGDS_FB_CACHE_INVALIDATED_RULES = 4,
    RGDS_FB_CACHE_INVALIDATED_VERSION = 5,
    RGDS_FB_CACHE_INVALIDATED_CORRUPT = 6
} rgds_firstboot_cache_status_t;

typedef enum rgds_firstboot_fault_point_e {
    RGDS_FB_FAULT_NONE = 0,
    RGDS_FB_FAULT_SHORT_WRITE = 1,
    RGDS_FB_FAULT_DISK_FULL = 2,
    RGDS_FB_FAULT_FSYNC = 3,
    RGDS_FB_FAULT_RENAME = 4,
    RGDS_FB_FAULT_DIR_FSYNC = 5,
    RGDS_FB_FAULT_INTERRUPTED = 6
} rgds_firstboot_fault_point_t;

typedef struct rgds_rom_info_s {
    rgds_rom_format_t format;
    size_t size;
    uint32_t crc1;
    uint32_t crc2;
    char cart_id[5];
    char region;
    uint8_t revision;
    char internal_name[21];
    uint8_t sha256[RGDS_FIRSTBOOT_SHA256_LEN];
} rgds_rom_info_t;

typedef struct rgds_firstboot_manifest_s {
    const char* title_id;
    const char* donor_id;
    uint32_t reconstructor_version;
    uint8_t rules_digest[RGDS_FIRSTBOOT_SHA256_LEN];
    size_t expected_rom_size;
    char expected_region;
    bool check_revision;
    uint8_t expected_revision;
    bool check_crc;
    uint32_t expected_crc1;
    uint32_t expected_crc2;
    bool check_sha256;
    uint8_t expected_rom_sha256[RGDS_FIRSTBOOT_SHA256_LEN];
} rgds_firstboot_manifest_t;

typedef void (*rgds_firstboot_progress_fn)(
    void* user_ctx,
    rgds_firstboot_stage_t stage,
    uint32_t completed,
    uint32_t total,
    const char* detail);

typedef rgds_status_t (*rgds_firstboot_build_fn)(
    void* user_ctx,
    const uint8_t* normalized_rom,
    size_t rom_size,
    const rgds_rom_info_t* rom_info,
    uint8_t** out_payload,
    size_t* out_payload_size);

typedef struct rgds_firstboot_config_s {
    const rgds_firstboot_manifest_t* manifest;
    const char* rom_path;
    const char* cache_path;
    rgds_firstboot_build_fn build_fn;
    void* build_ctx;
    rgds_firstboot_progress_fn progress_fn;
    void* progress_ctx;
    /* Required for unreconstructed VROM reads; the provider translates guest
     * ranges to its actual native payload layout. No implicit flat-cache map. */
    rgds_vrom_reconstruct_fn vrom_reconstruct_fn;
    void* vrom_reconstruct_ctx;
    rgds_firstboot_fault_point_t fault_point;
    int last_errno;
} rgds_firstboot_config_t;

typedef struct rgds_firstboot_result_s {
    rgds_firstboot_cache_status_t cache_status;
    rgds_rom_info_t rom_info;
    uint8_t* payload;
    size_t payload_size;
    uint8_t payload_sha256[RGDS_FIRSTBOOT_SHA256_LEN];
    bool loaded_from_cache;
    int last_errno;
} rgds_firstboot_result_t;

/* Self-contained SHA-256 helper */
void rgds_firstboot_sha256(
    const void* data,
    size_t len,
    uint8_t out_digest[RGDS_FIRSTBOOT_SHA256_LEN]);

/* ROM format detection, byte-order normalization, and header/digest inspection */
rgds_rom_format_t rgds_firstboot_detect_rom_format(const uint8_t* data, size_t size);
rgds_status_t rgds_firstboot_normalize_rom(uint8_t* data, size_t size, rgds_rom_format_t* out_format);
rgds_status_t rgds_firstboot_inspect_rom(const uint8_t* normalized_rom, size_t size, rgds_rom_info_t* out_info);
rgds_status_t rgds_firstboot_validate_rom(
    const rgds_rom_info_t* info,
    const rgds_firstboot_manifest_t* manifest);

/* Atomic cache publish & load/invalidation. SHA-256 binds cache identity and
 * detects accidental corruption; it is not a signature. A cache-only load
 * requires a ROM digest pinned by the caller or manifest. Version 2 rejects
 * old reconstruction semantics (notably texture storage order). After rename,
 * a directory-fsync error means publication durability is unknown; the new
 * complete generation may already be visible. */
rgds_status_t rgds_firstboot_publish_cache(
    const char* cache_path,
    const rgds_firstboot_manifest_t* manifest,
    const uint8_t rom_sha256[RGDS_FIRSTBOOT_SHA256_LEN],
    const uint8_t* payload,
    size_t payload_size,
    rgds_firstboot_fault_point_t fault_point,
    int* out_errno);

rgds_status_t rgds_firstboot_load_cache(
    const char* cache_path,
    const rgds_firstboot_manifest_t* manifest,
    const uint8_t* expected_rom_sha256,
    uint8_t** out_payload,
    size_t* out_payload_size,
    uint8_t out_payload_sha256[RGDS_FIRSTBOOT_SHA256_LEN],
    rgds_firstboot_cache_status_t* out_status,
    int* out_errno);

/* Full first-boot flow: locate -> validate -> cache check -> reconstruct -> verify -> publish */
rgds_status_t rgds_firstboot_run(
    rgds_firstboot_config_t* config,
    rgds_firstboot_result_t* out_result);
void rgds_firstboot_result_free(rgds_firstboot_result_t* result);

/* Page-aligned NOBITS asset buffer sealing via mprotect(PROT_READ) */
rgds_status_t rgds_firstboot_seal_nobits(void* addr, size_t size);

/* RGDS_SUBSYS_ASSET_RECON subsystem integration */
const rgds_subsystem_desc_t* rgds_firstboot_subsystem_descriptor(void);
rgds_status_t rgds_firstboot_subsystem_register(rgds_runtime_ctx_t* ctx);
rgds_status_t rgds_firstboot_subsystem_bind_config(
    rgds_runtime_ctx_t* ctx,
    const rgds_firstboot_config_t* config);
/* Borrowed result: payload remains owned by the subsystem; do not free it. */
rgds_status_t rgds_firstboot_subsystem_get_result(
    const rgds_runtime_ctx_t* ctx,
    rgds_firstboot_result_t* out_result);

#ifdef __cplusplus
}
#endif

#endif /* RGDS_FIRSTBOOT_H */
