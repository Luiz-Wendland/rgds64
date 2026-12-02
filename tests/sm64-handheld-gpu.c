/* ROM-free exerciser of the SM64 handheld GPU frame path. */
#include "rgds64_miyoo64_frame.h"
#include <stdio.h>
#include <string.h>

static void pack(uint8_t *p, float x, float y, float u, float v)
{
    const float uv[] = {u, v}, xyz[] = {x, y, 0.5f, 1.0f};
    memcpy(p, uv, 8);
    memset(p + 8, 255, 4);
    memcpy(p + 12, xyz, 16);
}

int main(void)
{
    char error[256] = {0};
    rg64 *r = rg64_create(64, 64, error, sizeof error);
    if (!r) {
        fprintf(stderr, "EGL/GLES setup: %s\n", error);
        return 1;
    }
    int result = 1;
    const char *stage = "open";
    rg64_hh_frame frame = {0};
    rg64_hh_textures *bank = NULL;
    uint32_t slot = 0, initial = 0;
    uint8_t packed[RG64_HH_VERTEX_BYTES * 3], texel[2] = {0x1f, 0x80};
    uint8_t pixel[4], scratch[4];
    rg64_vertex vertices[3];
    const float clear[4] = {0, 0, 0, 1};
    pack(packed, 8, 8, 0.5f, 0.5f);
    pack(packed + RG64_HH_VERTEX_BYTES, 56, 8, 0.5f, 0.5f);
    pack(packed + 2 * RG64_HH_VERTEX_BYTES, 8, 56, 0.5f, 0.5f);
    if (!rg64_hh_frame_open(&frame, r, 64, 64))
        goto done;
    stage = "allocate texture slot";
    bank = rg64_hh_textures_create(r, 1);
    if (!bank || !(slot = rg64_hh_texture_slot(bank)) ||
        rg64_hh_texture_slot(bank) || rg64_hh_texture_resolve(bank, slot))
        goto done;
    for (unsigned pass = 0; pass < 3; ++pass) {
        const uint8_t green[4] = {0, 255, 0, 255};
        const uint8_t blue[8] = {0, 0, 255, 255, 0, 0, 255, 255};
        const uint8_t *data = pass == 0 ? texel : pass == 1 ? green : blue;
        const size_t len = pass == 0 ? sizeof texel : pass == 1 ? sizeof green : sizeof blue;
        const unsigned format = pass == 0 ? RG64_HH_PSM_5551 : RG64_HH_PSM_8888;
        stage = "texture import";
        if (!rg64_hh_texture_store(bank, slot, format, data, len,
                pass == 2 ? 2 : 1, 1, scratch, sizeof scratch))
            goto done;
        const uint32_t texture = rg64_hh_texture_resolve(bank, slot);
        stage = "texture slot GPU identity";
        if (!texture || (pass == 1 && texture != initial) ||
            (pass == 2 && texture == initial))
            goto done;
        if (!pass)
            initial = texture;
        rg64_state state = {.depth_test=1, .depth_write=1, .texture=texture};
        stage = "frame submission";
        if (!rg64_hh_frame_begin(&frame, clear) ||
            !rg64_hh_frame_scissor(&frame, 0, 0, 32, 64) ||
            !rg64_hh_frame_draw(&frame, &state, NULL, packed, sizeof packed, 1,
                               vertices, sizeof vertices / sizeof vertices[0]) ||
            !rg64_hh_frame_end(&frame))
            goto done;
        stage = "diagnostic pixel";
        if (!rg64_read_pixel(r, 12, 12, pixel) ||
            pixel[0] != (!pass ? 255 : 0) || pixel[1] != (pass == 1 ? 255 : 0) ||
            pixel[2] != (pass == 2 ? 255 : 0) || pixel[3] != 255)
            goto done;
        stage = "scissor preservation";
        if (!rg64_read_pixel(r, 36, 12, pixel) ||
            pixel[0] || pixel[1] || pixel[2] || pixel[3] != 255)
            goto done;
    }
    printf("SM64 handheld GPU frame smoke passed: %s\n", rg64_gpu_name(r));
    result = 0;
done:
    if (result)
        fprintf(stderr, "SM64 handheld GPU frame smoke failed: %s\n", stage);
    rg64_hh_frame_close(&frame);
    rg64_hh_textures_destroy(bank);
    rg64_destroy(r);
    return result;
}
