/*
 * gta2_view3d_sky.m - GTA2 in 3D: GTA III's sky, fog and light (see gta2_view3d_sky.h).
 *
 * The cache (gta2_sky.h) is opened at start or at the first frame the option is on, as gta2_view3d_marks.m opens the
 * markers': a missing or broken folder is said once ("...; convert again for GTA III sky") and latched, so it is not
 * read again until the option has been off. Turning the option off frees it ("[3d] sky: classic (the option)"). The
 * textures are made on the GPU at their first use; the sky's pipeline once, kept across caches. Nothing is allocated
 * a frame. No ARC.
 *
 * Not taken from re3 (CTimeCycle, CClouds), each by the spec's word:
 *   - The fog's colour. re3 fogs toward (SkyTop + 2 x SkyBot) / 3 and hides the seam with a horizon band in that
 *     colour. Here the fog is SkyBot (the uniforms' sky), so a building fading out meets the sky's own colour at the
 *     horizon (the spec's anti-goal "Faixa na linha do horizonte"), and no band is needed (ruling R5).
 *   - The flat grey 50, 50, 50 background re3 draws when the camera looks within about 26 degrees of straight down
 *     (forward z below -0.9, CClouds::RenderBackground's dark background). GTA2's camera looks 18 to 20 degrees down,
 *     and a grey background behind a SkyBot fog would itself make a band (ruling R6). Straight down shows SkyBot.
 */
#import <Metal/Metal.h>
#include <limits.h>
#include <math.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <time.h>
#include "gta2_view3d.h"
#include "gta2_view3d_cars.h"                        /* gta2_view3d_g3_texture_make */
#include "gta2_view3d_shaders.metal.h"               /* k_v3d_sky_src */
#include "gta2_view3d_sky.h"

int gta_menu_gta2_sky3d(void);                       /* gta_menu.c: 1 GTA III's sky, 0 classic */
int gta_menu_gta2_sky3d_time(void);                  /* ...the hour's source: 0 GTA2's light, 1 the 3D clock, 2 the Mac's, 3 fixed */
int gta_menu_gta2_sky3d_hour(void);                  /* ...the fixed hour, and the 3D clock's start: 0..23 */
int gta_menu_gta2_sky3d_weather(void);               /* ...the weather, G3S_* */
const char *gta_menu_gta2_sky3d_dir(char *buf, size_t n);

enum { SRC_LEVEL, SRC_CLOCK3D, SRC_MAC, SRC_FIXED, SRC_ENV };
static const char *const k_src_name[5] = { "GTA2's light", "3D clock", "Mac clock", "fixed hour", "GTA2_3D_SKY" };
static const char *const k_weather_name[G3S_WEATHERS] = { "sunny", "cloudy", "rain", "fog" };
/* The textures the sky's tasks draw with (tools/gta3_xbox_sky.py's SKY_TEXTURES), said at open with the rain's and the
 * lights' own. */
static const char *const k_sky_tex[] = { "corona", "coronastar", "coronamoon", "cloud1", "cloud2", "cloud3", "cloudhilit",
                                         "cloudmasked", "headlight", "shad_exp", "lamp_shad_64", "pointlight" };
#define NSKYTEX ((int)(sizeof k_sky_tex / sizeof *k_sky_tex))

static g3s_cache_t g_c;
static int g_open;                                   /* g_c holds the cache */
static int g_failed;                                 /* it could not be opened: said; tried again once the option was off */
static int g_want_said = -1;
static int g_exit;
static pthread_t g_draw_thread;
static int g_draw_thread_set;
static id<MTLTexture> *g_tex;                        /* a cache texture each, made at first use */
static int8_t *g_tex_state;                          /* 0 not made, 1 made, -1 could not be */
static id<MTLRenderPipelineState> g_pp;
static id<MTLDepthStencilState> g_ds;
static int g_gpu;                                    /* 1 made, -1 could not be (said) */

/* This frame's sky (gta2_view3d_sky_update). */
static int g_on;
static float g_scene = 1.0f, g_a = 1.0f, g_hour = 12.0f, g_mix = 1.0f;
static int g_src = -1, g_from, g_to;
static g3s_row_t g_row;
static float g_level_a = -1.0f, g_level_hour;        /* h1's last a and hour: g3s_hour_level only when a changes */
static double g_clock_t0 = -1;                       /* the 3D clock: the game time it started at, and its start hour */
static int g_clock_start = -1;
static int g_env_read, g_env_ok, g_env_weather;      /* GTA2_3D_SKY, read once */
static float g_env_hour;
static int g_check = -1;
static double g_ck_t0;

static double now_s(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec + (double)ts.tv_nsec * 1e-9;
}

static void on_draw_thread(void) {
    if (!g_draw_thread_set) g_draw_thread = pthread_self(), g_draw_thread_set = 1;
}

static int tex_index(const char *name) {
    for (uint32_t i = 0; i < g_c.tex.ntextures; i++)
        if (!strcasecmp(g_c.tex.textures[i].name, name)) return (int)i;
    return -1;
}

static void cache_close(void) {
    if (g_tex)
        for (uint32_t i = 0; i < g_c.tex.ntextures; i++) [g_tex[i] release];
    free(g_tex), g_tex = NULL;
    free(g_tex_state), g_tex_state = NULL;
    if (g_open) g3s_close(&g_c);
    g_open = 0, g_level_a = -1.0f;
}

/* Adds name to the list (once) and, when the cache lacks it, to miss. */
static void tex_note(const char *name, const char **seen, int *nseen, int cap, int *found, char *miss, size_t mn) {
    if (!name || !name[0]) return;
    for (int i = 0; i < *nseen; i++) if (!strcasecmp(seen[i], name)) return;
    if (*nseen == cap) return;
    seen[(*nseen)++] = name;
    if (tex_index(name) >= 0) { (*found)++; return; }
    size_t l = strlen(miss);
    if (l + strlen(name) + 3 < mn) snprintf(miss + l, mn - l, "%s%s", l ? ", " : "", name);
}

static void cache_open(void) {
    char dir[PATH_MAX], why[512], miss[512] = "";
    struct stat st;
    g_failed = 1;
    if (!gta_menu_gta2_sky3d_dir(dir, sizeof dir)) {
        fprintf(stderr, "[3d] sky: no folder (no ini path to find gta3-sky beside); the classic sky; convert again for GTA III sky\n");
        return;
    }
    if (stat(dir, &st) != 0 || !S_ISDIR(st.st_mode)) {
        fprintf(stderr, "[3d] sky: no folder %s (python3 tools/gta3_xbox_sky.py convert <iso> %s); the classic sky; convert again for "
                        "GTA III sky\n", dir, dir);
        return;
    }
    why[0] = 0;
    if (g3s_open(&g_c, dir, why, sizeof why) != 0) {
        fprintf(stderr, "[3d] sky: %s: %s; the classic sky; convert again for GTA III sky\n", dir, why);
        return;
    }
    uint32_t n = g_c.tex.ntextures;
    g_tex = calloc(n ? n : 1, sizeof *g_tex);
    g_tex_state = calloc(n ? n : 1, sizeof *g_tex_state);
    if (!g_tex || !g_tex_state) {
        free(g_tex), g_tex = NULL;
        free(g_tex_state), g_tex_state = NULL;
        g3s_close(&g_c);
        fprintf(stderr, "[3d] sky: no memory for %u textures' places; the classic sky\n", n);
        return;
    }
    g_open = 1, g_failed = 0, g_level_a = -1.0f;
    const char *seen[64];
    int nseen = 0, found = 0;
    for (int i = 0; i < NSKYTEX; i++) tex_note(k_sky_tex[i], seen, &nseen, 64, &found, miss, sizeof miss);
    for (int r = 0; r < g_c.nrain; r++)
        for (int t = 0; t < g_c.rain[r].ntex; t++) tex_note(g_c.rain[r].tex[t], seen, &nseen, 64, &found, miss, sizeof miss);
    for (uint32_t i = 0; i < g_c.nlights; i++) {
        tex_note(g_c.lights[i].corona, seen, &nseen, 64, &found, miss, sizeof miss);
        tex_note(g_c.lights[i].shadow, seen, &nseen, 64, &found, miss, sizeof miss);
    }
    fprintf(stderr, "[3d] sky: GTA III sky from %s (disc %.12s...): %d hours, %d weathers (%s, %s, %s, %s), %u lights of %u models, "
                    "%d rain particles; textures %d of %d found, missing: %s\n", dir, g_c.sha256, G3S_HOURS, G3S_WEATHERS,
            k_weather_name[0], k_weather_name[1], k_weather_name[2], k_weather_name[3], g_c.nlights, g_c.nmodels, g_c.nrain, found,
            nseen, miss[0] ? miss : "none");
}

void gta2_view3d_sky_start(void) {
    if (!g_gta2_3d_want) return;                     /* read at the first 3D frame, if F9 turns the view on */
    if (gta_menu_gta2_sky3d()) cache_open();
    else fprintf(stderr, "[3d] sky: classic (the option: [game] sky3d=classic)\n");
    g_want_said = gta_menu_gta2_sky3d();
}

static void env_read(void) {
    if (g_env_read) return;
    g_env_read = 1;
    const char *e = getenv("GTA2_3D_SKY");
    if (!e) return;
    if (g3s_parse_env(e, &g_env_hour, &g_env_weather) != 0) {
        fprintf(stderr, "[3d] sky: GTA2_3D_SKY=%s is not <hour 0..24>,<sunny|cloudy|rain|fog>; the menu's hour and weather\n", e);
        return;
    }
    g_env_ok = 1;
    fprintf(stderr, "[3d] sky: GTA2_3D_SKY: hour %.2f, %s, over the menu's\n", (double)g_env_hour, k_weather_name[g_env_weather]);
}

static int clamp_idx(int v, int n) { return v < 0 ? 0 : v >= n ? n - 1 : v; }

/* GTA2_3D_CHECK=sky: a line every 5 s. */
static void check_report(void) {
    if (g_check < 0) g_check = gta2_view3d_check_word("sky");
    if (!g_check) return;
    double t = now_s();
    if (g_ck_t0 && t - g_ck_t0 < 5.0) return;
    g_ck_t0 = t;
    if (!g_on) {
        fprintf(stderr, "[3d] sky: check: scene %.3f a %.3f: classic (%s)\n", (double)g_scene, (double)g_a,
                !gta_menu_gta2_sky3d() ? "the option" : "no cache");
        return;
    }
    int hm = (int)(g_hour * 60.0f + 0.5f) % (24 * 60);
    fprintf(stderr, "[3d] sky: check: scene %.3f a %.3f hour %02d:%02d (%s) weather %s to %s mix %.2f E 1.00 1.00 1.00\n",
            (double)g_scene, (double)g_a, hm / 60, hm % 60, k_src_name[g_src], k_weather_name[g_from], k_weather_name[g_to],
            (double)g_mix);
}

int gta2_view3d_sky_update(double game_t, float scene) {
    g_scene = scene, g_a = g3s_game_light(scene), g_on = 0;
    if (g_exit) return 0;
    on_draw_thread();
    int want = gta_menu_gta2_sky3d();
    if (want != g_want_said) {
        fprintf(stderr, "[3d] sky: %s (the option)\n", want ? "GTA III" : "classic");
        g_want_said = want;
    }
    if (!want) {
        if (g_open) cache_close(), fprintf(stderr, "[3d] sky: the GTA III sky freed\n");
        g_failed = 0;                                /* turned on again later: tried again */
        g_clock_start = -1;                          /* ...and the 3D clock starts again */
        check_report();
        return 0;
    }
    if (!g_open && !g_failed) cache_open();
    if (!g_open) { check_report(); return 0; }
    env_read();
    int src = g_env_ok ? SRC_ENV : clamp_idx(gta_menu_gta2_sky3d_time(), 4);
    int start = clamp_idx(gta_menu_gta2_sky3d_hour(), G3S_HOURS);
    switch (src) {
    case SRC_ENV: g_hour = g_env_hour; break;
    case SRC_LEVEL:                                  /* h1: the same sunny brightness as the game's light */
        if (g_a != g_level_a) g_level_a = g_a, g_level_hour = g3s_hour_level(&g_c, g_a);
        g_hour = g_level_hour;
        break;
    case SRC_CLOCK3D:                                /* h2: from "3D sky hour", one game minute a game second */
        if (g_src != SRC_CLOCK3D || g_clock_start != start || g_clock_t0 < 0 || game_t < g_clock_t0)
            g_clock_t0 = game_t, g_clock_start = start;
        g_hour = g3s_hour_run((float)start, game_t - g_clock_t0);
        break;
    case SRC_MAC: {                                  /* h3 */
        time_t now = time(NULL);
        struct tm lt;
        g_hour = localtime_r(&now, &lt) ? g3s_hour_mac(&lt) : 12.0f;
        break;
    }
    default: g_hour = (float)start; break;           /* h4 */
    }
    g_src = src;
    g_from = g_to = g_env_ok ? g_env_weather : clamp_idx(gta_menu_gta2_sky3d_weather(), G3S_WEATHERS);
    g_mix = 1.0f;                                    /* at once; the sky's Task 8 blends a change */
    g3s_mix(&g_c, g_hour, g_from, g_to, g_mix, &g_row);
    g_on = 1;
    check_report();
    return 1;
}

float gta2_view3d_sky_light(void) { return g_a; }
const g3s_row_t *gta2_view3d_sky_row(void) { return g_on ? &g_row : NULL; }
float gta2_view3d_sky_hour(void) { return g_hour; }
const g3s_cache_t *gta2_view3d_sky_cache(void) { return g_open && !g_exit ? &g_c : NULL; }
float gta2_view3d_sky_weight(int weather) { return g_on ? g3s_weight(g_from, g_to, g_mix, weather) : 0.0f; }

int gta2_view3d_sky_uniforms(float sky[4], float tone[4], float fog3[4]) {
    tone[0] = tone[1] = tone[2] = tone[3] = 1.0f;    /* E: the sky's Task 5 */
    if (!g_on) {
        fog3[0] = fog3[1] = fog3[2] = fog3[3] = 0.0f;
        return 0;
    }
    for (int i = 0; i < 3; i++) sky[i] = g_row.c[G3S_SKY_BOT + i] / 255.0f;
    sky[3] = 1.0f;
    float f[2];
    g3s_fog_blocks(&g_row, f);
    fog3[0] = f[0], fog3[1] = f[1], fog3[2] = 1.0f, fog3[3] = 0.0f;
    return 1;
}

static void gpu_free(void) {
    [g_pp release], g_pp = nil;
    [g_ds release], g_ds = nil;
}

static int gpu_init(id<MTLDevice> dev) {
    if (g_gpu) return g_gpu > 0 ? 0 : -1;
    g_gpu = -1;
    @autoreleasepool {
        NSError *err = nil;
        id<MTLLibrary> lib = [dev newLibraryWithSource:[NSString stringWithUTF8String:k_v3d_sky_src] options:nil error:&err];
        if (!lib) {
            fprintf(stderr, "[3d] sky: the shaders did not compile: %s; the sky is SkyBot alone\n",
                    err ? err.localizedDescription.UTF8String : "?");
            return -1;
        }
        id<MTLFunction> v = [lib newFunctionWithName:@"v3d_sky_vs"], f = [lib newFunctionWithName:@"v3d_sky_fs"];
        MTLRenderPipelineDescriptor *d = [[MTLRenderPipelineDescriptor alloc] init];
        d.vertexFunction = v, d.fragmentFunction = f;
        d.colorAttachments[0].pixelFormat = MTLPixelFormatBGRA8Unorm;   /* the city's pass (gta2_view3d.m's city_pass) */
        d.depthAttachmentPixelFormat = MTLPixelFormatDepth32Float;
        g_pp = v && f ? [dev newRenderPipelineStateWithDescriptor:d error:&err] : nil;
        if (!g_pp) fprintf(stderr, "[3d] sky: pipeline: %s\n", err ? err.localizedDescription.UTF8String : "?");
        [d release], [v release], [f release], [lib release];
        MTLDepthStencilDescriptor *dd = [[MTLDepthStencilDescriptor alloc] init];
        dd.depthCompareFunction = MTLCompareFunctionAlways, dd.depthWriteEnabled = NO;
        g_ds = [dev newDepthStencilStateWithDescriptor:dd];
        [dd release];
    }
    if (!g_pp || !g_ds) {
        fprintf(stderr, "[3d] sky: the gradient's GPU objects could not be made; the sky is SkyBot alone\n");
        gpu_free();
        return -1;
    }
    g_gpu = 1;
    return 0;
}

void gta2_view3d_sky_draw(id<MTLRenderCommandEncoder> e, const float vp[16], const float view[16], const float eye[3]) {
    if (!g_on || g_exit || !e || gpu_init(e.device) != 0) return;
    /* The view is column-major: its z row, the camera's forward, is 2, 6, 10. */
    float fwd[3] = { view[2], view[6], view[10] };
    struct { float bot[4], top[4], band[4]; } k;
    for (int i = 0; i < 3; i++) k.bot[i] = g_row.c[G3S_SKY_BOT + i] / 255.0f, k.top[i] = g_row.c[G3S_SKY_TOP + i] / 255.0f;
    k.bot[3] = k.top[3] = 1.0f;
    k.band[0] = v3d_sky_horizon_ndc(vp, eye, fwd), k.band[1] = V3D_SKY_BAND, k.band[2] = k.band[3] = 0.0f;
    [e setRenderPipelineState:g_pp];
    [e setDepthStencilState:g_ds];
    [e setCullMode:MTLCullModeNone];
    [e setFragmentBytes:&k length:sizeof k atIndex:0];
    [e drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:3];
}

id<MTLTexture> gta2_view3d_sky_texture(id<MTLDevice> dev, const char *name) {
    if (g_exit || !g_open || !dev || !name) return nil;
    int i = tex_index(name);
    if (i < 0) return nil;
    if (g_tex_state[i]) return g_tex_state[i] > 0 ? g_tex[i] : nil;
    g_tex_state[i] = -1;                             /* tried once; gta2_view3d_g3_texture_make says why */
    id<MTLTexture> x = gta2_view3d_g3_texture_make(dev, &g_c.tex.textures[i], "sky");
    if (!x) return nil;
    g_tex[i] = x, g_tex_state[i] = 1;
    return x;
}

void gta2_view3d_sky_exit(void) {
    g_exit = 1;
    if (g_draw_thread_set && pthread_equal(pthread_self(), g_draw_thread)) {
        cache_close();
        gpu_free();
    } else if (g_open || g_gpu > 0) {
        fprintf(stderr, "[3d] sky: the process leaves from %s; the sky is left to its end\n",
                g_draw_thread_set ? "another thread" : "before any 3D frame");
    }
}
