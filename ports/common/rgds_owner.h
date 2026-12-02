#ifndef RGDS_OWNER_H
#define RGDS_OWNER_H
/* Synchronous same-process graphics-owner service. No socket, process,
 * shared-memory transport, or request copying. POSIX implementation.
 *
 * All callbacks execute on one owner thread, in order. init/close must
 * tolerate partial initialization; tick returns 0 for a terminal fault.
 * dispatch returning 0 rejects an individual request, not the service.
 * Payloads remain caller-owned until call returns; never retain them.
 * Callbacks must not re-enter this service. There is deliberately no RPC
 * timeout: returning early would let the caller reuse live guest memory.
 * stop waits for outstanding work; destroy only after callers quiesce.
 */
typedef struct RgdsOwner RgdsOwner;
typedef struct {
    int (*init)(void *context);
    int (*dispatch)(void *context,void *request);
    int (*tick)(void *context);
    void (*close)(void *context);
} RgdsOwnerOps;
RgdsOwner *rgds_owner_start(const RgdsOwnerOps *ops,void *context,unsigned poll_ms);
int rgds_owner_call(RgdsOwner *o,void *request);
int rgds_owner_failed(const RgdsOwner *o);
/* Wake a mailbox consumer; retain a notification racing with tick. */
void rgds_owner_notify(RgdsOwner *o);
void rgds_owner_stop(RgdsOwner *o);
void rgds_owner_destroy(RgdsOwner *o);
#endif
