#include "rgds_dma_vrom.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

int main(void) {
    /* The VROM module treats this opaque context as an owner identity only. */
    max_align_t owner = {0};
    rgds_runtime_ctx_t* ctx = (rgds_runtime_ctx_t*)(void*)&owner;
    assert(rgds_dma_vrom_init(ctx) == RGDS_OK);
    static rgds_vrom_entry_t entries[1552];
    for (size_t i = 0; i < 1552; ++i) {
        entries[i] = (rgds_vrom_entry_t){.name = "donor-scale", .vrom_start = i*16u,
            .vrom_end = (i+1u)*16u};
    }
    assert(rgds_vrom_register_table(ctx, entries, 1552) == RGDS_OK);
    assert(rgds_vrom_entry_count(ctx) == 1552);
    rgds_vrom_entry_t batch[2] = {
        {.name = "new", .vrom_start = 0x100000, .vrom_end = 0x100010}, entries[0]
    };
    assert(rgds_vrom_register_table(ctx, batch, 2) == RGDS_ERR_INVALID_ARG);
    assert(rgds_vrom_entry_count(ctx) == 1552);
    assert(rgds_vrom_register_entry(ctx, &batch[0]) == RGDS_OK);
    assert(rgds_vrom_register_table(ctx, entries, RGDS_VROM_MAX_ENTRIES) == RGDS_ERR_RESOURCE_LIMIT);
    uint8_t bytes[16] = {0};
    rgds_vrom_entry_t bad = {.name = "unattested", .vrom_start = 0x200000,
        .vrom_end = 0x200010, .backing_ptr = bytes, .reconstructed = true,
        .provenance_size = sizeof(bytes)};
    assert(rgds_vrom_register_entry(ctx, &bad) == RGDS_ERR_INVALID_ARG);
    bad.provenance_digest = 1;
    assert(rgds_vrom_register_entry(ctx, &bad) == RGDS_OK);
    uint8_t copy[16];
    memset(copy, 0xff, sizeof(copy));
    assert(rgds_vrom_read(ctx, bad.vrom_start, copy, sizeof(copy)) == RGDS_OK);
    assert(memcmp(bytes, copy, sizeof(copy)) == 0);

    static rgds_overlay_static_entry_t overlays[606];
    static uint8_t data[606];
    for (size_t i = 0; i < 606; ++i) {
        data[i] = (uint8_t)i;
        overlays[i] = (rgds_overlay_static_entry_t){.name = "donor-overlay", .key = i+1,
            .vrom_start = i*16, .vrom_end = (i+1)*16, .data_ptr = &data[i], .data_size = 1};
    }
    assert(rgds_overlay_statics_register_table(ctx, overlays, 606) == RGDS_OK);
    assert(rgds_overlay_statics_count(ctx) == 606);
    rgds_overlay_static_entry_t more[2] = {overlays[0], overlays[0]};
    more[0].key = 607;
    more[1].data_ptr = &data[1];
    assert(rgds_overlay_statics_register_table(ctx, more, 2) == RGDS_ERR_INVALID_ARG);
    assert(rgds_overlay_statics_count(ctx) == 606);
    assert(rgds_overlay_statics_register(ctx, &more[0]) == RGDS_OK);
    data[1] = 255;
    assert(rgds_overlay_statics_register(ctx, &overlays[1]) == RGDS_OK);
    assert(rgds_overlay_statics_reset(ctx, 2) == RGDS_OK);
    assert(data[1] == 1);
    rgds_dma_vrom_shutdown(ctx);
    assert(rgds_vrom_entry_count(ctx) == 0);
    assert(rgds_overlay_statics_count(ctx) == 0);
    puts("PASS: donor-scale VROM/overlays, atomic rollback, provenance and immutable snapshots");
    return 0;
}
