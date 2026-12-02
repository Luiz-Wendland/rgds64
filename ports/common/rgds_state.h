#ifndef RGDS_STATE_H
#define RGDS_STATE_H

#include <stddef.h>
#include <stdint.h>

/* A save state's binary format (including the semantic payload) is separate
 * from the game's ordinary save format. No state provider is enabled by
 * building or linking this library. All operations are synchronous. */
#define RGDS_STATE_MAX_PAYLOAD (64u * 1024u * 1024u)
#define RGDS_STATE_MANUAL_SLOTS 9u
#define RGDS_STATE_AUTO_SLOT 0u
#define RGDS_STATE_ABI_AARCH64_LE_LP64 UINT32_C(1)

typedef struct {
    uint32_t abi;                   /* RGDS_STATE_ABI_AARCH64_LE_LP64 */
    uint32_t schema;                /* nonzero, version of the game's payload */
    unsigned char game[16];         /* stable title ID; zero-padded */
    unsigned char rom_sha1[20];     /* exact canonical ROM revision digest */
    unsigned char build_sha256[32]; /* exact build digest, not a git short ID */
} RgdsStateIdentity;

typedef enum {
    RGDS_STATE_OK = 0, RGDS_STATE_IDLE, RGDS_STATE_BUSY, RGDS_STATE_UNSUPPORTED,
    RGDS_STATE_INVALID, RGDS_STATE_EMPTY, RGDS_STATE_MISMATCH, RGDS_STATE_CORRUPT,
    RGDS_STATE_LIMIT, RGDS_STATE_IO, RGDS_STATE_BACKEND,
    RGDS_STATE_DURABILITY_UNCONFIRMED
} RgdsStateResult;

typedef enum { RGDS_STATE_SAVE = 1, RGDS_STATE_LOAD = 2 } RgdsStateOp;

typedef struct {
    /* Save must fill the supplied buffer with semantic state; do not copy
     * arbitrary memory ranges, native pointers or platform-library handles. */
    int (*capture)(void *ctx, void *bytes, size_t capacity, size_t *length);

    /* Restore is two-phase. prepare must not modify live gameplay, saves,
     * or graphics/audio resources. It can stage replacement resources in
     * isolation. Input bytes remain valid through commit/discard. A failed
     * prepare owns its cleanup and must leave *plan NULL. */
    int (*prepare)(void *ctx, const void *bytes, size_t length, void **plan);
    /* A successful prepare guarantees commit cannot fail. The plan stays
     * valid until discard; commit can transfer selected owned resources. */
    void (*commit)(void *ctx, void *plan);
    void (*discard)(void *ctx, void *plan);
} RgdsStateBackend;

typedef struct {
    RgdsStateIdentity identity;
    RgdsStateBackend backend;
    void *context;
    size_t payload_limit;           /* actual per-port bound, <= shared limit */
    int directory_fd;               /* borrowed fd of dedicated states dir */
} RgdsStatePort;

typedef struct {
    unsigned slot;
    RgdsStateOp op;                 /* 0 when empty */
} RgdsStateRequest;

/* Zero-initialize requests. Queue on the simulation owner thread (or
 * transfer from UI with the application's own synchronization). One
 * outstanding request only; no implicit autosave or retry after failure.
 * Return UNSUPPORTED if the title has not installed a complete provider. */
RgdsStateResult rgds_state_request(const RgdsStatePort *port, RgdsStateRequest *request,
                                  RgdsStateOp op, unsigned slot);

/* Call only from the thread that owns gameplay, with quiescent=1 only after
 * graphics/DMA/audio are parked at a verified complete frame. False leaves
 * the request pending, with no I/O or backend calls. Reports and consumes
 * every attempt at a safe boundary. */
RgdsStateResult rgds_state_service(const RgdsStatePort *port, RgdsStateRequest *request,
                                  int quiescent);
int rgds_state_supported(const RgdsStatePort *port);

#endif
