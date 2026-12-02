#ifndef RG64_FI_REPLAY_H
#define RG64_FI_REPLAY_H
#include <stdint.h>
#include "rg64_fi_wire.h"
int oot_fi_bind(const rg64_fi_packet *packet,uint32_t dl,uint32_t end);
/* Single replay-owner thread. Hooks are removed even on rendering failure. */
int oot_fi_replay_open(const char *path,uint32_t dl,uint32_t end);
void oot_fi_replay_close(void);
#endif
