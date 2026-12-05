#define _POSIX_C_SOURCE 200809L

#include "rgds_save.h"
#include "rgds_scheduler.h"

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#define RGDS_SAVE_TAG_SRAM UINT32_C(0x5352414D) /* "SRAM" */
#define RGDS_SAVE_TAG_FLSH UINT32_C(0x464C5348) /* "FLSH" */
#define RGDS_SAVE_TAG_AUTO UINT32_C(0x4155544F) /* "AUTO" */
#define RGDS_SAVE_TAG_CONF UINT32_C(0x434F4E46) /* "CONF" */

#define RGDS_SAVE_ENVELOPE_HEADER_SIZE 24u

typedef struct rgds_save_state_s {
    bool initialized;
    bool configured;
    bool sram_loaded;
    bool sram_dirty;
    bool flash_open;
    bool flash_dirty;
    bool suspended;
    bool auto_flush_on_sram_write;
    char save_dir[256];
    char title_id[64];
    uint8_t sram_buf[RGDS_SAVE_SRAM_SIZE];
    uint8_t flash_buf[RGDS_SAVE_FLASH_SIZE];
    rgds_save_stats_t stats;
    rgds_runtime_ctx_t* runtime_ctx;
} rgds_save_state_t;

static rgds_save_state_t g_save = {
    .auto_flush_on_sram_write = true,
    .save_dir = ".",
    .title_id = "default"
};

/* --------------------------------------------------------------------------
 * Fault-injection state (reused from RGDS_AUTOSAVE_TESTING)
 * -------------------------------------------------------------------------- */
static rgds_save_fault_point_t g_fault_point = RGDS_SAVE_FAULT_NONE;
static unsigned g_fault_occurrence = 0u;

void rgds_save_test_fail(rgds_save_fault_point_t point, unsigned occurrence) {
    if (point == RGDS_SAVE_FAULT_NONE) {
        g_fault_point = RGDS_SAVE_FAULT_NONE;
        g_fault_occurrence = 0u;
        return;
    }
    g_fault_point = point;
    g_fault_occurrence = (occurrence != 0u) ? occurrence : 1u;
}

static int test_should_fail(rgds_save_fault_point_t point) {
    if (g_fault_point == RGDS_SAVE_FAULT_NONE || g_fault_point != point || g_fault_occurrence == 0u) {
        return 0;
    }
    if (--g_fault_occurrence != 0u) {
        return 0;
    }
    g_fault_point = RGDS_SAVE_FAULT_NONE;
    return 1;
}

/* --------------------------------------------------------------------------
 * Little-endian serialization & IEEE 802.3 CRC32
 * -------------------------------------------------------------------------- */
static void put_u32_le(uint8_t* dst, uint32_t v) {
    dst[0] = (uint8_t)(v & 0xFFu);
    dst[1] = (uint8_t)((v >> 8) & 0xFFu);
    dst[2] = (uint8_t)((v >> 16) & 0xFFu);
    dst[3] = (uint8_t)((v >> 24) & 0xFFu);
}

static uint32_t get_u32_le(const uint8_t* src) {
    return ((uint32_t)src[0]) |
           ((uint32_t)src[1] << 8) |
           ((uint32_t)src[2] << 16) |
           ((uint32_t)src[3] << 24);
}

uint32_t rgds_save_crc32(const void* data, size_t len) {
    const uint8_t* bytes = (const uint8_t*)data;
    uint32_t crc = UINT32_C(0xFFFFFFFF);
    if (bytes == NULL && len > 0u) {
        return 0u;
    }
    for (size_t i = 0u; i < len; ++i) {
        crc ^= (uint32_t)bytes[i];
        for (int b = 0; b < 8; ++b) {
            uint32_t mask = (uint32_t)-(int32_t)(crc & 1u);
            crc = (crc >> 1) ^ (UINT32_C(0xEDB88320) & mask);
        }
    }
    return ~crc;
}

/* --------------------------------------------------------------------------
 * Atomic file I/O (reused from oot-rgds-wt-unified/port/rgds_autosave.c)
 * -------------------------------------------------------------------------- */
static int create_temp_fd(char* tmp_path) {
    if (test_should_fail(RGDS_SAVE_FAULT_CREATE)) {
        errno = EIO;
        return -1;
    }
    return mkstemp(tmp_path);
}

static size_t write_all_checked(const void* data, size_t len, FILE* out) {
    if (test_should_fail(RGDS_SAVE_FAULT_PARTIAL_WRITE)) {
        size_t partial = (len > 0u) ? (len - 1u) : 0u;
        if (partial > 0u) {
            (void)fwrite(data, 1u, partial, out);
        }
        errno = EIO;
        return partial;
    }
    if (len == 0u) {
        return 0u;
    }
    return fwrite(data, 1u, len, out);
}

static int sync_file_fd(int fd) {
    if (test_should_fail(RGDS_SAVE_FAULT_FILE_FSYNC)) {
        errno = EIO;
        return -1;
    }
    return fsync(fd);
}

static int rename_atomic(const char* from, const char* to) {
    if (test_should_fail(RGDS_SAVE_FAULT_RENAME)) {
        errno = EIO;
        return -1;
    }
    return rename(from, to);
}

static int sync_parent_dir(const char* path) {
    char parent[RGDS_SAVE_PATH_MAX];
    size_t len = strlen(path);
    if (len >= sizeof(parent)) {
        return 0;
    }
    memcpy(parent, path, len + 1u);
    char* slash = strrchr(parent, '/');
    if (slash == NULL) {
        strcpy(parent, ".");
    } else if (slash == parent) {
        slash[1] = '\0';
    } else {
        *slash = '\0';
    }

    int fd = open(parent, O_RDONLY | O_CLOEXEC);
    if (fd < 0) {
        return 0;
    }
    int ok = (!test_should_fail(RGDS_SAVE_FAULT_DIR_SYNC) && fsync(fd) == 0);
    if (close(fd) != 0) {
        ok = 0;
    }
    return ok;
}

static rgds_status_t atomic_write_single(const char* path, const void* data, size_t len) {
    if (path == NULL || *path == '\0' || (data == NULL && len > 0u)) {
        return RGDS_ERR_INVALID_ARG;
    }

    char tmp[RGDS_SAVE_PATH_MAX];
    if (snprintf(tmp, sizeof(tmp), "%s.tmp.XXXXXX", path) >= (int)sizeof(tmp)) {
        return RGDS_ERR_INVALID_ARG;
    }

    int fd = create_temp_fd(tmp);
    if (fd < 0) {
        return RGDS_ERR_SUBSYSTEM_FAIL;
    }

    FILE* f = fdopen(fd, "wb");
    if (f == NULL) {
        close(fd);
        (void)unlink(tmp);
        return RGDS_ERR_SUBSYSTEM_FAIL;
    }

    int ok = 1;
    if (len > 0u && write_all_checked(data, len, f) != len) {
        ok = 0;
    }
    if (ok && (fflush(f) != 0 || sync_file_fd(fd) != 0)) {
        ok = 0;
    }
    if (fclose(f) != 0) {
        ok = 0;
    }
    if (ok && rename_atomic(tmp, path) != 0) {
        ok = 0;
    }
    if (ok && !sync_parent_dir(path)) {
        ok = 0;
    }
    if (!ok) {
        (void)unlink(tmp);
        return RGDS_ERR_SUBSYSTEM_FAIL;
    }
    return RGDS_OK;
}

static rgds_status_t read_entire_file(const char* path, uint8_t** out_buf, size_t* out_len, size_t max_bytes) {
    if (path == NULL || out_buf == NULL || out_len == NULL) {
        return RGDS_ERR_INVALID_ARG;
    }
    *out_buf = NULL;
    *out_len = 0u;

    FILE* f = fopen(path, "rb");
    if (f == NULL) {
        return RGDS_ERR_SUBSYSTEM_FAIL;
    }
    if (fseek(f, 0, SEEK_END) != 0) {
        fclose(f);
        return RGDS_ERR_SUBSYSTEM_FAIL;
    }
    long sz = ftell(f);
    if (sz < 0 || (uint64_t)sz > (uint64_t)max_bytes) {
        fclose(f);
        return RGDS_ERR_RESOURCE_LIMIT;
    }
    if (fseek(f, 0, SEEK_SET) != 0) {
        fclose(f);
        return RGDS_ERR_SUBSYSTEM_FAIL;
    }

    size_t len = (size_t)sz;
    uint8_t* buf = (uint8_t*)malloc(len > 0u ? len : 1u);
    if (buf == NULL) {
        fclose(f);
        return RGDS_ERR_OOM;
    }
    if (len > 0u && fread(buf, 1u, len, f) != len) {
        free(buf);
        fclose(f);
        return RGDS_ERR_SUBSYSTEM_FAIL;
    }
    fclose(f);
    *out_buf = buf;
    *out_len = len;
    return RGDS_OK;
}

static rgds_status_t rotate_backup_if_present(const char* path) {
    char bak[RGDS_SAVE_PATH_MAX];
    if (snprintf(bak, sizeof(bak), "%s.bak", path) >= (int)sizeof(bak)) {
        return RGDS_ERR_INVALID_ARG;
    }
    if (access(path, F_OK) != 0) {
        return (errno == ENOENT) ? RGDS_OK : RGDS_ERR_SUBSYSTEM_FAIL;
    }

    uint8_t* existing = NULL;
    size_t existing_len = 0u;
    rgds_status_t st = read_entire_file(path, &existing, &existing_len, 4u * 1024u * 1024u);
    if (st != RGDS_OK) {
        return st;
    }
    st = atomic_write_single(bak, existing, existing_len);
    free(existing);
    return st;
}

rgds_status_t rgds_save_atomic_write_raw(const char* path, const void* data, size_t len) {
    if (path == NULL || *path == '\0' || (data == NULL && len > 0u)) {
        return RGDS_ERR_INVALID_ARG;
    }
    rgds_status_t st = rotate_backup_if_present(path);
    if (st != RGDS_OK) {
        return st;
    }
    return atomic_write_single(path, data, len);
}

/* --------------------------------------------------------------------------
 * Integrity-checked envelope helpers
 * -------------------------------------------------------------------------- */
static rgds_status_t build_envelope(
    uint32_t tag,
    const void* payload,
    size_t payload_len,
    uint8_t** out_buf,
    size_t* out_total_len) {
    if (payload_len > UINT32_MAX - RGDS_SAVE_ENVELOPE_HEADER_SIZE) {
        return RGDS_ERR_INVALID_ARG;
    }
    if (payload == NULL && payload_len > 0u) {
        return RGDS_ERR_INVALID_ARG;
    }

    size_t total = RGDS_SAVE_ENVELOPE_HEADER_SIZE + payload_len;
    uint8_t* buf = (uint8_t*)malloc(total);
    if (buf == NULL) {
        return RGDS_ERR_OOM;
    }

    uint32_t payload_crc = rgds_save_crc32(payload, payload_len);
    put_u32_le(buf + 0u, RGDS_SAVE_ENVELOPE_MAGIC);
    put_u32_le(buf + 4u, RGDS_SAVE_ENVELOPE_VERSION);
    put_u32_le(buf + 8u, tag);
    put_u32_le(buf + 12u, (uint32_t)payload_len);
    put_u32_le(buf + 16u, payload_crc);
    uint32_t hdr_crc = rgds_save_crc32(buf, 20u);
    put_u32_le(buf + 20u, hdr_crc);
    if (payload_len > 0u) {
        memcpy(buf + RGDS_SAVE_ENVELOPE_HEADER_SIZE, payload, payload_len);
    }

    *out_buf = buf;
    *out_total_len = total;
    return RGDS_OK;
}

static rgds_status_t validate_and_extract_envelope(
    const uint8_t* raw,
    size_t raw_len,
    uint32_t expected_tag,
    void* out_payload,
    size_t max_len,
    size_t* out_len) {
    if (raw == NULL || raw_len < RGDS_SAVE_ENVELOPE_HEADER_SIZE) {
        return RGDS_ERR_SUBSYSTEM_FAIL;
    }
    uint32_t magic = get_u32_le(raw + 0u);
    uint32_t version = get_u32_le(raw + 4u);
    uint32_t tag = get_u32_le(raw + 8u);
    uint32_t payload_len = get_u32_le(raw + 12u);
    uint32_t payload_crc = get_u32_le(raw + 16u);
    uint32_t hdr_crc = get_u32_le(raw + 20u);

    if (magic != RGDS_SAVE_ENVELOPE_MAGIC ||
        version != RGDS_SAVE_ENVELOPE_VERSION ||
        tag != expected_tag) {
        return RGDS_ERR_SUBSYSTEM_FAIL;
    }
    if (rgds_save_crc32(raw, 20u) != hdr_crc) {
        return RGDS_ERR_SUBSYSTEM_FAIL;
    }
    if (raw_len != RGDS_SAVE_ENVELOPE_HEADER_SIZE + (size_t)payload_len) {
        return RGDS_ERR_SUBSYSTEM_FAIL;
    }
    if ((size_t)payload_len > max_len) {
        return RGDS_ERR_RESOURCE_LIMIT;
    }
    const uint8_t* payload = raw + RGDS_SAVE_ENVELOPE_HEADER_SIZE;
    if (rgds_save_crc32(payload, payload_len) != payload_crc) {
        return RGDS_ERR_SUBSYSTEM_FAIL;
    }

    if (out_payload != NULL && payload_len > 0u) {
        memcpy(out_payload, payload, payload_len);
    }
    if (out_len != NULL) {
        *out_len = (size_t)payload_len;
    }
    return RGDS_OK;
}

/* Rotate only an integrity-checked generation. Never replace a valid backup
 * with a damaged primary. fixed_size is used for complete SRAM/Flash images. */
static rgds_status_t write_checked_envelope(
    const char* path, uint32_t tag, const void* payload, size_t payload_len,
    bool fixed_size) {
    if (path == NULL || *path == '\0') {
        return RGDS_ERR_INVALID_ARG;
    }
    uint8_t* buf = NULL;
    size_t total = 0u;
    rgds_status_t st = build_envelope(tag, payload, payload_len, &buf, &total);
    if (st != RGDS_OK) {
        return st;
    }

    char bak[RGDS_SAVE_PATH_MAX];
    if (snprintf(bak, sizeof(bak), "%s.bak", path) >= (int)sizeof(bak)) {
        free(buf);
        return RGDS_ERR_INVALID_ARG;
    }
    if (access(path, F_OK) == 0) {
        uint8_t* previous = NULL;
        size_t previous_size = 0u;
        size_t previous_payload_size = 0u;
        st = read_entire_file(path, &previous, &previous_size,
            4u * 1024u * 1024u);
        if (st != RGDS_OK) {
            free(buf);
            return st;
        }
        if (validate_and_extract_envelope(previous, previous_size, tag, NULL,
                4u * 1024u * 1024u, &previous_payload_size) == RGDS_OK &&
            (!fixed_size || previous_payload_size == payload_len)) {
            st = atomic_write_single(bak, previous, previous_size);
        }
        free(previous);
        if (st != RGDS_OK) {
            free(buf);
            return st;
        }
    } else if (errno != ENOENT) {
        free(buf);
        return RGDS_ERR_SUBSYSTEM_FAIL;
    }

    st = atomic_write_single(path, buf, total);
    free(buf);
    return st;
}

rgds_status_t rgds_save_atomic_write_envelope(
    const char* path, uint32_t tag, const void* payload, size_t payload_len) {
    return write_checked_envelope(path, tag, payload, payload_len, false);
}

rgds_status_t rgds_save_read_envelope(
    const char* path,
    uint32_t expected_tag,
    void* out_payload,
    size_t max_len,
    size_t* out_len,
    bool* out_recovered_from_bak) {
    if (path == NULL || *path == '\0' || (out_payload == NULL && max_len > 0u)) {
        return RGDS_ERR_INVALID_ARG;
    }
    if (out_recovered_from_bak != NULL) {
        *out_recovered_from_bak = false;
    }

    uint8_t* raw = NULL;
    size_t raw_len = 0u;
    rgds_status_t st = read_entire_file(
        path,
        &raw,
        &raw_len,
        RGDS_SAVE_ENVELOPE_HEADER_SIZE + max_len);
    if (st == RGDS_OK) {
        st = validate_and_extract_envelope(raw, raw_len, expected_tag, out_payload, max_len, out_len);
        free(raw);
        if (st == RGDS_OK) {
            return RGDS_OK;
        }
    }

    char bak[RGDS_SAVE_PATH_MAX];
    if (snprintf(bak, sizeof(bak), "%s.bak", path) >= (int)sizeof(bak)) {
        return RGDS_ERR_INVALID_ARG;
    }
    raw = NULL;
    raw_len = 0u;
    st = read_entire_file(
        bak,
        &raw,
        &raw_len,
        RGDS_SAVE_ENVELOPE_HEADER_SIZE + max_len);
    if (st != RGDS_OK) {
        return st;
    }
    st = validate_and_extract_envelope(raw, raw_len, expected_tag, out_payload, max_len, out_len);
    if (st == RGDS_OK) {
        (void)atomic_write_single(path, raw, raw_len);
        g_save.stats.recoveries++;
        if (out_recovered_from_bak != NULL) {
            *out_recovered_from_bak = true;
        }
    }
    free(raw);
    return st;
}

/* --------------------------------------------------------------------------
 * Path construction & raw image + companion metadata persistence
 * -------------------------------------------------------------------------- */
static rgds_status_t format_save_path(char* out, size_t cap, const char* ext) {
    const char* dir = (g_save.save_dir[0] != '\0') ? g_save.save_dir : ".";
    const char* title = (g_save.title_id[0] != '\0') ? g_save.title_id : "default";
    if (snprintf(out, cap, "%s/%s.%s", dir, title, ext) >= (int)cap) {
        return RGDS_ERR_INVALID_ARG;
    }
    return RGDS_OK;
}

/*
 * The .meta file is now the authoritative complete save envelope, not a
 * separately committed CRC sidecar. The conventional .sram/.flash file is an
 * interoperability mirror; it is repaired from the envelope on next load.
 * This makes data + CRC a single atomic publication. Legacy CRC sidecars and
 * unadorned raw saves are accepted only as explicit migration inputs.
 */
static void mirror_save_image(const char* path, const uint8_t* data, size_t len) {
    uint8_t* current = NULL;
    size_t current_len = 0u;
    rgds_status_t st = read_entire_file(path, &current, &current_len, len);
    bool matches = st == RGDS_OK && current_len == len &&
        memcmp(current, data, len) == 0;
    free(current);
    if (!matches && atomic_write_single(path, data, len) != RGDS_OK) {
        g_save.stats.mirror_failures++;
        fprintf(stderr, "[rgds-save] authoritative envelope committed; raw mirror update failed: %s\n", path);
    }
}

static rgds_status_t write_raw_with_meta(
    const char* data_path, const char* meta_path, uint32_t tag,
    const uint8_t* data, size_t len) {
    rgds_status_t st = write_checked_envelope(meta_path, tag, data, len, true);
    if (st != RGDS_OK) {
        return st;
    }
    mirror_save_image(data_path, data, len);
    return RGDS_OK;
}

static rgds_status_t read_exact_envelope(
    const char* path, uint32_t tag, uint8_t* dst, size_t len) {
    uint8_t* raw = NULL;
    size_t raw_len = 0u;
    size_t actual = 0u;
    rgds_status_t st = read_entire_file(path, &raw, &raw_len,
        RGDS_SAVE_ENVELOPE_HEADER_SIZE + len);
    if (st == RGDS_OK) {
        st = validate_and_extract_envelope(raw, raw_len, tag, NULL, len, &actual);
        if (st == RGDS_OK) {
            if (actual != len) {
                st = RGDS_ERR_SUBSYSTEM_FAIL;
            } else {
                memcpy(dst, raw + RGDS_SAVE_ENVELOPE_HEADER_SIZE, len);
            }
        }
    }
    free(raw);
    return st;
}

static bool path_missing(const char* path) {
    return access(path, F_OK) != 0 && errno == ENOENT;
}

static rgds_status_t read_legacy_image(
    const char* data_path, const char* meta_path, uint32_t tag,
    uint8_t* dst, size_t len, bool raw_import) {
    uint8_t crc[4];
    if (!raw_import && read_exact_envelope(meta_path, tag, crc, sizeof(crc)) != RGDS_OK) {
        return RGDS_ERR_SUBSYSTEM_FAIL;
    }
    uint8_t* raw = NULL;
    size_t size = 0u;
    rgds_status_t st = read_entire_file(data_path, &raw, &size, len);
    if (st == RGDS_OK) {
        if (size != len || (!raw_import && rgds_save_crc32(raw, size) != get_u32_le(crc))) {
            st = RGDS_ERR_SUBSYSTEM_FAIL;
        } else {
            memcpy(dst, raw, len);
        }
    }
    free(raw);
    return st;
}

static rgds_status_t load_or_recover_raw_with_meta(
    const char* data_path, const char* meta_path, uint32_t tag,
    uint8_t* dst, size_t expected_len, uint8_t default_fill) {
    char bak_path[RGDS_SAVE_PATH_MAX];
    char bak_meta_path[RGDS_SAVE_PATH_MAX];
    if (snprintf(bak_path, sizeof(bak_path), "%s.bak", data_path) >= (int)sizeof(bak_path) ||
        snprintf(bak_meta_path, sizeof(bak_meta_path), "%s.bak", meta_path) >= (int)sizeof(bak_meta_path)) {
        return RGDS_ERR_INVALID_ARG;
    }

    /* Never trust a raw mirror instead of an existing complete envelope. */
    if (read_exact_envelope(meta_path, tag, dst, expected_len) == RGDS_OK) {
        mirror_save_image(data_path, dst, expected_len);
        return RGDS_OK;
    }
    if (read_exact_envelope(bak_meta_path, tag, dst, expected_len) == RGDS_OK) {
        /* write_checked_envelope skips damaged or legacy-size primaries,
         * so recovery cannot destroy the last good backup. */
        rgds_status_t st = write_raw_with_meta(data_path, meta_path, tag, dst, expected_len);
        if (st == RGDS_OK) {
            g_save.stats.recoveries++;
        }
        return st;
    }

    /* Migration: validate matching data/CRC pairs without auto-restoring
     * metadata separately. Raw-only import is allowed only when neither
     * metadata generation exists. Never silently ignore a corrupt CRC. */
    bool no_metadata = path_missing(meta_path) && path_missing(bak_meta_path);
    if (read_legacy_image(data_path, meta_path, tag, dst, expected_len, no_metadata) == RGDS_OK) {
        return write_raw_with_meta(data_path, meta_path, tag, dst, expected_len);
    }
    if (read_legacy_image(bak_path, bak_meta_path, tag, dst, expected_len, no_metadata) == RGDS_OK) {
        rgds_status_t st = write_raw_with_meta(data_path, meta_path, tag, dst, expected_len);
        if (st == RGDS_OK) {
            g_save.stats.recoveries++;
        }
        return st;
    }

    if (no_metadata && path_missing(data_path) && path_missing(bak_path)) {
        memset(dst, default_fill, expected_len);
        return write_raw_with_meta(data_path, meta_path, tag, dst, expected_len);
    }
    return RGDS_ERR_SUBSYSTEM_FAIL;
}

/* --------------------------------------------------------------------------
 * Configuration & stats
 * -------------------------------------------------------------------------- */
rgds_status_t rgds_save_configure(const rgds_save_config_t* cfg) {
    if (cfg == NULL) {
        return RGDS_ERR_INVALID_ARG;
    }
    if (cfg->save_dir != NULL && *cfg->save_dir != '\0') {
        if (strlen(cfg->save_dir) >= sizeof(g_save.save_dir)) {
            return RGDS_ERR_INVALID_ARG;
        }
        strcpy(g_save.save_dir, cfg->save_dir);
    } else {
        strcpy(g_save.save_dir, ".");
    }
    if (cfg->title_id != NULL && *cfg->title_id != '\0') {
        if (strlen(cfg->title_id) >= sizeof(g_save.title_id)) {
            return RGDS_ERR_INVALID_ARG;
        }
        strcpy(g_save.title_id, cfg->title_id);
    } else {
        strcpy(g_save.title_id, "default");
    }
    g_save.auto_flush_on_sram_write = cfg->auto_flush_on_sram_write;
    g_save.configured = true;
    g_save.sram_loaded = false;
    g_save.sram_dirty = false;
    g_save.flash_open = false;
    g_save.flash_dirty = false;
    return RGDS_OK;
}

static rgds_status_t flush_sram_locked(void) {
    char sram_path[RGDS_SAVE_PATH_MAX];
    char meta_path[RGDS_SAVE_PATH_MAX];
    rgds_status_t st = format_save_path(sram_path, sizeof(sram_path), "sram");
    if (st != RGDS_OK) {
        return st;
    }
    st = format_save_path(meta_path, sizeof(meta_path), "sram.meta");
    if (st != RGDS_OK) {
        return st;
    }
    st = write_raw_with_meta(
        sram_path,
        meta_path,
        RGDS_SAVE_TAG_SRAM,
        g_save.sram_buf,
        RGDS_SAVE_SRAM_SIZE);
    if (st == RGDS_OK) {
        g_save.sram_dirty = false;
    }
    return st;
}

static rgds_status_t flush_flash_locked(void) {
    char flash_path[RGDS_SAVE_PATH_MAX];
    char meta_path[RGDS_SAVE_PATH_MAX];
    rgds_status_t st = format_save_path(flash_path, sizeof(flash_path), "flash");
    if (st != RGDS_OK) {
        return st;
    }
    st = format_save_path(meta_path, sizeof(meta_path), "flash.meta");
    if (st != RGDS_OK) {
        return st;
    }
    st = write_raw_with_meta(
        flash_path,
        meta_path,
        RGDS_SAVE_TAG_FLSH,
        g_save.flash_buf,
        RGDS_SAVE_FLASH_SIZE);
    if (st == RGDS_OK) {
        g_save.flash_dirty = false;
    }
    return st;
}

rgds_status_t rgds_save_flush(void) {
    if (g_save.sram_dirty) {
        rgds_status_t st = flush_sram_locked();
        if (st != RGDS_OK) {
            return st;
        }
    }
    if (g_save.flash_dirty) {
        rgds_status_t st = flush_flash_locked();
        if (st != RGDS_OK) {
            return st;
        }
    }
    g_save.stats.flushes++;
    return RGDS_OK;
}

rgds_status_t rgds_save_get_stats(rgds_save_stats_t* out_stats) {
    if (out_stats == NULL) {
        return RGDS_ERR_INVALID_ARG;
    }
    g_save.stats.sram_dirty = g_save.sram_dirty;
    g_save.stats.flash_open = g_save.flash_open;
    g_save.stats.suspended = g_save.suspended;
    *out_stats = g_save.stats;
    return RGDS_OK;
}

/* --------------------------------------------------------------------------
 * SRAM & FlashRAM PortRgds_* implementations
 * -------------------------------------------------------------------------- */
static rgds_status_t ensure_sram_loaded(void) {
    if (g_save.sram_loaded) {
        return RGDS_OK;
    }
    char sram_path[RGDS_SAVE_PATH_MAX];
    char meta_path[RGDS_SAVE_PATH_MAX];
    rgds_status_t st = format_save_path(sram_path, sizeof(sram_path), "sram");
    if (st != RGDS_OK) {
        return st;
    }
    st = format_save_path(meta_path, sizeof(meta_path), "sram.meta");
    if (st != RGDS_OK) {
        return st;
    }
    st = load_or_recover_raw_with_meta(
        sram_path,
        meta_path,
        RGDS_SAVE_TAG_SRAM,
        g_save.sram_buf,
        RGDS_SAVE_SRAM_SIZE,
        0x00u);
    if (st == RGDS_OK) {
        g_save.sram_loaded = true;
    }
    return st;
}

static s32 fail_save_hook(rgds_status_t err, const char* detail) {
    rgds_runtime_ctx_t* ctx = (g_save.runtime_ctx != NULL) ? g_save.runtime_ctx : rgds_runtime_active();
    if (ctx != NULL) {
        rgds_runtime_set_error(ctx, err, detail);
    }
    return -1;
}

s32 rgds_save_sram_transfer(OSIoMesg* m, s32 dir) {
    if (m == NULL || m->dramAddr == NULL || m->size == 0u) {
        return fail_save_hook(RGDS_ERR_INVALID_ARG, "PortRgds_SramTransfer invalid OSIoMesg");
    }
    if (dir != OS_READ && dir != OS_WRITE) {
        return fail_save_hook(RGDS_ERR_INVALID_ARG, "PortRgds_SramTransfer invalid direction");
    }
    if (m->devAddr < (uintptr_t)RGDS_SAVE_SRAM_BASE) {
        return fail_save_hook(RGDS_ERR_INVALID_ARG, "PortRgds_SramTransfer devAddr below SRAM");
    }
    uintptr_t offset = m->devAddr - (uintptr_t)RGDS_SAVE_SRAM_BASE;
    if (offset > (uintptr_t)RGDS_SAVE_SRAM_SIZE || m->size > (size_t)(RGDS_SAVE_SRAM_SIZE - offset)) {
        return fail_save_hook(RGDS_ERR_INVALID_ARG, "PortRgds_SramTransfer out of 32 KiB SRAM bounds");
    }
    if (ensure_sram_loaded() != RGDS_OK) {
        return fail_save_hook(RGDS_ERR_SUBSYSTEM_FAIL, "PortRgds_SramTransfer failed to load SRAM");
    }

    if (dir == OS_READ) {
        memcpy(m->dramAddr, g_save.sram_buf + offset, m->size);
        g_save.stats.sram_reads++;
    } else {
        uint8_t prev_slice[RGDS_SAVE_SRAM_SIZE];
        memcpy(prev_slice, g_save.sram_buf + offset, m->size);
        memcpy(g_save.sram_buf + offset, m->dramAddr, m->size);

        if (g_save.auto_flush_on_sram_write) {
            if (flush_sram_locked() != RGDS_OK) {
                memcpy(g_save.sram_buf + offset, prev_slice, m->size);
                return fail_save_hook(RGDS_ERR_SUBSYSTEM_FAIL, "PortRgds_SramTransfer atomic write failed");
            }
        } else {
            g_save.sram_dirty = true;
        }
        g_save.stats.sram_writes++;
    }

    if (m->hdr.retQueue != NULL && rgds_sched_is_initialized()) {
        (void)rgds_sched_mesg_send(
            (rgds_mesg_queue_t*)m->hdr.retQueue,
            (rgds_mesg_t)m,
            OS_MESG_NOBLOCK);
    }
    return 0;
}

s32 rgds_save_flash_open(void) {
    char flash_path[RGDS_SAVE_PATH_MAX];
    char meta_path[RGDS_SAVE_PATH_MAX];
    if (format_save_path(flash_path, sizeof(flash_path), "flash") != RGDS_OK ||
        format_save_path(meta_path, sizeof(meta_path), "flash.meta") != RGDS_OK) {
        return fail_save_hook(RGDS_ERR_INVALID_ARG, "PortRgds_FlashOpen invalid path");
    }

    if (load_or_recover_raw_with_meta(
            flash_path,
            meta_path,
            RGDS_SAVE_TAG_FLSH,
            g_save.flash_buf,
            RGDS_SAVE_FLASH_SIZE,
            0xFFu) != RGDS_OK) {
        g_save.flash_open = false;
        return fail_save_hook(RGDS_ERR_SUBSYSTEM_FAIL, "PortRgds_FlashOpen failed");
    }

    g_save.flash_open = true;
    g_save.flash_dirty = false;
    return 0;
}

s32 rgds_save_flash_read(u32 offset, void* dst, size_t bytes) {
    /* On any failure, dst MUST remain completely untouched. */
    if (!g_save.flash_open) {
        return fail_save_hook(RGDS_ERR_BAD_STATE, "PortRgds_FlashRead flash not open");
    }
    if (dst == NULL || bytes == 0u) {
        return fail_save_hook(RGDS_ERR_INVALID_ARG, "PortRgds_FlashRead invalid args");
    }
    if (offset > RGDS_SAVE_FLASH_SIZE || bytes > (size_t)(RGDS_SAVE_FLASH_SIZE - offset)) {
        return fail_save_hook(RGDS_ERR_INVALID_ARG, "PortRgds_FlashRead out of bounds");
    }
    memcpy(dst, g_save.flash_buf + offset, bytes);
    g_save.stats.flash_reads++;
    return 0;
}

s32 rgds_save_flash_write_atomic(u32 offset, const void* src, size_t bytes) {
    if (!g_save.flash_open) {
        return fail_save_hook(RGDS_ERR_BAD_STATE, "PortRgds_FlashWriteAtomic flash not open");
    }
    if (src == NULL || bytes == 0u) {
        return fail_save_hook(RGDS_ERR_INVALID_ARG, "PortRgds_FlashWriteAtomic invalid args");
    }
    if (offset > RGDS_SAVE_FLASH_SIZE || bytes > (size_t)(RGDS_SAVE_FLASH_SIZE - offset)) {
        return fail_save_hook(RGDS_ERR_INVALID_ARG, "PortRgds_FlashWriteAtomic out of bounds");
    }
    if ((offset % RGDS_SAVE_FLASH_PAGE_SIZE) != 0u || (bytes % RGDS_SAVE_FLASH_PAGE_SIZE) != 0u) {
        return fail_save_hook(RGDS_ERR_INVALID_ARG, "PortRgds_FlashWriteAtomic unaligned page/sector");
    }

    uint8_t* staged = (uint8_t*)malloc(RGDS_SAVE_FLASH_SIZE);
    if (staged == NULL) {
        return fail_save_hook(RGDS_ERR_OOM, "PortRgds_FlashWriteAtomic OOM");
    }
    memcpy(staged, g_save.flash_buf, RGDS_SAVE_FLASH_SIZE);
    memcpy(staged + offset, src, bytes);

    char flash_path[RGDS_SAVE_PATH_MAX];
    char meta_path[RGDS_SAVE_PATH_MAX];
    if (format_save_path(flash_path, sizeof(flash_path), "flash") != RGDS_OK ||
        format_save_path(meta_path, sizeof(meta_path), "flash.meta") != RGDS_OK) {
        free(staged);
        return fail_save_hook(RGDS_ERR_INVALID_ARG, "PortRgds_FlashWriteAtomic invalid path");
    }

    rgds_status_t st = write_raw_with_meta(
        flash_path,
        meta_path,
        RGDS_SAVE_TAG_FLSH,
        staged,
        RGDS_SAVE_FLASH_SIZE);
    if (st != RGDS_OK) {
        free(staged);
        return fail_save_hook(RGDS_ERR_SUBSYSTEM_FAIL, "PortRgds_FlashWriteAtomic commit failed");
    }

    memcpy(g_save.flash_buf, staged, RGDS_SAVE_FLASH_SIZE);
    free(staged);
    g_save.flash_dirty = false;
    g_save.stats.flash_writes++;
    return 0;
}

s32 rgds_save_flash_erase(u32 offset, size_t bytes) {
    if (!g_save.flash_open) {
        return fail_save_hook(RGDS_ERR_BAD_STATE, "PortRgds_FlashErase flash not open");
    }
    if (bytes == 0u || offset > RGDS_SAVE_FLASH_SIZE || bytes > (size_t)(RGDS_SAVE_FLASH_SIZE - offset)) {
        return fail_save_hook(RGDS_ERR_INVALID_ARG, "PortRgds_FlashErase out of bounds");
    }
    if ((offset % RGDS_SAVE_FLASH_SECTOR_SIZE) != 0u || (bytes % RGDS_SAVE_FLASH_SECTOR_SIZE) != 0u) {
        return fail_save_hook(RGDS_ERR_INVALID_ARG, "PortRgds_FlashErase unaligned sector");
    }

    uint8_t* staged = (uint8_t*)malloc(RGDS_SAVE_FLASH_SIZE);
    if (staged == NULL) {
        return fail_save_hook(RGDS_ERR_OOM, "PortRgds_FlashErase OOM");
    }
    memcpy(staged, g_save.flash_buf, RGDS_SAVE_FLASH_SIZE);
    memset(staged + offset, 0xFF, bytes);

    char flash_path[RGDS_SAVE_PATH_MAX];
    char meta_path[RGDS_SAVE_PATH_MAX];
    if (format_save_path(flash_path, sizeof(flash_path), "flash") != RGDS_OK ||
        format_save_path(meta_path, sizeof(meta_path), "flash.meta") != RGDS_OK) {
        free(staged);
        return fail_save_hook(RGDS_ERR_INVALID_ARG, "PortRgds_FlashErase invalid path");
    }

    rgds_status_t st = write_raw_with_meta(
        flash_path,
        meta_path,
        RGDS_SAVE_TAG_FLSH,
        staged,
        RGDS_SAVE_FLASH_SIZE);
    if (st != RGDS_OK) {
        free(staged);
        return fail_save_hook(RGDS_ERR_SUBSYSTEM_FAIL, "PortRgds_FlashErase commit failed");
    }

    memcpy(g_save.flash_buf, staged, RGDS_SAVE_FLASH_SIZE);
    free(staged);
    g_save.flash_dirty = false;
    g_save.stats.flash_erases++;
    return 0;
}

/* --------------------------------------------------------------------------
 * Autosave gate & config persistence
 * -------------------------------------------------------------------------- */
void rgds_save_autosave_init(rgds_autosave_state_t* st) {
    if (st == NULL) {
        return;
    }
    memset(st, 0, sizeof(*st));
    st->period_ticks = RGDS_SAVE_AUTOSAVE_PERIOD_TICKS;
    st->cooldown_ticks = RGDS_SAVE_AUTOSAVE_COOLDOWN_TICKS;
}

int rgds_save_autosave_is_safe(const rgds_autosave_gate_t* g) {
    if (g == NULL || !g->enabled) {
        return 0;
    }
    if (!g->loaded_ok || g->game_mode != 0u || g->file_num >= 3u) {
        return 0;
    }
    if (!g->has_player || g->health <= 0 || g->entrance_index == 0xFFFFu) {
        return 0;
    }
    if (g->in_cutscene || g->in_transition || g->is_paused || g->in_dialogue || g->temp_state) {
        return 0;
    }
    return 1;
}

rgds_autosave_reason_t rgds_save_autosave_tick(
    rgds_autosave_state_t* st,
    const rgds_autosave_gate_t* g,
    int event_pending,
    int exiting) {
    if (st == NULL || g == NULL || !g->enabled) {
        return RGDS_SAVE_AUTOSAVE_NONE;
    }
    if (!rgds_save_autosave_is_safe(g)) {
        return RGDS_SAVE_AUTOSAVE_NONE;
    }
    if (exiting) {
        st->ticks_since_save = 0u;
        st->total_saves++;
        return RGDS_SAVE_AUTOSAVE_EXIT;
    }

    uint32_t cooldown = (st->cooldown_ticks != 0u) ? st->cooldown_ticks : RGDS_SAVE_AUTOSAVE_COOLDOWN_TICKS;
    uint32_t period = (st->period_ticks != 0u) ? st->period_ticks : RGDS_SAVE_AUTOSAVE_PERIOD_TICKS;

    st->ticks_since_save++;
    if (event_pending && st->ticks_since_save >= cooldown) {
        st->ticks_since_save = 0u;
        st->total_saves++;
        return RGDS_SAVE_AUTOSAVE_EVENT;
    }
    if (st->ticks_since_save >= period) {
        st->ticks_since_save = 0u;
        st->total_saves++;
        return RGDS_SAVE_AUTOSAVE_PERIODIC;
    }
    return RGDS_SAVE_AUTOSAVE_NONE;
}

rgds_status_t rgds_save_autosave_write(const char* dir, const uint8_t* sram, size_t len) {
    if (dir == NULL || *dir == '\0' || sram == NULL || len == 0u) {
        return RGDS_ERR_INVALID_ARG;
    }
    char path[RGDS_SAVE_PATH_MAX];
    if (snprintf(path, sizeof(path), "%s/autosave.sram.auto", dir) >= (int)sizeof(path)) {
        return RGDS_ERR_INVALID_ARG;
    }
    return rgds_save_atomic_write_envelope(path, RGDS_SAVE_TAG_AUTO, sram, len);
}

rgds_status_t rgds_save_config_write(const char* dir, const void* cfg_blob, size_t len) {
    if (dir == NULL || *dir == '\0' || (cfg_blob == NULL && len > 0u)) {
        return RGDS_ERR_INVALID_ARG;
    }
    char path[RGDS_SAVE_PATH_MAX];
    if (snprintf(path, sizeof(path), "%s/rgds_config.bin", dir) >= (int)sizeof(path)) {
        return RGDS_ERR_INVALID_ARG;
    }
    return rgds_save_atomic_write_envelope(path, RGDS_SAVE_TAG_CONF, cfg_blob, len);
}

rgds_status_t rgds_save_config_read(
    const char* dir,
    void* out_blob,
    size_t max_len,
    size_t* out_len,
    bool* out_recovered_from_bak) {
    if (dir == NULL || *dir == '\0') {
        return RGDS_ERR_INVALID_ARG;
    }
    char path[RGDS_SAVE_PATH_MAX];
    if (snprintf(path, sizeof(path), "%s/rgds_config.bin", dir) >= (int)sizeof(path)) {
        return RGDS_ERR_INVALID_ARG;
    }
    return rgds_save_read_envelope(
        path,
        RGDS_SAVE_TAG_CONF,
        out_blob,
        max_len,
        out_len,
        out_recovered_from_bak);
}

/* --------------------------------------------------------------------------
 * Subsystem vtable & lifecycle descriptor (RGDS_SUBSYS_SAVE)
 * -------------------------------------------------------------------------- */
static rgds_status_t save_vt_sram_transfer(void* impl_ctx, void* iomesg, int32_t direction) {
    (void)impl_ctx;
    return (rgds_save_sram_transfer((OSIoMesg*)iomesg, (s32)direction) == 0)
        ? RGDS_OK
        : RGDS_ERR_SUBSYSTEM_FAIL;
}

static rgds_status_t save_vt_flash_open(void* impl_ctx) {
    (void)impl_ctx;
    return (rgds_save_flash_open() == 0) ? RGDS_OK : RGDS_ERR_SUBSYSTEM_FAIL;
}

static rgds_status_t save_vt_flash_read(void* impl_ctx, uint32_t offset, void* dst, size_t bytes) {
    (void)impl_ctx;
    return (rgds_save_flash_read((u32)offset, dst, bytes) == 0) ? RGDS_OK : RGDS_ERR_SUBSYSTEM_FAIL;
}

static rgds_status_t save_vt_flash_write_atomic(
    void* impl_ctx,
    uint32_t offset,
    const void* src,
    size_t bytes) {
    (void)impl_ctx;
    return (rgds_save_flash_write_atomic((u32)offset, src, bytes) == 0)
        ? RGDS_OK
        : RGDS_ERR_SUBSYSTEM_FAIL;
}

static rgds_status_t save_vt_flash_erase(void* impl_ctx, uint32_t offset, size_t bytes) {
    (void)impl_ctx;
    return (rgds_save_flash_erase((u32)offset, bytes) == 0) ? RGDS_OK : RGDS_ERR_SUBSYSTEM_FAIL;
}

static const rgds_save_vtable_t g_save_vtable = {
    .abi_version = RGDS_RUNTIME_ABI_VERSION,
    .struct_size = sizeof(rgds_save_vtable_t),
    .sram_transfer = save_vt_sram_transfer,
    .flash_open = save_vt_flash_open,
    .flash_read = save_vt_flash_read,
    .flash_write_atomic = save_vt_flash_write_atomic,
    .flash_erase = save_vt_flash_erase
};

static void save_unbind_hooks(rgds_runtime_ctx_t* ctx) {
    if (ctx == NULL) {
        return;
    }
    rgds_port_hooks_t hooks = {0};
    if (rgds_runtime_get_hooks(ctx, &hooks) == RGDS_OK) {
        hooks.sram_transfer = NULL;
        hooks.flash_open = NULL;
        hooks.flash_read = NULL;
        hooks.flash_write_atomic = NULL;
        hooks.flash_erase = NULL;
        (void)rgds_runtime_bind_hooks(ctx, &hooks);
    }
}

static rgds_status_t save_subsys_init(void* impl_ctx, void* runtime_ctx) {
    (void)impl_ctx;
    rgds_runtime_ctx_t* ctx = (rgds_runtime_ctx_t*)runtime_ctx;
    if (ctx == NULL) {
        return RGDS_ERR_INVALID_ARG;
    }

    g_save.runtime_ctx = ctx;
    g_save.initialized = true;
    g_save.suspended = false;
    g_save.sram_loaded = false;
    g_save.sram_dirty = false;
    g_save.flash_open = false;
    g_save.flash_dirty = false;
    memset(&g_save.stats, 0, sizeof(g_save.stats));

    rgds_port_hooks_t hooks = {0};
    if (rgds_runtime_get_hooks(ctx, &hooks) != RGDS_OK) {
        memset(&hooks, 0, sizeof(hooks));
        hooks.abi_version = RGDS_RUNTIME_ABI_VERSION;
        hooks.struct_size = sizeof(rgds_port_hooks_t);
    }
    hooks.sram_transfer = rgds_save_sram_transfer;
    hooks.flash_open = rgds_save_flash_open;
    hooks.flash_read = rgds_save_flash_read;
    hooks.flash_write_atomic = rgds_save_flash_write_atomic;
    hooks.flash_erase = rgds_save_flash_erase;

    rgds_status_t st = rgds_runtime_bind_hooks(ctx, &hooks);
    if (st != RGDS_OK) {
        g_save.initialized = false;
        g_save.runtime_ctx = NULL;
        return st;
    }
    return RGDS_OK;
}

static void save_subsys_shutdown(void* impl_ctx, void* runtime_ctx) {
    (void)impl_ctx;
    rgds_runtime_ctx_t* ctx = (rgds_runtime_ctx_t*)runtime_ctx;
    (void)rgds_save_flush();
    save_unbind_hooks(ctx);
    g_save.initialized = false;
    g_save.flash_open = false;
    g_save.sram_loaded = false;
    g_save.suspended = false;
    g_save.runtime_ctx = NULL;
}

static rgds_status_t save_subsys_suspend(void* impl_ctx, void* runtime_ctx) {
    (void)impl_ctx;
    (void)runtime_ctx;
    rgds_status_t st = rgds_save_flush();
    if (st == RGDS_OK) {
        g_save.suspended = true;
    }
    return st;
}

static rgds_status_t save_subsys_resume(void* impl_ctx, void* runtime_ctx) {
    (void)impl_ctx;
    (void)runtime_ctx;
    g_save.suspended = false;
    if (g_save.sram_loaded) {
        g_save.sram_loaded = false;
        if (ensure_sram_loaded() != RGDS_OK) {
            return RGDS_ERR_SUBSYSTEM_FAIL;
        }
    }
    if (g_save.flash_open) {
        if (rgds_save_flash_open() != 0) {
            return RGDS_ERR_SUBSYSTEM_FAIL;
        }
    }
    return RGDS_OK;
}

static const rgds_subsystem_desc_t g_save_subsys_desc = {
    .id = RGDS_SUBSYS_SAVE,
    .name = "save",
    .abi_version = RGDS_RUNTIME_ABI_VERSION,
    .struct_size = sizeof(rgds_subsystem_desc_t),
    .dep_count = 1u,
    .deps = { RGDS_SUBSYS_CORE },
    .init = save_subsys_init,
    .shutdown = save_subsys_shutdown,
    .suspend = save_subsys_suspend,
    .resume = save_subsys_resume,
    .impl_ctx = NULL,
    .vtable = &g_save_vtable
};

const rgds_subsystem_desc_t* rgds_save_subsystem_descriptor(void) {
    return &g_save_subsys_desc;
}

rgds_status_t rgds_save_subsystem_register(rgds_runtime_ctx_t* ctx) {
    return rgds_runtime_register_subsystem(ctx, &g_save_subsys_desc);
}
