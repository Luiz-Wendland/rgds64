#define _POSIX_C_SOURCE 200809L

#include "rgds_core_subsystem.h"
#include "rgds_dma_vrom.h"
#include "rgds_firstboot.h"
#include "rgds_runtime.h"

#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

#define CHECK(cond)                                                               \
    do {                                                                          \
        if (!(cond)) {                                                            \
            fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);       \
            abort();                                                              \
        }                                                                         \
    } while (0)

static void make_synthetic_z64(
    uint8_t* buf,
    size_t size,
    uint32_t crc1,
    uint32_t crc2,
    char region,
    uint8_t rev,
    uint8_t seed) {
    memset(buf, 0, size);
    buf[0] = 0x80u;
    buf[1] = 0x37u;
    buf[2] = 0x12u;
    buf[3] = 0x40u;
    buf[0x10] = (uint8_t)(crc1 >> 24);
    buf[0x11] = (uint8_t)(crc1 >> 16);
    buf[0x12] = (uint8_t)(crc1 >> 8);
    buf[0x13] = (uint8_t)(crc1);
    buf[0x14] = (uint8_t)(crc2 >> 24);
    buf[0x15] = (uint8_t)(crc2 >> 16);
    buf[0x16] = (uint8_t)(crc2 >> 8);
    buf[0x17] = (uint8_t)(crc2);
    memcpy(buf + 0x20, "THE LEGEND OF ZELDA ", 20);
    buf[0x3B] = 'N';
    buf[0x3C] = 'Z';
    buf[0x3D] = 'L';
    buf[0x3E] = (uint8_t)region;
    buf[0x3F] = rev;
    for (size_t i = 0x1000u; i < size; ++i) {
        buf[i] = (uint8_t)((i * 17u + seed) & 0xFFu);
    }
}

static void to_n64_swap(const uint8_t* z64, uint8_t* n64, size_t size) {
    for (size_t i = 0u; i < size; i += 4u) {
        n64[i + 0u] = z64[i + 3u];
        n64[i + 1u] = z64[i + 2u];
        n64[i + 2u] = z64[i + 1u];
        n64[i + 3u] = z64[i + 0u];
    }
}

static void to_v64_swap(const uint8_t* z64, uint8_t* v64, size_t size) {
    for (size_t i = 0u; i < size; i += 2u) {
        v64[i + 0u] = z64[i + 1u];
        v64[i + 1u] = z64[i + 0u];
    }
}

static void write_file_bytes(const char* path, const uint8_t* data, size_t size) {
    int fd = open(path, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
    CHECK(fd >= 0);
    size_t off = 0u;
    while (off < size) {
        ssize_t n = write(fd, data + off, size - off);
        CHECK(n > 0);
        off += (size_t)n;
    }
    CHECK(close(fd) == 0);
}

typedef struct test_progress_log_s {
    uint32_t stage_mask;
    uint32_t calls;
} test_progress_log_t;

static void test_progress_cb(
    void* user_ctx,
    rgds_firstboot_stage_t stage,
    uint32_t completed,
    uint32_t total,
    const char* detail) {
    (void)completed;
    (void)total;
    (void)detail;
    test_progress_log_t* log = (test_progress_log_t*)user_ctx;
    log->stage_mask |= (1u << (uint32_t)stage);
    log->calls += 1u;
}

typedef struct test_build_ctx_s {
    uint32_t build_calls;
} test_build_ctx_t;

static rgds_status_t test_build_payload(
    void* user_ctx,
    const uint8_t* normalized_rom,
    size_t rom_size,
    const rgds_rom_info_t* rom_info,
    uint8_t** out_payload,
    size_t* out_payload_size) {
    (void)rom_info;
    test_build_ctx_t* bctx = (test_build_ctx_t*)user_ctx;
    bctx->build_calls += 1u;
    size_t plen = 256u;
    uint8_t* p = (uint8_t*)malloc(plen);
    CHECK(p != NULL);
    for (size_t i = 0u; i < plen; ++i) {
        p[i] = (uint8_t)(normalized_rom[0x1000u + (i % (rom_size - 0x1000u))] ^ 0x5Au);
    }
    *out_payload = p;
    *out_payload_size = plen;
    return RGDS_OK;
}

static void test_rom_formats_and_validation(void) {
    uint8_t z64[8192];
    uint8_t n64[8192];
    uint8_t v64[8192];
    make_synthetic_z64(z64, sizeof(z64), 0xEC7011B7u, 0x7616D72Bu, 'E', 0u, 1u);
    to_n64_swap(z64, n64, sizeof(z64));
    to_v64_swap(z64, v64, sizeof(z64));

    CHECK(rgds_firstboot_detect_rom_format(z64, sizeof(z64)) == RGDS_ROM_FORMAT_Z64);
    CHECK(rgds_firstboot_detect_rom_format(n64, sizeof(n64)) == RGDS_ROM_FORMAT_N64);
    CHECK(rgds_firstboot_detect_rom_format(v64, sizeof(v64)) == RGDS_ROM_FORMAT_V64);

    uint8_t bad[8192] = {0};
    CHECK(rgds_firstboot_detect_rom_format(bad, sizeof(bad)) == RGDS_ROM_FORMAT_UNKNOWN);
    CHECK(rgds_firstboot_normalize_rom(bad, sizeof(bad), NULL) == RGDS_ERR_INVALID_ARG);
    CHECK(rgds_firstboot_normalize_rom(z64, 4098u, NULL) == RGDS_ERR_INVALID_ARG);

    rgds_rom_format_t fmt = RGDS_ROM_FORMAT_UNKNOWN;
    CHECK(rgds_firstboot_normalize_rom(n64, sizeof(n64), &fmt) == RGDS_OK);
    CHECK(fmt == RGDS_ROM_FORMAT_N64);
    CHECK(memcmp(n64, z64, sizeof(z64)) == 0);

    CHECK(rgds_firstboot_normalize_rom(v64, sizeof(v64), &fmt) == RGDS_OK);
    CHECK(fmt == RGDS_ROM_FORMAT_V64);
    CHECK(memcmp(v64, z64, sizeof(z64)) == 0);

    rgds_rom_info_t info;
    CHECK(rgds_firstboot_inspect_rom(z64, sizeof(z64), &info) == RGDS_OK);
    CHECK(info.crc1 == 0xEC7011B7u && info.crc2 == 0x7616D72Bu);
    CHECK(info.region == 'E' && info.revision == 0u);
    CHECK(strcmp(info.cart_id, "NZLE") == 0);

    rgds_firstboot_manifest_t manifest = {0};
    manifest.title_id = "oot";
    manifest.donor_id = "oot-ntsc-1.0";
    manifest.reconstructor_version = 1u;
    manifest.expected_rom_size = sizeof(z64);
    manifest.expected_region = 'E';
    manifest.check_revision = true;
    manifest.expected_revision = 0u;
    manifest.check_crc = true;
    manifest.expected_crc1 = 0xEC7011B7u;
    manifest.expected_crc2 = 0x7616D72Bu;
    CHECK(rgds_firstboot_validate_rom(&info, &manifest) == RGDS_OK);

    manifest.expected_region = 'J';
    CHECK(rgds_firstboot_validate_rom(&info, &manifest) == RGDS_ERR_ABI_MISMATCH);
    manifest.expected_region = 'E';
    manifest.expected_crc1 = 0x11111111u;
    CHECK(rgds_firstboot_validate_rom(&info, &manifest) == RGDS_ERR_ABI_MISMATCH);
}

static void test_firstboot_flow_cache_and_faults(void) {
    char tmpdir[] = "/tmp/rgds_fb_test_XXXXXX";
    CHECK(mkdtemp(tmpdir) != NULL);

    char rom_path[512];
    char rom2_path[512];
    char cache_path[512];
    snprintf(rom_path, sizeof(rom_path), "%s/rom.v64", tmpdir);
    snprintf(rom2_path, sizeof(rom2_path), "%s/rom2.z64", tmpdir);
    snprintf(cache_path, sizeof(cache_path), "%s/firstboot.cache", tmpdir);

    uint8_t z64[8192];
    uint8_t v64[8192];
    uint8_t z64_alt[8192];
    make_synthetic_z64(z64, sizeof(z64), 0xEC7011B7u, 0x7616D72Bu, 'E', 0u, 7u);
    to_v64_swap(z64, v64, sizeof(z64));
    make_synthetic_z64(z64_alt, sizeof(z64_alt), 0xEC7011B7u, 0x7616D72Bu, 'E', 0u, 99u);
    write_file_bytes(rom_path, v64, sizeof(v64));
    write_file_bytes(rom2_path, z64_alt, sizeof(z64_alt));

    rgds_firstboot_manifest_t manifest = {0};
    manifest.title_id = "oot";
    manifest.donor_id = "oot-ntsc-1.0";
    manifest.reconstructor_version = 1u;
    memset(manifest.rules_digest, 0xA5, RGDS_FIRSTBOOT_SHA256_LEN);
    manifest.expected_rom_size = sizeof(z64);
    manifest.expected_region = 'E';
    manifest.check_crc = true;
    manifest.expected_crc1 = 0xEC7011B7u;
    manifest.expected_crc2 = 0x7616D72Bu;

    test_build_ctx_t bctx = {0};
    test_progress_log_t plog = {0};
    rgds_firstboot_config_t cfg = {0};
    cfg.manifest = &manifest;
    cfg.rom_path = rom_path;
    cfg.cache_path = cache_path;
    cfg.build_fn = test_build_payload;
    cfg.build_ctx = &bctx;
    cfg.progress_fn = test_progress_cb;
    cfg.progress_ctx = &plog;

    /* 1. First boot: reconstruct + atomic publish */
    rgds_firstboot_result_t res1;
    CHECK(rgds_firstboot_run(&cfg, &res1) == RGDS_OK);
    CHECK(res1.cache_status == RGDS_FB_CACHE_REBUILT);
    CHECK(!res1.loaded_from_cache);
    CHECK(bctx.build_calls == 1u);
    CHECK(res1.payload_size == 256u);
    CHECK((plog.stage_mask & (1u << RGDS_FB_STAGE_RECONSTRUCT)) != 0u);
    CHECK((plog.stage_mask & (1u << RGDS_FB_STAGE_PUBLISH)) != 0u);
    CHECK((plog.stage_mask & (1u << RGDS_FB_STAGE_DONE)) != 0u);

    /* 2. Subsequent boot: cache hit, build_fn NOT called */
    rgds_firstboot_result_t res2;
    CHECK(rgds_firstboot_run(&cfg, &res2) == RGDS_OK);
    CHECK(res2.cache_status == RGDS_FB_CACHE_HIT);
    CHECK(res2.loaded_from_cache);
    CHECK(bctx.build_calls == 1u);
    CHECK(res2.payload_size == res1.payload_size);
    CHECK(memcmp(res2.payload, res1.payload, res1.payload_size) == 0);
    rgds_firstboot_result_free(&res2);

    /* 3. Faults before rename preserve the prior generation. A directory
     * fsync failure after rename may already have installed a complete one. */
    const rgds_firstboot_fault_point_t faults[] = {
        RGDS_FB_FAULT_SHORT_WRITE,
        RGDS_FB_FAULT_DISK_FULL,
        RGDS_FB_FAULT_FSYNC,
        RGDS_FB_FAULT_RENAME,
        RGDS_FB_FAULT_DIR_FSYNC,
        RGDS_FB_FAULT_INTERRUPTED
    };
    for (size_t i = 0u; i < sizeof(faults) / sizeof(faults[0]); ++i) {
        int err = 0;
        CHECK(rgds_firstboot_publish_cache(
                  cache_path, &manifest, res1.rom_info.sha256,
                  res1.payload, res1.payload_size, faults[i], &err) == RGDS_ERR_SUBSYSTEM_FAIL);
        CHECK(err != 0);
        /* Existing cache must still load cleanly! */
        uint8_t* p = NULL;
        size_t ps = 0u;
        rgds_firstboot_cache_status_t st = RGDS_FB_CACHE_NONE;
        CHECK(rgds_firstboot_load_cache(
                  cache_path, &manifest, res1.rom_info.sha256, &p, &ps, NULL, &st, &err) == RGDS_OK);
        CHECK(st == RGDS_FB_CACHE_HIT && ps == res1.payload_size);
        free(p);
    }

    /* 4. Invalidation on rules mismatch */
    manifest.rules_digest[0] ^= 0x01u;
    rgds_firstboot_result_t res3;
    CHECK(rgds_firstboot_run(&cfg, &res3) == RGDS_OK);
    CHECK(res3.cache_status == RGDS_FB_CACHE_INVALIDATED_RULES);
    CHECK(!res3.loaded_from_cache);
    CHECK(bctx.build_calls == 2u);
    rgds_firstboot_result_free(&res3);

    /* 5. Invalidation on reconstructor version mismatch */
    manifest.reconstructor_version = 2u;
    rgds_firstboot_result_t res4;
    CHECK(rgds_firstboot_run(&cfg, &res4) == RGDS_OK);
    CHECK(res4.cache_status == RGDS_FB_CACHE_INVALIDATED_VERSION);
    CHECK(!res4.loaded_from_cache);
    CHECK(bctx.build_calls == 3u);
    rgds_firstboot_result_free(&res4);

    /* 6. Invalidation on ROM mismatch */
    cfg.rom_path = rom2_path;
    rgds_firstboot_result_t res5;
    CHECK(rgds_firstboot_run(&cfg, &res5) == RGDS_OK);
    CHECK(res5.cache_status == RGDS_FB_CACHE_INVALIDATED_ROM);
    CHECK(!res5.loaded_from_cache);
    CHECK(bctx.build_calls == 4u);
    rgds_firstboot_result_free(&res5);

    /* 7. Corrupt cache file detection & recovery */
    uint8_t garbage[64] = {0xDE, 0xAD, 0xBE, 0xEF};
    write_file_bytes(cache_path, garbage, sizeof(garbage));
    cfg.rom_path = NULL;
    manifest.check_sha256 = true;
    memcpy(manifest.expected_rom_sha256, res1.rom_info.sha256, RGDS_FIRSTBOOT_SHA256_LEN);
    rgds_firstboot_result_t res_bad;
    CHECK(rgds_firstboot_run(&cfg, &res_bad) == RGDS_ERR_ABI_MISMATCH);
    CHECK(res_bad.cache_status == RGDS_FB_CACHE_INVALIDATED_CORRUPT);

    cfg.rom_path = rom_path;
    rgds_firstboot_result_t res6;
    CHECK(rgds_firstboot_run(&cfg, &res6) == RGDS_OK);
    CHECK(res6.cache_status == RGDS_FB_CACHE_INVALIDATED_CORRUPT);
    CHECK(bctx.build_calls == 5u);
    rgds_firstboot_result_free(&res6);

    /* 8. Permission error handling (non-root) */
    if (geteuid() != 0) {
        CHECK(chmod(cache_path, 0000) == 0);
        rgds_firstboot_result_t res_perm;
        CHECK(rgds_firstboot_run(&cfg, &res_perm) == RGDS_ERR_SUBSYSTEM_FAIL);
        CHECK(res_perm.last_errno == EACCES);
        CHECK(chmod(cache_path, 0644) == 0);
    }

    rgds_firstboot_result_free(&res1);
    (void)unlink(cache_path);
    (void)unlink(rom_path);
    (void)unlink(rom2_path);
    (void)rmdir(tmpdir);
}

static void dummy_main(void* arg) {
    (void)arg;
}

static rgds_status_t test_read_mapped_payload(
    void* user_ctx, uint64_t vrom_addr, void* dst, size_t size) {
    rgds_firstboot_result_t result;
    if (dst == NULL || size == 0u ||
        vrom_addr < 0x1000u || vrom_addr > 0x10e0u) {
        return RGDS_ERR_INVALID_ARG;
    }
    rgds_status_t rc = rgds_firstboot_subsystem_get_result(user_ctx, &result);
    if (rc != RGDS_OK) {
        return rc;
    }
    size_t off = (size_t)(vrom_addr - 0x1000u) + 0x20u;
    if (off > result.payload_size || size > result.payload_size - off) {
        return RGDS_ERR_INVALID_ARG;
    }
    memcpy(dst, result.payload + off, size);
    return RGDS_OK;
}

static void test_subsystem_vrom_and_nobits_seal(void) {
    char tmpdir[] = "/tmp/rgds_fb_subsys_XXXXXX";
    CHECK(mkdtemp(tmpdir) != NULL);

    char rom_path[512];
    char cache_path[512];
    snprintf(rom_path, sizeof(rom_path), "%s/rom.z64", tmpdir);
    snprintf(cache_path, sizeof(cache_path), "%s/fb.cache", tmpdir);

    uint8_t z64[8192];
    make_synthetic_z64(z64, sizeof(z64), 0x12345678u, 0x9ABCDEF0u, 'E', 0u, 33u);
    write_file_bytes(rom_path, z64, sizeof(z64));

    rgds_firstboot_manifest_t manifest = {0};
    manifest.title_id = "mm";
    manifest.donor_id = "mm-n64-us";
    manifest.reconstructor_version = 1u;
    manifest.expected_region = 'E';

    test_build_ctx_t bctx = {0};
    rgds_firstboot_config_t cfg = {0};
    cfg.manifest = &manifest;
    cfg.rom_path = rom_path;
    cfg.cache_path = cache_path;
    cfg.build_fn = test_build_payload;
    cfg.build_ctx = &bctx;

    rgds_runtime_ctx_t* rt = rgds_runtime_create();
    CHECK(rt != NULL);
    CHECK(rgds_core_subsystem_register(rt) == RGDS_OK);
    CHECK(rgds_firstboot_subsystem_register(rt) == RGDS_OK);
    CHECK(rgds_firstboot_subsystem_bind_config(rt, &cfg) == RGDS_OK);

    rgds_game_descriptor_t game = {
        .magic = RGDS_GAME_DESCRIPTOR_MAGIC,
        .struct_size = sizeof(game),
        .abi_version = RGDS_RUNTIME_ABI_VERSION,
        .flags = RGDS_GAME_FLAG_NONE,
        .title_id = "mm",
        .title_name = "MM Test",
        .main_entry = dummy_main
    };
    CHECK(rgds_runtime_init(rt, &game) == RGDS_OK);

    const rgds_asset_recon_vtable_t* vt =
        (const rgds_asset_recon_vtable_t*)rgds_runtime_get_vtable(rt, RGDS_SUBSYS_ASSET_RECON);
    CHECK(vt != NULL && vt->mount_vrom != NULL && vt->resolve_segment != NULL);

    /* A valid cache alone must not invent a VROM mapping. */
    rgds_vrom_entry_t no_map = {
        .name = "no_map",
        .vrom_start = 0x0000u,
        .vrom_end = 0x0100u,
        .backing_ptr = NULL,
        .reconstructed = false
    };
    CHECK(rgds_vrom_register_entry(rt, &no_map) == RGDS_OK);
    uint8_t untouched[32];
    memset(untouched, 0xCC, sizeof(untouched));
    CHECK(rgds_vrom_read(rt, 0x0010u, untouched, sizeof(untouched)) == RGDS_ERR_UNIMPLEMENTED);
    for (size_t i = 0u; i < sizeof(untouched); ++i) {
        CHECK(untouched[i] == 0xCCu);
    }
    CHECK(rgds_runtime_shutdown(rt) == RGDS_OK);
    rgds_runtime_destroy(rt);

    rt = rgds_runtime_create();
    CHECK(rt != NULL);
    cfg.vrom_reconstruct_fn = test_read_mapped_payload;
    cfg.vrom_reconstruct_ctx = rt;
    CHECK(rgds_core_subsystem_register(rt) == RGDS_OK);
    CHECK(rgds_firstboot_subsystem_register(rt) == RGDS_OK);
    CHECK(rgds_firstboot_subsystem_bind_config(rt, &cfg) == RGDS_OK);
    CHECK(rgds_runtime_init(rt, &game) == RGDS_OK);
    vt = (const rgds_asset_recon_vtable_t*)rgds_runtime_get_vtable(rt, RGDS_SUBSYS_ASSET_RECON);
    CHECK(vt != NULL && vt->resolve_segment != NULL);

    /* Guest range differs from the native cache offset. */
    rgds_vrom_entry_t entry = {
        .name = "fb_seg",
        .vrom_start = 0x1000u,
        .vrom_end = 0x10e0u,
        .backing_ptr = NULL,
        .reconstructed = false
    };
    CHECK(rgds_vrom_register_entry(rt, &entry) == RGDS_OK);

    uint8_t seg_dst[64] = {0};
    CHECK(vt->resolve_segment(NULL, 0x1010u, seg_dst, sizeof(seg_dst)) == RGDS_ERR_BAD_STATE);
    CHECK(rgds_vrom_read(rt, 0x1010u, seg_dst, sizeof(seg_dst)) == RGDS_OK);

    rgds_firstboot_result_t sub_res;
    CHECK(rgds_firstboot_subsystem_get_result(rt, &sub_res) == RGDS_OK);
    CHECK(memcmp(seg_dst, sub_res.payload + 0x30u, sizeof(seg_dst)) == 0);
    CHECK(rgds_vrom_read(rt, 0x10d0u, seg_dst, sizeof(seg_dst)) == RGDS_ERR_INVALID_ARG);

    /* Page-aligned NOBITS mprotect(PROT_READ) sealing */
    long psize = sysconf(_SC_PAGESIZE);
    CHECK(psize > 0);
    size_t page = (size_t)psize;
    uint8_t* nobits_buf = (uint8_t*)mmap(
        NULL, page, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    CHECK(nobits_buf != MAP_FAILED);
    memcpy(nobits_buf, sub_res.payload, 64u);

    CHECK(rgds_firstboot_seal_nobits(nobits_buf + 1u, page) == RGDS_ERR_INVALID_ARG);
    CHECK(rgds_firstboot_seal_nobits(nobits_buf, 128u) == RGDS_ERR_INVALID_ARG);
    CHECK(rgds_firstboot_seal_nobits(nobits_buf, page) == RGDS_OK);
    CHECK(nobits_buf[0] == sub_res.payload[0]);

    /* Verify write after PROT_READ triggers SIGSEGV in child process */
    pid_t pid = fork();
    CHECK(pid >= 0);
    if (pid == 0) {
        volatile uint8_t* p = nobits_buf;
        *p = 0xFFu;
        _exit(0);
    }
    int wstatus = 0;
    CHECK(waitpid(pid, &wstatus, 0) == pid);
#if defined(__SANITIZE_ADDRESS__)
    CHECK((WIFSIGNALED(wstatus) && (WTERMSIG(wstatus) == SIGSEGV || WTERMSIG(wstatus) == SIGABRT)) ||
          (WIFEXITED(wstatus) && WEXITSTATUS(wstatus) != 0));
#else
    CHECK(WIFSIGNALED(wstatus) && WTERMSIG(wstatus) == SIGSEGV);
#endif

    CHECK(munmap(nobits_buf, page) == 0);
    CHECK(rgds_runtime_shutdown(rt) == RGDS_OK);
    rgds_runtime_destroy(rt);

    (void)unlink(cache_path);
    (void)unlink(rom_path);
    (void)rmdir(tmpdir);
}

int main(void) {
    test_rom_formats_and_validation();
    test_firstboot_flow_cache_and_faults();
    test_subsystem_vrom_and_nobits_seal();
    printf("test_p2_3_firstboot: PASS\n");
    return 0;
}
