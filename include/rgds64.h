#ifndef RGDS64_H
#define RGDS64_H
#include <stdint.h>
#include <stddef.h>
#ifdef __cplusplus
extern "C" {
#endif
/* Single owner thread. Clip coordinates use GL's -w..w depth range.
 * UV is normalized, color is RGBA8. Texture rows follow GL's upload order. */
typedef struct rg64 rg64;
typedef struct {
    float position[4];
    float uv[2];
    uint8_t rgba[4];
} rg64_vertex;
typedef struct {
    uint32_t depth_test, depth_write, blend, texture;
    /* Nonzero: affine screen-space RGBA; UV stays perspective-correct. */
    uint32_t affine_shade;
} rg64_state;

/* Tile mode 0 uses the original normalized UV API; 1 and 2 use raw N64
 * S10.5 coordinates in vertex.uv, independently shifted/scrolled per tile.
 * Mode 1 = point; mode 2 = the Miyoo three-point filter. cm: bit 0 mirror,
 * bit 1 clamp. mask and shift are N64 4-bit fields; ul is 10.2.
 * clip_width/height are the useful texture dimensions (not padded storage).
 * All enabled tiles in a draw must use the same raw coordinate convention. */
enum { RG64_UV_NORMALIZED = 0, RG64_TILE_POINT = 1, RG64_TILE_THREE_POINT = 2 };
typedef struct {
    uint8_t mode, cms, cmt, masks, maskt, shifts, shiftt;
    uint16_t uls, ult, clip_width, clip_height;
} rg64_tile;

/* N64 combiner state. cycles must be 1 or 2. Missing textures are transparent
 * black, matching the Miyoo reference. Each tile has its own addressing state.
 * Alpha compare: 0 off, 1 threshold, 3 donor Bayer dither.
 * coverage_times_alpha implements
 * the reference's low-alpha rejection, not full RDP coverage. */
enum { RG64_FOG_OFF=0, RG64_FOG_SHADE_ALPHA=1, RG64_FOG_COLOR_ALPHA=2,
       RG64_FOG_COMBINER_ALPHA=3, RG64_FOG_FULL=4 };
typedef struct {
    uint32_t combine_w0, combine_w1, cycles, texture1;
    uint8_t primitive[4], environment[4];
    uint8_t lod_fraction, primitive_lod_fraction;
    uint8_t alpha_compare, alpha_threshold, coverage_times_alpha;
    rg64_tile tile[2];
    /* Fog interpolation policy: RG64_FOG_* values. RGB = FOG*A+IN*(1-A).
     * This is not a general framebuffer-dependent RDP blender. */
    uint8_t fog_blend, fog_color[4];
    /* Donor opaque output, AFTER alpha/coverage rejection. */
    uint8_t opaque_after_alpha_test;
} rg64_material;
/* Texture dependencies of the current combiner, including alpha and the
 * cycle-1 TEXEL0 remap. Bit 0/1 denotes physical texture slot 0/1.
 * Pure CPU query; no renderer, GL state, or guest addresses. */
unsigned rg64_material_texture_mask(const rg64_material *material);
/* Standalone headless renderer: exclusive ownership of the default EGL
 * display. One owned renderer per linked library at a time, no external
 * EGL users of that display. Reject if an EGL context is already current.
 * Multi-context applications must manage EGL themselves and attach. */
rg64 *rg64_create(int width, int height, char *error, size_t error_size);
/* Attach to a caller-owned, fresh GLES3 EGL context and drawable. RGDS64
 * requires exclusive GL state ownership until destroy; caller owns swap,
 * window, current-context lifetime and EGL teardown. Destroy while current.
 * Duplicate attachment to the same EGL context is rejected. A standalone
 * instance may not coexist with a borrowed renderer in this library.
 * A non-EGL/GLX context is unsupported. */
rg64 *rg64_attach_current(int width,int height,char *error,size_t error_size);
/* Update a borrowed drawable size and refresh a replaced EGL draw/read
 * surface, only when the original context and display are still current.
 * Flush queued default-target work BEFORE resizing or switching surfaces.
 * A pending default-target batch makes a changed drawable refresh fail. */
int rg64_resize_drawable(rg64 *r,int width,int height);
/* Query actual current EGL surface size and refresh it after a platform swap.
 * A context or display replacement is not supported. */
int rg64_refresh_drawable(rg64 *r,int *width,int *height);
/* Destroy while the renderer's context is current. For an irrecoverably
 * lost borrowed context, destroy releases host bookkeeping only; the EGL
 * owner must destroy the old context to release its GPU objects. */
void rg64_destroy(rg64 *r);
/* When EGL/GL reports irrecoverable context loss, discard all pending
 * work and invalidate this renderer. No further GL work is permitted.
 * Destroy it before creating/attaching a replacement, and re-create
 * all GPU-owned resources from the runtime's own valid state.
 * Borrowed context destruction/recreation remains the platform's duty.
 * Not a suspend/resume or transient context-switch API. */
void rg64_abandon_context(rg64 *r);
int rg64_begin(rg64 *r, const float rgba[4]);

/* GPU-resident images. Color IDs can also be used as texture IDs.
 * Depth IDs are separate; never use them as textures.
 * A color image may share a same-sized depth image with another color image.
 * (0,0) selects the current default drawable; a nonzero color and zero depth
 * selects a color-only target. Images start with undefined contents.
 * Bind resets viewport and scissor. Clear/copy/bind flush queued draws.
 * All functions are for the renderer's single context-owner thread. */
uint32_t rg64_color_create(rg64 *r, int width, int height);
/* Replace an entire color image from tightly packed RGBA8, GL row order. */
int rg64_color_upload(rg64 *r, uint32_t color, const void *rgba, size_t size);
uint32_t rg64_depth_create(rg64 *r, int width, int height);
/* Opt-in before creating any depth images. The default renderbuffer path
 * stays unchanged. Sampleable depth supports exceptional CPU Z queries
 * without a whole-frame color/depth readback. */
int rg64_enable_sampled_depth(rg64 *r);
/* Replace a sampled depth image from normalized uint32_t samples, in GL
 * bottom-up row order. Only for explicitly CPU-owned depth initialization.
 * No readback; flush queued users before upload. */
int rg64_depth_upload(rg64 *r,uint32_t depth,const uint32_t *samples,size_t count);
enum { RG64_DEPTH_BATCH_MAX=32 };
/* Coordinates are top-left pairs. One draw/readback for 1..32 samples. */
int rg64_read_depth18_many(rg64 *r,uint32_t depth,const int xy[][2],unsigned count,uint32_t *values);
int rg64_read_depth18(rg64 *r,uint32_t depth,int x,int y,uint32_t *value);
/* Explicit exceptional depth export for GPU-to-TMEM feedback. Coordinates
 * top-left; output uint32_t Z18 samples in GL bottom-up row order. One
 * encoding draw and one synchronous readback, never a gameplay default.
 * No claim about missing packed DZ/hidden bits. Target/scissor preserved. */
int rg64_read_depth18_region(rg64 *r,uint32_t depth,int x,int y,int w,int h,uint32_t *values,size_t count);
int rg64_color_delete(rg64 *r, uint32_t color);
int rg64_depth_delete(rg64 *r, uint32_t depth);
int rg64_bind_target(rg64 *r, uint32_t color, uint32_t depth);
enum { RG64_CLEAR_COLOR=1, RG64_CLEAR_DEPTH=2 };
/* Clear respects current scissor, unlike begin. Depth is GL normalized depth. */
int rg64_clear(rg64 *r, unsigned mask, const float rgba[4], float depth);
/* Whole-image nearest GPU blit; IDs must be distinct nonzero color images.
 * The current target and scissor are preserved. */
int rg64_copy_color(rg64 *r, uint32_t dst, uint32_t src);
/* Same-size sampled depth attachments, GPU-only copy. */
int rg64_copy_depth(rg64 *r,uint32_t dst,uint32_t src);
/* GPU blit to the current drawable's default framebuffer, top-left
 * destination coordinates. Letterbox pixels are cleared to opaque black.
 * linear=0 nearest, linear=1 linear. Restore active target/scissor; no
 * readback, wait or swap. Caller performs platform swap/pacing. Requires
 * a non-multisampled drawable and source color image owned by renderer. */
int rg64_present_color(rg64 *r,uint32_t src,int x,int y,int width,int height,int linear);
/* Draw a second opaque region without clearing any pixels outside it. */
int rg64_present_layer(rg64 *r,uint32_t src,int x,int y,int width,int height,int linear);
/* Alternative GPU-only texture presentation. Set before presenting.
 * BLIT remains the headless default; TEXTURE avoids default-framebuffer
 * blit format restrictions. No readback, swap or forced GPU wait. */
enum { RG64_PRESENT_BLIT=0, RG64_PRESENT_TEXTURE=1 };
int rg64_set_present_mode(rg64 *r,int mode);

/* Ordered batching: adjacent draws with identical state/material are merged.
 * The caller retains no vertex or material lifetime obligations after submit.
 * Flush returns failure if queued work failed; draw remains immediate.
 * Do not sample the currently bound color image (use a separate copy). */
typedef struct {
    uint64_t draw_calls, triangles, upload_bytes, batch_flushes;
    uint64_t flush_state, flush_capacity, flush_boundary, target_switches;
    uint64_t color_copies, readbacks, shader_hits, shader_misses;
    uint64_t program_binds, texture_binds, uniform_updates, vertex_orphans;
    uint64_t present_blits, present_draws;
} rg64_stats;
int rg64_submit(rg64 *r, const rg64_state *state, const rg64_vertex *vertices, size_t count);
int rg64_submit_material(rg64 *r, const rg64_state *state, const rg64_material *material,
                         const rg64_vertex *vertices, size_t count);
/* Experimental read-only decal comparison against GPU-resident Z.
 * Uses an internal non-aliasing copy; no CPU depth readback. Requires an
 * active color target and sampled depth. Default submission is unchanged. */
int rg64_submit_resident_decal(rg64 *r,const rg64_state *state,const rg64_material *material,
                               const rg64_vertex *vertices,size_t count);
/* Successful snapshot refreshes over the lifetime of the context. */
uint64_t rg64_decal_depth_blits(const rg64 *r);
/* Optional RGB555 quantization for non-blended material output. Dither
 * patterns use top-left target pixels, then store expanded RGB555 and A1.
 * Does not affect basic draws, clears, uploads, backgrounds, or blended
 * materials. Changing policy flushes pending draws; default RGBA8. */
enum { RG64_COLOR_RGBA8=0, RG64_COLOR_RGBA5551=1,
       RG64_COLOR_DITHER_MAGIC=2, RG64_COLOR_DITHER_BAYER=3 };
int rg64_set_material_quantization(rg64 *r,unsigned mode);
/* Diagnostic donor source-alpha-over-memory subset. Requires a resident
 * RGBA16-compatible color target and RGB555 quantization mode. Snapshot
 * before EACH primitive, with ordered integer blending and opaque output.
 * No CPU readback; expensive on tile GPUs, never enabled by default.
 * Other blend selectors and RDP hidden coverage are not represented. */
int rg64_set_material_memory_blend(rg64 *r,int enabled);
/* Opt-in projected RDP diagnostic (RG64_RDP_COVERAGE=1 at creation).
 * One ordered positive-W triangle, RGBA16 color target, raw RDP other
 * modes H/L, blend color. Uses an 8-sample mask, persistent hidden
 * coverage and integer Z/blender arithmetic; projected GBI setup is
 * approximate. Rejects stochastic alpha/dither modes. Sampled depth
 * required for Z operations. This API does not change existing structs. */
int rg64_draw_rdp_triangle(rg64 *r,const rg64_state *s,const rg64_material *m,
                           const rg64_vertex v[3],uint32_t other_h,uint32_t other_l,
                           const uint8_t blend_color[4]);
/* Diagnostic CPU readback only: stored coverage 0..7, UINT32_MAX unknown.
 * Coordinates top-left. No readback is required to render coverage. */
int rg64_read_coverage(rg64 *r,uint32_t color,int x,int y,uint32_t *value);
int rg64_flush(rg64 *r);
int rg64_get_stats(const rg64 *r, rg64_stats *out);

/* Opt-in host wall-time profiling. Reset between completed frames.
 * These are timings of GL calls and CPU work, not GPU timer queries.
 * Categories exclude explicit preceding batch flushes; driver work can
 * be deferred to other calls. Disabled by default. */
typedef struct {
    uint64_t shader_build_ns, draw_driver_ns, texture_create_ns;
    uint64_t target_alloc_ns, color_upload_ns, target_bind_ns, clear_ns;
    uint64_t shader_builds, shader_evictions, texture_creates, texture_bytes;
    uint64_t target_allocs, color_upload_bytes;
} rg64_profile;
int rg64_profile_begin(rg64 *r);
int rg64_get_profile(const rg64 *r, rg64_profile *out);
/* Scissor in top-left pixel coordinates of the current target. Zero-sized
 * rectangles reject all fragments. Begin resets scissor to full target. */
int rg64_scissor(rg64 *r, int x, int y, int width, int height);
/* Returns zero on failure. Textures are owned by the renderer. Use color_delete for render targets. */
uint32_t rg64_texture_create(rg64 *r, int width, int height, const void *rgba);
int rg64_texture_delete(rg64 *r, uint32_t texture);
/* Replace an existing texture of identical dimensions. Flush queued users
 * first; useful for CPU-produced video/background images. */
int rg64_texture_upload(rg64 *r,uint32_t texture,int width,int height,const void *rgba);
/* Normalized UV sampler policy for ordinary textures only. Manual N64
 * tile shaders have independent wrap/filter semantics. Additive API. */
enum { RG64_WRAP_CLAMP=0, RG64_WRAP_REPEAT=1, RG64_WRAP_MIRROR=2 };
int rg64_texture_sampling(rg64 *r,uint32_t texture,int linear,unsigned wrap_s,unsigned wrap_t);
/* Exact integer point-sampled background rectangle. Coordinates are
 * top-left, origin/step are unsigned 10-fraction-bit texel units.
 * Source texture rows are top-down unless bottom_up is set (GPU color).
 * Preserves target/scissor; no CPU framebuffer raster or readback.
 * source must not alias the active render target. */
typedef struct {
    int x,y,width,height;
    uint32_t origin_s,origin_t,step_s,step_t;
    int flip_x,bottom_up,alpha_test,force_opaque;
} rg64_background;
int rg64_draw_background(rg64 *r,uint32_t source,const rg64_background *bg);
int rg64_draw(rg64 *r, const rg64_state *state, const rg64_vertex *vertices, size_t count);
int rg64_draw_material(rg64 *r, const rg64_state *state, const rg64_material *material,
                       const rg64_vertex *vertices, size_t count);
/* Diagnostic only: bottom-left origin, tightly packed RGBA8. */
int rg64_read_rgba(rg64 *r, void *pixels, size_t size);
/* Diagnostic-only synchronized reads, bottom-up RGBA8, no guest-memory
 * writes or target identity changes. Region coordinates are top-left. */
int rg64_read_color_rgba(rg64 *r,uint32_t color,void *pixels,size_t size);
int rg64_read_region_rgba(rg64 *r,int x,int y,int w,int h,void *pixels,size_t size);
/* Diagnostic only: one RGBA8 pixel in top-left target coordinates.
 * Both read functions flush and synchronize; never use per draw in gameplay. */
int rg64_read_pixel(rg64 *r, int x, int y, uint8_t rgba[4]);
/* Diagnostic only: submit pending work and block until GL has completed.
 * Host wait duration is not GPU execution time. */
int rg64_wait_idle(rg64 *r);
const char *rg64_gpu_name(rg64 *r);
#ifdef __cplusplus
}
#endif
#endif
