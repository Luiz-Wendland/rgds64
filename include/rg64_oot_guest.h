#ifndef RG64_OOT_GUEST_H
#define RG64_OOT_GUEST_H
#include <stdint.h>
/* OoT Fast3D guest address model, independent of any transport. */
#define RG64_OOT_GUEST_BASE UINT32_C(0x80000000)
#define RG64_OOT_GUEST_SPAN (16u*1024u*1024u)
#define RG64_OOT_COLOR_BYTES (320u*240u*2u)
#define RG64_OOT_MAX_COLORS 16u
#define RG64_OOT_DEPTH_MAX 32u
#endif
