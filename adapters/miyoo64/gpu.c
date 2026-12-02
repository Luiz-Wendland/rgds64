#include "rgds64_miyoo64.h"
#include <stdlib.h>

static uint8_t expand5(unsigned value)
{
    return (uint8_t)((value << 3) | (value >> 2));
}

int rg64_hh_upload(rg64 *r, uint32_t *texture, unsigned format,
    const void *source, size_t len, int width, int height,
    uint8_t *scratch, size_t scratch_len)
{
    if (!r || !texture || !source || width <= 0 || height <= 0)
        return 0;
    if (format != RG64_HH_PSM_5551 && format != RG64_HH_PSM_8888)
        return 0;
    if ((size_t)width > SIZE_MAX / (size_t)height)
        return 0;
    const size_t count = (size_t)width * (size_t)height;
    if (count > SIZE_MAX / 4)
        return 0;
    const size_t rgba_len = count * 4;
    const uint8_t *rgba = source;
    if (format == RG64_HH_PSM_5551) {
        if (len != count * 2 || !scratch || scratch_len < rgba_len)
            return 0;
        const uint8_t *packed = source;
        for (size_t i = 0; i < count; ++i) {
            const unsigned texel = packed[2 * i] | ((unsigned)packed[2 * i + 1] << 8);
            scratch[4 * i] = expand5(texel & 31u);
            scratch[4 * i + 1] = expand5((texel >> 5) & 31u);
            scratch[4 * i + 2] = expand5((texel >> 10) & 31u);
            scratch[4 * i + 3] = (texel & 0x8000u) ? 255 : 0;
        }
        rgba = scratch;
    } else if (len != rgba_len) {
        return 0;
    }
    if (*texture)
        return rg64_texture_upload(r, *texture, width, height, rgba);
    const uint32_t created = rg64_texture_create(r, width, height, rgba);
    if (!created)
        return 0;
    *texture = created;
    return 1;
}

int rg64_hh_mk64_upload(rg64 *r, uint32_t *texture, unsigned format,
    const void *source, size_t len, int width, int height,
    uint8_t *scratch, size_t scratch_len)
{
    return rg64_hh_upload(r, texture, format, source, len, width, height,
                          scratch, scratch_len);
}

int rg64_hh_submit_packed(rg64 *r, const rg64_state *state,
    const rg64_material *material, const void *source, size_t len,
    size_t triangles, int width, int height, rg64_vertex *scratch,
    size_t scratch_capacity)
{
    if (!r || !state)
        return 0;
    if (material && (material->tile[0].mode != RG64_UV_NORMALIZED ||
                     material->tile[1].mode != RG64_UV_NORMALIZED))
        return 0;
    const int textured = state->texture != 0 || (material && material->texture1 != 0);
    if (rg64_hh_convert(source, len, triangles, width, height, textured,
                        scratch, scratch_capacity) != RG64_HH_OK)
        return 0;
    if (!triangles)
        return 1;
    rg64_state batch = *state;
    batch.affine_shade = 1;
    return material ? rg64_submit_material(r, &batch, material, scratch, triangles * 3)
                    : rg64_submit(r, &batch, scratch, triangles * 3);
}

typedef struct {
    uint32_t image;
    int width, height, linear;
    unsigned wrap_s, wrap_t;
} hh_image;

struct rg64_hh_textures {
    rg64 *renderer;
    uint32_t capacity, used;
    hh_image images[];
};

rg64_hh_textures *rg64_hh_textures_create(rg64 *r, uint32_t capacity)
{
    const size_t n = capacity;
    if (!r || !n || n > (SIZE_MAX - sizeof(rg64_hh_textures)) / sizeof(hh_image))
        return NULL;
    rg64_hh_textures *bank = calloc(1, sizeof *bank + n * sizeof(hh_image));
    if (!bank)
        return NULL;
    bank->renderer = r;
    bank->capacity = capacity;
    return bank;
}

void rg64_hh_textures_destroy(rg64_hh_textures *bank)
{
    if (!bank)
        return;
    for (uint32_t i = 0; i < bank->used; ++i)
        if (bank->images[i].image)
            rg64_texture_delete(bank->renderer, bank->images[i].image);
    free(bank);
}

uint32_t rg64_hh_texture_slot(rg64_hh_textures *bank)
{
    if (!bank || bank->used == bank->capacity)
        return 0;
    return ++bank->used;
}

uint32_t rg64_hh_texture_resolve(const rg64_hh_textures *bank, uint32_t slot)
{
    return bank && slot && slot <= bank->used ? bank->images[slot - 1].image : 0;
}

int rg64_hh_texture_sampling(rg64_hh_textures *bank, uint32_t slot,
    int linear, unsigned wrap_s, unsigned wrap_t)
{
    if (!bank || !slot || slot > bank->used || (linear != 0 && linear != 1) ||
        wrap_s > RG64_WRAP_MIRROR || wrap_t > RG64_WRAP_MIRROR)
        return 0;
    hh_image *entry = &bank->images[slot - 1];
    if (entry->linear == linear && entry->wrap_s == wrap_s && entry->wrap_t == wrap_t)
        return 1;
    if (entry->image && !rg64_texture_sampling(bank->renderer, entry->image, linear, wrap_s, wrap_t))
        return 0;
    entry->linear = linear;
    entry->wrap_s = wrap_s;
    entry->wrap_t = wrap_t;
    return 1;
}

int rg64_hh_texture_store(rg64_hh_textures *bank, uint32_t slot, unsigned format,
    const void *source, size_t len, int width, int height,
    uint8_t *scratch, size_t scratch_len)
{
    if (!bank || !slot || slot > bank->used)
        return 0;
    hh_image *entry = &bank->images[slot - 1];
    if (entry->width == width && entry->height == height)
        return rg64_hh_upload(bank->renderer, &entry->image, format, source,
            len, width, height, scratch, scratch_len);

    uint32_t replacement = 0;
    if (!rg64_hh_upload(bank->renderer, &replacement, format, source,
            len, width, height, scratch, scratch_len))
        return 0;
    if ((entry->linear || entry->wrap_s || entry->wrap_t) &&
        !rg64_texture_sampling(bank->renderer, replacement,
            entry->linear, entry->wrap_s, entry->wrap_t)) {
        rg64_texture_delete(bank->renderer, replacement);
        return 0;
    }
    if (entry->image && !rg64_texture_delete(bank->renderer, entry->image)) {
        rg64_texture_delete(bank->renderer, replacement);
        return 0;
    }
    entry->image = replacement;
    entry->width = width;
    entry->height = height;
    return 1;
}
