#ifndef RG64_OOT_ZC_WIRE_H
#define RG64_OOT_ZC_WIRE_H
#include <stdint.h>
#include "rg64_fi_wire.h"
/* Trusted, little-endian, local parent/child only. No native pointers or
 * shared pthread layouts. One 4 KiB control page after the guest range. */
#define RG64_ZC_MAGIC UINT32_C(0x5a433031)
#define RG64_ZC_VERSION 4u
#define RG64_ZC_DEPTH_MAX 32u
#define RG64_ZC_BASE UINT32_C(0x80000000)
#define RG64_ZC_SPAN (16u*1024u*1024u)
#define RG64_ZC_CONTROL_BYTES 4096u
/* Separate page-aligned fixed-width interpolation mailboxes, owned by a
 * single locked TASK RPC; never part of the guest address space. */
#define RG64_ZC_FI_OFFSET (RG64_ZC_SPAN+RG64_ZC_CONTROL_BYTES)
#define RG64_ZC_FI_STRIDE ((sizeof(rg64_fi_packet)+4095u)&~4095u)
#define RG64_ZC_FILE_BYTES (RG64_ZC_FI_OFFSET+2u*RG64_ZC_FI_STRIDE)
#define RG64_ZC_UI_MODE_MASK 3u
#define RG64_ZC_UI_OPEN 4u
#define RG64_ZC_UI_EXIT_ROW 8u
#define RG64_ZC_UI_CONFIRM 16u
#define RG64_ZC_UI_MASK 31u
#define RG64_ZC_COLOR_BYTES (320u*240u*2u)
#define RG64_ZC_MAX_COLORS 16u
#define RG64_ZC_SOCK_FD 196
#define RG64_ZC_MEM_FD 197
enum { RG64_ZC_HELLO=1,RG64_ZC_TASK,RG64_ZC_SYNC_COLOR,RG64_ZC_INVALIDATE,
       RG64_ZC_DEPTH,RG64_ZC_PRESENT,RG64_ZC_STATS,RG64_ZC_DEPTH_MANY };
enum { RG64_ZC_OK=0,RG64_ZC_BAD_REQUEST,RG64_ZC_RENDER_FAILED };
/* All these 32-bit fields are accessed with lock-free __atomic operations.
 * VI is a latest-value mailbox: one game VI writer, one renderer reader.
 * Odd vi_seq means the writer is changing vi_addr. */
typedef struct {
    uint32_t magic,version,shared_bytes,end,vi_seq,vi_addr,stop,failed,vi_task;
    /* One locked parent RPC owns these arrays until its reply. */
    uint32_t depth_xy[RG64_ZC_DEPTH_MAX][2],depth_words[RG64_ZC_DEPTH_MAX];
    /* Approximate KiB counters for optional worker-side telemetry. */
    uint32_t static_copied_kib,static_scanned_kib,static_shared_kib;
    uint32_t ui_state; /* one atomic word; 0/1/2 = 20/30/60 target */
} rg64_zc_control;
typedef struct {
    uint32_t magic,version,sequence,op,address,bytes,x,y;
} rg64_zc_request;
typedef struct {
    uint32_t magic,version,sequence,op,status,value,count,commands;
    uint32_t tasks,presents,readbacks,depth_queries,color_syncs,draws;
    uint32_t colors[RG64_ZC_MAX_COLORS];
} rg64_zc_reply;
_Static_assert(sizeof(rg64_zc_control)==436,"zero-copy control ABI");
_Static_assert(sizeof(rg64_zc_control)<=RG64_ZC_CONTROL_BYTES,"control page capacity");
_Static_assert(sizeof(rg64_zc_request)==32,"zero-copy request ABI");
_Static_assert(sizeof(rg64_zc_reply)==120,"zero-copy reply ABI");
_Static_assert(__atomic_always_lock_free(4,0),"requires lock-free 32-bit atomics");
#endif
