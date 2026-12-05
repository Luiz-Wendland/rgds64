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
#define RGDS_FB_MAX_CACHE_SIZE (128u * 1024u * 1024u)
#define RGDS_FB_CACHE_HEADER_SIZE 216u

typedef struct rgds_fb_cache_header_s {
    uint8_t magic[RGDS_FIRSTBOOT_CACHE_MAGIC_LEN];
    uint32_t format_version;
    uint32_t reconstructor_version;
    char title_id[RGDS_FIRSTBOOT_ID_MAX];
    char donor_id[RGDS_FIRSTBOOT_ID_MAX];
    uint8_t rom_sha256[RGDS_FIRSTBOOT_SHA256_LEN];
    uint8_t rules_digest[RGDS_FIRSTBOOT_SHA256_LEN];
    uint64_t payload_size;
    uint8_t payload_sha256[RGDS_FIRSTBOOT_SHA256_LEN];
    uint8_t header_sha256[RGDS_FIRSTBOOT_SHA256_LEN];
} rgds_fb_cache_header_t;

/* -------------------------------------------------------------------------- */
/* Self-contained SHA-256 (FIPS 180-4)                                        */
/* -------------------------------------------------------------------------- */

typedef struct rgds_sha256_ctx_s {
    uint32_t state[8];
    uint64_t bitlen;
    uint8_t data[64];
    size_t datalen;
} rgds_sha256_ctx_t;

static inline uint32_t rotr32(uint32_t x, uint32_t n) {
    return (x >> n) | (x << (32u - n));
}

static void sha256_transform(rgds_sha256_ctx_t* ctx, const uint8_t block[64]) {
    static const uint32_t k[64] = {
        0x428a2f98u, 0x71374491u, 0xb5c0fbcfu, 0xe9b5dba5u,
        0x3956c25bu, 0x59f111f1u, 0x923f82a4u, 0xab1c5ed5u,
        0xd807aa98u, 0x12835b01u, 0x243185beu, 0x550c7dc3u,
        0x72be5d74u, 0x80deb1feu, 0x9bdc06a7u, 0xc19bf174u,
        0xe49b69c1u, 0xefbe4786u, 0x0fc19dc6u, 0x240ca1ccu,
        0x2de92c6fu, 0x4a7484aau, 0x5cb0a9dcu, 0x76f988dau,
        0x983e5152u, 0xa831c66du, 0xb00327c8u, 0xbf597fc7u,
        0xc6e00bf3u, 0xd5a79147u, 0x06ca6351u, 0x14292967u,
        0x27b70a85u, 0x2e1b2138u, 0x4d2c6dfcu, 0x53380d13u,
        0x650a7354u, 0x766a0abbu, 0x81c2c92eu, 0x92722c85u,
        0xa2bfe8a1u, 0xa81a664bu, 0xc24b8b70u, 0xc76c51a3u,
        0xd192e819u, 0xd6990624u, 0xf40e3585u, 0x106aa070u,
        0x19a4c116u, 0x1e376c08u, 0x2748774cu, 0x34b0bcb5u,
        0x391c0cb3u, 0x4ed8aa4au, 0x5b9cca4fu, 0x682e6ff3u,
        0x748f82eeu, 0x78a5636fu, 0x84c87814u, 0x8cc70208u,
        0x90befffau, 0xa4506cebu, 0xbef9a3f7u, 0xc67178f2u
    };
    uint32_t m[64];
    for (size_t i = 0u; i < 16u; ++i) {
        size_t j = i * 4u;
        m[i] = ((uint32_t)block[j] << 24) |
               ((uint32_t)block[j + 1u] << 16) |
               ((uint32_t)block[j + 2u] << 8) |
               ((uint32_t)block[j + 3u]);
    }
    for (size_t i = 16u; i < 64u; ++i) {
        uint32_t s0 = rotr32(m[i - 15u], 7u) ^ rotr32(m[i - 15u], 18u) ^ (m[i - 15u] >> 3);
        uint32_t s1 = rotr32(m[i - 2u], 17u) ^ rotr32(m[i - 2u], 19u) ^ (m[i - 2u] >> 10);
        m[i] = m[i - 16u] + s0 + m[i - 7u] + s1;
    }
    uint32_t a = ctx->state[0];
    uint32_t b = ctx->state[1];
    uint32_t c = ctx->state[2];
    uint32_t d = ctx->state[3];
    uint32_t e = ctx->state[4];
    uint32_t f = ctx->state[5];
    uint32_t g = ctx->state[6];
    uint32_t h = ctx->state[7];
    for (size_t i = 0u; i < 64u; ++i) {
        uint32_t S1 = rotr32(e, 6u) ^ rotr32(e, 11u) ^ rotr32(e, 25u);
        uint32_t ch = (e & f) ^ ((~e) & g);
        uint32_t temp1 = h + S1 + ch + k[i] + m[i];
        uint32_t S0 = rotr32(a, 2u) ^ rotr32(a, 13u) ^ rotr32(a, 22u);
        uint32_t maj = (a & b) ^ (a & c) ^ (b & c);
        uint32_t temp2 = S0 + maj;
        h = g;
        g = f;
        f = e;
        e = d + temp1;
        d = c;
        c = b;
        b = a;
        a = temp1 + temp2;
    }
    ctx->state[0] += a;
    ctx->state[1] += b;
    ctx->state[2] += c;
    ctx->state[3] += d;
    ctx->state[4] += e;
    ctx->state[5] += f;
    ctx->state[6] += g;
    ctx->state[7] += h;
}

static void sha256_init(rgds_sha256_ctx_t* ctx) {
    ctx->datalen = 0u;
    ctx->bitlen = 0u;
    ctx->state[0] = 0x6a09e667u;
    ctx->state[1] = 0xbb67ae85u;
    ctx->state[2] = 0x3c6ef372u;
    ctx->state[3] = 0xa54ff53au;
    ctx->state[4] = 0x510e527fu;
    ctx->state[5] = 0x9b05688cu;
    ctx->state[6] = 0x1f83d9abu;
    ctx->state[7] = 0x5be0cd19u;
}

static void sha256_update(rgds_sha256_ctx_t* ctx, const uint8_t* data, size_t len) {
    for (size_t i = 0u; i < len; ++i) {
        ctx->data[ctx->datalen++] = data[i];
        if (ctx->datalen == 64u) {
            sha256_transform(ctx, ctx->data);
            ctx->bitlen += 512u;
            ctx->datalen = 0u;
        }
    }
}

static void sha256_final(rgds_sha256_ctx_t* ctx, uint8_t hash[32]) {
    size_t i = ctx->datalen;
    if (ctx->datalen < 56u) {
        ctx->data[i++] = 0x80u;
        while (i < 56u) {
            ctx->data[i++] = 0x00u;
        }
    } else {
        ctx->data[i++] = 0x80u;
        while (i < 64u) {
            ctx->data[i++] = 0x00u;
        }
        sha256_transform(ctx, ctx->data);
        memset(ctx->data, 0, 56u);
    }
    ctx->bitlen += (uint64_t)ctx->datalen * 8u;
    for (size_t b = 0u; b < 8u; ++b) {
        ctx->data[63u - b] = (uint8_t)(ctx->bitlen >> (b * 8u));
    }
    sha256_transform(ctx, ctx->data);
    for (size_t w = 0u; w < 8u; ++w) {
        hash[w * 4u + 0u] = (uint8_t)(ctx->state[w] >> 24);
        hash[w * 4u + 1u] = (uint8_t)(ctx->state[w] >> 16);
        hash[w * 4u + 2u] = (uint8_t)(ctx->state[w] >> 8);
        hash[w * 4u + 3u] = (uint8_t)(ctx->state[w]);
    }
}

void rgds_firstboot_sha256(
    const void* data,
    size_t len,
    uint8_t out_digest[RGDS_FIRSTBOOT_SHA256_LEN]) {
    if (out_digest == NULL) {
        return;
    }
    rgds_sha256_ctx_t ctx;
    sha256_init(&ctx);
    if (data != NULL && len > 0u) {
        sha256_update(&ctx, (const uint8_t*)data, len);
    }
    sha256_final(&ctx, out_digest);
}

/* -------------------------------------------------------------------------- */
/* Helpers                                                                    */
/* -------------------------------------------------------------------------- */

static uint32_t read_be32(const uint8_t* p) {
    return ((uint32_t)p[0] << 24) |
           ((uint32_t)p[1] << 16) |
           ((uint32_t)p[2] << 8) |
           ((uint32_t)p[3]);
}

static uint64_t read_le64(const uint8_t* p) {
    uint64_t v = 0u;
    for (size_t i = 0u; i < 8u; ++i) {
        v |= ((uint64_t)p[i]) << (i * 8u);
    }
    return v;
}

static uint32_t read_le32(const uint8_t* p) {
    return ((uint32_t)p[0]) |
           ((uint32_t)p[1] << 8) |
           ((uint32_t)p[2] << 16) |
           ((uint32_t)p[3] << 24);
}

static void write_le32(uint8_t* p, uint32_t v) {
    p[0] = (uint8_t)(v & 0xFFu);
    p[1] = (uint8_t)((v >> 8) & 0xFFu);
    p[2] = (uint8_t)((v >> 16) & 0xFFu);
    p[3] = (uint8_t)((v >> 24) & 0xFFu);
}

static void write_le64(uint8_t* p, uint64_t v) {
    for (size_t i = 0u; i < 8u; ++i) {
        p[i] = (uint8_t)((v >> (i * 8u)) & 0xFFu);
    }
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

static rgds_status_t copy_id_field(char dst[RGDS_FIRSTBOOT_ID_MAX], const char* src) {
    memset(dst, 0, RGDS_FIRSTBOOT_ID_MAX);
    if (src == NULL || src[0] == '\0') {
        return RGDS_ERR_INVALID_ARG;
    }
    size_t len = strlen(src);
    if (len >= RGDS_FIRSTBOOT_ID_MAX) {
        return RGDS_ERR_INVALID_ARG;
    }
    memcpy(dst, src, len);
    return RGDS_OK;
}

static void serialize_cache_header(
    const rgds_fb_cache_header_t* hdr,
    uint8_t out_buf[RGDS_FB_CACHE_HEADER_SIZE]) {
    memset(out_buf, 0, RGDS_FB_CACHE_HEADER_SIZE);
    memcpy(out_buf + 0u, hdr->magic, 8u);
    write_le32(out_buf + 8u, hdr->format_version);
    write_le32(out_buf + 12u, hdr->reconstructor_version);
    memcpy(out_buf + 16u, hdr->title_id, 32u);
    memcpy(out_buf + 48u, hdr->donor_id, 32u);
    memcpy(out_buf + 80u, hdr->rom_sha256, 32u);
    memcpy(out_buf + 112u, hdr->rules_digest, 32u);
    write_le64(out_buf + 144u, hdr->payload_size);
    memcpy(out_buf + 152u, hdr->payload_sha256, 32u);
    rgds_firstboot_sha256(out_buf, 184u, out_buf + 184u);
}

static bool parse_cache_header(
    const uint8_t buf[RGDS_FB_CACHE_HEADER_SIZE],
    rgds_fb_cache_header_t* out_hdr) {
    uint8_t expected_hdr_sha[32];
    rgds_firstboot_sha256(buf, 184u, expected_hdr_sha);
    if (memcmp(expected_hdr_sha, buf + 184u, 32u) != 0) {
        return false;
    }
    memcpy(out_hdr->magic, buf + 0u, 8u);
    out_hdr->format_version = read_le32(buf + 8u);
    out_hdr->reconstructor_version = read_le32(buf + 12u);
    memcpy(out_hdr->title_id, buf + 16u, 32u);
    memcpy(out_hdr->donor_id, buf + 48u, 32u);
    memcpy(out_hdr->rom_sha256, buf + 80u, 32u);
    memcpy(out_hdr->rules_digest, buf + 112u, 32u);
    out_hdr->payload_size = read_le64(buf + 144u);
    memcpy(out_hdr->payload_sha256, buf + 152u, 32u);
    memcpy(out_hdr->header_sha256, buf + 184u, 32u);
    return true;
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

    int fd = open(path, O_RDONLY | O_CLOEXEC | O_NOFOLLOW);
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
            free(buf);
            close(fd);
            return RGDS_ERR_SUBSYSTEM_FAIL;
        }
        off += (size_t)n;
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
/* Atomic Cache Publish & Load                                                */
/* -------------------------------------------------------------------------- */

static rgds_status_t write_all_checked(
    int fd,
    const uint8_t* data,
    size_t len,
    rgds_firstboot_fault_point_t fault_point,
    int* out_errno) {
    size_t off = 0u;
    while (off < len) {
        size_t chunk = len - off;
        if (fault_point == RGDS_FB_FAULT_SHORT_WRITE && off > 0u) {
            if (out_errno != NULL) {
                *out_errno = EIO;
            }
            return RGDS_ERR_SUBSYSTEM_FAIL;
        }
        if (fault_point == RGDS_FB_FAULT_DISK_FULL) {
            if (out_errno != NULL) {
                *out_errno = ENOSPC;
            }
            return RGDS_ERR_SUBSYSTEM_FAIL;
        }
        if (fault_point == RGDS_FB_FAULT_SHORT_WRITE && chunk > 16u) {
            chunk = 16u;
        }
        ssize_t n = write(fd, data + off, chunk);
        if (n < 0) {
            if (errno == EINTR) {
                continue;
            }
            if (out_errno != NULL) {
                *out_errno = errno;
            }
            return RGDS_ERR_SUBSYSTEM_FAIL;
        }
        if (n == 0) {
            if (out_errno != NULL) {
                *out_errno = EIO;
            }
            return RGDS_ERR_SUBSYSTEM_FAIL;
        }
        off += (size_t)n;
    }
    return RGDS_OK;
}

rgds_status_t rgds_firstboot_publish_cache(
    const char* cache_path,
    const rgds_firstboot_manifest_t* manifest,
    const uint8_t rom_sha256[RGDS_FIRSTBOOT_SHA256_LEN],
    const uint8_t* payload,
    size_t payload_size,
    rgds_firstboot_fault_point_t fault_point,
    int* out_errno) {
    if (out_errno != NULL) {
        *out_errno = 0;
    }
    if (cache_path == NULL || cache_path[0] == '\0' || manifest == NULL ||
        rom_sha256 == NULL || payload == NULL || payload_size == 0u ||
        payload_size > RGDS_FB_MAX_CACHE_SIZE) {
        return RGDS_ERR_INVALID_ARG;
    }

    rgds_fb_cache_header_t hdr;
    memset(&hdr, 0, sizeof(hdr));
    memcpy(hdr.magic, RGDS_FIRSTBOOT_CACHE_MAGIC, RGDS_FIRSTBOOT_CACHE_MAGIC_LEN);
    hdr.format_version = RGDS_FIRSTBOOT_CACHE_FORMAT_VERSION;
    hdr.reconstructor_version = manifest->reconstructor_version;
    if (copy_id_field(hdr.title_id, manifest->title_id) != RGDS_OK ||
        copy_id_field(hdr.donor_id, manifest->donor_id) != RGDS_OK) {
        return RGDS_ERR_INVALID_ARG;
    }
    memcpy(hdr.rom_sha256, rom_sha256, RGDS_FIRSTBOOT_SHA256_LEN);
    memcpy(hdr.rules_digest, manifest->rules_digest, RGDS_FIRSTBOOT_SHA256_LEN);
    hdr.payload_size = (uint64_t)payload_size;
    rgds_firstboot_sha256(payload, payload_size, hdr.payload_sha256);

    uint8_t hdr_bytes[RGDS_FB_CACHE_HEADER_SIZE];
    serialize_cache_header(&hdr, hdr_bytes);

    size_t path_len = strlen(cache_path);
    char* tmp_path = (char*)malloc(path_len + 64u);
    char* dir_path = (char*)malloc(path_len + 4u);
    if (tmp_path == NULL || dir_path == NULL) {
        free(tmp_path);
        free(dir_path);
        return RGDS_ERR_OOM;
    }

    snprintf(tmp_path, path_len + 64u, "%s.tmp.%ld", cache_path, (long)getpid());
    const char* slash = strrchr(cache_path, '/');
    if (slash == NULL) {
        strcpy(dir_path, ".");
    } else if (slash == cache_path) {
        strcpy(dir_path, "/");
    } else {
        size_t dlen = (size_t)(slash - cache_path);
        memcpy(dir_path, cache_path, dlen);
        dir_path[dlen] = '\0';
    }

    (void)unlink(tmp_path);
    int fd = open(tmp_path, O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0644);
    if (fd < 0) {
        if (out_errno != NULL) {
            *out_errno = errno;
        }
        free(tmp_path);
        free(dir_path);
        return RGDS_ERR_SUBSYSTEM_FAIL;
    }

    rgds_status_t st = write_all_checked(fd, hdr_bytes, sizeof(hdr_bytes), RGDS_FB_FAULT_NONE, out_errno);
    if (st == RGDS_OK) {
        if (fault_point == RGDS_FB_FAULT_INTERRUPTED) {
            if (out_errno != NULL) {
                *out_errno = EINTR;
            }
            st = RGDS_ERR_SUBSYSTEM_FAIL;
        } else {
            st = write_all_checked(fd, payload, payload_size, fault_point, out_errno);
        }
    }

    if (st == RGDS_OK) {
        if (fault_point == RGDS_FB_FAULT_FSYNC || fsync(fd) != 0) {
            if (out_errno != NULL) {
                *out_errno = (fault_point == RGDS_FB_FAULT_FSYNC) ? EIO : errno;
            }
            st = RGDS_ERR_SUBSYSTEM_FAIL;
        }
    }

    if (close(fd) != 0 && st == RGDS_OK) {
        if (out_errno != NULL) {
            *out_errno = errno;
        }
        st = RGDS_ERR_SUBSYSTEM_FAIL;
    }

    if (st != RGDS_OK) {
        (void)unlink(tmp_path);
        free(tmp_path);
        free(dir_path);
        return st;
    }

    if (fault_point == RGDS_FB_FAULT_RENAME || rename(tmp_path, cache_path) != 0) {
        if (out_errno != NULL) {
            *out_errno = (fault_point == RGDS_FB_FAULT_RENAME) ? EIO : errno;
        }
        (void)unlink(tmp_path);
        free(tmp_path);
        free(dir_path);
        return RGDS_ERR_SUBSYSTEM_FAIL;
    }

    int dir_fd = open(dir_path, O_RDONLY | O_CLOEXEC);
    if (dir_fd < 0 || fault_point == RGDS_FB_FAULT_DIR_FSYNC || fsync(dir_fd) != 0) {
        if (out_errno != NULL) {
            *out_errno = (fault_point == RGDS_FB_FAULT_DIR_FSYNC) ? EIO : errno;
        }
        if (dir_fd >= 0) {
            close(dir_fd);
        }
        free(tmp_path);
        free(dir_path);
        return RGDS_ERR_SUBSYSTEM_FAIL;
    }
    close(dir_fd);
    free(tmp_path);
    free(dir_path);
    return RGDS_OK;
}

rgds_status_t rgds_firstboot_load_cache(
    const char* cache_path,
    const rgds_firstboot_manifest_t* manifest,
    const uint8_t* expected_rom_sha256,
    uint8_t** out_payload,
    size_t* out_payload_size,
    uint8_t out_payload_sha256[RGDS_FIRSTBOOT_SHA256_LEN],
    rgds_firstboot_cache_status_t* out_status,
    int* out_errno) {
    if (out_errno != NULL) {
        *out_errno = 0;
    }
    if (out_status != NULL) {
        *out_status = RGDS_FB_CACHE_NONE;
    }
    if (out_payload == NULL || out_payload_size == NULL || manifest == NULL || cache_path == NULL) {
        return RGDS_ERR_INVALID_ARG;
    }
    *out_payload = NULL;
    *out_payload_size = 0u;

    int io_err = 0;
    uint8_t* raw = NULL;
    size_t raw_size = 0u;
    rgds_status_t st = read_regular_file(
        cache_path,
        RGDS_FB_CACHE_HEADER_SIZE + RGDS_FB_MAX_CACHE_SIZE,
        &raw,
        &raw_size,
        &io_err);
    if (st != RGDS_OK) {
        if (out_errno != NULL) {
            *out_errno = io_err;
        }
        if (io_err == ENOENT) {
            if (out_status != NULL) {
                *out_status = RGDS_FB_CACHE_NONE;
            }
            return RGDS_ERR_BAD_STATE;
        }
        if (io_err == EACCES || io_err == EPERM) {
            return RGDS_ERR_SUBSYSTEM_FAIL;
        }
        if (out_status != NULL) {
            *out_status = RGDS_FB_CACHE_INVALIDATED_CORRUPT;
        }
        return RGDS_ERR_ABI_MISMATCH;
    }

    if (raw_size <= RGDS_FB_CACHE_HEADER_SIZE) {
        free(raw);
        if (out_status != NULL) {
            *out_status = RGDS_FB_CACHE_INVALIDATED_CORRUPT;
        }
        return RGDS_ERR_ABI_MISMATCH;
    }

    rgds_fb_cache_header_t hdr;
    if (!parse_cache_header(raw, &hdr) ||
        memcmp(hdr.magic, RGDS_FIRSTBOOT_CACHE_MAGIC, RGDS_FIRSTBOOT_CACHE_MAGIC_LEN) != 0 ||
        hdr.format_version != RGDS_FIRSTBOOT_CACHE_FORMAT_VERSION ||
        hdr.payload_size == 0u ||
        hdr.payload_size != (uint64_t)(raw_size - RGDS_FB_CACHE_HEADER_SIZE)) {
        free(raw);
        if (out_status != NULL) {
            *out_status = RGDS_FB_CACHE_INVALIDATED_CORRUPT;
        }
        return RGDS_ERR_ABI_MISMATCH;
    }

    uint8_t actual_payload_sha[32];
    rgds_firstboot_sha256(raw + RGDS_FB_CACHE_HEADER_SIZE, (size_t)hdr.payload_size, actual_payload_sha);
    if (memcmp(actual_payload_sha, hdr.payload_sha256, 32u) != 0) {
        free(raw);
        if (out_status != NULL) {
            *out_status = RGDS_FB_CACHE_INVALIDATED_CORRUPT;
        }
        return RGDS_ERR_ABI_MISMATCH;
    }

    if (hdr.reconstructor_version != manifest->reconstructor_version) {
        free(raw);
        if (out_status != NULL) {
            *out_status = RGDS_FB_CACHE_INVALIDATED_VERSION;
        }
        return RGDS_ERR_ABI_MISMATCH;
    }

    char expected_title[RGDS_FIRSTBOOT_ID_MAX];
    char expected_donor[RGDS_FIRSTBOOT_ID_MAX];
    if (copy_id_field(expected_title, manifest->title_id) != RGDS_OK ||
        copy_id_field(expected_donor, manifest->donor_id) != RGDS_OK) {
        free(raw);
        return RGDS_ERR_INVALID_ARG;
    }
    if (memcmp(hdr.title_id, expected_title, RGDS_FIRSTBOOT_ID_MAX) != 0 ||
        memcmp(hdr.donor_id, expected_donor, RGDS_FIRSTBOOT_ID_MAX) != 0 ||
        memcmp(hdr.rules_digest, manifest->rules_digest, RGDS_FIRSTBOOT_SHA256_LEN) != 0) {
        free(raw);
        if (out_status != NULL) {
            *out_status = RGDS_FB_CACHE_INVALIDATED_RULES;
        }
        return RGDS_ERR_ABI_MISMATCH;
    }

    if (expected_rom_sha256 != NULL &&
        memcmp(hdr.rom_sha256, expected_rom_sha256, RGDS_FIRSTBOOT_SHA256_LEN) != 0) {
        free(raw);
        if (out_status != NULL) {
            *out_status = RGDS_FB_CACHE_INVALIDATED_ROM;
        }
        return RGDS_ERR_ABI_MISMATCH;
    }

    size_t plen = (size_t)hdr.payload_size;
    uint8_t* payload = (uint8_t*)malloc(plen);
    if (payload == NULL) {
        free(raw);
        return RGDS_ERR_OOM;
    }
    memcpy(payload, raw + RGDS_FB_CACHE_HEADER_SIZE, plen);
    free(raw);

    if (out_payload_sha256 != NULL) {
        memcpy(out_payload_sha256, actual_payload_sha, 32u);
    }
    if (out_status != NULL) {
        *out_status = RGDS_FB_CACHE_HIT;
    }
    *out_payload = payload;
    *out_payload_size = plen;
    return RGDS_OK;
}

/* -------------------------------------------------------------------------- */
/* Full First-Boot Flow                                                       */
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
        if (st != RGDS_OK) {
            config->last_errno = io_err;
            out_result->last_errno = io_err;
            return st;
        }
        have_rom = true;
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
            free(rom_buf);
            out_result->cache_status = RGDS_FB_CACHE_HIT;
            out_result->loaded_from_cache = true;
            report_progress(config, RGDS_FB_STAGE_DONE, 1u, 1u, "cache hit");
            return RGDS_OK;
        }
        if (cst == RGDS_ERR_SUBSYSTEM_FAIL) {
            free(rom_buf);
            config->last_errno = io_err;
            out_result->last_errno = io_err;
            return cst;
        }
        if (!have_rom) {
            out_result->cache_status = cache_status;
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
    if (st->has_config && st->config.vrom_reconstruct_fn != NULL) {
        return st->config.vrom_reconstruct_fn(
            st->config.vrom_reconstruct_ctx,
            vrom_addr,
            dst,
            size);
    }
    if (!st->has_result || st->result.payload == NULL || size == 0u || dst == NULL) {
        return RGDS_ERR_UNIMPLEMENTED;
    }
    if (vrom_addr > (uint64_t)st->result.payload_size ||
        size > st->result.payload_size - (size_t)vrom_addr) {
        return RGDS_ERR_INVALID_ARG;
    }
    memcpy(dst, st->result.payload + (size_t)vrom_addr, size);
    return RGDS_OK;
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
