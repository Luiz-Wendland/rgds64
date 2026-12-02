#ifndef RG64_OOT_BRIDGE_WIRE_H
#define RG64_OOT_BRIDGE_WIRE_H
#include <stdint.h>

/* Local, trusted parent/child IPC. Little-endian on ARM32 and AArch64.
 * No pointers, native size_t, padding-dependent structs, or game data on
 * the socket. The shared file is a 16 MiB mirror of guest-address memory.
 * Not a sandbox or a network protocol. */
#define RG64_BRIDGE_MAGIC UINT32_C(0x52474231)
#define RG64_BRIDGE_VERSION 1u
#define RG64_BRIDGE_BASE UINT32_C(0x80000000)
#define RG64_BRIDGE_SPAN (16u * 1024u * 1024u)
#define RG64_BRIDGE_COLOR_BYTES (320u * 240u * 2u)
#define RG64_BRIDGE_MAX_COLORS 16u
#define RG64_BRIDGE_SOCKET_FD 198
#define RG64_BRIDGE_MEMORY_FD 199
enum { RG64_BRIDGE_HELLO=1, RG64_BRIDGE_TASK=2 };
enum { RG64_BRIDGE_OK=0, RG64_BRIDGE_BAD_REQUEST=1, RG64_BRIDGE_RENDER_FAILED=2 };
enum { RG64_BRIDGE_DEPTH_APPROX=1u };
typedef struct {
    uint32_t magic, version, command, sequence, dl, end;
} rg64_bridge_request;
typedef struct {
    uint32_t magic, version, command, sequence, status, count, flags, commands, triangles;
    uint32_t colors[RG64_BRIDGE_MAX_COLORS];
} rg64_bridge_reply;
_Static_assert(sizeof(rg64_bridge_request)==24,"bridge request ABI");
_Static_assert(sizeof(rg64_bridge_reply)==100,"bridge reply ABI");
#endif
