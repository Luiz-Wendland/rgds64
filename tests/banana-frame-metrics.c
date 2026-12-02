/* Test the private fdinfo parser without requiring a GPU or any game data. */
#include "../ports/miyoo64/common/rgds_perf.c"

static struct gpu_sample parse(const char *str)
{
    FILE *f = tmpfile();
    if (!f)
        abort();
    fputs(str, f);
    rewind(f);
    struct gpu_sample sample = parse_gpu_fd(f);
    fclose(f);
    return sample;
}

int main(void)
{
    const struct gpu_sample good = parse("drm-driver: panfrost\ndrm-client-id: 51\n"
        "drm-engine-fragment: 4085000 ns\ndrm-engine-vertex-tiler: 79200 ns\n");
    const struct gpu_sample wrong_unit = parse("drm-driver: panfrost\ndrm-client-id: 51\n"
        "drm-engine-fragment: 4085000 MHz\ndrm-engine-vertex-tiler: 79200 ns\n");
    const struct gpu_sample other_driver = parse("drm-driver: rockchip\ndrm-client-id: 51\n"
        "drm-engine-fragment: 4085000 ns\ndrm-engine-vertex-tiler: 79200 ns\n");
    if (!good.valid || good.client != 51 || good.fragment != 4085000 || good.tiler != 79200 ||
        wrong_unit.valid || other_driver.valid)
        return 1;
    if (SDL_setenv("RGDS_PERF", "1", 1) != 0 || SDL_Init(SDL_INIT_TIMER) != 0)
        return 2;
    rgds_perf_init();
    const uint64_t start = rgds_perf_now();
    rgds_perf_scene(6, 1);
    rgds_perf_audio(512);
    SDL_Delay(1050);
    const uint64_t end = rgds_perf_now();
    if (!start || end <= start)
        return 3;
    rgds_perf_present(start, start, start, start, end);
    SDL_Quit();
    return 0;
}
