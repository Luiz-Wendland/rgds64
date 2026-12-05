#ifndef RGDS_ROM_WIRE_H
#define RGDS_ROM_WIRE_H
#include <stddef.h>
#include <stdint.h>
#include <stdbool.h>
#include "rgds_runtime_abi.h"

#define RGDS_ROM_WIRE_LIMIT (128u * 1024u * 1024u)
#define RGDS_ROM_DMA_LIMIT 4096u

typedef struct rgds_rom_dma_entry_s {
    uint32_t vrom_start, vrom_end, prom_start, prom_end;
    bool syms, compressed;
} rgds_rom_dma_entry_t;

/* Input is normalized big-endian wire data. Outputs are caller-owned.
 * A NULL output with zero capacity measures/validates without writing.
 * Failure leaves destination and output counts unchanged. No native asset
 * relocation or title-specific reconstruction is implied by raw extraction. */
rgds_status_t rgds_rom_yaz0(const void* input, size_t size, void* output,
    size_t capacity, size_t* written);
rgds_status_t rgds_rom_dma_parse(const void* rom, size_t size, size_t table_offset,
    rgds_rom_dma_entry_t* entries, size_t capacity, size_t* count);
rgds_status_t rgds_rom_dma_extract(const void* rom, size_t size,
    const rgds_rom_dma_entry_t* entry, void* output, size_t capacity, size_t* written);
rgds_status_t rgds_rom_yar(const void* input, size_t size, void* output,
    size_t capacity, size_t* written, size_t* blocks);
#endif
