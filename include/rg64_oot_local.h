#ifndef RG64_OOT_LOCAL_H
#define RG64_OOT_LOCAL_H
#include "rgds64.h"
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif
#define RG64_OOT_LOCAL_ABI 1u
typedef struct rg64_oot_local rg64_oot_local;
typedef struct {
    uint32_t abi,guest_end;
    uint32_t window,width,height,top_width,top_height,swap_interval;
    uint32_t menu_bottom; /* prefer lower panel if nonzero and available */
} rg64_oot_local_config;
typedef struct {
    rg64_stats gpu;
    uint64_t tasks,submitted_presents,swaps,depth_queries,color_syncs;
    uint64_t menu_redraws,menu_swaps;
} rg64_oot_local_stats;
/* Native renderer service; optional read-only geometry interpolation. The game owns guest RAM and
 * establishes the same Gfx/VI and CPU framebuffer ownership barriers as
 * before. No guest mirror, packet copying, subprocess or memory remap.
 *
 * All graphics work is serialized on one owner thread. Linux SDL/GBM
 * window mode owns SDL video/events only (game uses its separate evdev
 * input path). Other platforms can use the lower-level borrowed-context
 * RGDS64::oot_native API on their required UI thread.
 * Start/stop from the normal game lifecycle, never a signal handler.
 */
rg64_oot_local *rg64_oot_local_start(const rg64_oot_local_config *config,
                                      char *error,size_t error_size);
int rg64_oot_local_task(rg64_oot_local *s,uintptr_t dl,uint32_t *commands);
/* Additive version 3; synchronous borrowed pose buffers. */
int rg64_oot_local_task_fi(rg64_oot_local *s,uintptr_t dl,uint32_t *commands,unsigned fps,
                           const void *step1,const void *step2,size_t bytes);
int rg64_oot_local_task_stats(rg64_oot_local *s,uintptr_t dl,uint32_t *commands,
                               rg64_oot_local_stats *out);
/* Synchronous test-only presentation; no concurrent VI publisher. Unknown
 * targets return 0, without treating a deferred VI as a rendered image. */
int rg64_oot_local_present(rg64_oot_local *s,uintptr_t address);
int rg64_oot_local_sync(rg64_oot_local *s,uintptr_t addr,uint32_t bytes);
int rg64_oot_local_invalidate(rg64_oot_local *s,uintptr_t addr,uint32_t bytes);
int rg64_oot_local_depth(rg64_oot_local *s,uintptr_t addr,const int xy[][2],
                         unsigned count,uint32_t *words);
/* Latest-value VI mailbox: no waiting for rendering or GL calls on the writer.
 * A short owner notification mutex wakes the graphics thread.
 * A newer publication replaces an unpresented older address. */
int rg64_oot_local_vi(rg64_oot_local *s,uintptr_t address);
/* Compatibility v4 view stays canonical 20 FPS. Native version 3 menu
 * accepts explicit 20/30/60 capability; game owns input and actions. */
int rg64_oot_local_ui(rg64_oot_local *s,uint32_t state); /* v1 compatibility */
/* Native menu ABI (additive symbol; existing ABI 1 structs unchanged).
 * Page/row numbers match the common RgdsMenu model. The game owns state
 * and action dispatch. This API only presents the supplied view. */
enum rg64_local_menu_page {
    RG64_LOCAL_MENU_CLOSED, RG64_LOCAL_MENU_MAIN,
    RG64_LOCAL_MENU_CONTROLS, RG64_LOCAL_MENU_CONFIRM
};
int rg64_oot_local_menu(rg64_oot_local *s,unsigned page,unsigned selected,unsigned hud);
int rg64_oot_local_menu_fps(rg64_oot_local *s,unsigned page,unsigned selected,unsigned hud,unsigned fps);
/* Additive v4: complete lower-panel tap, consumed once by the game input
 * thread. A stale view is discarded; no menu mutations on graphics owner. */
enum { RG64_LOCAL_TOUCH_OPEN=1, RG64_LOCAL_TOUCH_BACK=2, RG64_LOCAL_TOUCH_ROW0=3 };
unsigned rg64_oot_local_touch_action(rg64_oot_local *s,unsigned page,unsigned selected,unsigned hud,unsigned fps);
int rg64_oot_local_get_stats(rg64_oot_local *s,rg64_oot_local_stats *out);
int rg64_oot_local_failed(rg64_oot_local *s);
int rg64_oot_local_quit_requested(rg64_oot_local *s);
void rg64_oot_local_stop(rg64_oot_local *s);
/* Destroy only after all game/VI/RPC callers are quiescent. */
void rg64_oot_local_destroy(rg64_oot_local *s);
#ifdef __cplusplus
}
#endif
#endif
