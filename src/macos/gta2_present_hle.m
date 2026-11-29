/*
 * gta2_present_hle.m - GTA2's frames presented from the GPU.
 *
 * With Direct3D on Metal, each flip used to pack the new front into memory
 * (a compute pass, a copy to shared memory), have the CPU apply the gamma,
 * and upload it to SDL again. Here the flip copies the front into a ring
 * texture (d3d_metal.m, hle_metal_direct) and screen.c hands this hook a
 * Metal encoder aimed at its own SDL texture, which the shader of
 * gta2_metal_present.m fills. The rest of the presenter (scaling, the bars,
 * crt, the F10 menu, pacing) is unchanged.
 *
 * Only when SDL renders with Metal on the device Direct3D draws on; and not
 * with GTA2_PRESENT_READBACK, kept for comparisons. Built without ARC.
 */
#import <Metal/Metal.h>
#import <QuartzCore/CAMetalLayer.h>
#import <AppKit/AppKit.h>
#include <SDL2/SDL.h>
#include <stdio.h>
#include <stdlib.h>
#include <strings.h>
#include "win32hle.h"
#include "gta2_hle_extensions.h"
#include "gta2_gamma.h"
#include "gta2_metal_present.h"

static int g_on;
static void (*g_capture)(const uint8_t *px, int w, int h, int pitch, int bpp);
static uint32_t g_interval, g_last_capture;
static int g_captured_once;
static id<MTLCommandQueue> g_cap_q;
static id<MTLTexture> g_cap_tex;
static uint8_t *g_cap_px;

static void fall_back(const char *why) {
    if (!g_on) return;
    g_on = 0, hle_metal_direct = 0, hle_screen_gpu_hook = NULL;
    fprintf(stderr, "[present] frames come down to memory again: %s\n", why);
}

/* A validation capture: the same draw into a texture of ours, read back.
 * Only every interval_ms, so normal frames never wait for the GPU. */
static void capture(id<MTLTexture> frame, int w, int h, const uint32_t bits[3], const uint8_t lut[3][256]) {
    id<MTLDevice> dev = frame.device;
    if (!g_cap_q) g_cap_q = [dev newCommandQueue];
    if (!g_cap_tex || (int)g_cap_tex.width != w || (int)g_cap_tex.height != h) {
        [g_cap_tex release];
        MTLTextureDescriptor *d = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatBGRA8Unorm
                                                                                     width:(NSUInteger)w height:(NSUInteger)h mipmapped:NO];
        d.usage = MTLTextureUsageRenderTarget, d.storageMode = MTLStorageModeShared;
        g_cap_tex = [dev newTextureWithDescriptor:d];
        free(g_cap_px);
        g_cap_px = (uint8_t *)malloc((size_t)w * (size_t)h * 4);
    }
    if (!g_cap_q || !g_cap_tex || !g_cap_px) return;
    MTLRenderPassDescriptor *pd = [MTLRenderPassDescriptor renderPassDescriptor];
    pd.colorAttachments[0].texture = g_cap_tex;
    pd.colorAttachments[0].loadAction = MTLLoadActionDontCare;
    pd.colorAttachments[0].storeAction = MTLStoreActionStore;
    id<MTLCommandBuffer> c = [g_cap_q commandBuffer];
    id<MTLRenderCommandEncoder> e = [c renderCommandEncoderWithDescriptor:pd];
    int ok = gta2_metal_present_encode(e, frame, w, h, bits, lut) == 0;
    [e endEncoding];
    [c commit];
    [c waitUntilCompleted];
    if (!ok || c.status != MTLCommandBufferStatusCompleted) return;
    [g_cap_tex getBytes:g_cap_px bytesPerRow:(NSUInteger)w * 4 fromRegion:MTLRegionMake2D(0, 0, (NSUInteger)w, (NSUInteger)h)
            mipmapLevel:0];
    g_capture(g_cap_px, w, h, w * 4, 32);                /* BGRA in memory: XRGB8888 */
}

/* With the scaler on, the frame is taken when screen.c asks for the target's
 * size (its resampled texture decides it), and drawn by the next gpu_hook. */
static id<MTLTexture> g_taken;
static int g_taken_w, g_taken_h;
static uint32_t g_taken_bits[4];
static uint64_t g_sc_shown, g_sc_unscaled;
static int size_hook(int w, int h, int dw, int dh, int *tw, int *th) {
    int fw = 0, fh = 0;
    uint32_t bits[4];
    g_taken = nil;
    if (!g_on || !gta2_metal_present_scaler_on()) { gta2_metal_present_scale_to(0, 0); return 0; }
    gta2_metal_present_scale_to(dw, dh);                 /* the next flips' frames are made at this size */
    id<MTLTexture> t = (id<MTLTexture>)hle_metal_frame(1, &fw, &fh, bits);
    if (!t || fw != w || fh != h) return 0;
    id<MTLTexture> s = (id<MTLTexture>)gta2_metal_present_scaled(t, dw, dh);
    g_taken = s ? s : t, g_taken_w = s ? dw : fw, g_taken_h = s ? dh : fh;
    memcpy(g_taken_bits, bits, sizeof bits);
    if (s) g_taken_bits[0] = g_taken_bits[1] = g_taken_bits[2] = 8, g_sc_shown++;   /* stored as 8-bit channels */
    else if (dw != w || dh != h) g_sc_unscaled++;       /* the first frames at a new size, until the flips catch up */
    *tw = g_taken_w, *th = g_taken_h;
    return 1;
}

static int gpu_hook(void *encoder, int w, int h) {
    int fw = 0, fh = 0;
    uint32_t bits[4];
    if (!g_on) return 0;
    if (!encoder) {
        g_taken = nil;
        if (w <= 0 || h <= 0) { fall_back("the SDL renderer gave no Metal encoder"); return 0; }
        return hle_metal_frame(0, &fw, &fh, bits) && fw == w && fh == h;
    }
    @autoreleasepool {
        id<MTLTexture> t;
        if (g_taken) {                                   /* taken by size_hook */
            t = g_taken, fw = g_taken_w, fh = g_taken_h, memcpy(bits, g_taken_bits, sizeof bits);
            g_taken = nil;
        } else {
            t = (id<MTLTexture>)hle_metal_frame(1, &fw, &fh, bits);
        }
        if (!t || fw != w || fh != h) return 0;
        uint8_t lut[3][256];
        gta2_gamma_table(gta2_gamma_current(), lut);
        if (gta2_metal_present_encode(encoder, t, w, h, bits, lut) != 0) {
            fall_back("the frame could not be drawn");
            return 0;
        }
        uint32_t now = hle_ticks_ms();
        extern int gta2_replay_shot_wanted(void);       /* GTA2_TICK_SHOTS: this frame, whatever the interval */
        if (g_capture && (!g_captured_once || now - g_last_capture >= g_interval || gta2_replay_shot_wanted())) {
            g_captured_once = 1, g_last_capture = now;
            capture(t, w, h, bits, lut);
        }
    }
    return 1;
}

/* Each flip's frame, on the GPU: its bloom, in the command buffer that copies it. */
static void flip_hook(void *cmdbuf, void *frame, int slot, const uint32_t bits[4]) {
    static int told, told_sc;
    if (gta2_metal_present_bloom_frame(cmdbuf, frame, slot, bits) != 0 && !told) {
        told = 1;
        fprintf(stderr, "[present] bloom: a frame's levels could not be made; shown without it\n");
    }
    if (gta2_metal_present_scale_frame(cmdbuf, frame, slot, bits) != 0 && !told_sc) {
        told_sc = 1;
        fprintf(stderr, "[present] scaler: a frame could not be resampled; shown as SDL scales it\n");
    }
}

/* The world is drawn and the HUD comes next (patch_gen_gta2.py, in
 * sub_0045A5A0 before sub_004CA440): SMAA on the world, in place, so the HUD
 * drawn over it keeps its pixels; then bloom's bright parts, of the world alone. */
static void world_cb(void *cmdbuf, void *color, const uint32_t bits[4]) {
    static int told, told_aa, told_ao;
    float block_px = 0;
    void *dist = hle_metal_world_dist(&block_px);
    if (gta2_metal_present_ao_world(cmdbuf, color, dist, block_px) != 0 && !told_ao) {
        told_ao = 1;
        fprintf(stderr, "[present] ambient occlusion: the world's could not be made; shown without it\n");
    }
    if (gta2_metal_present_aa_world(cmdbuf, color) != 0 && !told_aa) {
        told_aa = 1;
        fprintf(stderr, "[present] SMAA: the world could not be anti-aliased; shown without it\n");
    }
    if (gta2_metal_present_bloom_world(cmdbuf, color, bits) != 0 && !told) {
        told = 1;
        fprintf(stderr, "[present] bloom: the world's bright parts could not be made; shown without it\n");
    }
}
void gta2_world_drawn(void) {
    if (g_on && (gta2_metal_present_bloom_on() || gta2_metal_present_smaa_on() || gta2_metal_present_ao_on()))
        hle_metal_at_target(world_cb);
}

int gta2_present_direct(void) { return g_on; }
static void picture_reapply(void);
static void picture_apply(void);

/* The scaler (--scaler, F10's Resampling). */
static const char *const k_scalers[] = { "off", "lanczos", "metalfx" };
static int g_scaler_want, g_scaler_applied = -1;
int gta2_present_scaler_of(const char *name) {
    for (int i = 0; name && i < 3; i++) if (!strcasecmp(name, k_scalers[i])) return i;
    return -1;
}
const char *gta2_present_scaler_name(int mode) { return mode >= 0 && mode < 3 ? k_scalers[mode] : "off"; }
int gta2_present_scaler(int mode) {
    if (mode < 0 || mode > 2) mode = 0;
    g_scaler_want = mode;
    if (!g_on) return mode;                              /* applied when the presentation starts, if it is direct */
    if (mode == g_scaler_applied) return gta2_metal_present_scaler_on();
    g_scaler_applied = mode;
    int got = gta2_metal_present_scaler(mode);
    hle_screen_filter_refresh();
    fprintf(stderr, "[present] scaler: %s%s\n", k_scalers[got],
            got != mode ? " (MetalFX is not supported on this GPU)" : "");
    return got;
}
void gta2_present_scale_report(void) {
    float block_px = 0;
    hle_metal_world_dist(&block_px);
    if (g_on) gta2_metal_present_ao_report(block_px);
    if (!g_on || !gta2_metal_present_scaler_on()) return;
    gta2_metal_present_scale_report();
    fprintf(stderr, "[present] scaler: %llu frames shown resampled, %llu at their own size while the flips caught up\n",
            (unsigned long long)g_sc_shown, (unsigned long long)g_sc_unscaled);
}

int gta2_present_start(void (*cap)(const uint8_t *px, int w, int h, int pitch, int bpp), uint32_t interval_ms) {
    id<MTLDevice> dev = (id<MTLDevice>)hle_metal_device();
    if (getenv("GTA2_PRESENT_READBACK")) {
        fprintf(stderr, "[present] frames through memory (GTA2_PRESENT_READBACK)\n");
        return 0;
    }
    if (!dev) return 0;                                  /* software Direct3D: the frames are in memory */
    SDL_Window *win = hle_screen_sdl_window();
    SDL_Renderer *ren = win ? SDL_GetRenderer(win) : NULL;
    if (!ren) return 0;                                  /* headless */
    CAMetalLayer *layer = (CAMetalLayer *)SDL_RenderGetMetalLayer(ren);
    if (!layer) {
        fprintf(stderr, "[present] the SDL renderer is not Metal: frames through memory\n");
        return 0;
    }
    if (layer.device != dev) {
        fprintf(stderr, "[present] SDL draws on %s, Direct3D on %s: frames through memory\n",
                layer.device.name.UTF8String, dev.name.UTF8String);
        return 0;
    }
    if (gta2_metal_present_init(dev) != 0) return -1;
    int lag = (int)layer.maximumDrawableCount;
    hle_metal_direct_lag(lag);
    g_capture = cap, g_interval = interval_ms;
    hle_screen_gpu_hook = gpu_hook;
    hle_screen_gpu_size_hook = size_hook;
    hle_metal_flip_hook = flip_hook;
    hle_metal_direct = 1, g_on = 1;
    if (g_scaler_want) gta2_present_scaler(g_scaler_want);   /* --scaler, given before the device was there */
    picture_reapply();                                   /* SMAA, chosen before the device was there */
    picture_apply();                                     /* ambient occlusion needs g_on */
    fprintf(stderr, "[present] frames stay on the GPU: drawn into SDL's Metal frame (%d drawables)\n", lag);
    return 0;
}

/* The main display's top safe-area inset in points: a notched MacBook's
 * full screen sits below the camera housing, so its height is this less. */
int gta2_display_top_inset(void) {
    @autoreleasepool {
        NSScreen *s = [NSScreen mainScreen];
        if (@available(macOS 12.0, *)) return s ? (int)s.safeAreaInsets.top : 0;
        return 0;
    }
}

/* The picture presets (--preset, F10's Picture). Effects need the direct
 * presentation (they are drawn with the frame); through memory, or with
 * software Direct3D, the picture stays as the original. */
static const struct { const char *name; float fx[5], bloom[2]; } k_presets[] = {
    { "classic",    { 0, 0, 0, 0, 0 }, { 0, 0 } },                         /* the original picture, exactly */
    { "enhanced",   { 0.35f, 0.04f, 0, 0.15f, 0 }, { 0, 0 } },              /* a light sharpen, a touch of contrast and vibrance */
    { "remastered", { 0.5f, 0.08f, 0.05f, 0.25f, 0.2f }, { 0.5f, 0.75f } }, /* more of each, a soft vignette, and bloom */
};
static int g_preset = -1;
int gta2_present_preset_of(const char *name) {
    for (int i = 0; name && i < 3; i++) if (!strcasecmp(name, k_presets[i].name)) return i;
    return -1;
}
const char *gta2_present_preset_name(int preset) { return preset >= 0 && preset < 3 ? k_presets[preset].name : "classic"; }
static int g_aa = -1;                                /* 1 FXAA, 2 SMAA, on top of any preset */
static float g_bloom_set[2] = { -1, -1 };           /* --bloom, over the preset's; -1: the preset's */
static int g_lighting_set = -1;                     /* --lighting, over the preset's (Enhanced and Remastered: per pixel) */
static int g_shadows_set = -1;                      /* --shadows, over the preset's (Remastered: soft) */
static float g_ao_set[2] = { -1, -1 };              /* --ao, over the preset's */
static int g_aniso_set = -1;                        /* --aniso, over the preset's */
#define SOFT_SHADOW_TEXELS 1.5f
static void picture_apply(void) {
    float fx[6] = { 0 }, bl[2] = { 0, 0.75f };
    if (g_preset >= 0) memcpy(fx, k_presets[g_preset].fx, sizeof k_presets[g_preset].fx);
    if (g_preset >= 0 && k_presets[g_preset].bloom[0] > 0) memcpy(bl, k_presets[g_preset].bloom, sizeof bl);
    if (g_bloom_set[0] >= 0) bl[0] = g_bloom_set[0];
    if (g_bloom_set[1] >= 0) bl[1] = g_bloom_set[1];
    fx[5] = g_aa == 1 ? 1.0f : 0.0f;
    gta2_metal_present_picture(fx);
    if (gta2_metal_present_smaa(g_aa == 2) != (g_aa == 2) && g_on) {
        fprintf(stderr, "[present] SMAA could not be made: anti-aliasing off\n");
        g_aa = 0;
    }
    gta2_metal_present_bloom(bl[0], bl[1]);
    /* Per-pixel lighting is drawn by Direct3D on the GPU (d3d_metal.m); with
     * software Direct3D nothing draws it and d3ddll's corner lighting stays. */
    hle_metal_pixel_lights = g_lighting_set >= 0 ? g_lighting_set : g_preset > 0;
    /* Soft shadows, drawn by Direct3D on the GPU too: software Direct3D keeps the original edge. */
    hle_metal_shadows((g_shadows_set >= 0 ? g_shadows_set : g_preset == 2) ? SOFT_SHADOW_TEXELS : 0);
    /* Anisotropic filtering: Direct3D on the GPU; software Direct3D samples as before. */
    hle_metal_aniso(g_aniso_set > 0 ? g_aniso_set : 0);   /* opt-in: no preset turns it on */
    /* Ambient occlusion: Direct3D keeps the distances only while it is on. */
    float ao[2] = { g_preset == 2 ? 0.6f : 0, 0.75f };
    if (g_ao_set[0] >= 0) ao[0] = g_ao_set[0];
    if (g_ao_set[1] >= 0) ao[1] = g_ao_set[1];
    gta2_metal_present_ao(ao[0], ao[1]);
    hle_metal_ao(g_on && ao[0] > 0);
    hle_screen_filter_refresh();                         /* shown again with it */
}
void gta2_present_preset(int preset) {
    if (preset < 0 || preset > 2 || preset == g_preset) return;
    g_preset = preset;
    picture_apply();
    const float *f = k_presets[preset].fx;
    fprintf(stderr, "[present] picture %s: sharpen %.2f, contrast %+.2f, saturation %+.2f, vibrance %+.2f, vignette %.2f%s\n",
            k_presets[preset].name, f[0], f[1], f[2], f[3], f[4],
            preset && !g_on ? " (frames through memory: shown without effects)" : "");
}
void gta2_present_bloom(float strength, float threshold) {
    g_bloom_set[0] = strength, g_bloom_set[1] = threshold;
    picture_apply();
    fprintf(stderr, "[present] bloom: %s%.2f over %.2f%s\n", strength < 0 ? "the preset's, " : "",
            strength < 0 ? 0 : strength, threshold < 0 ? 0.75f : threshold,
            g_on ? "" : " (frames through memory: shown without it)");
}
void gta2_present_lighting(int pixel) {
    g_lighting_set = pixel != 0;
    picture_apply();
    fprintf(stderr, "[present] lighting: %s%s\n", pixel ? "per pixel" : "at the corners (d3ddll's)",
            pixel && getenv("GTA2_SOFTWARE_D3D") ? " (software Direct3D: at the corners)" : "");
}
static void picture_reapply(void) { if (g_aa == 2) picture_apply(); }
void gta2_present_ao(float strength, float radius) {
    g_ao_set[0] = strength, g_ao_set[1] = radius;
    picture_apply();
    fprintf(stderr, "[present] ambient occlusion: %s%.2f over %.2f blocks%s\n", strength < 0 ? "the preset's, " : "",
            strength < 0 ? 0 : strength, radius < 0 ? 0.75f : radius, g_on ? "" : " (frames through memory: none)");
}
void gta2_present_aniso(int taps) {
    g_aniso_set = taps >= 2 && taps <= 16 ? taps : 0;
    picture_apply();
    fprintf(stderr, "[present] anisotropic filtering: %s\n", g_aniso_set ? "on" : "off");
    if (g_aniso_set) fprintf(stderr, "[present]   up to %d taps along a pixel's longer extent in a texture\n", g_aniso_set);
}
void gta2_present_shadows(int soft) {
    g_shadows_set = soft != 0;
    picture_apply();
    fprintf(stderr, "[present] shadows: %s%s\n", soft ? "soft (a penumbra inside the original edge)" : "original",
            soft && getenv("GTA2_SOFTWARE_D3D") ? " (software Direct3D: original)" : "");
}
void gta2_present_aa(int mode) {
    if (mode < 0 || mode > 2) mode = 0;
    if (mode == g_aa) return;
    g_aa = mode;
    picture_apply();
    static const char *const names[] = { "off", "FXAA", "SMAA 1x" };
    fprintf(stderr, "[present] anti-aliasing: %s%s\n", names[g_aa],
            g_aa && !g_on ? " (frames through memory: shown without it)" : "");
}

/* A .cube 3D LUT (Adobe/Resolve text form: LUT_3D_SIZE n, then n^3 lines of
 * r g b in 0..1, red fastest). Strength 0..1. 0, or -1 with the reason. */
int gta2_present_load_lut(const char *path, float strength) {
    FILE *f = fopen(path, "r");
    if (!f) { fprintf(stderr, "[present] LUT %s: cannot open\n", path); return -1; }
    char line[512];
    int n = 0, count = 0;
    float *rgb = NULL, lo[3] = { 0, 0, 0 }, hi[3] = { 1, 1, 1 };
    const char *why = NULL;
    while (!why && fgets(line, sizeof line, f)) {
        char *t = line;
        while (*t == ' ' || *t == '\t') t++;
        if (*t == '#' || *t == '\n' || *t == '\r' || !*t) continue;
        if (!strncmp(t, "TITLE", 5)) continue;
        if (!strncmp(t, "LUT_1D_SIZE", 11)) { why = "a 1D LUT (3D expected)"; break; }
        if (!strncmp(t, "LUT_3D_SIZE", 11)) {
            n = atoi(t + 11);
            if (n < 2 || n > 64 || rgb) { why = "LUT_3D_SIZE must be 2..64, once"; break; }
            rgb = malloc(sizeof *rgb * 3 * (size_t)n * n * n);
            if (!rgb) why = "no memory";
            continue;
        }
        if (!strncmp(t, "DOMAIN_MIN", 10)) { if (sscanf(t + 10, "%f %f %f", &lo[0], &lo[1], &lo[2]) != 3) why = "DOMAIN_MIN"; continue; }
        if (!strncmp(t, "DOMAIN_MAX", 10)) { if (sscanf(t + 10, "%f %f %f", &hi[0], &hi[1], &hi[2]) != 3) why = "DOMAIN_MAX"; continue; }
        float r, g, b;
        if (sscanf(t, "%f %f %f", &r, &g, &b) != 3) { why = "a line that is neither a keyword nor r g b"; break; }
        if (!rgb) { why = "data before LUT_3D_SIZE"; break; }
        if (count >= n * n * n) { why = "more data lines than LUT_3D_SIZE^3"; break; }
        rgb[3 * count] = r, rgb[3 * count + 1] = g, rgb[3 * count + 2] = b, count++;
    }
    fclose(f);
    for (int i = 0; !why && i < 3; i++) if (lo[i] != 0 || hi[i] != 1) why = "a domain other than 0..1";
    if (!why && (!rgb || count != n * n * n)) why = "fewer data lines than LUT_3D_SIZE^3";
    if (!why && gta2_metal_present_lut(rgb, n, strength < 0 ? 0 : strength > 1 ? 1 : strength) != 0) why = "the GPU texture";
    free(rgb);
    if (why) { fprintf(stderr, "[present] LUT %s refused: %s\n", path, why); return -1; }
    hle_screen_filter_refresh();
    fprintf(stderr, "[present] LUT %s: %d^3 at strength %.2f%s\n", path, n, strength,
            g_on ? "" : " (frames through memory: shown without it)");
    return 0;
}
