#include "rg64_fast3d.h"

#include <stdio.h>

#define CHECK(e) do { if (!(e)) { fprintf(stderr, "Fast3D GPU check failed at line %d\n", __LINE__); goto done; } } while (0)

int main(void)
{
    char error[512] = {0};
    rg64 *r = rg64_create(16, 16, error, sizeof error);
    if (!r) {
        fprintf(stderr, "EGL: %s\n", error);
        return 1;
    }
    int ret = 1;
    rg64_vertex scratch[3];
    const float clear[] = {0,0,0,1};
    const float shade[] = {
        -1,-1,0,1, 1,0,0,
         1,-1,0,1, 1,0,0,
        -1, 1,0,1, 1,0,0
    };
    const float tex[] = {
        -1,-1,0,1, .5f,.5f,
         1,-1,0,1, .5f,.5f,
        -1, 1,0,1, .5f,.5f
    };
    uint8_t pixel[4], green[4] = {0,255,0,255};
    rg64_state state = {0};
    CHECK(rg64_begin(r, clear));
    CHECK(rg64_f3d_queue(r, 1u << 9, &state, 0, shade, 21, 1, scratch, 3) == RG64_F3D_OK);
    CHECK(rg64_f3d_queue(r, 1u << 25, &state, 0, shade, 21, 1, scratch, 3) == RG64_F3D_FOG);
    CHECK(rg64_read_pixel(r, 2, 13, pixel) && pixel[0] == 255 && pixel[1] == 0);
    CHECK(rg64_begin(r, clear));
    state.texture = rg64_texture_create(r, 1, 1, green);
    CHECK(state.texture);
    CHECK(rg64_f3d_queue(r, 5u << 9, &state, 0, tex, 18, 1, scratch, 3) == RG64_F3D_OK);
    CHECK(rg64_read_pixel(r, 2, 13, pixel) && pixel[0] == 0 && pixel[1] == 255);
    puts("Fast3D translated shade and texture rendered through RGDS64");
    ret = 0;
done:
    rg64_destroy(r);
    return ret;
}
