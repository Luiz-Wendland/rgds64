#define _POSIX_C_SOURCE 200809L

#include "rgds_scheduler.h"

#include <string.h>
#include <time.h>

typedef struct rgds_thread_slot_s {
    int in_use;
    OSThread* handle;
    PortThreadEntry entry;
    void* arg;
    void* sp;
    OSId id;
    OSPri pri;
    rgds_thread_state_t state;
    rgds_mesg_queue_t* blocked_mq;
    int32_t wait_next;
    int entry_running;
    int wait_cancelled;
    uint64_t seq;
} rgds_thread_slot_t;

typedef struct rgds_sched_state_s {
    int initialized;
    rgds_runtime_ctx_t* runtime_ctx;
    rgds_thread_slot_t slots[RGDS_SCHED_MAX_THREADS];
    int32_t current_idx;
    uint64_t next_seq;
    rgds_sched_pump_events_fn pump_fn;
    rgds_sched_next_deadline_fn next_deadline_fn;
    rgds_sched_monotonic_ns_fn monotonic_ns_fn;
    void* event_user_ctx;
} rgds_sched_state_t;

static uint8_t g_boot_thread_storage[64];
static rgds_sched_state_t g_sched = {0};

static int32_t rgds_sched_find_slot(const OSThread* t) {
    if (t == NULL) {
        return -1;
    }
    for (uint32_t i = 0u; i < RGDS_SCHED_MAX_THREADS; ++i) {
        if (g_sched.slots[i].in_use && g_sched.slots[i].handle == t) {
            return (int32_t)i;
        }
    }
    return -1;
}

static int32_t rgds_sched_resolve_slot(const OSThread* t) {
    if (t == NULL) {
        if (g_sched.current_idx < 0 || (uint32_t)g_sched.current_idx >= RGDS_SCHED_MAX_THREADS) {
            return -1;
        }
        if (!g_sched.slots[g_sched.current_idx].in_use) {
            return -1;
        }
        return g_sched.current_idx;
    }
    return rgds_sched_find_slot(t);
}

static int32_t rgds_sched_pick_next_runnable(int require_not_running_entry, OSPri min_pri) {
    int32_t best = -1;
    for (uint32_t i = 0u; i < RGDS_SCHED_MAX_THREADS; ++i) {
        const rgds_thread_slot_t* s = &g_sched.slots[i];
        if (!s->in_use || s->state != RGDS_THREAD_STATE_RUNNABLE) {
            continue;
        }
        if (require_not_running_entry && (s->entry_running || s->entry == NULL)) {
            continue;
        }
        if (s->pri < min_pri) {
            continue;
        }
        if (best < 0 || s->pri > g_sched.slots[best].pri ||
            (s->pri == g_sched.slots[best].pri && s->seq < g_sched.slots[best].seq)) {
            best = (int32_t)i;
        }
    }
    return best;
}

static void rgds_waitlist_push(int32_t* head, int32_t idx) {
    g_sched.slots[idx].wait_next = *head;
    *head = idx;
}

static void rgds_waitlist_remove(int32_t* head, int32_t idx) {
    int32_t prev = -1;
    int32_t cur = *head;
    while (cur >= 0) {
        if (cur == idx) {
            if (prev < 0) {
                *head = g_sched.slots[cur].wait_next;
            } else {
                g_sched.slots[prev].wait_next = g_sched.slots[cur].wait_next;
            }
            g_sched.slots[cur].wait_next = -1;
            return;
        }
        prev = cur;
        cur = g_sched.slots[cur].wait_next;
    }
}

static int32_t rgds_waitlist_pop_best(int32_t* head) {
    int32_t best = -1;
    int32_t cur = *head;
    while (cur >= 0) {
        const rgds_thread_slot_t* s = &g_sched.slots[cur];
        if (best < 0 || s->pri > g_sched.slots[best].pri ||
            (s->pri == g_sched.slots[best].pri && s->seq < g_sched.slots[best].seq)) {
            best = cur;
        }
        cur = s->wait_next;
    }
    if (best >= 0) {
        rgds_waitlist_remove(head, best);
    }
    return best;
}

static void rgds_sched_cancel_wait(int32_t idx) {
    rgds_thread_slot_t* s = &g_sched.slots[idx];
    if (s->blocked_mq != NULL) {
        rgds_waitlist_remove(&s->blocked_mq->send_wait_head, idx);
        rgds_waitlist_remove(&s->blocked_mq->recv_wait_head, idx);
        s->blocked_mq = NULL;
    }
    s->wait_cancelled = 1;
}

static uint32_t rgds_sched_dispatch_one(OSPri min_pri) {
    int32_t next_idx = rgds_sched_pick_next_runnable(1, min_pri);
    if (next_idx < 0) {
        return 0u;
    }

    int32_t prev_idx = g_sched.current_idx;
    if (prev_idx >= 0 && g_sched.slots[prev_idx].in_use &&
        g_sched.slots[prev_idx].state == RGDS_THREAD_STATE_RUNNING) {
        g_sched.slots[prev_idx].state = RGDS_THREAD_STATE_RUNNABLE;
    }

    rgds_thread_slot_t* next = &g_sched.slots[next_idx];
    g_sched.current_idx = next_idx;
    next->state = RGDS_THREAD_STATE_RUNNING;
    next->entry_running = 1;

    next->entry(next->arg);

    next->entry_running = 0;
    if (next->state == RGDS_THREAD_STATE_RUNNING) {
        next->state = RGDS_THREAD_STATE_STOPPED;
    }

    if (prev_idx >= 0 && g_sched.slots[prev_idx].in_use &&
        g_sched.slots[prev_idx].state != RGDS_THREAD_STATE_DESTROYED) {
        g_sched.current_idx = prev_idx;
        if (g_sched.slots[prev_idx].state == RGDS_THREAD_STATE_RUNNABLE) {
            g_sched.slots[prev_idx].state = RGDS_THREAD_STATE_RUNNING;
        }
    } else if (g_sched.current_idx == next_idx &&
               next->state == RGDS_THREAD_STATE_DESTROYED) {
        g_sched.current_idx = rgds_sched_pick_next_runnable(0, INT32_MIN);
        if (g_sched.current_idx >= 0) {
            g_sched.slots[g_sched.current_idx].state = RGDS_THREAD_STATE_RUNNING;
        }
    }

    return 1u;
}

static int rgds_sched_wait_for_timer_if_pending(void) {
    if (g_sched.next_deadline_fn == NULL || g_sched.monotonic_ns_fn == NULL) {
        return 0;
    }
    uint64_t deadline = g_sched.next_deadline_fn(g_sched.event_user_ctx);
    if (deadline == UINT64_MAX) {
        return 0;
    }
    uint64_t now = g_sched.monotonic_ns_fn(g_sched.event_user_ctx);
    if (deadline > now) {
        uint64_t delta = deadline - now;
        if (delta > 2000000ULL) {
            delta = 2000000ULL;
        }
        struct timespec req;
        req.tv_sec = (time_t)(delta / 1000000000ULL);
        req.tv_nsec = (long)(delta % 1000000000ULL);
        nanosleep(&req, NULL);
    }
    return 1;
}

rgds_status_t rgds_sched_init(rgds_runtime_ctx_t* ctx) {
    if (g_sched.initialized) {
        return RGDS_ERR_ALREADY_INIT;
    }

    memset(&g_sched, 0, sizeof(g_sched));
    g_sched.initialized = 1;
    g_sched.runtime_ctx = ctx;
    g_sched.current_idx = 0;
    g_sched.next_seq = 1u;

    for (uint32_t i = 0u; i < RGDS_SCHED_MAX_THREADS; ++i) {
        g_sched.slots[i].wait_next = -1;
    }

    g_sched.slots[0].in_use = 1;
    g_sched.slots[0].handle = (OSThread*)g_boot_thread_storage;
    g_sched.slots[0].id = 1;
    g_sched.slots[0].pri = 10;
    g_sched.slots[0].state = RGDS_THREAD_STATE_RUNNING;
    g_sched.slots[0].seq = g_sched.next_seq++;

    return RGDS_OK;
}

void rgds_sched_shutdown(rgds_runtime_ctx_t* ctx) {
    (void)ctx;
    if (!g_sched.initialized) {
        return;
    }
    for (uint32_t i = 0u; i < RGDS_SCHED_MAX_THREADS; ++i) {
        if (g_sched.slots[i].in_use) {
            rgds_sched_cancel_wait((int32_t)i);
        }
    }
    memset(&g_sched, 0, sizeof(g_sched));
    g_sched.current_idx = -1;
}

int rgds_sched_is_initialized(void) {
    return g_sched.initialized;
}

void rgds_sched_set_event_source(
    rgds_sched_pump_events_fn pump_fn,
    rgds_sched_next_deadline_fn next_deadline_fn,
    rgds_sched_monotonic_ns_fn monotonic_ns_fn,
    void* user_ctx) {
    g_sched.pump_fn = pump_fn;
    g_sched.next_deadline_fn = next_deadline_fn;
    g_sched.monotonic_ns_fn = monotonic_ns_fn;
    g_sched.event_user_ctx = user_ctx;
}

OSThread* rgds_sched_current_thread(void) {
    if (!g_sched.initialized || g_sched.current_idx < 0 ||
        (uint32_t)g_sched.current_idx >= RGDS_SCHED_MAX_THREADS) {
        return NULL;
    }
    const rgds_thread_slot_t* s = &g_sched.slots[g_sched.current_idx];
    if (!s->in_use || s->state == RGDS_THREAD_STATE_DESTROYED) {
        return NULL;
    }
    return s->handle;
}

OSThread* rgds_sched_boot_thread(void) {
    if (!g_sched.initialized) {
        return NULL;
    }
    return (OSThread*)g_boot_thread_storage;
}

s32 rgds_sched_thread_transition(
    u32 op,
    OSThread* t,
    PortThreadEntry fn,
    void* arg,
    void* sp,
    OSId id,
    OSPri pri) {
    if (!g_sched.initialized) {
        return -1;
    }

    switch ((rgds_thread_op_t)op) {
        case RGDS_THREAD_OP_CREATE: {
            if (t == NULL) {
                return -1;
            }
            int32_t existing = rgds_sched_find_slot(t);
            int32_t target = -1;
            if (existing >= 0) {
                if (g_sched.slots[existing].state != RGDS_THREAD_STATE_DESTROYED) {
                    return -1;
                }
                target = existing;
            } else {
                for (uint32_t i = 0u; i < RGDS_SCHED_MAX_THREADS; ++i) {
                    if (!g_sched.slots[i].in_use) {
                        target = (int32_t)i;
                        break;
                    }
                }
                if (target < 0) {
                    for (uint32_t i = 0u; i < RGDS_SCHED_MAX_THREADS; ++i) {
                        if (g_sched.slots[i].in_use &&
                            g_sched.slots[i].state == RGDS_THREAD_STATE_DESTROYED &&
                            !g_sched.slots[i].entry_running) {
                            target = (int32_t)i;
                            break;
                        }
                    }
                }
            }
            if (target < 0) {
                return -1;
            }
            rgds_thread_slot_t* s = &g_sched.slots[target];
            memset(s, 0, sizeof(*s));
            s->in_use = 1;
            s->handle = t;
            s->entry = fn;
            s->arg = arg;
            s->sp = sp;
            s->id = id;
            s->pri = pri;
            s->state = RGDS_THREAD_STATE_STOPPED;
            s->wait_next = -1;
            s->seq = g_sched.next_seq++;
            return 0;
        }

        case RGDS_THREAD_OP_START: {
            int32_t idx = rgds_sched_resolve_slot(t);
            if (idx < 0 || g_sched.slots[idx].state == RGDS_THREAD_STATE_DESTROYED) {
                return -1;
            }
            if (g_sched.slots[idx].state == RGDS_THREAD_STATE_STOPPED) {
                g_sched.slots[idx].state = RGDS_THREAD_STATE_RUNNABLE;
                g_sched.slots[idx].seq = g_sched.next_seq++;
            }
            return 0;
        }

        case RGDS_THREAD_OP_STOP: {
            int32_t idx = rgds_sched_resolve_slot(t);
            if (idx < 0 || g_sched.slots[idx].state == RGDS_THREAD_STATE_DESTROYED) {
                return -1;
            }
            if (g_sched.slots[idx].state == RGDS_THREAD_STATE_WAITING) {
                rgds_sched_cancel_wait(idx);
            }
            g_sched.slots[idx].state = RGDS_THREAD_STATE_STOPPED;
            return 0;
        }

        case RGDS_THREAD_OP_DESTROY: {
            int32_t idx = rgds_sched_resolve_slot(t);
            if (idx < 0 || g_sched.slots[idx].state == RGDS_THREAD_STATE_DESTROYED) {
                return -1;
            }
            rgds_sched_cancel_wait(idx);
            g_sched.slots[idx].state = RGDS_THREAD_STATE_DESTROYED;
            if (idx == g_sched.current_idx) {
                int32_t next_idx = rgds_sched_pick_next_runnable(0, INT32_MIN);
                g_sched.current_idx = next_idx;
                if (next_idx >= 0) {
                    g_sched.slots[next_idx].state = RGDS_THREAD_STATE_RUNNING;
                }
            }
            return 0;
        }

        case RGDS_THREAD_OP_SET_PRI: {
            int32_t idx = rgds_sched_resolve_slot(t);
            if (idx < 0 || g_sched.slots[idx].state == RGDS_THREAD_STATE_DESTROYED) {
                return -1;
            }
            g_sched.slots[idx].pri = pri;
            return 0;
        }

        case RGDS_THREAD_OP_YIELD: {
            rgds_sched_yield();
            return 0;
        }

        default:
            return -1;
    }
}

rgds_status_t rgds_sched_get_thread_info(const OSThread* t, rgds_sched_thread_info_t* out_info) {
    if (!g_sched.initialized || out_info == NULL) {
        return RGDS_ERR_INVALID_ARG;
    }
    int32_t idx = rgds_sched_resolve_slot(t);
    if (idx < 0) {
        return RGDS_ERR_BAD_STATE;
    }
    const rgds_thread_slot_t* s = &g_sched.slots[idx];
    out_info->handle = s->handle;
    out_info->entry = s->entry;
    out_info->arg = s->arg;
    out_info->sp = s->sp;
    out_info->id = s->id;
    out_info->pri = s->pri;
    out_info->state = s->state;
    out_info->blocked_mq = s->blocked_mq;
    return RGDS_OK;
}

uint32_t rgds_sched_active_thread_count(void) {
    if (!g_sched.initialized) {
        return 0u;
    }
    uint32_t count = 0u;
    for (uint32_t i = 0u; i < RGDS_SCHED_MAX_THREADS; ++i) {
        if (g_sched.slots[i].in_use &&
            g_sched.slots[i].state != RGDS_THREAD_STATE_DESTROYED) {
            count++;
        }
    }
    return count;
}

void rgds_sched_yield(void) {
    if (!g_sched.initialized) {
        return;
    }
    if (g_sched.pump_fn != NULL) {
        (void)g_sched.pump_fn(g_sched.event_user_ctx);
    }
    OSPri min_pri = INT32_MIN;
    if (g_sched.current_idx >= 0 &&
        g_sched.slots[g_sched.current_idx].state == RGDS_THREAD_STATE_RUNNING) {
        min_pri = g_sched.slots[g_sched.current_idx].pri;
    }
    for (uint32_t guard = 0u; guard < RGDS_SCHED_MAX_THREADS; ++guard) {
        if (rgds_sched_dispatch_one(min_pri) == 0u) {
            break;
        }
    }
}

uint32_t rgds_sched_pump(void) {
    if (!g_sched.initialized) {
        return 0u;
    }
    uint32_t total = 0u;
    if (g_sched.pump_fn != NULL) {
        total += g_sched.pump_fn(g_sched.event_user_ctx);
    }
    for (uint32_t guard = 0u; guard < RGDS_SCHED_MAX_THREADS; ++guard) {
        uint32_t ran = rgds_sched_dispatch_one(INT32_MIN);
        if (ran == 0u) {
            break;
        }
        total += ran;
    }
    return total;
}

rgds_status_t rgds_sched_mesg_create_queue(
    rgds_mesg_queue_t* mq,
    rgds_mesg_t* msg_buf,
    int32_t msg_count) {
    if (mq == NULL || msg_buf == NULL || msg_count <= 0) {
        return RGDS_ERR_INVALID_ARG;
    }
    mq->msg_buf = msg_buf;
    mq->msg_count = msg_count;
    mq->valid_count = 0;
    mq->first = 0;
    mq->send_wait_head = -1;
    mq->recv_wait_head = -1;
    return RGDS_OK;
}

static void rgds_mesg_enqueue(rgds_mesg_queue_t* mq, rgds_mesg_t msg) {
    int32_t tail = (mq->first + mq->valid_count) % mq->msg_count;
    mq->msg_buf[tail] = msg;
    mq->valid_count++;

    int32_t waiter = rgds_waitlist_pop_best(&mq->recv_wait_head);
    if (waiter >= 0) {
        g_sched.slots[waiter].blocked_mq = NULL;
        if (g_sched.slots[waiter].state == RGDS_THREAD_STATE_WAITING) {
            g_sched.slots[waiter].state = RGDS_THREAD_STATE_RUNNABLE;
            g_sched.slots[waiter].seq = g_sched.next_seq++;
        }
    }
}

static rgds_mesg_t rgds_mesg_dequeue(rgds_mesg_queue_t* mq) {
    rgds_mesg_t msg = mq->msg_buf[mq->first];
    mq->first = (mq->first + 1) % mq->msg_count;
    mq->valid_count--;

    int32_t waiter = rgds_waitlist_pop_best(&mq->send_wait_head);
    if (waiter >= 0) {
        g_sched.slots[waiter].blocked_mq = NULL;
        if (g_sched.slots[waiter].state == RGDS_THREAD_STATE_WAITING) {
            g_sched.slots[waiter].state = RGDS_THREAD_STATE_RUNNABLE;
            g_sched.slots[waiter].seq = g_sched.next_seq++;
        }
    }
    return msg;
}

rgds_status_t rgds_sched_mesg_send(
    rgds_mesg_queue_t* mq,
    rgds_mesg_t msg,
    int32_t flags) {
    if (!g_sched.initialized || mq == NULL || mq->msg_buf == NULL || mq->msg_count <= 0) {
        return RGDS_ERR_INVALID_ARG;
    }
    if (flags != OS_MESG_NOBLOCK && flags != OS_MESG_BLOCK) {
        return RGDS_ERR_INVALID_ARG;
    }

    if (mq->valid_count < mq->msg_count) {
        rgds_mesg_enqueue(mq, msg);
        return RGDS_OK;
    }

    if (flags == OS_MESG_NOBLOCK) {
        return RGDS_ERR_BAD_STATE;
    }

    int32_t cur_idx = g_sched.current_idx;
    if (cur_idx < 0 || g_sched.slots[cur_idx].state != RGDS_THREAD_STATE_RUNNING) {
        return RGDS_ERR_BAD_STATE;
    }

    g_sched.slots[cur_idx].state = RGDS_THREAD_STATE_WAITING;
    g_sched.slots[cur_idx].blocked_mq = mq;
    g_sched.slots[cur_idx].wait_cancelled = 0;
    rgds_waitlist_push(&mq->send_wait_head, cur_idx);

    for (;;) {
        if (g_sched.slots[cur_idx].wait_cancelled ||
            g_sched.slots[cur_idx].state == RGDS_THREAD_STATE_DESTROYED) {
            rgds_waitlist_remove(&mq->send_wait_head, cur_idx);
            g_sched.slots[cur_idx].blocked_mq = NULL;
            return RGDS_ERR_BAD_STATE;
        }

        if (mq->valid_count < mq->msg_count) {
            rgds_waitlist_remove(&mq->send_wait_head, cur_idx);
            g_sched.slots[cur_idx].blocked_mq = NULL;
            g_sched.slots[cur_idx].state = RGDS_THREAD_STATE_RUNNING;
            rgds_mesg_enqueue(mq, msg);
            return RGDS_OK;
        }

        uint32_t progressed = 0u;
        if (g_sched.pump_fn != NULL) {
            progressed += g_sched.pump_fn(g_sched.event_user_ctx);
        }
        if (mq->valid_count < mq->msg_count) {
            continue;
        }
        progressed += rgds_sched_dispatch_one(INT32_MIN);
        if (progressed > 0u) {
            continue;
        }
        if (rgds_sched_wait_for_timer_if_pending()) {
            continue;
        }

        /* True deadlock: no runnable threads and no pending timers/events */
        rgds_waitlist_remove(&mq->send_wait_head, cur_idx);
        g_sched.slots[cur_idx].blocked_mq = NULL;
        g_sched.slots[cur_idx].state = RGDS_THREAD_STATE_RUNNING;
        if (g_sched.runtime_ctx != NULL) {
            rgds_runtime_set_error(
                g_sched.runtime_ctx,
                RGDS_ERR_BAD_STATE,
                "scheduler deadlock on mesg_send");
        }
        return RGDS_ERR_BAD_STATE;
    }
}

rgds_status_t rgds_sched_mesg_recv(
    rgds_mesg_queue_t* mq,
    rgds_mesg_t* out_msg,
    int32_t flags) {
    if (!g_sched.initialized || mq == NULL || mq->msg_buf == NULL || mq->msg_count <= 0) {
        return RGDS_ERR_INVALID_ARG;
    }
    if (flags != OS_MESG_NOBLOCK && flags != OS_MESG_BLOCK) {
        return RGDS_ERR_INVALID_ARG;
    }

    if (mq->valid_count > 0) {
        rgds_mesg_t msg = rgds_mesg_dequeue(mq);
        if (out_msg != NULL) {
            *out_msg = msg;
        }
        return RGDS_OK;
    }

    if (flags == OS_MESG_NOBLOCK) {
        return RGDS_ERR_BAD_STATE;
    }

    int32_t cur_idx = g_sched.current_idx;
    if (cur_idx < 0 || g_sched.slots[cur_idx].state != RGDS_THREAD_STATE_RUNNING) {
        return RGDS_ERR_BAD_STATE;
    }

    g_sched.slots[cur_idx].state = RGDS_THREAD_STATE_WAITING;
    g_sched.slots[cur_idx].blocked_mq = mq;
    g_sched.slots[cur_idx].wait_cancelled = 0;
    rgds_waitlist_push(&mq->recv_wait_head, cur_idx);

    for (;;) {
        if (g_sched.slots[cur_idx].wait_cancelled ||
            g_sched.slots[cur_idx].state == RGDS_THREAD_STATE_DESTROYED) {
            rgds_waitlist_remove(&mq->recv_wait_head, cur_idx);
            g_sched.slots[cur_idx].blocked_mq = NULL;
            return RGDS_ERR_BAD_STATE;
        }

        if (mq->valid_count > 0) {
            rgds_waitlist_remove(&mq->recv_wait_head, cur_idx);
            g_sched.slots[cur_idx].blocked_mq = NULL;
            g_sched.slots[cur_idx].state = RGDS_THREAD_STATE_RUNNING;
            rgds_mesg_t msg = rgds_mesg_dequeue(mq);
            if (out_msg != NULL) {
                *out_msg = msg;
            }
            return RGDS_OK;
        }

        uint32_t progressed = 0u;
        if (g_sched.pump_fn != NULL) {
            progressed += g_sched.pump_fn(g_sched.event_user_ctx);
        }
        if (mq->valid_count > 0) {
            continue;
        }
        progressed += rgds_sched_dispatch_one(INT32_MIN);
        if (progressed > 0u) {
            continue;
        }
        if (rgds_sched_wait_for_timer_if_pending()) {
            continue;
        }

        /* True deadlock: no runnable threads and no pending timers/events */
        rgds_waitlist_remove(&mq->recv_wait_head, cur_idx);
        g_sched.slots[cur_idx].blocked_mq = NULL;
        g_sched.slots[cur_idx].state = RGDS_THREAD_STATE_RUNNING;
        if (g_sched.runtime_ctx != NULL) {
            rgds_runtime_set_error(
                g_sched.runtime_ctx,
                RGDS_ERR_BAD_STATE,
                "scheduler deadlock on mesg_recv");
        }
        return RGDS_ERR_BAD_STATE;
    }
}
