#define _POSIX_C_SOURCE 200809L

#include "rgds_core_subsystem.h"
#include "rgds_port_hooks.h"
#include "rgds_runtime.h"
#include "rgds_save.h"
#include "rgds_scheduler.h"

#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#define CHECK(cond)                                                         \
    do {                                                                    \
        if (!(cond)) {                                                      \
            fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
            abort();                                                        \
        }                                                                   \
    } while (0)

static void read_file_exact(const char* path, uint8_t* dst, size_t expected_len) {
    struct stat st;
    CHECK(stat(path, &st) == 0);
    CHECK((size_t)st.st_size == expected_len);
    FILE* f = fopen(path, "rb");
    CHECK(f != NULL);
    CHECK(fread(dst, 1u, expected_len, f) == expected_len);
    fclose(f);
}

static void corrupt_file_byte(const char* path, size_t offset, uint8_t xor_mask) {
    int fd = open(path, O_RDWR | O_CLOEXEC);
    CHECK(fd >= 0);
    uint8_t b = 0u;
    CHECK(pread(fd, &b, 1u, (off_t)offset) == 1);
    b ^= xor_mask;
    CHECK(pwrite(fd, &b, 1u, (off_t)offset) == 1);
    close(fd);
}

static void cleanup_dir(const char* dir) {
    const char* files[] = {
        "mm_test.sram",
        "mm_test.sram.bak",
        "mm_test.sram.meta",
        "mm_test.sram.meta.bak",
        "mm_test.flash",
        "mm_test.flash.bak",
        "mm_test.flash.meta",
        "mm_test.flash.meta.bak",
        "autosave.sram.auto",
        "autosave.sram.auto.bak",
        "rgds_config.bin",
        "rgds_config.bin.bak"
    };
    char p[512];
    for (size_t i = 0u; i < sizeof(files) / sizeof(files[0]); ++i) {
        snprintf(p, sizeof(p), "%s/%s", dir, files[i]);
        (void)unlink(p);
    }
    (void)rmdir(dir);
}

static void test_sram_and_layout(const char* dir, rgds_runtime_ctx_t* ctx) {
    rgds_save_config_t cfg = {
        .save_dir = dir,
        .title_id = "mm_test",
        .auto_flush_on_sram_write = true
    };
    CHECK(rgds_save_configure(&cfg) == RGDS_OK);

    uint8_t wbuf[256];
    for (size_t i = 0u; i < sizeof(wbuf); ++i) {
        wbuf[i] = (uint8_t)(0xA0u ^ (i * 7u));
    }

    rgds_mesg_t qbuf[4];
    rgds_mesg_queue_t mq;
    CHECK(rgds_sched_mesg_create_queue(&mq, qbuf, 4) == RGDS_OK);

    OSIoMesg msg = {0};
    msg.hdr.retQueue = &mq;
    msg.dramAddr = wbuf;
    msg.devAddr = RGDS_SAVE_SRAM_BASE + 0x100u;
    msg.size = sizeof(wbuf);
    CHECK(PortRgds_SramTransfer(&msg, OS_WRITE) == 0);

    rgds_mesg_t got_msg = 0u;
    CHECK(rgds_sched_mesg_recv(&mq, &got_msg, OS_MESG_NOBLOCK) == RGDS_OK);
    CHECK(got_msg == (rgds_mesg_t)&msg);

    /* Verify raw 32 KiB layout on disk */
    char sram_path[512];
    snprintf(sram_path, sizeof(sram_path), "%s/mm_test.sram", dir);
    uint8_t disk_sram[RGDS_SAVE_SRAM_SIZE];
    read_file_exact(sram_path, disk_sram, RGDS_SAVE_SRAM_SIZE);
    CHECK(memcmp(disk_sram + 0x100u, wbuf, sizeof(wbuf)) == 0);

    /* Negative bounds checks */
    OSIoMesg bad = msg;
    bad.devAddr = RGDS_SAVE_SRAM_BASE - 4u;
    CHECK(PortRgds_SramTransfer(&bad, OS_READ) == -1);
    bad.devAddr = RGDS_SAVE_SRAM_BASE + RGDS_SAVE_SRAM_SIZE - 16u;
    bad.size = 32u;
    CHECK(PortRgds_SramTransfer(&bad, OS_WRITE) == -1);
    CHECK(PortRgds_SramTransfer(&msg, 99) == -1);
    CHECK(PortRgds_SramTransfer(NULL, OS_READ) == -1);

    /* Reload from disk after re-configure */
    CHECK(rgds_save_configure(&cfg) == RGDS_OK);
    uint8_t rbuf[256];
    memset(rbuf, 0, sizeof(rbuf));
    OSIoMesg rmsg = {0};
    rmsg.dramAddr = rbuf;
    rmsg.devAddr = RGDS_SAVE_SRAM_BASE + 0x100u;
    rmsg.size = sizeof(rbuf);
    CHECK(PortRgds_SramTransfer(&rmsg, OS_READ) == 0);
    CHECK(memcmp(rbuf, wbuf, sizeof(wbuf)) == 0);
    (void)ctx;
}

static void test_flashram_and_dst_intact(const char* dir) {
    rgds_save_config_t cfg = {
        .save_dir = dir,
        .title_id = "mm_test",
        .auto_flush_on_sram_write = true
    };
    CHECK(rgds_save_configure(&cfg) == RGDS_OK);

    /* FlashRead before FlashOpen must fail and leave dst intact */
    uint8_t sentinel[256];
    memset(sentinel, 0xA5, sizeof(sentinel));
    CHECK(PortRgds_FlashRead(0u, sentinel, sizeof(sentinel)) == -1);
    for (size_t i = 0u; i < sizeof(sentinel); ++i) {
        CHECK(sentinel[i] == 0xA5u);
    }

    CHECK(PortRgds_FlashOpen() == 0);

    /* Initial FlashRAM is 0xFF */
    uint8_t page[RGDS_SAVE_FLASH_PAGE_SIZE];
    CHECK(PortRgds_FlashRead(0u, page, sizeof(page)) == 0);
    for (size_t i = 0u; i < sizeof(page); ++i) {
        CHECK(page[i] == 0xFFu);
    }

    /* Write 2 pages at sector 1 (offset 0x4000) */
    uint8_t wdata[256];
    for (size_t i = 0u; i < sizeof(wdata); ++i) {
        wdata[i] = (uint8_t)(i ^ 0x5Au);
    }
    CHECK(PortRgds_FlashWriteAtomic(0x4000u, wdata, sizeof(wdata)) == 0);

    /* Alignment checks */
    CHECK(PortRgds_FlashWriteAtomic(0x4001u, wdata, sizeof(wdata)) == -1);
    CHECK(PortRgds_FlashWriteAtomic(0x4000u, wdata, 100u) == -1);
    CHECK(PortRgds_FlashErase(0x4080u, RGDS_SAVE_FLASH_SECTOR_SIZE) == -1);

    /* FlashRead failure cases MUST leave dst intact */
    memset(sentinel, 0xA5, sizeof(sentinel));
    CHECK(PortRgds_FlashRead(RGDS_SAVE_FLASH_SIZE, sentinel, 128u) == -1);
    CHECK(PortRgds_FlashRead(RGDS_SAVE_FLASH_SIZE - 64u, sentinel, 128u) == -1);
    CHECK(PortRgds_FlashRead(0u, sentinel, 0u) == -1);
    CHECK(PortRgds_FlashRead(0u, NULL, 128u) == -1);
    for (size_t i = 0u; i < sizeof(sentinel); ++i) {
        CHECK(sentinel[i] == 0xA5u);
    }

    /* Valid readback */
    uint8_t rdata[256];
    memset(rdata, 0, sizeof(rdata));
    CHECK(PortRgds_FlashRead(0x4000u, rdata, sizeof(rdata)) == 0);
    CHECK(memcmp(rdata, wdata, sizeof(wdata)) == 0);

    /* Sector erase resets sector 1 to 0xFF */
    CHECK(PortRgds_FlashErase(0x4000u, RGDS_SAVE_FLASH_SECTOR_SIZE) == 0);
    CHECK(PortRgds_FlashRead(0x4000u, rdata, sizeof(rdata)) == 0);
    for (size_t i = 0u; i < sizeof(rdata); ++i) {
        CHECK(rdata[i] == 0xFFu);
    }
}

static void test_fault_injection_and_recovery(const char* dir) {
    rgds_save_config_t cfg = {
        .save_dir = dir,
        .title_id = "mm_test",
        .auto_flush_on_sram_write = true
    };
    CHECK(rgds_save_configure(&cfg) == RGDS_OK);
    CHECK(PortRgds_FlashOpen() == 0);

    /* Seed known good SRAM + FlashRAM */
    uint8_t good_sram[128];
    uint8_t bad_sram[128];
    memset(good_sram, 0x33, sizeof(good_sram));
    memset(bad_sram, 0x99, sizeof(bad_sram));

    OSIoMesg sm = {0};
    sm.dramAddr = good_sram;
    sm.devAddr = RGDS_SAVE_SRAM_BASE;
    sm.size = sizeof(good_sram);
    CHECK(PortRgds_SramTransfer(&sm, OS_WRITE) == 0);
    /* Second write rotates the complete authoritative .sram.meta envelope. */
    CHECK(PortRgds_SramTransfer(&sm, OS_WRITE) == 0);

    uint8_t good_flash[128];
    uint8_t bad_flash[128];
    memset(good_flash, 0x44, sizeof(good_flash));
    memset(bad_flash, 0x88, sizeof(bad_flash));
    CHECK(PortRgds_FlashWriteAtomic(0u, good_flash, sizeof(good_flash)) == 0);

    /* Inject every fault point on FlashWriteAtomic and verify good_flash remains intact */
    rgds_save_fault_point_t points[] = {
        RGDS_SAVE_FAULT_CREATE,
        RGDS_SAVE_FAULT_PARTIAL_WRITE,
        RGDS_SAVE_FAULT_FILE_FSYNC,
        RGDS_SAVE_FAULT_RENAME
    };
    for (size_t i = 0u; i < sizeof(points) / sizeof(points[0]); ++i) {
        rgds_save_test_fail(points[i], 1u);
        CHECK(PortRgds_FlashWriteAtomic(0u, bad_flash, sizeof(bad_flash)) == -1);
        rgds_save_test_fail(RGDS_SAVE_FAULT_NONE, 0u);

        uint8_t verify[128];
        CHECK(PortRgds_FlashRead(0u, verify, sizeof(verify)) == 0);
        CHECK(memcmp(verify, good_flash, sizeof(good_flash)) == 0);
    }

    /* Fault-inject SRAM write and verify good_sram remains intact */
    rgds_save_test_fail(RGDS_SAVE_FAULT_RENAME, 1u);
    sm.dramAddr = bad_sram;
    CHECK(PortRgds_SramTransfer(&sm, OS_WRITE) == -1);
    rgds_save_test_fail(RGDS_SAVE_FAULT_NONE, 0u);

    uint8_t verify_sram[128];
    sm.dramAddr = verify_sram;
    CHECK(PortRgds_SramTransfer(&sm, OS_READ) == 0);
    CHECK(memcmp(verify_sram, good_sram, sizeof(good_sram)) == 0);

    /* A raw mirror may be interrupted independently; recover current image
     * from the authoritative complete envelope, not the stale raw mirror. */
    char sram_path[512];
    snprintf(sram_path, sizeof(sram_path), "%s/mm_test.sram", dir);
    corrupt_file_byte(sram_path, 0u, 0xFFu);
    CHECK(rgds_save_configure(&cfg) == RGDS_OK);
    CHECK(PortRgds_SramTransfer(&sm, OS_READ) == 0);
    CHECK(memcmp(verify_sram, good_sram, sizeof(good_sram)) == 0);

    /* Failure between backup publication and authoritative primary rename. */
    sm.dramAddr = bad_sram;
    rgds_save_test_fail(RGDS_SAVE_FAULT_RENAME, 2u);
    CHECK(PortRgds_SramTransfer(&sm, OS_WRITE) == -1);
    rgds_save_test_fail(RGDS_SAVE_FAULT_NONE, 0u);
    CHECK(rgds_save_configure(&cfg) == RGDS_OK);
    sm.dramAddr = verify_sram;
    CHECK(PortRgds_SramTransfer(&sm, OS_READ) == 0);
    CHECK(memcmp(verify_sram, good_sram, sizeof(good_sram)) == 0);

    /* Damage the canonical envelope itself; recover its valid full backup. */
    char meta_path[512];
    snprintf(meta_path, sizeof(meta_path), "%s/mm_test.sram.meta", dir);
    corrupt_file_byte(meta_path, 0u, 0xFFu);

    CHECK(rgds_save_configure(&cfg) == RGDS_OK);
    memset(verify_sram, 0, sizeof(verify_sram));
    CHECK(PortRgds_SramTransfer(&sm, OS_READ) == 0);
    CHECK(memcmp(verify_sram, good_sram, sizeof(good_sram)) == 0);

    rgds_save_stats_t stats = {0};
    CHECK(rgds_save_get_stats(&stats) == RGDS_OK);
    CHECK(stats.recoveries >= 1u);
}

static void test_autosave_config_and_suspend(const char* dir, rgds_runtime_ctx_t* ctx) {
    /* Autosave gate & debounce */
    rgds_autosave_state_t as;
    rgds_save_autosave_init(&as);

    rgds_autosave_gate_t gate = {
        .enabled = 1u,
        .game_mode = 0u,
        .file_num = 0u,
        .has_player = 1u,
        .loaded_ok = 1u,
        .health = 48,
        .entrance_index = 0x0010u
    };
    CHECK(rgds_save_autosave_is_safe(&gate) == 1);

    gate.in_cutscene = 1u;
    CHECK(rgds_save_autosave_is_safe(&gate) == 0);
    CHECK(rgds_save_autosave_tick(&as, &gate, 1, 0) == RGDS_SAVE_AUTOSAVE_NONE);
    gate.in_cutscene = 0u;

    for (unsigned t = 0u; t < RGDS_SAVE_AUTOSAVE_COOLDOWN_TICKS - 1u; ++t) {
        CHECK(rgds_save_autosave_tick(&as, &gate, 1, 0) == RGDS_SAVE_AUTOSAVE_NONE);
    }
    CHECK(rgds_save_autosave_tick(&as, &gate, 1, 0) == RGDS_SAVE_AUTOSAVE_EVENT);
    CHECK(rgds_save_autosave_tick(&as, &gate, 0, 1) == RGDS_SAVE_AUTOSAVE_EXIT);
    CHECK(as.total_saves == 2u);

    /* Autosave & config persistence + .bak recovery */
    uint8_t sram_img[64];
    for (size_t i = 0u; i < sizeof(sram_img); ++i) {
        sram_img[i] = (uint8_t)(i + 1u);
    }
    CHECK(rgds_save_autosave_write(dir, sram_img, sizeof(sram_img)) == RGDS_OK);

    const uint8_t cfg1[16] = {1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16};
    const uint8_t cfg2[16] = {9, 8, 7, 6, 5, 4, 3, 2, 1, 0, 1, 2, 3, 4, 5, 6};
    CHECK(rgds_save_config_write(dir, cfg1, sizeof(cfg1)) == RGDS_OK);
    CHECK(rgds_save_config_write(dir, cfg2, sizeof(cfg2)) == RGDS_OK);

    /* Fault-injected config write leaves cfg2 intact */
    rgds_save_test_fail(RGDS_SAVE_FAULT_DIR_SYNC, 1u);
    (void)rgds_save_config_write(dir, cfg1, sizeof(cfg1));
    rgds_save_test_fail(RGDS_SAVE_FAULT_NONE, 0u);

    /* Corrupt primary config -> recovers cfg2 from .bak */
    char cfg_path[512];
    snprintf(cfg_path, sizeof(cfg_path), "%s/rgds_config.bin", dir);
    corrupt_file_byte(cfg_path, 24u, 0xFFu);

    uint8_t cfg_out[32];
    size_t cfg_len = 0u;
    bool recovered = false;
    CHECK(rgds_save_config_read(dir, cfg_out, sizeof(cfg_out), &cfg_len, &recovered) == RGDS_OK);
    CHECK(recovered == true);
    CHECK(cfg_len == sizeof(cfg2));
    CHECK(memcmp(cfg_out, cfg2, sizeof(cfg2)) == 0);

    /* Deferred SRAM flush on runtime suspend/resume */
    rgds_save_config_t scfg = {
        .save_dir = dir,
        .title_id = "mm_test",
        .auto_flush_on_sram_write = false
    };
    CHECK(rgds_save_configure(&scfg) == RGDS_OK);

    uint8_t defer_data[64];
    memset(defer_data, 0x7E, sizeof(defer_data));
    OSIoMesg dm = {0};
    dm.dramAddr = defer_data;
    dm.devAddr = RGDS_SAVE_SRAM_BASE + 0x200u;
    dm.size = sizeof(defer_data);
    CHECK(PortRgds_SramTransfer(&dm, OS_WRITE) == 0);

    rgds_save_stats_t stats = {0};
    CHECK(rgds_save_get_stats(&stats) == RGDS_OK);
    CHECK(stats.sram_dirty == true);

    CHECK(rgds_runtime_suspend(ctx) == RGDS_OK);
    CHECK(rgds_save_get_stats(&stats) == RGDS_OK);
    CHECK(stats.sram_dirty == false);
    CHECK(stats.suspended == true);

    CHECK(rgds_runtime_resume(ctx) == RGDS_OK);
    CHECK(rgds_save_get_stats(&stats) == RGDS_OK);
    CHECK(stats.suspended == false);
}

static void dummy_main_entry(void* arg) {
    (void)arg;
}

int main(void) {
    char dir_tpl[] = "/tmp/rgds_p2_7_save_XXXXXX";
    char* dir = mkdtemp(dir_tpl);
    CHECK(dir != NULL);

    rgds_runtime_ctx_t* ctx = rgds_runtime_create();
    CHECK(ctx != NULL);
    CHECK(rgds_core_subsystem_register(ctx) == RGDS_OK);
    CHECK(rgds_save_subsystem_register(ctx) == RGDS_OK);

    rgds_game_descriptor_t game = {
        .magic = RGDS_GAME_DESCRIPTOR_MAGIC,
        .struct_size = sizeof(game),
        .abi_version = RGDS_RUNTIME_ABI_VERSION,
        .flags = RGDS_GAME_FLAG_USES_FLASHRAM | RGDS_GAME_FLAG_USES_SRAM,
        .title_id = "mm_test",
        .title_name = "RGDS Save Test",
        .main_entry = dummy_main_entry
    };
    CHECK(rgds_runtime_init(ctx, &game) == RGDS_OK);
    rgds_runtime_set_active(ctx);

    const rgds_save_vtable_t* vt =
        (const rgds_save_vtable_t*)rgds_runtime_get_vtable(ctx, RGDS_SUBSYS_SAVE);
    CHECK(vt != NULL);
    CHECK(vt->sram_transfer != NULL);
    CHECK(vt->flash_open != NULL);
    CHECK(vt->flash_read != NULL);
    CHECK(vt->flash_write_atomic != NULL);
    CHECK(vt->flash_erase != NULL);

    test_sram_and_layout(dir, ctx);
    test_flashram_and_dst_intact(dir);
    test_fault_injection_and_recovery(dir);
    test_autosave_config_and_suspend(dir, ctx);

    CHECK(rgds_runtime_shutdown(ctx) == RGDS_OK);
    rgds_runtime_set_active(NULL);
    rgds_runtime_destroy(ctx);
    cleanup_dir(dir);

    printf("test_p2_7_save: PASS\n");
    return 0;
}
