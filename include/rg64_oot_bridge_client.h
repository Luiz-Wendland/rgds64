#ifndef RG64_OOT_BRIDGE_CLIENT_H
#define RG64_OOT_BRIDGE_CLIENT_H
#include "rg64_oot_bridge_wire.h"

/* Single owner: game's graphics worker. No renderer or SDL dependency.
 * Start only in an explicitly isolated experimental session. */
typedef struct rg64_bridge rg64_bridge;
rg64_bridge *rg64_bridge_open(const char *worker);
int rg64_bridge_task(rg64_bridge *bridge,uint32_t dl,uint32_t end,rg64_bridge_reply *reply);
void rg64_bridge_close(rg64_bridge *bridge);
#endif
