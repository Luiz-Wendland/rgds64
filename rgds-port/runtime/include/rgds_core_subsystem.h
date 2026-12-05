#ifndef RGDS_CORE_SUBSYSTEM_H
#define RGDS_CORE_SUBSYSTEM_H

#include "rgds_runtime.h"

#ifdef __cplusplus
extern "C" {
#endif

rgds_status_t rgds_core_subsystem_register(rgds_runtime_ctx_t* ctx);
const rgds_subsystem_desc_t* rgds_core_subsystem_descriptor(void);

#ifdef __cplusplus
}
#endif

#endif /* RGDS_CORE_SUBSYSTEM_H */
