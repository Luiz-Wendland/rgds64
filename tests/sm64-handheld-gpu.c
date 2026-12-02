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
    uint32_t texture = 0;
    uint8_t packed[RG64_HH_VERTEX_BYTES * 3], texel[2] = {0x1f, 0x80};
    uint8_t pixel[4], scratch[4];
    rg64_vertex vertices[3];
    const float clear[4] = {0, 0, 0, 1};
    pack(packed, 8, 8, 0.5f, 0.5f);
    pack(packed + RG64_HH_VERTEX_BYTES, 56, 8, 0.5f, 0.5f);
    pack(packed + 2 * RG64_HH_VERTEX_BYTES, 8, 56, 0.5f, 0.5f);
    if (!rg64_hh_frame_open(&frame, r, 64, 64))
        goto done;
    for (unsigned pass = 0; pass < 2; ++pass) {
        const uint8_t green[4] = {0, 255, 0, 255};
        stage = "texture import";
        if (pass ? !rg64_hh_upload(r, &texture, RG64_HH_PSM_8888,
                                   green, sizeof green, 1, 1, NULL, 0)
                 : !rg64_hh_upload(r, &texture, RG64_HH_PSM_5551,
                                   texel, sizeof texel, 1, 1, scratch, sizeof scratch))
            goto done;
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
            pixel[0] != (pass ? 0 : 255) || pixel[1] != (pass ? 255 : 0) ||
            pixel[2] != 0 || pixel[3] != 255)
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
    if (texture)
        rg64_texture_delete(r, texture);
    rg64_destroy(r);
    return result;
}
