/* Test the production blob parser, reconstruction helper and cache paths.
 * Build on the host with BananaOS LP64 layout; the input ELF is real AArch64. */
#include "assets_handheld.c"
#include <assert.h>

__asm__(".pushsection .bss\n"
        ".balign 16\n"
        ".globl __assets_start, __assets_end\n"
        "__assets_start:\n"
        ".space 32\n"
        "__assets_end:\n"
        ".popsection\n");

const uint32_t port_build_stamp = 0xaabbccdd;
void port_log_always(const char *fmt, ...) { (void)fmt; }
const char *port_save_dir(void) { return "."; }

int main(int argc, char **argv)
{
    assert(argc == 3);
    uint32_t len;
    char error[256];
    snprintf(sBlobPath, sizeof(sBlobPath), "%s", argv[1]);
    uint8_t *blob = blob_load(&len, error, sizeof(error));
    assert(blob != NULL && blob_parse(blob, len));
    assert(!blob_parse(blob, len - 17));
    assert(blob_parse(blob, len));
    assert(sH->region_size == 32 && sH->reloc_count == 2);
    assert(sH->recipe_count == 3);
    for (uint32_t i = 0; i < sH->recipe_count; ++i) {
        const PortAssetRecipe *r = &sRecipes[i];
        if (r->kind == PA_RAW) {
            assert(r->dst == 16 && r->size == 16 && r->src == 0 && r->xform == PA_XF_ID);
            memcpy(__assets_start + r->dst, "ABCDEFGHIJKLMNOP", r->size);
        } else {
            assert(r->kind == PA_RELOCS);
        }
    }
    const uintptr_t base = (uintptr_t)__assets_start;
    assert(base > UINT32_MAX);
    memset(__assets_start, 0xda, 16);
    assert(mk64_relocate(__assets_start, 32, base, sRelocs, 2, 0));
    assert(port_crc32(0, __assets_start, 32) == sH->data_crc);
    assert(mk64_relocate(__assets_start, 32, base, sRelocs, 2, 1));

    uint64_t first, second;
    memcpy(&first, __assets_start, 8);
    memcpy(&second, __assets_start + 8, 8);
    assert(first == base + 17);
    assert(second == UINT64_C(0x150000000));

    assert(write_cache(argv[2], error, sizeof(error)));
    memset(__assets_start, 0, 32);
    assert(try_load(argv[2], error, sizeof(error)));
    memcpy(&first, __assets_start, 8);
    memcpy(&second, __assets_start + 8, 8);
    assert(first == base + 17 && second == UINT64_C(0x150000000));
    assert(memcmp(__assets_start + 16, "ABCDEFGHIJKLMNOP", 16) == 0);

    /* Changing only the high half of the cached address must invalidate it. */
    FILE *f = fopen(argv[2], "r+b");
    assert(f && fseek(f, 16, SEEK_SET) == 0);
    const uint32_t bad_hi = 0;
    assert(fwrite(&bad_hi, 4, 1, f) == 1 && fclose(f) == 0);
    assert(!try_load(argv[2], error, sizeof(error)));

    uint8_t reloc[12] = {28};   /* slot out of bounds */
    assert(!mk64_relocate(__assets_start, 32, base, reloc, 1, 1));
    reloc[0] = 0;
    reloc[4] = 33;              /* region-relative target out of bounds */
    assert(!mk64_relocate(__assets_start, 32, base, reloc, 1, 1));
    uint8_t duplicate[24] = {0};
    assert(!mk64_relocate(__assets_start, 32, base, duplicate, 2, 1));
    free(blob);
    return 0;
}
