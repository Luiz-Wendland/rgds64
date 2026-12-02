#include "rgds_present_clock.h"
#include <assert.h>
#include <stdio.h>

static void rate_test(unsigned rate)
{
    RgdsPresentClock clock = {0};
    const uint64_t frequency = 1001;
    for (unsigned i = 0; i < rate; ++i) {
        uint64_t due = (uint64_t)i * frequency / rate;
        assert(rgds_present_wait(&clock, due, frequency, rate) == 0);
    }
    assert(clock.deadline == frequency && clock.remainder == 0);
    assert(rgds_present_wait(&clock, frequency - 2, frequency, rate) == 2);
    assert(rgds_present_wait(&clock, 9000, frequency, rate) == 0);
    assert(clock.deadline == 9000 + frequency / rate);
    assert(rgds_present_wait(&clock, 9001, frequency, rate + 1) == 0);
    assert(clock.deadline == 9001 + frequency / (rate + 1));
    assert(rgds_present_wait(&clock, 9002, 2002, rate + 1) == 0);
    assert(rgds_present_wait(&clock, 5, frequency, 0) == 0 && !clock.rate);
}
int main(void)
{
    rate_test(20); rate_test(25); rate_test(30); rate_test(60);
    RgdsPresentClock late={0};
    assert(!rgds_present_wait(&late,0,60000,60));
    rgds_present_bound_lateness(&late,1400,60000,60);
    assert(late.rate==60); /* sub-frame jitter keeps phase */
    assert(!rgds_present_wait(&late,1400,60000,60)&&late.deadline==2000);
    rgds_present_bound_lateness(&late,5200,60000,60);
    assert(!late.rate);
    assert(!rgds_present_wait(&late,5200,60000,60)&&late.deadline==6200);
    assert(rgds_present_wait(&late,6100,60000,60)==100);
    RgdsSwapWindow w = {0};
    RgdsSwapSample s;
    assert(!rgds_swap_window_record(&w, 0, 6000, &s));
    for (uint64_t t = 100; t < 6000; t += 100)
        assert(!rgds_swap_window_record(&w, t, 6000, &s));
    assert(rgds_swap_window_record(&w, 6000, 6000, &s));
    assert(s.swaps_per_second == 60 && s.max_interval_ms > 16.6 && s.max_interval_ms < 16.7);
    assert(!rgds_swap_window_record(&w, 6000, 6000, &s));
    assert(!rgds_swap_window_record(&w, 42, 6000, &s) && w.intervals == 0);
    assert(!rgds_swap_window_record(&w, 100, 12000, &s) && w.intervals == 0);
    puts("presentation clock: fractional pacing, rate/reset and completed-swap sample passed");
    return 0;
}
