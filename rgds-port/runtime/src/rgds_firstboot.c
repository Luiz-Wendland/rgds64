#define _POSIX_C_SOURCE 200809L

#include "rgds_firstboot.h"

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>

#define RGDS_FB_MAX_ROM_SIZE (128u * 1024u * 1024u)
static uint32_t read_be32(const uint8_t* p) {
    return ((uint32_t)p[0] << 24) |
           ((uint32_t)p[1] << 16) |
           ((uint32_t)p[2] << 8) |
           ((uint32_t)p[3]);
}

static void report_progress(
    const rgds_firstboot_config_t* cfg,
    rgds_firstboot_stage_t stage,
    uint32_t completed,
    uint32_t total,
    const char* detail) {
    if (cfg != NULL && cfg->progress_fn != NULL) {
        cfg->progress_fn(cfg->progress_ctx, stage, completed, total, detail);
    }
}

static rgds_status_t read_regular_file(
    const char* path,
    size_t max_bytes,
    uint8_t** out_buf,
    size_t* out_size,
    int* out_errno) {
    if (out_errno != NULL) {
        *out_errno = 0;
    }
    if (path == NULL || path[0] == '\0' || out_buf == NULL || out_size == NULL) {
        return RGDS_ERR_INVALID_ARG;
    }
    *out_buf = NULL;
    *out_size = 0u;

    int fd = open(path, O_RDONLY | O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK);
    if (fd < 0) {
        if (out_errno != NULL) {
            *out_errno = errno;
        }
        return RGDS_ERR_SUBSYSTEM_FAIL;
    }

    struct stat st;
    if (fstat(fd, &st) != 0) {
        if (out_errno != NULL) {
            *out_errno = errno;
        }
        close(fd);
        return RGDS_ERR_SUBSYSTEM_FAIL;
    }
    if (!S_ISREG(st.st_mode) || st.st_size < 0 || (uint64_t)st.st_size > (uint64_t)max_bytes) {
        close(fd);
        return RGDS_ERR_INVALID_ARG;
    }

    size_t total = (size_t)st.st_size;
    if (total == 0u) {
        close(fd);
        return RGDS_ERR_INVALID_ARG;
    }

    uint8_t* buf = (uint8_t*)malloc(total);
    if (buf == NULL) {
        close(fd);
        return RGDS_ERR_OOM;
    }

    size_t off = 0u;
    while (off < total) {
        ssize_t n = read(fd, buf + off, total - off);
        if (n < 0) {
            if (errno == EINTR) {
                continue;
            }
            if (out_errno != NULL) {
                *out_errno = errno;
            }
            free(buf);
            close(fd);
            return RGDS_ERR_SUBSYSTEM_FAIL;
        }
        if (n == 0) {
            if (out_errno != NULL) *out_errno = EIO;
            free(buf);
            close(fd);
            return RGDS_ERR_SUBSYSTEM_FAIL;
        }
        off += (size_t)n;
    }

    uint8_t extra;
    ssize_t tail;
    do { tail = read(fd, &extra, 1u); } while (tail < 0 && errno == EINTR);
    if (tail != 0) {
        if (out_errno != NULL) *out_errno = tail < 0 ? errno : EIO;
        free(buf);
        close(fd);
        return RGDS_ERR_SUBSYSTEM_FAIL;
    }
    close(fd);
    *out_buf = buf;
    *out_size = total;
    return RGDS_OK;
}

/* -------------------------------------------------------------------------- */
/* ROM Format Detection, Normalization & Validation                           */
/* -------------------------------------------------------------------------- */

rgds_rom_format_t rgds_firstboot_detect_rom_format(const uint8_t* data, size_t size) {
    if (data == NULL || size < 4u || (size % 4u) != 0u) {
        return RGDS_ROM_FORMAT_UNKNOWN;
    }
    if (data[0] == 0x80u && data[1] == 0x37u && data[2] == 0x12u && data[3] == 0x40u) {
        return RGDS_ROM_FORMAT_Z64;
    }
    if (data[0] == 0x40u && data[1] == 0x12u && data[2] == 0x37u && data[3] == 0x80u) {
        return RGDS_ROM_FORMAT_N64;
    }
    if (data[0] == 0x37u && data[1] == 0x80u && data[2] == 0x40u && data[3] == 0x12u) {
        return RGDS_ROM_FORMAT_V64;
    }
    return RGDS_ROM_FORMAT_UNKNOWN;
}

rgds_status_t rgds_firstboot_normalize_rom(
    uint8_t* data,
    size_t size,
    rgds_rom_format_t* out_format) {
    if (data == NULL || size < RGDS_FIRSTBOOT_ROM_HEADER_MIN || (size % 4u) != 0u) {
        return RGDS_ERR_INVALID_ARG;
    }
    rgds_rom_format_t fmt = rgds_firstboot_detect_rom_format(data, size);
    if (out_format != NULL) {
        *out_format = fmt;
    }
    if (fmt == RGDS_ROM_FORMAT_UNKNOWN) {
        return RGDS_ERR_INVALID_ARG;
    }
    if (fmt == RGDS_ROM_FORMAT_N64) {
        for (size_t i = 0u; i < size; i += 4u) {
            uint8_t b0 = data[i + 0u];
            uint8_t b1 = data[i + 1u];
            uint8_t b2 = data[i + 2u];
            uint8_t b3 = data[i + 3u];
            data[i + 0u] = b3;
            data[i + 1u] = b2;
            data[i + 2u] = b1;
            data[i + 3u] = b0;
        }
    } else if (fmt == RGDS_ROM_FORMAT_V64) {
        for (size_t i = 0u; i < size; i += 2u) {
            uint8_t b0 = data[i + 0u];
            data[i + 0u] = data[i + 1u];
            data[i + 1u] = b0;
        }
    }
    return RGDS_OK;
}

rgds_status_t rgds_firstboot_inspect_rom(
    const uint8_t* normalized_rom,
    size_t size,
    rgds_rom_info_t* out_info) {
    if (normalized_rom == NULL || out_info == NULL || size < RGDS_FIRSTBOOT_ROM_HEADER_MIN) {
        return RGDS_ERR_INVALID_ARG;
    }
    if (rgds_firstboot_detect_rom_format(normalized_rom, size) != RGDS_ROM_FORMAT_Z64) {
        return RGDS_ERR_INVALID_ARG;
    }
    memset(out_info, 0, sizeof(*out_info));
    out_info->format = RGDS_ROM_FORMAT_Z64;
    out_info->size = size;
    out_info->crc1 = read_be32(normalized_rom + 0x10u);
    out_info->crc2 = read_be32(normalized_rom + 0x14u);
    memcpy(out_info->internal_name, normalized_rom + 0x20u, 20u);
    out_info->internal_name[20] = '\0';
    memcpy(out_info->cart_id, normalized_rom + 0x3Bu, 4u);
    out_info->cart_id[4] = '\0';
    out_info->region = (char)normalized_rom[0x3Eu];
    out_info->revision = normalized_rom[0x3Fu];
    rgds_firstboot_sha256(normalized_rom, size, out_info->sha256);
    return RGDS_OK;
}

rgds_status_t rgds_firstboot_validate_rom(
    const rgds_rom_info_t* info,
    const rgds_firstboot_manifest_t* manifest) {
    if (info == NULL || manifest == NULL) {
        return RGDS_ERR_INVALID_ARG;
    }
    if (info->format != RGDS_ROM_FORMAT_Z64 || info->size < RGDS_FIRSTBOOT_ROM_HEADER_MIN) {
        return RGDS_ERR_INVALID_ARG;
    }
    if (manifest->expected_rom_size != 0u && info->size != manifest->expected_rom_size) {
        return RGDS_ERR_ABI_MISMATCH;
    }
    if (manifest->expected_region != '\0' && info->region != manifest->expected_region) {
        return RGDS_ERR_ABI_MISMATCH;
    }
    if (manifest->check_revision && info->revision != manifest->expected_revision) {
        return RGDS_ERR_ABI_MISMATCH;
    }
    if (manifest->check_crc &&
        (info->crc1 != manifest->expected_crc1 || info->crc2 != manifest->expected_crc2)) {
        return RGDS_ERR_ABI_MISMATCH;
    }
    if (manifest->check_sha256 &&
        memcmp(info->sha256, manifest->expected_rom_sha256, RGDS_FIRSTBOOT_SHA256_LEN) != 0) {
        return RGDS_ERR_ABI_MISMATCH;
    }
    return RGDS_OK;
}

/* -------------------------------------------------------------------------- */
/* First-Boot Flow (cache IO and SHA-256 in separate runtime modules)         */
/* -------------------------------------------------------------------------- */

rgds_status_t rgds_firstboot_run(
    rgds_firstboot_config_t* config,
    rgds_firstboot_result_t* out_result) {
    if (config == NULL || config->manifest == NULL || out_result == NULL) {
        return RGDS_ERR_INVALID_ARG;
    }
    memset(out_result, 0, sizeof(*out_result));
    config->last_errno = 0;

    uint8_t* rom_buf = NULL;
    size_t rom_size = 0u;
    bool have_rom = false;

    report_progress(config, RGDS_FB_STAGE_LOCATE, 0u, 1u, "locating inputs");
    if (config->rom_path != NULL && config->rom_path[0] != '\0') {
        int io_err = 0;
        rgds_status_t st = read_regular_file(
            config->rom_path,
            RGDS_FB_MAX_ROM_SIZE,
            &rom_buf,
            &rom_size,
            &io_err);
        if (st == RGDS_OK) {
            have_rom = true;
        } else if (!(io_err == ENOENT && config->manifest->check_sha256 &&
                     config->cache_path != NULL && config->cache_path[0] != '\0')) {
            config->last_errno = io_err;
            out_result->last_errno = io_err;
            return st;
        }
        /* An absent cartridge is acceptable only through a pinned cache.
         * Do not fall back for permission errors, bad ROMs or other I/O failures. */
    }

    if (have_rom) {
        report_progress(config, RGDS_FB_STAGE_VALIDATE, 0u, 1u, "normalizing and validating ROM");
        rgds_rom_format_t orig_fmt = RGDS_ROM_FORMAT_UNKNOWN;
        rgds_status_t st = rgds_firstboot_normalize_rom(rom_buf, rom_size, &orig_fmt);
        if (st != RGDS_OK) {
            free(rom_buf);
            return st;
        }
        st = rgds_firstboot_inspect_rom(rom_buf, rom_size, &out_result->rom_info);
        if (st != RGDS_OK) {
            free(rom_buf);
            return st;
        }
        st = rgds_firstboot_validate_rom(&out_result->rom_info, config->manifest);
        if (st != RGDS_OK) {
            free(rom_buf);
            return st;
        }
        out_result->rom_info.format = orig_fmt;
        report_progress(config, RGDS_FB_STAGE_VALIDATE, 1u, 1u, "ROM validated");
    } else if (config->cache_path == NULL || config->cache_path[0] == '\0') {
        return RGDS_ERR_INVALID_ARG;
    }

    rgds_firstboot_cache_status_t cache_status = RGDS_FB_CACHE_NONE;
    if (config->cache_path != NULL && config->cache_path[0] != '\0') {
        report_progress(config, RGDS_FB_STAGE_CACHE_CHECK, 0u, 1u, "checking cache");
        const uint8_t* expected_sha = NULL;
        if (have_rom) {
            expected_sha = out_result->rom_info.sha256;
        } else if (config->manifest->check_sha256) {
            expected_sha = config->manifest->expected_rom_sha256;
        }
        int io_err = 0;
        rgds_status_t cst = rgds_firstboot_load_cache(
            config->cache_path,
            config->manifest,
            expected_sha,
            &out_result->payload,
            &out_result->payload_size,
            out_result->payload_sha256,
            &cache_status,
            &io_err);
        if (cst == RGDS_OK) {
            if (!have_rom) {
                /* Only the pinned digest is known; do not invent header metadata. */
                memcpy(out_result->rom_info.sha256, expected_sha, RGDS_FIRSTBOOT_SHA256_LEN);
            }
            free(rom_buf);
            out_result->cache_status = RGDS_FB_CACHE_HIT;
            out_result->loaded_from_cache = true;
            report_progress(config, RGDS_FB_STAGE_DONE, 1u, 1u, "cache hit");
            return RGDS_OK;
        }
        if (!have_rom || (cst != RGDS_ERR_BAD_STATE && cst != RGDS_ERR_ABI_MISMATCH)) {
            free(rom_buf);
            out_result->cache_status = cache_status;
            config->last_errno = io_err;
            out_result->last_errno = io_err;
            return cst;
        }
    }

    if (config->build_fn == NULL) {
        free(rom_buf);
        return RGDS_ERR_INVALID_ARG;
    }

    report_progress(config, RGDS_FB_STAGE_RECONSTRUCT, 0u, 1u, "reconstructing assets");
    uint8_t* built = NULL;
    size_t built_size = 0u;
    rgds_status_t bst = config->build_fn(
        config->build_ctx,
        rom_buf,
        rom_size,
        &out_result->rom_info,
        &built,
        &built_size);
    if (bst != RGDS_OK || built == NULL || built_size == 0u) {
        free(built);
        free(rom_buf);
        return (bst != RGDS_OK) ? bst : RGDS_ERR_SUBSYSTEM_FAIL;
    }
    if (built_size > RGDS_FIRSTBOOT_MAX_CACHE_SIZE) {
        free(built);
        free(rom_buf);
        return RGDS_ERR_RESOURCE_LIMIT;
    }
    report_progress(config, RGDS_FB_STAGE_RECONSTRUCT, 1u, 1u, "reconstructed");

    report_progress(config, RGDS_FB_STAGE_VERIFY, 0u, 1u, "verifying reconstructed payload");
    rgds_firstboot_sha256(built, built_size, out_result->payload_sha256);
    report_progress(config, RGDS_FB_STAGE_VERIFY, 1u, 1u, "verified");

    if (config->cache_path != NULL && config->cache_path[0] != '\0') {
        report_progress(config, RGDS_FB_STAGE_PUBLISH, 0u, 1u, "publishing cache atomically");
        int io_err = 0;
        rgds_status_t pst = rgds_firstboot_publish_cache(
            config->cache_path,
            config->manifest,
            out_result->rom_info.sha256,
            built,
            built_size,
            config->fault_point,
            &io_err);
        if (pst != RGDS_OK) {
            free(built);
            free(rom_buf);
            config->last_errno = io_err;
            out_result->last_errno = io_err;
            return pst;
        }
        report_progress(config, RGDS_FB_STAGE_PUBLISH, 1u, 1u, "published");
    }

    free(rom_buf);
    out_result->payload = built;
    out_result->payload_size = built_size;
    out_result->loaded_from_cache = false;
    out_result->cache_status = (cache_status == RGDS_FB_CACHE_NONE) ? RGDS_FB_CACHE_REBUILT : cache_status;
    report_progress(config, RGDS_FB_STAGE_DONE, 1u, 1u, "firstboot complete");
    return RGDS_OK;
}

void rgds_firstboot_result_free(rgds_firstboot_result_t* result) {
    if (result == NULL) {
        return;
    }
    free(result->payload);
    memset(result, 0, sizeof(*result));
}

/* -------------------------------------------------------------------------- */
/* Page-aligned NOBITS Sealing                                                */
/* -------------------------------------------------------------------------- */

rgds_status_t rgds_firstboot_seal_nobits(void* addr, size_t size) {
    if (addr == NULL || size == 0u) {
        return RGDS_ERR_INVALID_ARG;
    }
    long psize = sysconf(_SC_PAGESIZE);
    if (psize <= 0) {
        return RGDS_ERR_SUBSYSTEM_FAIL;
    }
    size_t page_size = (size_t)psize;
    if ((((uintptr_t)addr) % page_size) != 0u || (size % page_size) != 0u) {
        return RGDS_ERR_INVALID_ARG;
    }
    if (mprotect(addr, size, PROT_READ) != 0) {
        return RGDS_ERR_SUBSYSTEM_FAIL;
    }
    return RGDS_OK;
}

/* -------------------------------------------------------------------------- */
/* RGDS_SUBSYS_ASSET_RECON Subsystem Integration                              */
/* -------------------------------------------------------------------------- */

typedef struct rgds_fb_subsys_state_s {
    int initialized;
    rgds_runtime_ctx_t* runtime_ctx;
    bool has_config;
    rgds_firstboot_config_t config;
    rgds_firstboot_manifest_t manifest_copy;
    bool has_result;
    rgds_firstboot_result_t result;
} rgds_fb_subsys_state_t;

static rgds_fb_subsys_state_t g_fb_subsys = {0};

static rgds_status_t fb_vrom_reconstruct_bridge(
    void* user_ctx,
    uint64_t vrom_addr,
    void* dst,
    size_t size) {
    rgds_fb_subsys_state_t* st = (rgds_fb_subsys_state_t*)user_ctx;
    if (st == NULL || !st->initialized) {
        return RGDS_ERR_BAD_STATE;
    }
    if (dst == NULL || size == 0u) {
        return RGDS_ERR_INVALID_ARG;
    }
    /* A packed native cache is not a VROM image. Require a title provider
     * that knows its layout; never reinterpret a guest address as a cache offset. */
    if (!st->has_config || st->config.vrom_reconstruct_fn == NULL) {
        return RGDS_ERR_UNIMPLEMENTED;
    }
    return st->config.vrom_reconstruct_fn(
        st->config.vrom_reconstruct_ctx,
        vrom_addr,
        dst,
        size);
}

static rgds_status_t fb_vtable_mount_vrom(void* impl_ctx, const char* path) {
    rgds_fb_subsys_state_t* st = (rgds_fb_subsys_state_t*)impl_ctx;
    if (st == NULL || !st->initialized || path == NULL || path[0] == '\0') {
        return RGDS_ERR_INVALID_ARG;
    }
    if (!st->has_config) {
        return RGDS_ERR_BAD_STATE;
    }
    st->config.rom_path = path;
    rgds_firstboot_result_free(&st->result);
    st->has_result = false;
    rgds_status_t rc = rgds_firstboot_run(&st->config, &st->result);
    if (rc == RGDS_OK) {
        st->has_result = true;
    }
    return rc;
}

static rgds_status_t fb_vtable_resolve_segment(
    void* impl_ctx,
    uint32_t vrom_addr,
    void* dst,
    size_t bytes) {
    rgds_fb_subsys_state_t* st = (rgds_fb_subsys_state_t*)impl_ctx;
    if (st == NULL || !st->initialized || st->runtime_ctx == NULL) {
        return RGDS_ERR_BAD_STATE;
    }
    return rgds_vrom_read(st->runtime_ctx, (uint64_t)vrom_addr, dst, bytes);
}

static const rgds_asset_recon_vtable_t g_fb_vtable = {
    .abi_version = RGDS_RUNTIME_ABI_VERSION,
    .struct_size = sizeof(rgds_asset_recon_vtable_t),
    .mount_vrom = fb_vtable_mount_vrom,
    .resolve_segment = fb_vtable_resolve_segment
};

static rgds_status_t fb_subsys_init(void* impl_ctx, void* runtime_ctx) {
    rgds_fb_subsys_state_t* st = (rgds_fb_subsys_state_t*)impl_ctx;
    rgds_runtime_ctx_t* ctx = (rgds_runtime_ctx_t*)runtime_ctx;
    if (st == NULL || ctx == NULL) {
        return RGDS_ERR_INVALID_ARG;
    }
    st->runtime_ctx = ctx;
    st->initialized = 1;

    rgds_status_t rc = rgds_vrom_bind_reconstructor(ctx, fb_vrom_reconstruct_bridge, st);
    if (rc != RGDS_OK) {
        st->initialized = 0;
        st->runtime_ctx = NULL;
        return rc;
    }

    if (st->has_config && (st->config.rom_path != NULL || st->config.cache_path != NULL)) {
        rgds_firstboot_result_free(&st->result);
        st->has_result = false;
        rc = rgds_firstboot_run(&st->config, &st->result);
        if (rc != RGDS_OK) {
            (void)rgds_vrom_bind_reconstructor(ctx, NULL, NULL);
            st->initialized = 0;
            st->runtime_ctx = NULL;
            return rc;
        }
        st->has_result = true;
    }
    return RGDS_OK;
}

static void fb_subsys_shutdown(void* impl_ctx, void* runtime_ctx) {
    rgds_fb_subsys_state_t* st = (rgds_fb_subsys_state_t*)impl_ctx;
    rgds_runtime_ctx_t* ctx = (rgds_runtime_ctx_t*)runtime_ctx;
    if (ctx != NULL) {
        (void)rgds_vrom_bind_reconstructor(ctx, NULL, NULL);
    }
    if (st != NULL) {
        rgds_firstboot_result_free(&st->result);
        st->has_result = false;
        st->has_config = false;
        st->initialized = 0;
        st->runtime_ctx = NULL;
    }
}

static const rgds_subsystem_desc_t g_fb_subsystem_desc = {
    .id = RGDS_SUBSYS_ASSET_RECON,
    .name = "asset_recon",
    .abi_version = RGDS_RUNTIME_ABI_VERSION,
    .struct_size = sizeof(rgds_subsystem_desc_t),
    .dep_count = 1u,
    .deps = { RGDS_SUBSYS_CORE },
    .init = fb_subsys_init,
    .shutdown = fb_subsys_shutdown,
    .suspend = NULL,
    .resume = NULL,
    .impl_ctx = &g_fb_subsys,
    .vtable = &g_fb_vtable
};

const rgds_subsystem_desc_t* rgds_firstboot_subsystem_descriptor(void) {
    return &g_fb_subsystem_desc;
}

rgds_status_t rgds_firstboot_subsystem_register(rgds_runtime_ctx_t* ctx) {
    return rgds_runtime_register_subsystem(ctx, &g_fb_subsystem_desc);
}

rgds_status_t rgds_firstboot_subsystem_bind_config(
    rgds_runtime_ctx_t* ctx,
    const rgds_firstboot_config_t* config) {
    (void)ctx;
    if (config == NULL || config->manifest == NULL) {
        return RGDS_ERR_INVALID_ARG;
    }
    g_fb_subsys.manifest_copy = *config->manifest;
    g_fb_subsys.config = *config;
    g_fb_subsys.config.manifest = &g_fb_subsys.manifest_copy;
    g_fb_subsys.has_config = true;
    return RGDS_OK;
}

rgds_status_t rgds_firstboot_subsystem_get_result(
    const rgds_runtime_ctx_t* ctx,
    rgds_firstboot_result_t* out_result) {
    if (ctx == NULL || out_result == NULL || !g_fb_subsys.initialized || !g_fb_subsys.has_result) {
        return RGDS_ERR_BAD_STATE;
    }
    *out_result = g_fb_subsys.result;
    return RGDS_OK;
}
