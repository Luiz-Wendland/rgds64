#ifndef OOT_GPU_HOOKS_H
#define OOT_GPU_HOOKS_H
#include "gfx_priv.h"
#include "rgds64.h"

/* The patched donor sources call these instead of the CPU pixel loops.
 * Single frame, single thread, 320x240 preview. No CPU raster fallback. */
int oot_gpu_start(rg64 *renderer);
typedef struct {
    double flush_ms, wait_ms, readback_ms, write_ms;
} oot_gpu_timing;
double oot_gpu_now_ms(void);
int oot_gpu_set_probe(int x,int y);
void oot_gpu_clear_live_probe(uint32_t task);
/* Standalone A/B: both arms use sampled depth, optionally importing the
 * initial Z image. The caller must prove that its entire span was captured. */
int oot_gpu_replay_depth(uint32_t address,int keep);
/* A/B experiments intentionally change output, never normal gameplay. */
enum { OOT_DIAG_NORMAL, OOT_DIAG_DECAL_NO_DEPTH, OOT_DIAG_DECAL_NO_ALPHA,
       OOT_DIAG_SKIP_BLENDED_FILL, OOT_DIAG_DECAL_TOLERANCE, OOT_DIAG_DECAL_RESIDENT };
int oot_gpu_diagnostics(int profile,int inspect,int experiment);
/* Finish the display list, expose its GPU-resident color image, and do
 * not wait/read pixels. The ID is valid until task reset/destruction;
 * address is the corresponding native N64 color target. This chooses
 * the same provisional output target as diagnostic replay, not a VI
 * emulation or a guarantee of complete game framebuffer ownership. */
int oot_gpu_complete_task(uint32_t *color_id,uint32_t *address);
int oot_gpu_finish(const char *ppm_path,oot_gpu_timing *timing);
/* Experimental live bridge: export every registered RGBA16 color image
 * into the shared guest mirror (big-endian, top-left). Depth is not
 * exported; bit 0 of flags reports that depth targets were used. */
int oot_gpu_export_colors(uint32_t *addresses,unsigned capacity,uint32_t *count,uint32_t *flags);
/* Live resident mode: keep address identity and contents across tasks.
 * CPU accesses must use explicit sync/invalidate boundaries. */
int oot_gpu_live_start(rg64 *renderer);
int oot_gpu_live_begin_task(void);
int oot_gpu_live_end_task(void);
/* Render one isolated GPU intermediate, caller owns a private RAM map. */
int oot_gpu_live_intermediate(uint32_t dl,uint32_t *color_id,uint32_t *address);
int oot_gpu_readonly_intermediate(void);
void oot_gpu_fi_set_deadline(double deadline_ms);
int oot_gpu_fi_abort_requested(void);
const char *oot_gpu_fi_last_reason(void);
/* Actual copies and avoided copies: color, depth, color avoided, depth avoided. */
void oot_gpu_fi_copy_counts(uint64_t out[4]);
int oot_gpu_live_intermediate_readonly(uint32_t dl,uint32_t *color_id,uint32_t *address);
/* A spare caller-owned RGBA8 320x240 slot (or zero). The caller must
 * invalidate old tokens and not pass a currently displayed image.
 * On rejection the spare slot may contain unfinished data. A wrong hint
 * falls back to the correct completed target and ordinary output copy. */
int oot_gpu_live_intermediate_slot(uint32_t dl,uint32_t *color_id,uint32_t *address,uint32_t hint);
void oot_gpu_fi_output_counts(uint64_t out[2]);
int oot_gpu_live_color(uint32_t address,uint32_t *id);
int oot_gpu_live_color_generation(uint32_t address,uint32_t *id,uint64_t *generation);
/* Lookup only. Unknown/invalidated/not-completed color returns zero. */
int oot_gpu_live_completed_color(uint32_t address,uint32_t *id,uint64_t *generation,uint64_t *task);
uint64_t oot_gpu_depth_cache_hits(void);
uint64_t oot_gpu_depth_far_hits(void);
int oot_gpu_live_sync(uint32_t address,uint32_t bytes,uint32_t *addresses,unsigned capacity,uint32_t *count);
int oot_gpu_live_invalidate(uint32_t address,uint32_t bytes);
int oot_gpu_live_depth(uint32_t address,int x,int y,uint32_t *word);
int oot_gpu_live_depth_many(uint32_t address,const int xy[][2],unsigned count,uint32_t *words);
int oot_gpu_live_default_target(void);
int oot_gpu_resident_copy(uint32_t src,uint32_t dst,int opaque);
int oot_gpu_port_command(uint32_t tag,uint32_t word);
uint64_t oot_gpu_resident_copies(void);
void oot_gpu_preview_stats(uint64_t out[2]);
/* Reset task bindings and logical image contents. When keep_resources is
 * nonzero, retain decoded-texture GPU copies and fixed-size target storage.
 * The next capture must call oot_gpu_start; first use reloads captured color
 * and initializes depth. No assumption of continuous game framebuffer state. */
int oot_gpu_release_frame(int keep_resources);
/* Generated donor hook: invalidate tile-generation memoization after restoring
 * captured RAM/state while preserving content-keyed decoded CPU textures. */
void oot_gpu_reset_cpu_texture_memo(void);
/* Valid only after successful finish and until the next capture starts. */
const uint8_t *oot_gpu_frame(size_t *size,uint32_t *target);
int oot_gpu_write_ppm(const char *path);
void oot_gpu_stop(void);
void oot_gpu_replay_scope(int managed,int active);
uint64_t oot_gpu_command_block_epoch(void);
void oot_gpu_command_block_reset(void);
void oot_gpu_command_block_stats(uint64_t out[6]);
int oot_gpu_projected_enabled(void);
void oot_gpu_projected_stats(uint64_t out[3]);
uint64_t oot_gpu_vertex_memo_epoch(void);
void oot_gpu_vertex_memo_stats(uint64_t out[3]);
void oot_gpu_vertex_memo_reset(void);
void oot_gpu_tri_run_begin(void);
void oot_gpu_tri_run_end(void);
/* Canonical preparations/hits, isolated FI preparations/hits. */
void oot_gpu_tri_run_stats(uint64_t out[4]);
void oot_gpu_tri(const GxVtx *a,const GxVtx *b,const GxVtx *c);
void oot_gpu_fill(uint32_t w0,uint32_t w1);
void oot_gpu_rect(uint32_t w0,uint32_t w1,uint32_t h1,uint32_t h2,int flip);
void oot_gpu_bg(uint32_t w1,int copy);
/* Draws, CPU uploads, cache hits, resident GPU-source draws. */
void oot_gpu_background_stats(uint64_t out[4]);
/* Generated unmodified donor background pixel loop, test reference only. */
void gx_bg_rect_reference(uint32_t w1,int copy);
/* Synchronize precisely the readable bytes of a TMEM source span. No
 * synchronization for SETTIMG alone; reject unsupported depth aliases. */
int oot_gpu_reading_range(const void *p,size_t bytes);
void oot_gpu_reading(const void *p);
#endif
