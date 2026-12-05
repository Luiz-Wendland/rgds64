#include "rgds_core_subsystem.h"
#include "rgds_dma_vrom.h"
#include "rgds_events.h"
#include "rgds_memory.h"
#include "rgds_port_hooks.h"
#include "rgds_runtime.h"
#include "rgds_scheduler.h"

#include <assert.h>
#include <stdio.h>
#include <string.h>

struct OSThread {
    uint64_t dummy[8];
};

static OSThread g_threads[40];
static OSThread g_graph_thread;
static OSThread g_pri_hi;
static OSThread g_pri_lo;
static OSThread g_pri_eq1;
static OSThread g_pri_eq2;
static OSThread g_self_destroy;
static OSThread g_producer;
static OSThread g_nested;

static int g_order[16];
static size_t g_order_count = 0u;
static int g_graph_entry_calls = 0;
static uintptr_t g_graph_entry_arg = 0u;

static void record_order(int v) {
    assert(g_order_count < 16u);
    g_order[g_order_count++] = v;
}

static void pri_entry(void* arg) {
    int id = (int)(intptr_t)arg;
    record_order(id);
}

static void self_destroy_entry(void* arg) {
    (void)arg;
    OSThread* me = rgds_sched_current_thread();
    assert(me == &g_self_destroy);
    assert(rgds_sched_thread_transition(RGDS_THREAD_OP_DESTROY, NULL, NULL, NULL, NULL, 0, 0) == 0);
    /* Current thread must not remain pointing to destroyed thread */
    assert(rgds_sched_current_thread() != &g_self_destroy);
}

static void nested_child_entry(void* arg) {
    rgds_mesg_queue_t* mq = (rgds_mesg_queue_t*)arg;
    assert(rgds_sched_mesg_send(mq, (rgds_mesg_t)0xCAFEu, OS_MESG_NOBLOCK) == RGDS_OK);
}

static void producer_entry(void* arg) {
    rgds_mesg_queue_t* mq = (rgds_mesg_queue_t*)arg;
    /* Reentrant create/start/yield inside a running thread */
    assert(rgds_sched_thread_transition(
               RGDS_THREAD_OP_CREATE,
               &g_nested,
               nested_child_entry,
               mq,
               NULL,
               99,
               20) == 0);
    assert(rgds_sched_thread_transition(RGDS_THREAD_OP_START, &g_nested, NULL, NULL, NULL, 0, 0) == 0);
    rgds_sched_yield();
    assert(rgds_sched_thread_transition(RGDS_THREAD_OP_DESTROY, &g_nested, NULL, NULL, NULL, 0, 0) == 0);
}

typedef struct mock_event_state_s {
    rgds_mesg_queue_t* target_mq;
    int ticks_until_fire;
    int fired;
} mock_event_state_t;

static uint64_t g_mock_ns = 1000000ULL;

static uint32_t mock_pump(void* user_ctx) {
    mock_event_state_t* st = (mock_event_state_t*)user_ctx;
    if (st->fired || st->ticks_until_fire < 0) {
        return 0u;
    }
    if (st->ticks_until_fire == 0) {
        st->fired = 1;
        assert(rgds_sched_mesg_send(st->target_mq, (rgds_mesg_t)0xBEEFu, OS_MESG_NOBLOCK) == RGDS_OK);
        return 1u;
    }
    st->ticks_until_fire--;
    g_mock_ns += 500000ULL;
    return 0u;
}

static uint64_t mock_next_deadline(void* user_ctx) {
    mock_event_state_t* st = (mock_event_state_t*)user_ctx;
    if (st->fired || st->ticks_until_fire < 0) {
        return UINT64_MAX;
    }
    return g_mock_ns + 500000ULL;
}

static uint64_t mock_monotonic_ns(void* user_ctx) {
    (void)user_ctx;
    return g_mock_ns;
}

static void Graph_ThreadEntry(void* arg) {
    g_graph_entry_calls++;
    g_graph_entry_arg = (uintptr_t)arg;
}

static void donor_Main(rgds_mesg_queue_t* irq_mq) {
    assert(rgds_sched_thread_transition(
               RGDS_THREAD_OP_CREATE,
               &g_graph_thread,
               Graph_ThreadEntry,
               NULL,
               NULL,
               4,
               9) == 0);
    assert(rgds_sched_thread_transition(
               RGDS_THREAD_OP_START,
               &g_graph_thread,
               NULL,
               NULL,
               NULL,
               0,
               0) == 0);

    rgds_mesg_t msg = 0u;
    /* Cooperative non-blocking poll returns empty without invoking Graph_ThreadEntry */
    assert(rgds_sched_mesg_recv(irq_mq, &msg, OS_MESG_NOBLOCK) == RGDS_ERR_BAD_STATE);
    assert(g_graph_entry_calls == 0);

    /* Destroy gGraphThread before Graph_ThreadEntry(0) is invoked directly */
    assert(rgds_sched_thread_transition(
               RGDS_THREAD_OP_DESTROY,
               &g_graph_thread,
               NULL,
               NULL,
               NULL,
               0,
               0) == 0);

    rgds_sched_thread_info_t info = {0};
    assert(rgds_sched_get_thread_info(&g_graph_thread, &info) == RGDS_OK);
    assert(info.state == RGDS_THREAD_STATE_DESTROYED);
}

static void test_capacity_and_lifecycle(rgds_runtime_ctx_t* ctx) {
    assert(rgds_sched_init(ctx) == RGDS_OK);
    assert(rgds_sched_init(ctx) == RGDS_ERR_ALREADY_INIT);

    OSThread* boot = rgds_sched_current_thread();
    assert(boot != NULL);
    assert(boot == rgds_sched_boot_thread());

    /* Create >= 32 threads (we create 36) */
    for (size_t i = 0u; i < 36u; ++i) {
        assert(rgds_sched_thread_transition(
                   RGDS_THREAD_OP_CREATE,
                   &g_threads[i],
                   pri_entry,
                   (void*)(intptr_t)(i + 1u),
                   NULL,
                   (OSId)(100 + (OSId)i),
                   5) == 0);
    }
    assert(rgds_sched_active_thread_count() >= 37u);

    /* Duplicate active create must fail */
    assert(rgds_sched_thread_transition(
               RGDS_THREAD_OP_CREATE,
               &g_threads[0],
               pri_entry,
               NULL,
               NULL,
               100,
               5) == -1);

    /* Priority change & stop/destroy */
    assert(rgds_sched_thread_transition(RGDS_THREAD_OP_SET_PRI, &g_threads[0], NULL, NULL, NULL, 0, 15) == 0);
    rgds_sched_thread_info_t info = {0};
    assert(rgds_sched_get_thread_info(&g_threads[0], &info) == RGDS_OK);
    assert(info.pri == 15);
    assert(info.state == RGDS_THREAD_STATE_STOPPED);

    for (size_t i = 0u; i < 36u; ++i) {
        assert(rgds_sched_thread_transition(RGDS_THREAD_OP_DESTROY, &g_threads[i], NULL, NULL, NULL, 0, 0) == 0);
    }
    assert(rgds_sched_active_thread_count() == 1u);

    rgds_sched_shutdown(ctx);
}

static void test_priority_and_self_destroy(rgds_runtime_ctx_t* ctx) {
    assert(rgds_sched_init(ctx) == RGDS_OK);
    g_order_count = 0u;

    assert(rgds_sched_thread_transition(RGDS_THREAD_OP_CREATE, &g_pri_lo, pri_entry, (void*)1, NULL, 10, 5) == 0);
    assert(rgds_sched_thread_transition(RGDS_THREAD_OP_CREATE, &g_pri_eq1, pri_entry, (void*)2, NULL, 11, 10) == 0);
    assert(rgds_sched_thread_transition(RGDS_THREAD_OP_CREATE, &g_pri_eq2, pri_entry, (void*)3, NULL, 12, 10) == 0);
    assert(rgds_sched_thread_transition(RGDS_THREAD_OP_CREATE, &g_pri_hi, pri_entry, (void*)4, NULL, 13, 20) == 0);

    assert(rgds_sched_thread_transition(RGDS_THREAD_OP_START, &g_pri_lo, NULL, NULL, NULL, 0, 0) == 0);
    assert(rgds_sched_thread_transition(RGDS_THREAD_OP_START, &g_pri_eq1, NULL, NULL, NULL, 0, 0) == 0);
    assert(rgds_sched_thread_transition(RGDS_THREAD_OP_START, &g_pri_eq2, NULL, NULL, NULL, 0, 0) == 0);
    assert(rgds_sched_thread_transition(RGDS_THREAD_OP_START, &g_pri_hi, NULL, NULL, NULL, 0, 0) == 0);

    /* Yield runs >= current pri (10): hi (20), eq1 (10), eq2 (10) */
    rgds_sched_yield();
    assert(g_order_count == 3u);
    assert(g_order[0] == 4);
    assert(g_order[1] == 2);
    assert(g_order[2] == 3);

    /* Pump runs remaining lower-pri thread */
    rgds_sched_pump();
    assert(g_order_count == 4u);
    assert(g_order[3] == 1);

    /* Current-thread destruction inside running thread */
    assert(rgds_sched_thread_transition(RGDS_THREAD_OP_CREATE, &g_self_destroy, self_destroy_entry, NULL, NULL, 14, 15) == 0);
    assert(rgds_sched_thread_transition(RGDS_THREAD_OP_START, &g_self_destroy, NULL, NULL, NULL, 0, 0) == 0);
    rgds_sched_yield();
    assert(rgds_sched_current_thread() == rgds_sched_boot_thread());

    rgds_sched_shutdown(ctx);
}

static void test_mesg_queue_blocking_and_deadlock(rgds_runtime_ctx_t* ctx) {
    assert(rgds_sched_init(ctx) == RGDS_OK);

    rgds_mesg_t buf[2] = {0};
    rgds_mesg_queue_t mq = {0};
    assert(rgds_sched_mesg_create_queue(&mq, buf, 2) == RGDS_OK);

    rgds_mesg_t out = 0u;
    assert(rgds_sched_mesg_recv(&mq, &out, OS_MESG_NOBLOCK) == RGDS_ERR_BAD_STATE);

    /* NOBLOCK send/recv */
    assert(rgds_sched_mesg_send(&mq, 11u, OS_MESG_NOBLOCK) == RGDS_OK);
    assert(rgds_sched_mesg_send(&mq, 22u, OS_MESG_NOBLOCK) == RGDS_OK);
    assert(rgds_sched_mesg_send(&mq, 33u, OS_MESG_NOBLOCK) == RGDS_ERR_BAD_STATE);
    assert(rgds_sched_mesg_recv(&mq, &out, OS_MESG_NOBLOCK) == RGDS_OK && out == 11u);
    assert(rgds_sched_mesg_recv(&mq, &out, OS_MESG_NOBLOCK) == RGDS_OK && out == 22u);

    /* True deadlock: empty queue, no runnable threads, no event source */
    assert(rgds_sched_mesg_recv(&mq, &out, OS_MESG_BLOCK) == RGDS_ERR_BAD_STATE);
    assert(rgds_runtime_last_error(ctx) == RGDS_ERR_BAD_STATE);

    /* Blocking recv woken by runnable producer + reentrant child */
    assert(rgds_sched_thread_transition(RGDS_THREAD_OP_CREATE, &g_producer, producer_entry, &mq, NULL, 20, 8) == 0);
    assert(rgds_sched_thread_transition(RGDS_THREAD_OP_START, &g_producer, NULL, NULL, NULL, 0, 0) == 0);
    assert(rgds_sched_mesg_recv(&mq, &out, OS_MESG_BLOCK) == RGDS_OK);
    assert(out == (rgds_mesg_t)0xCAFEu);

    /* Blocking recv woken by timer/event source without busy loop */
    mock_event_state_t ev = { .target_mq = &mq, .ticks_until_fire = 2, .fired = 0 };
    rgds_sched_set_event_source(mock_pump, mock_next_deadline, mock_monotonic_ns, &ev);
    assert(rgds_sched_mesg_recv(&mq, &out, OS_MESG_BLOCK) == RGDS_OK);
    assert(out == (rgds_mesg_t)0xBEEFu);
    assert(ev.fired == 1);

    rgds_sched_set_event_source(NULL, NULL, NULL, NULL);
    rgds_sched_shutdown(ctx);
}

static void test_donor_main_sequence(rgds_runtime_ctx_t* ctx) {
    assert(rgds_sched_init(ctx) == RGDS_OK);

    rgds_mesg_t irq_buf[8] = {0};
    rgds_mesg_queue_t irq_mq = {0};
    assert(rgds_sched_mesg_create_queue(&irq_mq, irq_buf, 8) == RGDS_OK);

    g_graph_entry_calls = 0;
    g_graph_entry_arg = 123u;
    donor_Main(&irq_mq);
    Graph_ThreadEntry(0);

    assert(g_graph_entry_calls == 1);
    assert(g_graph_entry_arg == 0u);

    rgds_sched_shutdown(ctx);
}

static void core_subsys_main(void* arg) {
    rgds_runtime_ctx_t* ctx = (rgds_runtime_ctx_t*)arg;
    assert(PortRgds_CurrentThread() != NULL);

    /* P2.4/P2.5/P2.7 hooks must remain unbound / fail-closed */
    assert(PortRgds_RunGraphicsTask(NULL) == -1);
    assert(rgds_runtime_last_error(ctx) == RGDS_ERR_UNIMPLEMENTED);
    assert(PortRgds_AudioSetRate(32000u) == -1);
    assert(PortRgds_FlashOpen() == -1);

    /* Wire test: timer -> rgds_sched_mesg_send -> blocked recv */
    rgds_mesg_t buf[4] = {0};
    rgds_mesg_queue_t mq = {0};
    assert(rgds_sched_mesg_create_queue(&mq, buf, 4) == RGDS_OK);

    rgds_timer_id_t tid = RGDS_TIMER_INVALID_ID;
    uint64_t ticks_1ms = rgds_events_ns_to_ticks(1000000ULL);
    assert(rgds_timer_start(ticks_1ms, 0u, &mq, (uintptr_t)0x777u, &tid) == RGDS_OK);

    rgds_mesg_t out = 0u;
    assert(rgds_sched_mesg_recv(&mq, &out, OS_MESG_BLOCK) == RGDS_OK);
    assert(out == (rgds_mesg_t)0x777u);

    /* Wire test: VROM DMA -> rgds_sched_mesg_send -> recv */
    static const uint8_t rom_bytes[8] = {1, 2, 3, 4, 5, 6, 7, 8};
    uint8_t dst_bytes[8] = {0};
    rgds_vrom_entry_t vrom_entry = {
        .name = "test_rom",
        .vrom_start = 0x1000u,
        .vrom_end = 0x1008u,
        .backing_ptr = rom_bytes,
        .reconstructed = true,
        .provenance_digest = 0x1234u,
        .provenance_size = sizeof(rom_bytes)
    };
    assert(rgds_vrom_register_entry(ctx, &vrom_entry) == RGDS_OK);
    assert(rgds_dma_transfer(ctx, 0x1000u, dst_bytes, sizeof(dst_bytes), &mq, (uintptr_t)0x888u) == RGDS_OK);
    assert(memcmp(dst_bytes, rom_bytes, sizeof(rom_bytes)) == 0);
    assert(rgds_sched_mesg_recv(&mq, &out, OS_MESG_NOBLOCK) == RGDS_OK);
    assert(out == (rgds_mesg_t)0x888u);

    /* Thread transition through PortRgds_* dispatchers */
    assert(PortRgds_ThreadTransition(
               RGDS_THREAD_OP_CREATE,
               &g_graph_thread,
               Graph_ThreadEntry,
               NULL,
               NULL,
               7,
               9) == 0);
    assert(PortRgds_ThreadTransition(RGDS_THREAD_OP_START, &g_graph_thread, NULL, NULL, NULL, 0, 0) == 0);
    assert(PortRgds_ThreadTransition(RGDS_THREAD_OP_DESTROY, &g_graph_thread, NULL, NULL, NULL, 0, 0) == 0);
}

static void test_core_subsystem_integration(void) {
    rgds_runtime_ctx_t* ctx = rgds_runtime_create();
    assert(ctx != NULL);
    rgds_runtime_ctx_t* prev = rgds_runtime_active();
    rgds_runtime_set_active(ctx);

    assert(rgds_core_subsystem_register(ctx) == RGDS_OK);

    rgds_game_descriptor_t game = {
        .magic = RGDS_GAME_DESCRIPTOR_MAGIC,
        .struct_size = sizeof(rgds_game_descriptor_t),
        .abi_version = RGDS_RUNTIME_ABI_VERSION,
        .flags = RGDS_GAME_FLAG_NONE,
        .title_id = "test-core",
        .title_name = "Test Core",
        .main_entry = core_subsys_main,
        .main_arg = ctx
    };

    assert(rgds_runtime_init(ctx, &game) == RGDS_OK);
    assert(rgds_runtime_get_vtable(ctx, RGDS_SUBSYS_CORE) != NULL);
    assert(rgds_runtime_run(ctx) == RGDS_OK);
    assert(rgds_runtime_suspend(ctx) == RGDS_OK);
    assert(rgds_runtime_resume(ctx) == RGDS_OK);
    assert(rgds_runtime_shutdown(ctx) == RGDS_OK);

    assert(PortRgds_CurrentThread() == NULL);

    rgds_runtime_set_active(prev);
    rgds_runtime_destroy(ctx);
}

int main(void) {
    rgds_runtime_ctx_t* ctx = rgds_runtime_create();
    assert(ctx != NULL);

    test_capacity_and_lifecycle(ctx);
    test_priority_and_self_destroy(ctx);
    test_mesg_queue_blocking_and_deadlock(ctx);
    test_donor_main_sequence(ctx);

    rgds_runtime_destroy(ctx);

    test_core_subsystem_integration();

    printf("test_p2_2_scheduler: all tests passed\n");
    return 0;
}
