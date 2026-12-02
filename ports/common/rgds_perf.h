#ifndef RGDS_PERF_H
#define RGDS_PERF_H
#include <stdint.h>

void rgds_perf_init(void);
uint64_t rgds_perf_now(void);
void rgds_perf_reset_window(void);
void rgds_perf_scene(int level, int area);
void rgds_perf_audio(int frames);
void rgds_perf_present(uint64_t start, uint64_t drawn,
    uint64_t paced, uint64_t swap_start, uint64_t swap_done);

#endif
