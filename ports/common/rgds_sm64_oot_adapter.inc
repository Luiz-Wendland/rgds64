/* Included by the SM64 SDL2/GLES adapter. No Miyoo hardware backend. */
#include "rgds_oot_skin.h"

static int overlay_fps, overlay_hud, overlay_filter, overlay_scale, overlay_theme;
static int overlay_retro, overlay_strength, overlay_fast_forward, overlay_status;
static const char *const overlay_retro_modes[] = {"Off", "Scanlines", "CRT"};
static const char *const overlay_strengths[] = {"Low", "Medium", "High"};
static const char *const overlay_rates[] = {"30 FPS", "60 FPS"};
static const char *const overlay_filters[] = {"Sharp", "Smooth"};
static const char *const overlay_scales[] = {"Fit 4:3", "Integer"};
static const char *const overlay_themes[] = {"Dark", "Light"};
static RgdsSm64Controls overlay_controls;
static const char *const overlay_bindings[]={"None","N64 A","N64 B","N64 Z","N64 R",
    "N64 L","C Up","C Down","C Left","C Right"};
static const char *const overlay_deadzones[]={"10%","15%","20%","25%","30%"};
static const char *const overlay_rumble_levels[]={"Off","Low","Medium","High"};
enum { OVERLAY_DEFAULTS = 3, OVERLAY_EXIT, OVERLAY_RESET_CONTROLS };
static const RgdsOotRow general_rows[] = {
    {"Menu theme", "Switch between the dark and light Mario red palettes. The layout stays the same.",
     RGDS_OOT_CHOICE, &overlay_theme, overlay_themes, 1, 0},
    {"Fast-forward", "Session-only 2x target: one current pose per 60 Hz game tick, no interpolation, muted audio. Off restores normal timing.",
     RGDS_OOT_SWITCH, &overlay_fast_forward, NULL, 1, 0},
    {"Status panel", "Session-only lower-screen course progress, coins, stars, lives and power. Independent of Performance HUD.",
     RGDS_OOT_SWITCH, &overlay_status, NULL, 1, 0},
    {.label="Restore defaults", .help="Restore all port settings, including controls, rumble and display. Does not erase game saves. Press A twice.",
     .kind=RGDS_OOT_ACTION, .action=OVERLAY_DEFAULTS},
    {.label="Exit", .help="Returns to BananaOS Ports. Save in-game first. Press A twice.",
     .kind=RGDS_OOT_ACTION, .action=OVERLAY_EXIT}
};
#define BIND_ROW(label,index) {label,"Choose the N64 button sent by this physical control. Menu navigation is not remapped.",RGDS_OOT_CHOICE,&overlay_controls.map[index],overlay_bindings,SM64_MAP_COUNT-1,0}
static const RgdsOotRow control_rows[] = {
    BIND_ROW("Physical A",SM64_PAD_A), BIND_ROW("Physical B",SM64_PAD_B),
    BIND_ROW("Physical X",SM64_PAD_X), BIND_ROW("Physical Y",SM64_PAD_Y),
    BIND_ROW("L",SM64_PAD_L), BIND_ROW("R",SM64_PAD_R),
    BIND_ROW("L2",SM64_PAD_L2), BIND_ROW("R2",SM64_PAD_R2),
    BIND_ROW("D-pad Up",SM64_PAD_UP), BIND_ROW("D-pad Down",SM64_PAD_DOWN),
    BIND_ROW("D-pad Left",SM64_PAD_LEFT), BIND_ROW("D-pad Right",SM64_PAD_RIGHT),
    {"Stick deadzone","Left stick movement threshold; the original value is 15%.",
     RGDS_OOT_CHOICE,&overlay_controls.deadzone,overlay_deadzones,SM64_DEADZONE_COUNT-1,0},
    {"Rumble Pak","Uses the original Mario Rumble Pak events. Requires SDL controller vibration support; no effect on unsupported pads.",
     RGDS_OOT_CHOICE,&overlay_controls.rumble,overlay_rumble_levels,SM64_RUMBLE_COUNT-1,0},
    {.label="Restore controls",.help="Reset the original RG DS mapping, deadzone and rumble. Press A twice.",
     .kind=RGDS_OOT_ACTION,.action=OVERLAY_RESET_CONTROLS},
    {.label="START: original pause",.help="START and F+START are reserved; the menu cannot be disabled by remapping."}
};
#undef BIND_ROW
static const RgdsOotRow gfx_rows[] = {
    {"Frame rate", "At 30 FPS the original frames are presented. At 60 FPS intermediate frames make the game look smoother. Both modes run the game at 30 updates per second.",
     RGDS_OOT_CHOICE, &overlay_fps, overlay_rates, 1, 0},
    {"Display filter", "Sharp preserves pixel edges. Smooth blends final picture pixels. Neither mode changes texture sampling inside the game.",
     RGDS_OOT_CHOICE, &overlay_filter, overlay_filters, 1, 0},
    {"Display scale", "Fit fills the largest 4:3 area. Integer keeps output pixels uniform by using whole multiples of the fixed 320x240 game render.",
     RGDS_OOT_CHOICE, &overlay_scale, overlay_scales, 1, 0},
    {.label="Performance HUD", .help="Shows completed swaps and game tick rate, P95/max intervals, CPU/core, RSS, available GPU counters and PCM queue. Logs once per second. Not physical flips or unique frames.",
     .kind=RGDS_OOT_SWITCH, .value=&overlay_hud, .max=1},
    {"Retro filter", "Lightweight single-pass scanlines or CRT RGB mask. Only the game image is filtered. Off uses the normal blit.",
     RGDS_OOT_CHOICE, &overlay_retro, overlay_retro_modes, RGDS_FX_COUNT-1, 0},
    {"Retro strength", "Adjusts scanline and CRT mask intensity when a retro filter is selected. No effect with Off; does not change brightness.",
     RGDS_OOT_CHOICE, &overlay_strength, overlay_strengths, RGDS_FX_STRENGTHS-1, 0}
};
#define OVERLAY_N(a) (sizeof(a)/sizeof((a)[0]))
static RgdsOotTab overlay_tabs[] = {
    {.label="Save",
     .help="Save states unavailable: no snapshot backend is enabled. Use the original in-game save."},
    {.label="Load",
     .help="Save states unavailable: load your ordinary save from the original file select."},
    {.label="General", .rows=general_rows, .count=OVERLAY_N(general_rows)},
    {.label="Controls", .rows=control_rows, .count=OVERLAY_N(control_rows)},
    {.label="Enhance", .help="No gameplay enhancements enabled. The original Mario behavior is unchanged."},
    {.label="Fixes", .help="No optional game fixes are enabled in this build."},
    {.label="Cheats", .help="No cheats are wired to the Mario runtime."},
    {.label="Graphics", .rows=gfx_rows, .count=OVERLAY_N(gfx_rows)}
};
static RgdsOotMenu overlay = {
    .tabs=overlay_tabs, .tab_count=OVERLAY_N(overlay_tabs), .red=true
};

static GLuint overlay_fbo, overlay_texture;
static uint32_t *overlay_bg, *overlay_page;
static uint8_t *overlay_upload;
static bool overlay_enabled, overlay_cached, overlay_failed;

static double overlay_now(void)
{
    return (double)SDL_GetPerformanceCounter() * 1000.0 / (double)SDL_GetPerformanceFrequency();
}

static void overlay_sync(void)
{
    overlay_fps = banana_menu.fps == 60;
    overlay_hud = banana_menu.hud;
    overlay_filter = banana_menu.smooth_scale;
    overlay_scale = banana_menu.integer_scale;
    overlay_retro = banana_menu.retro_mode;
    overlay_strength = banana_menu.retro_strength;
    overlay_fast_forward = banana_fast_forward;
    overlay_status = banana_status_enabled;
    overlay_controls = banana_controls;
    overlay_theme = banana_menu.light_menu;
    overlay.light = overlay_theme;
}

static void overlay_apply(bool reset)
{
    const unsigned old_preferred=banana_menu.preferred_fps;
    const bool old_hud=banana_menu.hud, old_filter=banana_menu.smooth_scale,
        old_scale=banana_menu.integer_scale, old_theme=banana_menu.light_menu;
    const unsigned old_retro=banana_menu.retro_mode, old_strength=banana_menu.retro_strength;
    if (banana_menu.fps_count > 1 && (reset || banana_menu.fps != (overlay_fps ? 60u : 30u)))
        banana_menu.fps = banana_menu.preferred_fps = overlay_fps ? 60 : 30;
    banana_menu.hud = overlay_hud;
    banana_menu.smooth_scale = overlay_filter;
    banana_menu.integer_scale = overlay_scale;
    banana_menu.retro_mode = (unsigned)overlay_retro;
    banana_menu.retro_strength = (unsigned)overlay_strength;
    banana_menu.light_menu = overlay.light = overlay_theme;
    if (banana_fast_forward != (bool)overlay_fast_forward ||
        banana_status_enabled != (bool)overlay_status)
        banana_status_dirty = true;
    banana_fast_forward = overlay_fast_forward != 0;
    banana_status_enabled = overlay_status != 0;
    if (rgds_sm64_controls_valid(&overlay_controls) &&
        memcmp(&banana_controls,&overlay_controls,sizeof banana_controls)!=0) {
        banana_controls=overlay_controls;
        if(!rgds_sm64_controls_store(&banana_controls,"rgds-sm64-controls.cfg"))
            fputs("[rgds-controls] could not persist controls\n",stderr);
    }
    if ((old_preferred!=banana_menu.preferred_fps || old_hud!=banana_menu.hud ||
         old_filter!=banana_menu.smooth_scale || old_scale!=banana_menu.integer_scale ||
         old_theme!=banana_menu.light_menu || old_retro!=banana_menu.retro_mode ||
         old_strength!=banana_menu.retro_strength) && !rgds_menu_store(&banana_menu))
        fputs("[rgds-menu] could not persist port settings\n", stderr);
}

static void overlay_input(uint16_t pressed)
{
    static const struct { uint16_t bit; enum RgdsOotKey key; } keys[] = {
        {RGDS_UP, RGDS_OOT_UP}, {RGDS_DOWN, RGDS_OOT_DOWN},
        {RGDS_LEFT, RGDS_OOT_LEFT}, {RGDS_RIGHT, RGDS_OOT_RIGHT},
        {RGDS_TAB_PREV, RGDS_OOT_PREV}, {RGDS_TAB_NEXT, RGDS_OOT_NEXT},
        {RGDS_OK, RGDS_OOT_OK}
    };
    const double now = overlay_now();
    for (unsigned i = 0; i < OVERLAY_N(keys); ++i) if (pressed & keys[i].bit) {
        const int result = rgds_oot_skin_key(&overlay, keys[i].key, now);
        if (result == OVERLAY_EXIT) exit(0);
        if (result == OVERLAY_DEFAULTS) {
            overlay_fps = banana_menu.smooth_fps == 60;
            overlay_hud = overlay_filter = overlay_scale = overlay_theme = overlay_retro = 0;
            overlay_strength = 1;
            overlay_fast_forward = 0;
            overlay_status = 1;
        }
        if (result == OVERLAY_RESET_CONTROLS || result == OVERLAY_DEFAULTS)
            rgds_sm64_controls_defaults(&overlay_controls);
        if (result == RGDS_OOT_CHANGED || result == OVERLAY_DEFAULTS ||
            result == OVERLAY_RESET_CONTROLS)
            overlay_apply(result==OVERLAY_DEFAULTS);
        break;
    }
}

/* Same 350 ms initial delay and 70 ms repeat as the donor D-pad.
 * Buttons already held when opening cannot start repeating. */
static double overlay_repeat_at[RGDS_MENU_SOURCES][4];
static const uint16_t overlay_directions[] = {RGDS_UP, RGDS_DOWN, RGDS_LEFT, RGDS_RIGHT};

static void overlay_snapshot(unsigned source, uint16_t pressed, uint16_t held)
{
    const double now = overlay_now();
    for (unsigned i = 0; i < OVERLAY_N(overlay_directions); ++i) {
        const uint16_t direction = overlay_directions[i];
        if (!(held & direction) || (held & RGDS_F))
            overlay_repeat_at[source][i] = 0;
        else if (pressed & direction)
            overlay_repeat_at[source][i] = now + 350.0;
    }
    if (!(held & RGDS_F)) {
        /* Independent physical trigger latches, same tab actions in the UI. */
        if(pressed&RGDS_AUX_L2)pressed|=RGDS_TAB_PREV;
        if(pressed&RGDS_AUX_R2)pressed|=RGDS_TAB_NEXT;
        overlay_input(pressed);
    }
}

static void overlay_repeat(void)
{
    const double now = overlay_now();
    for (unsigned source = 0; source < RGDS_MENU_SOURCES; ++source)
        for (unsigned i = 0; i < OVERLAY_N(overlay_directions); ++i) {
            double *deadline = &overlay_repeat_at[source][i];
            if (*deadline > 0 && *deadline <= now) {
                *deadline = now + 70.0;
                overlay_input(overlay_directions[i]);
                return;
            }
        }
}

static void overlay_release_gl(void)
{
    glDeleteFramebuffers(1, &overlay_fbo);
    glDeleteTextures(1, &overlay_texture);
    overlay_fbo = overlay_texture = 0;
    free(overlay_bg); free(overlay_page); free(overlay_upload);
    overlay_bg = overlay_page = NULL;
    overlay_upload = NULL;
}

static bool overlay_allocate(void)
{
    if (overlay_fbo) return true;
    overlay_bg = malloc((size_t)RGDS_OOT_W * RGDS_OOT_H * sizeof *overlay_bg);
    overlay_page = malloc((size_t)RGDS_OOT_W * RGDS_OOT_H * sizeof *overlay_page);
    overlay_upload = malloc((size_t)RGDS_OOT_W * RGDS_OOT_H * 4);
    if (!overlay_bg || !overlay_page || !overlay_upload) {
        overlay_release_gl();
        return false;
    }
    GLint previous_texture;
    glGetIntegerv(GL_TEXTURE_BINDING_2D, &previous_texture);
    glGenTextures(1, &overlay_texture);
    glBindTexture(GL_TEXTURE_2D, overlay_texture);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, RGDS_OOT_W, RGDS_OOT_H, 0,
                 GL_RGBA, GL_UNSIGNED_BYTE, NULL);
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_NEAREST);
    glBindTexture(GL_TEXTURE_2D, previous_texture);
    glGenFramebuffers(1, &overlay_fbo);
    glBindFramebuffer(GL_FRAMEBUFFER, overlay_fbo);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, overlay_texture, 0);
    const bool ok = glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE;
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    if (!ok) overlay_release_gl();
    return ok;
}

static bool overlay_capture(void)
{
    if (!overlay_allocate()) return false;
    glBindFramebuffer(GL_READ_FRAMEBUFFER, banana_fbo);
    glReadPixels(0, 0, SM64_W, SM64_H, GL_RGBA, GL_UNSIGNED_BYTE, overlay_upload);
    glBindFramebuffer(GL_READ_FRAMEBUFFER, 0);
    if (glGetError() != GL_NO_ERROR) return false;
    /* 320x240 -> 640x480; donor background dims to one quarter intensity.
     * One readback at opening, never a readback per frame. */
    for (int y = 0; y < RGDS_OOT_H; ++y)
        for (int x = 0; x < RGDS_OOT_W; ++x) {
            const int sy = SM64_H - 1 - y / 2, sx = x / 2;
            const uint8_t *p = overlay_upload + ((size_t)sy * SM64_W + sx) * 4;
            overlay_bg[(size_t)y * RGDS_OOT_W + x] =
                ((uint32_t)(p[0] >> 2) << 16) | ((uint32_t)(p[1] >> 2) << 8) | (p[2] >> 2);
        }
    return true;
}

static void overlay_present(int width, int height, bool top)
{
    const int h = banana_stack ? height / 2 : height;
    const int w = (int64_t)width * RGDS_OOT_H > (int64_t)h * RGDS_OOT_W
        ? (int)((int64_t)h * RGDS_OOT_W / RGDS_OOT_H) : width;
    const int ih = (int)((int64_t)w * RGDS_OOT_H / RGDS_OOT_W);
    if (w < 1 || ih < 1) return;
    const double now = overlay_now();
    if (!overlay_cached || rgds_oot_skin_dirty(&overlay, now)) {
        memcpy(overlay_page, overlay_bg, (size_t)RGDS_OOT_W * RGDS_OOT_H * 4);
        rgds_oot_skin_draw(&overlay, overlay_page, now);
        for (int y = 0; y < RGDS_OOT_H; ++y) {
            uint8_t *out = overlay_upload + (size_t)(RGDS_OOT_H - 1 - y) * RGDS_OOT_W * 4;
            for (int x = 0; x < RGDS_OOT_W; ++x, out += 4) {
                const uint32_t p = overlay_page[(size_t)y * RGDS_OOT_W + x];
                out[0] = p >> 16; out[1] = p >> 8; out[2] = p; out[3] = 255;
            }
        }
        GLint previous_texture;
        glGetIntegerv(GL_TEXTURE_BINDING_2D, &previous_texture);
        glBindTexture(GL_TEXTURE_2D, overlay_texture);
        glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, RGDS_OOT_W, RGDS_OOT_H,
                        GL_RGBA, GL_UNSIGNED_BYTE, overlay_upload);
        glBindTexture(GL_TEXTURE_2D, previous_texture);
        overlay_cached = true;
    }
    const int x = (width - w) / 2, y = (top && banana_stack ? h : 0) + (h - ih) / 2;
    const GLboolean scissor = glIsEnabled(GL_SCISSOR_TEST);
    glDisable(GL_SCISSOR_TEST);
    glBindFramebuffer(GL_READ_FRAMEBUFFER, overlay_fbo);
    glBlitFramebuffer(0, 0, RGDS_OOT_W, RGDS_OOT_H, x, y, x + w, y + ih,
                      GL_COLOR_BUFFER_BIT, GL_LINEAR);
    glBindFramebuffer(GL_READ_FRAMEBUFFER, 0);
    if (scissor) glEnable(GL_SCISSOR_TEST);
}
