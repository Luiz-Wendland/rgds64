#ifndef RG64_HH_DONOR_H
#define RG64_HH_DONOR_H
#include "rg64_frame.h"
#ifdef __cplusplus
extern "C" {
#endif
struct GfxRenderingAPI;
/* Candidate vtable for the pinned handheld donor. One session per owner
 * thread, bound before callbacks; caller owns renderer and EGL lifetime.
 * No guest addresses enter this interface. No automatic backend fallback.
 * After the first failed operation the candidate cannot present a frame. */
typedef struct rg64_hh_donor rg64_hh_donor;
rg64_hh_donor *rg64_hh_donor_open(rg64 *r,int width,int height,
    uint32_t texture_slots,size_t texture_budget,size_t vertex_capacity,int linear);
void rg64_hh_donor_close(rg64_hh_donor *session);
struct GfxRenderingAPI *rg64_hh_donor_api(rg64_hh_donor *session);
const char *rg64_hh_donor_error(const rg64_hh_donor *session);
const rg64_frame *rg64_hh_donor_ready(const rg64_hh_donor *session);
/* Direct donor hooks must explicitly report unsupported work until their
 * semantics are implemented. The whole frame then fails closed. */
void rg64_hh_donor_unsupported(rg64_hh_donor *session,const char *operation);
#ifdef __cplusplus
}
#endif
#endif
