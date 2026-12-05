#ifndef RGDS_OSTASK_H
#define RGDS_OSTASK_H

#include "rgds_port_hooks.h"

/* Include the converted donor's sptask.h first when compiling donor TUs.
 * Standalone runtime TUs share this LP64 mirror of the two donor unions.
 * MM: f0b6e138/include/PR/sptask.h (cc29559b).
 * OoT: 2e5f5864/include/ultra64/sptask.h (5218c64c).
 */
#ifndef M_NULTASK
#define M_NULTASK 0u
#endif
#ifndef M_GFXTASK
#define M_GFXTASK 1u
#endif
#ifndef M_AUDTASK
#define M_AUDTASK 2u
#endif

#if !defined(PR_SPTASK_H) && !defined(ULTRA64_SPTASK_H)
#define RGDS_OSTASK_DEFINED 1
typedef struct rgds_ostask_t_s {
    uint32_t type;
    uint32_t flags;
    uint64_t* ucode_boot;
    uint32_t ucode_boot_size;
    uint64_t* ucode;
    uint32_t ucode_size;
    uint64_t* ucode_data;
    uint32_t ucode_data_size;
    uint64_t* dram_stack;
    uint32_t dram_stack_size;
    uint64_t* output_buff;
    uint64_t* output_buff_size;
    uint64_t* data_ptr;
    uint32_t data_size;
    uint64_t* yield_data_ptr;
    uint32_t yield_data_size;
} rgds_ostask_t;
typedef rgds_ostask_t rgds_ostask_t_t;

union OSTask {
    rgds_ostask_t t;
    long long int force_structure_alignment;
};
#endif

/* Also check the real converted donor definition when it preceded this header. */
#if defined(__STDC_VERSION__) && __STDC_VERSION__ >= 201112L && defined(__LP64__)
_Static_assert(sizeof(OSTask) == 120u, "OSTask LP64 union size");
_Static_assert(_Alignof(OSTask) == 8u, "OSTask LP64 alignment");
_Static_assert(offsetof(OSTask, t.type) == 0u, "OSTask type offset");
_Static_assert(offsetof(OSTask, t.flags) == 4u, "OSTask flags offset");
_Static_assert(offsetof(OSTask, t.output_buff) == 72u, "OSTask output offset");
_Static_assert(offsetof(OSTask, t.data_ptr) == 88u, "OSTask data pointer offset");
_Static_assert(offsetof(OSTask, t.data_size) == 96u, "OSTask data size offset");
_Static_assert(offsetof(OSTask, t.yield_data_ptr) == 104u, "OSTask yield offset");
_Static_assert(offsetof(OSTask, force_structure_alignment) == 0u, "OSTask union overlap");
#endif
#endif
