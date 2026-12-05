#ifndef RGDS_SCHEDULER_H
#define RGDS_SCHEDULER_H

#include <stddef.h>
#include <stdint.h>

#include "rgds_port_hooks.h"
#include "rgds_runtime.h"

#ifdef __cplusplus
extern "C" {
#endif

#define RGDS_SCHED_MAX_THREADS 64u

#ifndef OS_MESG_NOBLOCK
#define OS_MESG_NOBLOCK 0
#endif

#ifndef OS_MESG_BLOCK
#define OS_MESG_BLOCK 1
#endif

typedef enum rgds_thread_op_e {
    RGDS_THREAD_OP_CREATE = 1,
    RGDS_THREAD_OP_START = 2,
    RGDS_THREAD_OP_STOP = 3,
    RGDS_THREAD_OP_DESTROY = 4,
    RGDS_THREAD_OP_SET_PRI = 5,
    RGDS_THREAD_OP_YIELD = 6
} rgds_thread_op_t;

typedef enum rgds_thread_state_e {
    RGDS_THREAD_STATE_STOPPED = 0,
    RGDS_THREAD_STATE_RUNNABLE = 1,
    RGDS_THREAD_STATE_RUNNING = 2,
    RGDS_THREAD_STATE_WAITING = 3,
    RGDS_THREAD_STATE_DESTROYED = 4
} rgds_thread_state_t;

typedef uintptr_t rgds_mesg_t;

typedef struct rgds_mesg_queue_s {
    rgds_mesg_t* msg_buf;
    int32_t msg_count;
    int32_t valid_count;
    int32_t first;
    int32_t send_wait_head;
    int32_t recv_wait_head;
} rgds_mesg_queue_t;

typedef struct rgds_sched_thread_info_s {
    OSThread* handle;
    PortThreadEntry entry;
    void* arg;
    void* sp;
    OSId id;
    OSPri pri;
    rgds_thread_state_t state;
    rgds_mesg_queue_t* blocked_mq;
} rgds_sched_thread_info_t;

typedef uint32_t (*rgds_sched_pump_events_fn)(void* user_ctx);
typedef uint64_t (*rgds_sched_next_deadline_fn)(void* user_ctx);
typedef uint64_t (*rgds_sched_monotonic_ns_fn)(void* user_ctx);

rgds_status_t rgds_sched_init(rgds_runtime_ctx_t* ctx);
void rgds_sched_shutdown(rgds_runtime_ctx_t* ctx);
int rgds_sched_is_initialized(void);

void rgds_sched_set_event_source(
    rgds_sched_pump_events_fn pump_fn,
    rgds_sched_next_deadline_fn next_deadline_fn,
    rgds_sched_monotonic_ns_fn monotonic_ns_fn,
    void* user_ctx);

OSThread* rgds_sched_current_thread(void);
OSThread* rgds_sched_boot_thread(void);
s32 rgds_sched_thread_transition(
    u32 op,
    OSThread* t,
    PortThreadEntry fn,
    void* arg,
    void* sp,
    OSId id,
    OSPri pri);

rgds_status_t rgds_sched_get_thread_info(const OSThread* t, rgds_sched_thread_info_t* out_info);
uint32_t rgds_sched_active_thread_count(void);

void rgds_sched_yield(void);
uint32_t rgds_sched_pump(void);

rgds_status_t rgds_sched_mesg_create_queue(
    rgds_mesg_queue_t* mq,
    rgds_mesg_t* msg_buf,
    int32_t msg_count);

rgds_status_t rgds_sched_mesg_send(
    rgds_mesg_queue_t* mq,
    rgds_mesg_t msg,
    int32_t flags);

rgds_status_t rgds_sched_mesg_recv(
    rgds_mesg_queue_t* mq,
    rgds_mesg_t* out_msg,
    int32_t flags);

#ifdef __cplusplus
}
#endif

#endif /* RGDS_SCHEDULER_H */
