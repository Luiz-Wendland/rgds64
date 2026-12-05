#ifndef RGDS_RUNTIME_H
#define RGDS_RUNTIME_H

#include "rgds_runtime_abi.h"

#ifdef __cplusplus
extern "C" {
#endif

#define RGDS_RUNTIME_MAX_RESOURCES 128u

typedef struct rgds_runtime_ctx_s rgds_runtime_ctx_t;

typedef void (*rgds_resource_cleanup_fn)(void* resource, void* owner_ctx);

rgds_runtime_ctx_t* rgds_runtime_create(void);
void rgds_runtime_destroy(rgds_runtime_ctx_t* ctx);

rgds_status_t rgds_runtime_register_subsystem(rgds_runtime_ctx_t* ctx, const rgds_subsystem_desc_t* desc);
const void* rgds_runtime_get_vtable(const rgds_runtime_ctx_t* ctx, rgds_subsystem_id_t id);

rgds_status_t rgds_runtime_register_resource(
    rgds_runtime_ctx_t* ctx,
    const char* tag,
    void* resource,
    rgds_resource_cleanup_fn cleanup,
    void* owner_ctx);
rgds_status_t rgds_runtime_release_resource(rgds_runtime_ctx_t* ctx, void* resource);
size_t rgds_runtime_resource_count(const rgds_runtime_ctx_t* ctx);

rgds_status_t rgds_runtime_init(rgds_runtime_ctx_t* ctx, const rgds_game_descriptor_t* game);
rgds_status_t rgds_runtime_run(rgds_runtime_ctx_t* ctx);
rgds_status_t rgds_runtime_suspend(rgds_runtime_ctx_t* ctx);
rgds_status_t rgds_runtime_resume(rgds_runtime_ctx_t* ctx);
rgds_status_t rgds_runtime_shutdown(rgds_runtime_ctx_t* ctx);
void rgds_runtime_fault(rgds_runtime_ctx_t* ctx, rgds_status_t reason, const char* detail);

rgds_lifecycle_state_t rgds_runtime_state(const rgds_runtime_ctx_t* ctx);
rgds_status_t rgds_runtime_last_error(const rgds_runtime_ctx_t* ctx);
const char* rgds_runtime_last_error_detail(const rgds_runtime_ctx_t* ctx);
void rgds_runtime_set_error(rgds_runtime_ctx_t* ctx, rgds_status_t err, const char* detail);

const char* rgds_status_str(rgds_status_t status);
const char* rgds_state_str(rgds_lifecycle_state_t state);

rgds_runtime_ctx_t* rgds_runtime_active(void);
void rgds_runtime_set_active(rgds_runtime_ctx_t* ctx);

int rgds_runtime_main(int argc, char** argv, const rgds_game_descriptor_t* game);

#ifdef __cplusplus
}
#endif

#endif /* RGDS_RUNTIME_H */
