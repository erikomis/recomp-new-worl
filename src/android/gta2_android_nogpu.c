/*
 * gta2_android_nogpu.c - GTA2 on Android (docs/android.md), stage 0: the 51
 * symbols the Mac's .m files (Metal) give its C side, with what the Mac does
 * when there is no Metal device, or with the 3D view off - 50 of them since
 * stage 2, whose gta2_present_vk.c starts Direct3D on Vulkan
 * (hle_d3d_metal_enable; tools/android/check_gpu_symbols.py keeps each of
 * the 51 defined once).
 *
 * The Mac target links gta2_metal_present.m, gta2_present_hle.m,
 * gta2_view3d*.m and win32hle's d3d_metal.m; the Android build leaves all of
 * them out (cmake/Gta2Android.cmake). Direct3D is drawn by Vulkan
 * (d3d_vulkan.c) or win32hle's software rasteriser, frames come down to
 * memory and SDL shows them. So:
 *   - the GTA2 extensions of Direct3D on the GPU keep the Mac's initial
 *     values: its hooks and switches are d3d_metal.m's, the per-pixel lights
 *     are never turned on, and the lazy-lock fault handler has no guarded
 *     pixels;
 *   - the presenter does not start; a picture effect asked for (anything but
 *     off or Classic) is refused with a line saying so, once per setting,
 *     and never reported as applied; names parse as on the Mac;
 *   - the 3D view stays off: F9 and a wanted 3D view say so once, and every
 *     hook the lift calls returns at once, as each does on the Mac with the
 *     view off.
 * Later stages replace parts of this file with Vulkan (Direct3D's extensions
 * and the presenter in stage 2, the 3D view in stage 3, the presenter's
 * effects in stage 4).
 */
#include <stdint.h>
#include <stdio.h>
#include <strings.h>
#include "d3d_gpu.h"
#include "gta2_hle_extensions.h"
#include "gta2_metal_present.h"
#include "gta2_view3d.h"
#include "gta2_view3d_cars.h"
#include "gta2_view3d_fx.h"
#include "gta2_view3d_marks.h"
#include "gta2_view3d_night.h"
#include "gta2_view3d_peds.h"
#include "gta2_view3d_props.h"
#include "gta2_view3d_rain.h"
#include "gta2_view3d_sky.h"

/* Called by the lift (tools/patch_gen_gta2.py) with no header of their own. */
void gta2_world_drawn(void);
int gta2_view3d_offscreen_kept(void);

/* ---- Direct3D on the GPU: win32hle's d3d_metal.m, GTA2 build ---- */

/* The hooks gta2_main.c sets and the switches it and gta2_lighting.c read, at
 * d3d_metal.m's initial values. d3d_vulkan.c calls the texture and free hooks
 * as d3d_metal.m does; hle_metal_pixel_lights stays 0, so gta2_lighting.c
 * keeps d3ddll's corner lighting, as with the per-pixel lights off on the Mac. */
int (*hle_metal_texture_hook)(struct surf *s, int *w, int *h, const uint32_t **argb, const uint8_t **keyed);
void (*hle_metal_free_hook)(struct surf *s);
int hle_metal_lazy_locks;
int hle_metal_pixel_lights;
int hle_metal_wait_latest = 1;

/* No pixels are ever guarded (d3d_vulkan.c sets no lock hook; its lazy locks come later in stage 2):
 * the fault is not ours. */
int hle_metal_fault(void *addr) {
    (void)addr;
    return 0;
}
/* Per-pixel lights: only called while hle_metal_pixel_lights, which no setter here turns on. */
void hle_metal_lights(int n, const float (*l)[12], float ambient) {
    (void)n, (void)l, (void)ambient;
}
void hle_metal_lit_prim(int n, const float (*xy)[2], const float (*wp)[3], const float (*base)[3], const uint32_t mask[2]) {
    (void)n, (void)xy, (void)wp, (void)base, (void)mask;
}

/* ---- the presenter: gta2_present_hle.m ---- */

static void needs_gpu(int *told, const char *effect, const char *name) {
    if (*told) return;
    *told = 1;
    fprintf(stderr, "[present] %s%s%s needs the GPU presenter (Android stage 4): not applied\n", effect, name ? " " : "",
            name ? name : "");
}

/* Frames stay in memory, where SDL shows them: gta2_main.c says so ("frames through memory"). */
int gta2_present_start(void (*capture)(const uint8_t *px, int w, int h, int pitch, int bpp), uint32_t interval_ms) {
    (void)capture, (void)interval_ms;
    return -1;
}
/* The activity is fullscreen with no cutout area. */
int gta2_display_top_inset(void) { return 0; }
int gta2_present_direct(void) { return 0; }
/* The world's end: with no presenter and no 3D view there is nothing to draw into it. */
void gta2_world_drawn(void) {}

static const char *const k_presets[] = { "classic", "enhanced", "remastered" };
int gta2_present_preset_of(const char *name) {
    for (int i = 0; name && i < 3; i++) if (!strcasecmp(name, k_presets[i])) return i;
    return -1;
}
void gta2_present_preset(int preset) {
    static int set = -1, told;
    if (preset < 0 || preset > 2 || preset == set) return;   /* the pump asks every frame: only a change */
    set = preset;
    if (preset) needs_gpu(&told, "picture", k_presets[preset]);
}
void gta2_present_aa(int mode) {
    static int told;
    static const char *const names[] = { "off", "FXAA", "SMAA 1x" };
    if (mode > 0 && mode <= 2) needs_gpu(&told, "anti-aliasing", names[mode]);
}
void gta2_present_bloom(float strength, float threshold) {
    static int told;
    (void)threshold;
    if (strength > 0) needs_gpu(&told, "bloom", NULL);
}
void gta2_present_lighting(int pixel) {
    static int told;
    if (pixel) needs_gpu(&told, "per-pixel lighting", NULL);
}
void gta2_present_shadows(int soft) {
    static int told;
    if (soft) needs_gpu(&told, "soft shadows", NULL);
}
void gta2_present_aniso(int taps) {
    static int told;
    if (taps >= 2 && taps <= 16) needs_gpu(&told, "anisotropic filtering", NULL);
}
void gta2_present_ao(float strength, float radius) {
    static int told;
    (void)radius;
    if (strength > 0) needs_gpu(&told, "ambient occlusion", NULL);
}
int gta2_present_load_lut(const char *path, float strength) {
    (void)strength;
    fprintf(stderr, "[present] LUT %s needs the GPU presenter (Android stage 4): not applied\n", path ? path : "");
    return -1;
}

static const char *const k_scalers[] = { "off", "lanczos", "metalfx" };
int gta2_present_scaler_of(const char *name) {
    for (int i = 0; name && i < 3; i++) if (!strcasecmp(name, k_scalers[i])) return i;
    return -1;
}
/* The mode in effect: 0, SDL scales the frames. */
int gta2_present_scaler(int mode) {
    static int told;
    if (mode > 0 && mode <= 2) needs_gpu(&told, "scaler", k_scalers[mode]);
    return 0;
}
/* Nothing resampled, so nothing to report. */
void gta2_present_scale_report(void) {}

/* ---- the 3D view: gta2_view3d*.m ---- */

static void view3d_off(void) {
    static int told;
    if (told) return;
    told = 1;
    fprintf(stderr, "[3d] the 3D view needs Vulkan (Android stage 3): off in this build\n");
}

/* F9 (gta2_main.c's request, a key script): the view stays off, g_gta2_3d_want unchanged. */
void gta2_view3d_toggle(void) { view3d_off(); }

/* The lift's hooks, each as on the Mac with the view off: no frame is on, no hook installed, nothing captured. */
void gta2_view3d_draw_begin(void) {}
void gta2_view3d_draw_end(void) {}
void gta2_view3d_sprite(uint32_t spr) { (void)spr; }
void gta2_view3d_sprite_end(void) {}
void gta2_view3d_arrows_begin(void) {}
void gta2_view3d_arrow_one(uint32_t arrow) { (void)arrow; }
void gta2_view3d_arrows_end(void) {}
int gta2_view3d_offscreen_kept(void) { return 0; }
int gta2_view3d_drawn(void) { return 0; }
int gta2_view3d_cam_yaw(float *yaw) {
    (void)yaw;
    return 0;
}
/* No sprite parts are kept. */
void gta2_view3d_forget(struct surf *s) { (void)s; }
void gta2_view3d_shutdown(void) {}

/* The GTA III caches are read only for a wanted 3D view, which this build cannot draw. */
void gta2_view3d_cars_start(void) { if (g_gta2_3d_want) view3d_off(); }
void gta2_view3d_peds_start(void) { if (g_gta2_3d_want) view3d_off(); }
void gta2_view3d_props_start(void) { if (g_gta2_3d_want) view3d_off(); }
void gta2_view3d_marks_start(void) { if (g_gta2_3d_want) view3d_off(); }
void gta2_view3d_sky_start(void) { if (g_gta2_3d_want) view3d_off(); }
/* Nothing was opened or made, so nothing to free. */
void gta2_view3d_cars_exit(void) {}
void gta2_view3d_peds_exit(void) {}
void gta2_view3d_props_stop(void) {}
void gta2_view3d_marks_exit(void) {}
void gta2_view3d_sky_exit(void) {}
void gta2_view3d_fx_exit(void) {}
void gta2_view3d_night_exit(void) {}
void gta2_view3d_rain_exit(void) {}
