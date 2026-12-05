#include "rgds_audio.h"
#include "rgds_core_subsystem.h"
#include "rgds_memory.h"
#include "rgds_port_hooks.h"
#include "rgds_runtime.h"

#include <assert.h>
#include <limits.h>
#include <stdio.h>
#include <string.h>

/* ---- Mock pluggable audio sink (exercises full pipeline without silent no-ops) ---- */

typedef struct mock_sink_ctx_s {
    int opened;
    int paused;
    uint32_t rate;
    uint16_t channels;
    uint16_t buffer_frames;
    uint32_t open_calls;
    uint32_t close_calls;
    uint32_t pause_calls;
    uint32_t unpause_calls;
    uint32_t clear_calls;
    uint32_t write_calls;
    uint32_t frames_consumed;
    uint32_t device_queued;

    int fail_open;
    int fail_pause;
    int fail_unpause;
    int fail_set_rate;
    int fail_write;
    int fail_clear;
    int fail_queued;

    int16_t last_samples[8192 * 2];
    uint32_t last_sample_frames;
} mock_sink_ctx_t;

static int mock_sink_open(void* user_ctx, uint32_t rate, uint16_t channels, uint16_t buffer_frames) {
    mock_sink_ctx_t* s = (mock_sink_ctx_t*)user_ctx;
    s->open_calls++;
    if (s->fail_open) {
        return -1;
    }
    s->opened = 1;
    s->rate = rate;
    s->channels = channels;
    s->buffer_frames = buffer_frames;
    return 0;
}

static void mock_sink_close(void* user_ctx) {
    mock_sink_ctx_t* s = (mock_sink_ctx_t*)user_ctx;
    s->close_calls++;
    s->opened = 0;
}

static int mock_sink_set_paused(void* user_ctx, int paused) {
    mock_sink_ctx_t* s = (mock_sink_ctx_t*)user_ctx;
    if (paused) {
        s->pause_calls++;
        if (s->fail_pause) {
            return -1;
        }
    } else {
        s->unpause_calls++;
        if (s->fail_unpause) {
            return -1;
        }
    }
    s->paused = paused;
    return 0;
}

static int mock_sink_set_rate(void* user_ctx, uint32_t rate) {
    mock_sink_ctx_t* s = (mock_sink_ctx_t*)user_ctx;
    if (s->fail_set_rate) {
        return -1;
    }
    s->rate = rate;
    return (int)rate;
}

static int32_t mock_sink_write_pcm(void* user_ctx, const int16_t* pcm, uint32_t frames) {
    mock_sink_ctx_t* s = (mock_sink_ctx_t*)user_ctx;
    s->write_calls++;
    if (s->fail_write) {
        return -1;
    }
    uint32_t copy = frames;
    if (s->last_sample_frames + copy > 8192u) {
        copy = (s->last_sample_frames < 8192u) ? (8192u - s->last_sample_frames) : 0u;
    }
    if (copy > 0u) {
        memcpy(&s->last_samples[s->last_sample_frames * 2u], pcm, (size_t)copy * 4u);
        s->last_sample_frames += copy;
    }
    s->frames_consumed += frames;
    s->device_queued += frames;
    return (int32_t)frames;
}

static int mock_sink_clear(void* user_ctx) {
    mock_sink_ctx_t* s = (mock_sink_ctx_t*)user_ctx;
    s->clear_calls++;
    if (s->fail_clear) {
        return -1;
    }
    s->device_queued = 0u;
    return 0;
}

static int mock_sink_queued_frames(void* user_ctx, uint32_t* out_frames) {
    mock_sink_ctx_t* s = (mock_sink_ctx_t*)user_ctx;
    if (s->fail_queued) {
        return -1;
    }
    *out_frames = s->device_queued;
    return 0;
}

static rgds_audio_sink_t make_mock_sink(mock_sink_ctx_t* ctx, int with_write) {
    rgds_audio_sink_t sink = {
        .abi_version = RGDS_RUNTIME_ABI_VERSION,
        .struct_size = sizeof(rgds_audio_sink_t),
        .name = "mock_sdl_sink",
        .open = mock_sink_open,
        .close = mock_sink_close,
        .set_paused = mock_sink_set_paused,
        .set_rate = mock_sink_set_rate,
        .write_pcm = with_write ? mock_sink_write_pcm : NULL,
        .clear = mock_sink_clear,
        .queued_frames = mock_sink_queued_frames,
        .user_ctx = ctx
    };
    return sink;
}

static void dummy_main(void* arg) {
    (void)arg;
}

static rgds_game_descriptor_t make_test_game(void) {
    rgds_game_descriptor_t game = {
        .magic = RGDS_GAME_DESCRIPTOR_MAGIC,
        .struct_size = sizeof(rgds_game_descriptor_t),
        .abi_version = RGDS_RUNTIME_ABI_VERSION,
        .flags = RGDS_GAME_FLAG_NONE,
        .title_id = "test_audio",
        .title_name = "Audio Test",
        .main_entry = dummy_main,
        .main_arg = NULL
    };
    return game;
}

/* ---- Helpers to build Acmd words ---- */

static uint64_t make_acmd(uint32_t w0, uint32_t w1) {
    uint32_t words[2] = { w0, w1 };
    uint64_t out = 0;
    memcpy(&out, words, sizeof(out));
    return out;
}

/* ---- Tests ---- */

static void test_negative_init_and_uninitialized(void) {
    rgds_runtime_ctx_t* ctx = rgds_runtime_create();
    assert(ctx != NULL);
    rgds_runtime_set_active(ctx);

    /* Uninitialized hooks must fail with -1 */
    u32 q = 123u;
    int16_t dummy_pcm[8] = {0};
    OSTask task = {0};
    task.t.type = M_AUDTASK;
    uint64_t noop_cmd = make_acmd(0u, 0u);
    task.t.data_ptr = &noop_cmd;
    task.t.data_size = 8u;

    assert(rgds_audio_is_initialized() == 0);
    assert(rgds_audio_run_task(&task) == -1);
    assert(rgds_audio_set_rate(32000u) == -1);
    assert(rgds_audio_queued_frames(&q) == -1);
    assert(rgds_audio_submit(dummy_pcm, 4u) == -1);
    assert(rgds_audio_suspend(ctx) == RGDS_ERR_BAD_STATE);
    assert(rgds_audio_resume(ctx) == RGDS_ERR_BAD_STATE);

    /* NULL sink must fail (no silent no-op fallback) */
    assert(rgds_audio_init(ctx, NULL) == RGDS_ERR_INVALID_ARG);

    /* Sink open failure must propagate */
    mock_sink_ctx_t mctx = { .fail_open = 1 };
    rgds_audio_sink_t sink = make_mock_sink(&mctx, 1);
    assert(rgds_audio_init(ctx, &sink) == RGDS_ERR_SUBSYSTEM_FAIL);
    assert(mctx.open_calls == 1u);
    assert(rgds_audio_is_initialized() == 0);

    rgds_runtime_destroy(ctx);
}

static void test_prebuffer_underrun_overflow_and_rates(void) {
    rgds_runtime_ctx_t* ctx = rgds_runtime_create();
    assert(ctx != NULL);
    rgds_runtime_set_active(ctx);

    mock_sink_ctx_t mctx = {0};
    rgds_audio_sink_t sink = make_mock_sink(&mctx, 1);

    assert(rgds_core_subsystem_register(ctx) == RGDS_OK);
    assert(rgds_audio_subsystem_register(ctx, &sink) == RGDS_OK);

    rgds_game_descriptor_t game = make_test_game();
    assert(rgds_runtime_init(ctx, &game) == RGDS_OK);
    assert(rgds_audio_is_initialized() == 1);
    assert(mctx.opened == 1);
    assert(mctx.paused == 1);

    /* Rate validation */
    assert(PortRgds_AudioSetRate(0u) == -1);
    assert(PortRgds_AudioSetRate((u32)INT32_MAX + 1u) == -1);
    assert(PortRgds_AudioSetRate(44100u) == 44100);
    assert(mctx.rate == 44100u);
    assert(PortRgds_AudioSetRate(32000u) == 32000);
    mctx.fail_set_rate = 1;
    assert(PortRgds_AudioSetRate(48000u) == -1);
    mctx.fail_set_rate = 0;

    /* Submit negative controls */
    int16_t buf[512 * 2];
    for (uint32_t i = 0u; i < 512u * 2u; ++i) {
        buf[i] = (int16_t)(i & 0xFFu);
    }
    assert(PortRgds_AudioSubmit(NULL, 512u) == -1);
    assert(PortRgds_AudioSubmit(buf, 0u) == -1);
    assert(PortRgds_AudioSubmit(buf, RGDS_AUDIO_MAX_SUBMIT_FRAMES + 1u) == -1);
    assert(PortRgds_AudioQueuedFrames(NULL) == -1);

    /* Prebuffer: 512 < START_FRAMES (1024) stays paused */
    assert(PortRgds_AudioSubmit(buf, 512u) == 0);
    assert(mctx.paused == 1);
    assert(mctx.frames_consumed == 0u);
    rgds_audio_stats_t st = rgds_audio_get_stats();
    assert(st.started == 0);
    assert(st.primed_frames == 512u);

    u32 q = 0u;
    assert(PortRgds_AudioQueuedFrames(&q) == 0);
    assert(q == 512u - (u32)gPortAudioMargin); /* 512 - 256 = 256 */
    assert(q <= UINT32_MAX / 4u);

    /* Second 512 reaches START_FRAMES (1024) -> unpauses and flushes to sink */
    assert(PortRgds_AudioSubmit(buf, 512u) == 0);
    assert(mctx.paused == 0);
    assert(mctx.frames_consumed == 1024u);
    st = rgds_audio_get_stats();
    assert(st.started == 1);
    assert(st.queued_frames == 0u);
    assert(PortRgds_AudioQueuedFrames(&q) == 0);
    assert(q == 1024u - (u32)gPortAudioMargin);

    /* Overflow check: device_queued = 1024, try submitting 6000 (> 6400 - 1024) */
    static int16_t big_buf[6000 * 2];
    assert(PortRgds_AudioSubmit(big_buf, 6000u) == -1);
    assert(gPortPerfAudioDrops > 0u);

    /* Underrun detection: simulate device draining to 0 while started == 1 */
    mctx.device_queued = 0u;
    assert(PortRgds_AudioSubmit(buf, 256u) == 0);
    assert(gPortPerfAudioUnderruns == 1u);
    assert(mctx.paused == 1); /* paused again until re-prebuffered */
    st = rgds_audio_get_stats();
    assert(st.started == 0);
    assert(st.underruns == 1u);
    assert(st.primed_frames == 256u);

    /* Re-prebuffer 768 more frames -> 1024 total -> unpauses */
    int16_t buf768[768 * 2];
    memset(buf768, 0x11, sizeof(buf768));
    assert(PortRgds_AudioSubmit(buf768, 768u) == 0);
    assert(mctx.paused == 0);
    assert(rgds_audio_get_stats().started == 1);

    /* Suspend / resume */
    assert(rgds_runtime_suspend(ctx) == RGDS_OK);
    assert(mctx.paused == 1);
    assert(rgds_audio_get_stats().suspended == 1);

    assert(rgds_runtime_resume(ctx) == RGDS_OK);
    assert(mctx.paused == 0);
    assert(rgds_audio_get_stats().suspended == 0);

    /* Sink error propagation (never masked with fake silence) */
    mctx.fail_write = 1;
    assert(PortRgds_AudioSubmit(buf, 128u) == -1);
    mctx.fail_write = 0;

    mctx.fail_queued = 1;
    assert(PortRgds_AudioQueuedFrames(&q) == -1);
    mctx.fail_queued = 0;

    /* Resync clears ring & sink */
    assert(rgds_audio_resync() == RGDS_OK);
    assert(mctx.clear_calls >= 1u);
    assert(mctx.device_queued == 0u);
    assert(rgds_audio_get_stats().started == 0);

    assert(rgds_runtime_shutdown(ctx) == RGDS_OK);
    assert(rgds_audio_is_initialized() == 0);
    assert(mctx.close_calls == 1u);
    assert(PortRgds_AudioSetRate(32000u) == -1);

    rgds_runtime_destroy(ctx);
}

static void test_pull_mode_and_acmd_task(void) {
    rgds_runtime_ctx_t* ctx = rgds_runtime_create();
    assert(ctx != NULL);
    rgds_runtime_set_active(ctx);

    mock_sink_ctx_t mctx = {0};
    rgds_audio_sink_t sink = make_mock_sink(&mctx, 0); /* pull mode: write_pcm == NULL */

    assert(rgds_core_subsystem_register(ctx) == RGDS_OK);
    assert(rgds_audio_subsystem_register(ctx, &sink) == RGDS_OK);
    rgds_game_descriptor_t game = make_test_game();
    assert(rgds_runtime_init(ctx, &game) == RGDS_OK);

    /* Pull mode: submit 1024 frames, then pull them out of the ring */
    int16_t src[1024 * 2];
    int16_t dst[1024 * 2];
    for (uint32_t i = 0u; i < 1024u * 2u; ++i) {
        src[i] = (int16_t)(i - 512);
    }
    assert(PortRgds_AudioSubmit(src, 1024u) == 0);
    assert(mctx.paused == 0);
    uint32_t pulled = rgds_audio_pull_pcm(dst, 1024u);
    assert(pulled == 1024u);
    assert(memcmp(src, dst, sizeof(src)) == 0);

    /* M_AUDTASK negative controls */
    assert(PortRgds_RunAudioTask(NULL) == -1);

    OSTask bad_task = {0};
    uint64_t cmd_buf[8] = {0};
    bad_task.t.type = 1u; /* M_GFXTASK, not M_AUDTASK */
    bad_task.t.data_ptr = cmd_buf;
    bad_task.t.data_size = 8u;
    assert(PortRgds_RunAudioTask(&bad_task) == -1);

    bad_task.t.type = M_AUDTASK;
    bad_task.t.data_ptr = NULL;
    assert(PortRgds_RunAudioTask(&bad_task) == -1);

    bad_task.t.data_ptr = cmd_buf;
    bad_task.t.data_size = 0u;
    assert(PortRgds_RunAudioTask(&bad_task) == -1);

    bad_task.t.data_size = 12u; /* not multiple of 8 */
    assert(PortRgds_RunAudioTask(&bad_task) == -1);

    /* Real Acmd task: load 32 bytes (16 mono samples) from low arena, interleave L/R, save back */
    int16_t* low_buf = (int16_t*)rgds_memory_alloc_low_arena(4096u, 16u);
    assert(low_buf != NULL);
    uint32_t w1_in = 0u, w1_out = 0u;
    assert(rgds_addr_to_gbi_word(low_buf, &w1_in) == RGDS_OK);
    assert(rgds_addr_to_gbi_word(low_buf + 512, &w1_out) == RGDS_OK);

    for (int i = 0; i < 16; ++i) {
        low_buf[i] = (int16_t)(100 + i);
        low_buf[16 + i] = (int16_t)(200 + i);
    }
    memset(low_buf + 512, 0, 64u);

    /*
     * A_LOADBUFF: op=20, count_16=(nbytes>>4) in bits 16..23, dmem in 0..15, w1=addr
     * A_INTERLEAVE: op=13, count_16=(nbytes>>4) in bits 16..23, dest in 0..15, w1=(L<<16)|R
     * A_SAVEBUFF: op=21, count_16=(nbytes>>4) in bits 16..23, dmem in 0..15, w1=addr
     */
    cmd_buf[0] = make_acmd((20u << 24) | (2u << 16) | 0x0000u, w1_in);
    cmd_buf[1] = make_acmd((20u << 24) | (2u << 16) | 0x0100u, w1_in + 32u);
    cmd_buf[2] = make_acmd((13u << 24) | (2u << 16) | 0x0200u, (0x0000u << 16) | 0x0100u);
    cmd_buf[3] = make_acmd((21u << 24) | (4u << 16) | 0x0200u, w1_out);

    OSTask aud_task = {0};
    aud_task.t.type = M_AUDTASK;
    aud_task.t.data_ptr = cmd_buf;
    aud_task.t.data_size = 4u * 8u;

    assert(PortRgds_RunAudioTask(&aud_task) == 0);
    assert(rgds_audio_get_stats().audio_tasks_run == 1u);

    for (int i = 0; i < 16; ++i) {
        assert(low_buf[512 + i * 2 + 0] == (int16_t)(100 + i));
        assert(low_buf[512 + i * 2 + 1] == (int16_t)(200 + i));
    }

    rgds_memory_free_low_arena(low_buf);
    assert(rgds_runtime_shutdown(ctx) == RGDS_OK);
    rgds_runtime_destroy(ctx);
}

int main(void) {
    test_negative_init_and_uninitialized();
    test_prebuffer_underrun_overflow_and_rates();
    test_pull_mode_and_acmd_task();
    printf("test_p2_5_audio: PASS\n");
    return 0;
}
