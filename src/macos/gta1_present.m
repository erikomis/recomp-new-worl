/*
 * gta1_present.m - GTA1's frames drawn on the GPU, with GTA2's presenter.
 *
 * GTA1 draws in software: each frame is in memory, 16-bit RGB565 in the city
 * and 8-bit through a palette in the front end. screen.c uploads it to an SDL
 * texture and scales that to the window. With an effect on (a picture preset,
 * FXAA, a LUT or the scaler), this hook takes the frame instead. It uploads it
 * to a Metal texture of its own (565 as B5G6R5, read back exactly as SDL
 * widens it; 8-bit through the palette, as screen.c converts it), optionally
 * resamples it to the size it is shown at, and draws it with
 * gta2_metal_present.m's shader into SDL's target. screen.c then scales,
 * letterboxes and draws the menu as before. With every effect off the hook
 * declines and screen.c's own path runs, untouched.
 *
 * A texture is written by the CPU while SDL's command buffers may still read
 * an older one, so the frames go round a ring longer than the drawables SDL
 * keeps in flight (nextDrawable blocks past them), as GTA2's ring does.
 *
 * GTA1_PRESENT_GPU=1 takes the GPU path with no effect at all,
 * GTA1_PRESENT_CHECK=1 compares what it draws with screen.c's conversion of
 * the same frame, and GTA1_PRESENT_SHOTS=DIR writes what it draws (effects
 * included, before any resampling) as PPMs, every two seconds: all three are
 * for tests. Built without ARC.
 */
#import <Metal/Metal.h>
#import <QuartzCore/CAMetalLayer.h>
#include <SDL2/SDL.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include "win32hle.h"
#include "gta2_hle_extensions.h"
#include "gta2_metal_present.h"
#include "gta2_cube.h"
#include "gta1_present.h"

#define RING_MAX 8
static int g_on;                                     /* the presenter is up on SDL's Metal device */
static id<MTLDevice> g_dev;
static id<MTLCommandQueue> g_q;
static id<MTLTexture> g_ring[RING_MAX];
static int g_ring_n = 5, g_cur = -1;                 /* the entry holding the frame being shown */
static unsigned g_cur_seq;
static int g_cur_w, g_cur_h, g_cur_bpp;
static uint32_t *g_conv;                             /* an 8-bit frame through its palette */
static size_t g_conv_n;
static id<MTLTexture> g_draw;                        /* what the next gpu_hook draws: the entry, or its resampling */
static int g_draw_w, g_draw_h;
static uint32_t g_draw_bits[3];
static int g_scaled_for_cur = -1, g_scaled_w, g_scaled_h;   /* the entry and size its resampling is of */

static int g_preset, g_aa, g_scaler, g_lut, g_force, g_check;
static const char *g_shots;
static uint64_t g_uploads, g_drawn, g_scaled, g_check_frames, g_check_bad;
static uint32_t g_check_last;

static const struct { const char *name; float fx[5]; } k_presets[] = {
    { "classic",    { 0, 0, 0, 0, 0 } },                     /* the original picture, exactly */
    { "enhanced",   { 0.35f, 0.04f, 0, 0.15f, 0 } },          /* GTA2's: a light sharpen, contrast, vibrance */
    { "remastered", { 0.5f, 0.08f, 0.05f, 0.25f, 0.2f } },    /* GTA2's, less its bloom (the HUD is in the frame) */
};
static const char *const k_scalers[] = { "off", "lanczos", "metalfx" };
int gta1_present_preset_of(const char *name) {
    for (int i = 0; name && i < 3; i++) if (!strcasecmp(name, k_presets[i].name)) return i;
    return -1;
}
int gta1_present_scaler_of(const char *name) {
    for (int i = 0; name && i < 3; i++) if (!strcasecmp(name, k_scalers[i])) return i;
    return -1;
}

static int wanted(void) { return g_force || g_preset > 0 || g_aa || g_scaler || g_lut; }

static void apply(void) {
    float fx[6] = { 0 };
    memcpy(fx, k_presets[g_preset].fx, sizeof k_presets[g_preset].fx);
    fx[5] = g_aa ? 1.0f : 0.0f;
    gta2_metal_present_picture(fx);
    if (g_on) gta2_metal_present_scaler(g_scaler);
    g_scaled_for_cur = -1;
    hle_screen_filter_refresh();                         /* shown again with it */
}
void gta1_present_preset(int preset) {
    if (preset < 0 || preset > 2) return;
    g_preset = preset;
    apply();
}
void gta1_present_aa(int mode) {
    g_aa = mode == 1;
    apply();
}
int gta1_present_scaler(int mode) {
    if (mode < 0 || mode > 2) mode = 0;
    g_scaler = mode;
    if (!g_on) return mode;                              /* applied when the presenter starts */
    g_scaler = gta2_metal_present_scaler(mode);
    apply();
    return g_scaler;
}
int gta1_present_lut(const char *path, float strength) {
    float *rgb = NULL;
    int n = 0;
    const char *why = NULL;
    if (!path || !*path) { gta2_metal_present_lut(NULL, 0, 0); g_lut = 0; apply(); return 0; }
    if (gta2_cube_read(path, &rgb, &n, &why) != 0) { fprintf(stderr, "[present] LUT %s refused: %s\n", path, why); return -1; }
    if (gta2_metal_present_lut(rgb, n, strength < 0 ? 0 : strength > 1 ? 1 : strength) != 0) why = "the GPU texture";
    free(rgb);
    if (why) { fprintf(stderr, "[present] LUT %s refused: %s\n", path, why); return -1; }
    g_lut = 1;
    apply();
    fprintf(stderr, "[present] LUT %s: %d^3 at strength %.2f\n", path, n, strength);
    return 0;
}

static void fall_back(const char *why) {
    if (!g_on) return;
    g_on = 0;
    hle_screen_gpu_hook = NULL, hle_screen_gpu_size_hook = NULL;
    fprintf(stderr, "[present] effects off, frames through screen.c again: %s\n", why);
}

/* The frame into ring entry e: 0, or -1. */
static int upload(int e, const uint8_t *px, int w, int h, int pitch, int bpp, const uint32_t *pal) {
    MTLPixelFormat f = bpp == 16 ? MTLPixelFormatB5G6R5Unorm : MTLPixelFormatBGRA8Unorm;
    id<MTLTexture> t = g_ring[e];
    if (!t || (int)t.width != w || (int)t.height != h || t.pixelFormat != f) {
        [t release];
        MTLTextureDescriptor *d = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:f width:(NSUInteger)w
                                                                                    height:(NSUInteger)h mipmapped:NO];
        d.usage = MTLTextureUsageShaderRead, d.storageMode = MTLStorageModeShared;
        t = g_ring[e] = [g_dev newTextureWithDescriptor:d];
        if (!t) return -1;
    }
    MTLRegion r = MTLRegionMake2D(0, 0, (NSUInteger)w, (NSUInteger)h);
    if (bpp == 16) {
        [t replaceRegion:r mipmapLevel:0 withBytes:px bytesPerRow:(NSUInteger)pitch];
    } else {                                             /* screen.c's conversion: PALETTEENTRY r, g, b */
        size_t n = (size_t)w * (size_t)h;
        if (g_conv_n < n) {
            uint32_t *c = realloc(g_conv, n * 4);
            if (!c) return -1;
            g_conv = c, g_conv_n = n;
        }
        for (int y = 0; y < h; y++)
            for (int x = 0; x < w; x++) {
                uint32_t v = pal ? pal[px[(size_t)y * pitch + x]] : 0;
                g_conv[(size_t)y * w + x] = 0xFF000000u | (v & 0xFF) << 16 | (v & 0xFF00) | (v >> 16 & 0xFF);
            }
        [t replaceRegion:r mipmapLevel:0 withBytes:g_conv bytesPerRow:(NSUInteger)w * 4];
    }
    g_uploads++;
    return 0;
}

/* GTA1_PRESENT_CHECK: the frame as this path draws it, read back, against
 * screen.c's conversion of the same pixels (565 widened by bit replication,
 * 8-bit through the palette). Only meaningful with no effect on. */
static void check(id<MTLTexture> t, const uint8_t *px, int w, int h, int pitch, int bpp, const uint32_t *pal) {
    static uint8_t lut[3][256];
    for (int i = 0; i < 3; i++) for (int v = 0; v < 256; v++) lut[i][v] = (uint8_t)v;
    uint32_t bits[3] = { bpp == 16 ? 5u : 8u, bpp == 16 ? 6u : 8u, bpp == 16 ? 5u : 8u };
    MTLTextureDescriptor *d = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatBGRA8Unorm
                                                                                 width:(NSUInteger)w height:(NSUInteger)h mipmapped:NO];
    d.usage = MTLTextureUsageRenderTarget, d.storageMode = MTLStorageModeShared;
    id<MTLTexture> o = [[g_dev newTextureWithDescriptor:d] autorelease];
    uint32_t *got = malloc((size_t)w * h * 4);
    if (!o || !got) { free(got); return; }
    MTLRenderPassDescriptor *pd = [MTLRenderPassDescriptor renderPassDescriptor];
    pd.colorAttachments[0].texture = o;
    pd.colorAttachments[0].loadAction = MTLLoadActionDontCare;
    pd.colorAttachments[0].storeAction = MTLStoreActionStore;
    id<MTLCommandBuffer> c = [g_q commandBuffer];
    id<MTLRenderCommandEncoder> e = [c renderCommandEncoderWithDescriptor:pd];
    int ok = gta2_metal_present_encode(e, t, w, h, bits, lut) == 0;
    [e endEncoding];
    [c commit];
    [c waitUntilCompleted];
    if (!ok) { free(got); return; }
    [o getBytes:got bytesPerRow:(NSUInteger)w * 4 fromRegion:MTLRegionMake2D(0, 0, (NSUInteger)w, (NSUInteger)h) mipmapLevel:0];
    uint64_t bad = 0;
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++) {
            uint32_t want;
            if (bpp == 16) {
                uint16_t v = *(const uint16_t *)(px + (size_t)y * pitch + (size_t)x * 2);
                uint32_t r = v >> 11, g = v >> 5 & 63, b = v & 31;
                want = (r << 3 | r >> 2) << 16 | (g << 2 | g >> 4) << 8 | (b << 3 | b >> 2);
            } else {
                uint32_t v = pal ? pal[px[(size_t)y * pitch + x]] : 0;
                want = (v & 0xFF) << 16 | (v & 0xFF00) | (v >> 16 & 0xFF);
            }
            if ((got[(size_t)y * w + x] & 0xFFFFFFu) != want) bad++;
        }
    if (g_shots) {
        static int k;
        char path[1024];
        snprintf(path, sizeof path, "%s/present%03d.ppm", g_shots, k++);
        FILE *f = fopen(path, "wb");
        if (f) {
            fprintf(f, "P6\n%d %d\n255\n", w, h);
            for (size_t i = 0; i < (size_t)w * h; i++) {
                uint8_t rgb[3] = { (uint8_t)(got[i] >> 16), (uint8_t)(got[i] >> 8), (uint8_t)got[i] };
                fwrite(rgb, 1, 3, f);
            }
            fclose(f);
        }
    }
    free(got);
    if (!g_check) bad = 0;
    else {
        g_check_frames++, g_check_bad += bad != 0;
        fprintf(stderr, "[present] check: %dx%d %d-bit frame, %llu pixels differ from screen.c's\n",
                w, h, bpp, (unsigned long long)bad);
    }
}

/* (NULL, w, h): with an effect on, the frame becomes a texture here. */
static int gpu_hook(void *encoder, int w, int h) {
    if (!g_on) return 0;
    if (!encoder) {
        if (w <= 0 || h <= 0) { fall_back("the SDL renderer gave no Metal encoder"); return 0; }
        g_draw = nil;
        if (!wanted()) return 0;                         /* screen.c's own path */
        const uint8_t *px;
        const uint32_t *pal = NULL;
        int fw, fh, pitch, bpp;
        unsigned seq = 0;
        if (!hle_dd_frame(&px, &fw, &fh, &pitch, &bpp, &pal, &seq) || fw != w || fh != h) return 0;
        if (bpp != 16 && bpp != 8) return 0;
        @autoreleasepool {
            /* A new frame, or the 8-bit front end (a palette fade changes no pixel). */
            if (g_cur < 0 || seq != g_cur_seq || bpp == 8 || w != g_cur_w || h != g_cur_h || bpp != g_cur_bpp) {
                int e = (g_cur + 1) % g_ring_n;
                if (upload(e, px, w, h, pitch, bpp, pal) != 0) { fall_back("a frame could not be uploaded"); return 0; }
                g_cur = e, g_cur_seq = seq, g_cur_w = w, g_cur_h = h, g_cur_bpp = bpp;
                g_scaled_for_cur = -1;
            }
            uint32_t now = hle_ticks_ms();
            if ((g_check || g_shots) && now - g_check_last >= 2000) g_check_last = now, check(g_ring[g_cur], px, w, h, pitch, bpp, pal);
        }
        g_draw = g_ring[g_cur], g_draw_w = w, g_draw_h = h;
        g_draw_bits[0] = bpp == 16 ? 5 : 8, g_draw_bits[1] = bpp == 16 ? 6 : 8, g_draw_bits[2] = bpp == 16 ? 5 : 8;
        /* screen.c leaves its recorder out for texture frames; GTA1's frame
         * counters (main.c's count_shown) still want each present. */
        if (hle_screen_frame_hook) hle_screen_frame_hook(px, w, h, pitch, bpp);
        return 1;
    }
    if (!g_draw || g_draw_w != w || g_draw_h != h) return 0;
    @autoreleasepool {
        static uint8_t lut[3][256];
        static int lut_made;
        if (!lut_made) { for (int i = 0; i < 3; i++) for (int v = 0; v < 256; v++) lut[i][v] = (uint8_t)v; lut_made = 1; }
        if (gta2_metal_present_encode(encoder, g_draw, w, h, g_draw_bits, lut) != 0) {
            fall_back("the frame could not be drawn");
            return 0;
        }
    }
    g_drawn++;
    g_draw = nil;
    return 1;
}

/* With the scaler on, the frame is resampled to the size it is shown at
 * (dw x dh), once per frame and size, and drawn at that size. */
static int size_hook(int w, int h, int dw, int dh, int *tw, int *th) {
    if (!g_on || !g_draw || !gta2_metal_present_scaler_on()) { gta2_metal_present_scale_to(0, 0); return 0; }
    gta2_metal_present_scale_to(dw, dh);
    if (dw == w && dh == h) return 0;
    id<MTLTexture> t = g_ring[g_cur];
    if (g_scaled_for_cur != g_cur || g_scaled_w != dw || g_scaled_h != dh || !gta2_metal_present_scaled(t, dw, dh)) {
        @autoreleasepool {
            uint32_t bits[4] = { g_draw_bits[0], g_draw_bits[1], g_draw_bits[2], 0 };
            id<MTLCommandBuffer> c = [g_q commandBuffer];
            int ok = gta2_metal_present_scale_frame(c, t, g_cur, bits) == 0;
            [c commit];
            [c waitUntilCompleted];                      /* ready before SDL's queue reads it */
            if (!ok || c.status != MTLCommandBufferStatusCompleted) return 0;
        }
        g_scaled_for_cur = g_cur, g_scaled_w = dw, g_scaled_h = dh;
        g_scaled++;
    }
    id<MTLTexture> s = (id<MTLTexture>)gta2_metal_present_scaled(t, dw, dh);
    if (!s) return 0;                                    /* past the scaler's ratio: as SDL scales it */
    g_draw = s, g_draw_w = dw, g_draw_h = dh;
    g_draw_bits[0] = g_draw_bits[1] = g_draw_bits[2] = 8; /* stored as 8-bit channels */
    *tw = dw, *th = dh;
    return 1;
}

int gta1_present_start(void) {
    g_force = getenv("GTA1_PRESENT_GPU") != NULL;
    g_check = getenv("GTA1_PRESENT_CHECK") != NULL;
    g_shots = getenv("GTA1_PRESENT_SHOTS");
    SDL_Window *win = hle_screen_sdl_window();
    SDL_Renderer *ren = win ? SDL_GetRenderer(win) : NULL;
    if (!ren) return 0;                                  /* headless */
    CAMetalLayer *layer = (CAMetalLayer *)SDL_RenderGetMetalLayer(ren);
    if (!layer || !layer.device) {
        if (wanted()) fprintf(stderr, "[present] the SDL renderer is not Metal: the picture stays as the original\n");
        return -1;
    }
    g_dev = [layer.device retain];
    if (gta2_metal_present_init(g_dev) != 0) { fprintf(stderr, "[present] the presenter's shaders could not be made\n"); return -1; }
    g_q = [g_dev newCommandQueue];
    if (!g_q) return -1;
    int lag = (int)layer.maximumDrawableCount;
    g_ring_n = lag + 2 <= RING_MAX ? lag + 2 : RING_MAX;   /* never the one shown, nor one a drawable in flight reads */
    hle_screen_gpu_hook = gpu_hook;
    hle_screen_gpu_size_hook = size_hook;
    g_on = 1;
    gta1_present_scaler(g_scaler);                       /* given before the device was there */
    apply();
    fprintf(stderr, "[present] GTA1 on the GPU when an effect is on: picture %s, AA %s, scaler %s%s%s (%d frames in the ring)\n",
            k_presets[g_preset].name, g_aa ? "FXAA" : "off", k_scalers[g_scaler], g_lut ? ", a LUT" : "",
            g_force ? ", forced (GTA1_PRESENT_GPU)" : "", g_ring_n);
    return 0;
}

void gta1_present_report(void) {
    if (!g_on && !g_uploads) return;
    fprintf(stderr, "[present] GTA1: %llu frames uploaded, %llu draws, %llu resampled",
            (unsigned long long)g_uploads, (unsigned long long)g_drawn, (unsigned long long)g_scaled);
    if (g_check_frames) fprintf(stderr, "; checked %llu frames, %llu with differences", (unsigned long long)g_check_frames,
                                (unsigned long long)g_check_bad);
    fputc('\n', stderr);
}
