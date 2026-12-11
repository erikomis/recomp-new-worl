/*
 * gta2_view3d_peds.m - GTA2 in 3D: the people drawn with the user's own GTA
 * III ped models and animations. See gta2_view3d_peds.h.
 *
 * What is drawn (the spec's stage 1):
 *  - the model the table picks for the ped (g3p_table_pick: the player is
 *    GTA III's player, the rest by remap and sprite set; a stable pick from
 *    the ped's pointer among a key's models);
 *  - its place is the game's: the sprite's place (blended between ticks by
 *    --fps, as mode A draws the sprite), its feet there: each model's feet
 *    are measured once, posed at its idle clip's first frame (the cache's box
 *    is the bind pose, which lies along +x, not the standing ped); turned to
 *    the sprite's own angle (the ped's heading [ped+0x168]+0x40 at a tick) plus the model's yaw offset
 *    (V3D_PED_YAW, measured with GTA2_3D_CHECK=peds: the heading against the
 *    way the ped moves), scaled by V3D_PED_BLOCKS_PER_UNIT;
 *  - its clip from its speed over the ground (idle, walk, run with
 *    hysteresis), measured on ped+0x1AC between the game's ticks in its
 *    pool slot, played at that speed over the clip's stride (the feet do not
 *    slide; g3p_step clamps the rate to 0.5..2), on the game's time (paused,
 *    it stands), the root's travel dropped (the game moves the ped), a clip
 *    change cross-faded over 0.15 s, walk and run in step;
 *  - the skeleton posed on the CPU (g3p_pose_full), the skin on the GPU:
 *    one palette a ped (setVertexBytes: the 16 bones' skin matrices and the
 *    rigid parts' own, all times the model-to-world), see the shader;
 *  - lit as the cars: prelight + ambient + the cars' sun on the normal,
 *    times the game's light of the ped's sprite, then the city's fog; a ped
 *    fading out at the view's edge cut by the cars' ordered dither.
 *
 * Resources: the cache (CPU) is read at start (gta2_main.c) or when the
 * option is turned on, and freed when it is turned off, all on the drawing
 * thread but the start. A model's GPU buffers are made at its first draw and
 * kept, by model, in g_pm; textures likewise. They go when the cache does.
 * Nothing is allocated per frame: the animation states live in a fixed pool
 * (g3p_pool_t), the palette and the draw's constants on the stack.
 */
#import <Metal/Metal.h>
#include <limits.h>
#include <math.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include "win32hle.h"
#include "gta2_peds3d.h"
#include "gta2_view3d.h"
#include "gta2_view3d_cars.h"
#include "gta2_view3d_peds.h"
#include "gta2_view3d_shaders.metal.h"

extern int g_gta2_3d_want;                                        /* gta_menu.c */
int gta_menu_gta2_peds3d(void);                                   /* gta_menu.c: 1 GTA III models, 0 sprites */
const char *gta_menu_gta2_peds3d_dir(char *buf, size_t n);        /* ...the cache folder */
const char *gta_menu_gta2_dir(char *buf, size_t n);               /* ...the ini's folder */

#define AMBIENT 0.55f                                /* the cars' light (gta2_view3d_cars.m) */
#define SUN 0.6f
#define MAX_RIGID 8                                  /* rigid parts a model (GTA III's: head and two hands) */
#define PAL_N (G3P_MAX_BONES + MAX_RIGID)
#define TICKS_PER_S 30                               /* GTA2's world ticks */
/* The model's facing against the ped's heading, radians, added to the heading. GTA III's posed peds face +Y of
 * model space, which v3d_car_matrix's mapping puts on the heading's forward; GTA2_3D_CHECK=peds measures the
 * heading against the way each walking or running ped moves ("[3d] peds check: facing"): see the report. */
#define V3D_PED_YAW 0.0f
#define FOOT_MIN 0.3f                                /* GTA III units: a foot offset outside these is not a standing ped */
#define FOOT_MAX 2.0f

typedef struct {
    uint32_t first, count;                           /* in the model's index buffer */
    uint32_t tex;
    float rgba[4];
} item_t;
typedef struct {
    int state;                                       /* 0 not made, 1 made, -1 could not be */
    id<MTLBuffer> vb, ib;
    item_t *items;
    int nitems;
    int nrigid;
    int rigid_bone[MAX_RIGID];
    float rigid_m[MAX_RIGID][12];
    const g3p_anim_t *anim[G3P_CLIPS];               /* the group's clips (sprint may be NULL) */
    float dur[G3P_CLIPS], stride[G3P_CLIPS];
    float foot;                                      /* GTA III units from the origin (the waist) down to the feet */
} pmodel_t;

static g3p_cache_t g_c;
static g3p_table_t g_t;
static g3p_groups_t g_g;
static int g_open;                                   /* the cache, the table and the groups read */
static int g_failed;                                 /* ...could not be, said; tried again once the option was off */
static int g_want_said = -1;
static int g_exit;
static pthread_t g_draw_thread;
static int g_draw_thread_set;
static pmodel_t *g_pm;
static id<MTLTexture> *g_tex;
static int8_t *g_tex_state;                          /* 0 not made, 1 made, -1 could not be */
static int16_t g_name_model[G3P_TABLE_NAMES];        /* the table's name i: -2 not looked up, -1 not in the cache, else the model */
static g3p_pool_t g_pool;
static id<MTLRenderPipelineState> g_pp;
static id<MTLDepthStencilState> g_ds;
static id<MTLSamplerState> g_smp;
static id<MTLTexture> g_white;
static int g_gpu;                                    /* 1 made, -1 could not be */

/* The frame's state. */
static int g_frame_ok, g_bound;
static uint8_t g_u[256];
static size_t g_ulen;
static double g_prev_t;
static int g_have_t;
static float g_dt;
static uint64_t g_tick;

/* The 5 s line's counts. */
static uint32_t g_rep_t0;
static uint64_t g_rep_frames, g_n_model, g_n_state[V3D_PED_STATES + 1], g_n_hidden, g_n_car, g_n_nokey, g_n_missing, g_n_nogpu,
    g_n_full, g_n_unread;

/* ---- the cache ---- */

static void gpu_models_free(void) {
    for (uint32_t i = 0; g_pm && i < g_c.nmodels; i++) {
        [g_pm[i].vb release], [g_pm[i].ib release];
        free(g_pm[i].items);
    }
    free(g_pm), g_pm = NULL;
    for (uint32_t i = 0; g_tex && i < g_c.ntextures; i++) [g_tex[i] release];
    free(g_tex), g_tex = NULL;
    free(g_tex_state), g_tex_state = NULL;
}

static void cache_close(void) {
    if (!g_open) return;
    gpu_models_free();
    g3p_close(&g_c);
    g_open = 0;
    g3p_pool_init(&g_pool, TICKS_PER_S);
}

static int exists(const char *path) { struct stat st; return stat(path, &st) == 0; }

/* name in the cache's folder if it is there, else beside the ini (CMake copies config/'s there). */
static void config_path(const char *dir, const char *name, char *out, size_t n) {
    char idir[PATH_MAX];
    snprintf(out, n, "%s/%s", dir, name);
    if (!exists(out) && gta_menu_gta2_dir(idir, sizeof idir)) snprintf(out, n, "%s/%s", idir, name);
}

static void cache_open(void) {
    char dir[PATH_MAX], table[PATH_MAX], groups[PATH_MAX], why[512];
    if (!gta_menu_gta2_peds3d_dir(dir, sizeof dir)) {
        fprintf(stderr, "[3d] peds: no folder for the GTA III people (no ini path); the people are drawn as sprites\n");
        g_failed = 1;
        return;
    }
    config_path(dir, "gta2-gta3-peds.txt", table, sizeof table);
    config_path(dir, "gta3-ped-animgroups.txt", groups, sizeof groups);
    if (g3p_open(&g_c, dir, why, sizeof why) != 0) {
        fprintf(stderr, "[3d] peds: %s; the people are drawn as sprites (convert your own GTA III Xbox disc: "
                "python3 tools/gta3_xbox_peds.py convert <iso> %s)\n", why, dir);
        g_failed = 1;
        return;
    }
    if (g3p_table_load(&g_t, table, why, sizeof why) != 0 || g3p_groups_load(&g_g, groups, why, sizeof why) != 0) {
        fprintf(stderr, "[3d] peds: %s; the people are drawn as sprites\n", why);
        g3p_close(&g_c);
        g_failed = 1;
        return;
    }
    g_pm = calloc(g_c.nmodels ? g_c.nmodels : 1, sizeof *g_pm);
    g_tex = calloc(g_c.ntextures ? g_c.ntextures : 1, sizeof *g_tex);
    g_tex_state = calloc(g_c.ntextures ? g_c.ntextures : 1, 1);
    if (!g_pm || !g_tex || !g_tex_state) {
        free(g_pm), free(g_tex), free(g_tex_state), g_pm = NULL, g_tex = NULL, g_tex_state = NULL;
        g3p_close(&g_c);
        fprintf(stderr, "[3d] peds: no memory for the models' state; the people are drawn as sprites\n");
        g_failed = 1;
        return;
    }
    for (int i = 0; i < G3P_TABLE_NAMES; i++) g_name_model[i] = -2;
    g3p_pool_init(&g_pool, TICKS_PER_S);
    g_have_t = 0;
    g_open = 1, g_failed = 0;
    fprintf(stderr, "[3d] peds: GTA III people from %s: %u models, %u clips, %u textures (disc %.12s...); the table %s, "
            "%u names; the groups %s, %u; %.4f blocks a GTA III unit; idle under %.2f blocks/s, run from %.2f\n",
            dir, g_c.nmodels, g_c.nanims, g_c.ntextures, g_c.sha256, table, g_t.nnames, groups, g_g.n,
            V3D_PED_BLOCKS_PER_UNIT, V3D_PED_WALK_MIN, V3D_PED_RUN_MIN);
}

void gta2_view3d_peds_start(void) {
    if (!g_gta2_3d_want) return;                     /* read at the first 3D frame, if F9 turns the view on */
    if (gta_menu_gta2_peds3d()) cache_open();
    else fprintf(stderr, "[3d] peds: sprites (the option: [game] peds3d=sprites)\n");
    g_want_said = gta_menu_gta2_peds3d();
}

/* ---- the GPU ---- */

static int gpu_init(id<MTLDevice> dev) {
    if (g_gpu) return g_gpu > 0 ? 0 : -1;
    g_gpu = -1;
    @autoreleasepool {
        NSError *err = nil;
        id<MTLLibrary> lib = [dev newLibraryWithSource:[NSString stringWithUTF8String:k_v3d_peds_src] options:nil error:&err];
        if (!lib) {
            fprintf(stderr, "[3d] peds: the shaders did not compile: %s; the people are drawn as sprites\n",
                    err ? err.localizedDescription.UTF8String : "?");
            return -1;
        }
        id<MTLFunction> v = [lib newFunctionWithName:@"v3d_ped_vs"], f = [lib newFunctionWithName:@"v3d_ped_fs"];
        MTLRenderPipelineDescriptor *d = [[MTLRenderPipelineDescriptor alloc] init];
        d.vertexFunction = v, d.fragmentFunction = f;
        d.colorAttachments[0].pixelFormat = MTLPixelFormatBGRA8Unorm;
        d.depthAttachmentPixelFormat = MTLPixelFormatDepth32Float;
        g_pp = v && f ? [dev newRenderPipelineStateWithDescriptor:d error:&err] : nil;
        if (!g_pp) fprintf(stderr, "[3d] peds: pipeline: %s\n", err ? err.localizedDescription.UTF8String : "?");
        [d release];
        [v release], [f release], [lib release];
        MTLDepthStencilDescriptor *dd = [[MTLDepthStencilDescriptor alloc] init];
        dd.depthCompareFunction = MTLCompareFunctionLess, dd.depthWriteEnabled = YES;
        g_ds = [dev newDepthStencilStateWithDescriptor:dd];
        [dd release];
        MTLSamplerDescriptor *sd = [[MTLSamplerDescriptor alloc] init];
        sd.minFilter = sd.magFilter = MTLSamplerMinMagFilterLinear, sd.mipFilter = MTLSamplerMipFilterLinear;
        sd.sAddressMode = sd.tAddressMode = MTLSamplerAddressModeRepeat;
        sd.maxAnisotropy = 4;
        g_smp = [dev newSamplerStateWithDescriptor:sd];
        [sd release];
        MTLTextureDescriptor *td = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatBGRA8Unorm width:1 height:1 mipmapped:NO];
        td.usage = MTLTextureUsageShaderRead, td.storageMode = MTLStorageModeShared;
        g_white = [dev newTextureWithDescriptor:td];
        static const uint32_t white = 0xFFFFFFFFu;
        [g_white replaceRegion:MTLRegionMake2D(0, 0, 1, 1) mipmapLevel:0 withBytes:&white bytesPerRow:4];
    }
    if (!g_pp || !g_ds || !g_smp || !g_white) {
        fprintf(stderr, "[3d] peds: no pipeline; the people are drawn as sprites\n");
        return -1;
    }
    g_gpu = 1;
    return 0;
}

static id<MTLTexture> texture(id<MTLDevice> dev, uint32_t i) {
    if (i >= g_c.ntextures) return nil;
    if (g_tex_state[i]) return g_tex_state[i] > 0 ? g_tex[i] : nil;
    g_tex_state[i] = -1;
    id<MTLTexture> x = gta2_view3d_g3_texture_make(dev, &g_c.textures[i], "peds");
    if (!x) return nil;
    g_tex[i] = x, g_tex_state[i] = 1;
    return x;
}

/* ---- matrices (3 rows x 4, row-major, as gta2_peds3d.h) ---- */
static void m34_mul(const float a[12], const float b[12], float o[12]) {
    float r[12];
    for (int i = 0; i < 3; i++) {
        for (int j = 0; j < 4; j++) r[i * 4 + j] = a[i * 4] * b[j] + a[i * 4 + 1] * b[4 + j] + a[i * 4 + 2] * b[8 + j];
        r[i * 4 + 3] += a[i * 4 + 3];
    }
    memcpy(o, r, sizeof r);
}
static void m34_apply(const float m[12], const float v[3], float o[3]) {
    for (int i = 0; i < 3; i++) o[i] = m[i * 4] * v[0] + m[i * 4 + 1] * v[1] + m[i * 4 + 2] * v[2] + m[i * 4 + 3];
}

/* The lowest point of model m posed at a's time t (the root's travel dropped): the body through the skin, the
 * rigid parts through their bone (never the inverse bind). */
static float posed_min_z(const g3p_model_t *m, const g3p_anim_t *a, float t) {
    float pal[G3P_MAX_BONES][12], world[G3P_MAX_BONES][12], lo = INFINITY;
    g3p_pose_full(m, a, t, NULL, 0.0f, 0.0f, 1, pal, world);
    for (uint32_t i = 0; i < m->nparts; i++) {
        const g3p_part_t *p = &m->parts[i];
        float rm[12], o[3];
        if (p->bone >= 0) g3p_rigid_matrix(world[p->bone], p->m, rm);
        for (uint32_t k = 0; k < p->nverts; k++) {
            const g3p_vertex_t *v = &p->verts[k];
            if (p->bone >= 0) m34_apply(rm, v->pos, o);
            else {
                o[2] = 0;
                for (int j = 0; j < 4; j++) {
                    float q[3];
                    if (!v->w[j]) continue;
                    m34_apply(pal[v->bone[j]], v->pos, q);
                    o[2] += v->w[j] / 255.0f * q[2];
                }
            }
            if (o[2] < lo) lo = o[2];
        }
    }
    return lo;
}

/* Models sharing one .g3p (g3p_open read it once) share the GPU buffers too: the first of them. */
static int gpu_index(int mi) {
    const g3p_model_t *m = &g_c.models[mi];
    if (!m->shared) return mi;
    for (int j = 0; j < mi; j++) if (!g_c.models[j].shared && g_c.models[j].parts == m->parts) return j;
    return mi;
}

/* A model's buffers and what its draw needs: its parts' vertices (a rigid part's weights and indices rewritten to
 * its own palette entry), their indices made the model's, an item a sub-mesh; its group's clips, their strides and
 * durations; its feet. -1 if it cannot be made (said once). */
static int model_make(id<MTLDevice> dev, int mi) {
    pmodel_t *g = &g_pm[mi];
    if (g->state) return g->state > 0 ? 0 : -1;
    g->state = -1;
    const g3p_model_t *m = &g_c.models[mi];
    int src = gpu_index(mi);
    for (int k = 0; k < G3P_CLIPS; k++) {
        const char *name = g3p_group_clip(&g_g, m->group, k);
        g->anim[k] = name ? g3p_anim(&g_c, name) : NULL;
        g->dur[k] = g->anim[k] ? g->anim[k]->duration : 0;
        g->stride[k] = g3p_anim_stride(g->anim[k]);
        if (!g->anim[k] && k != G3P_SPRINT) {
            fprintf(stderr, "[3d] peds: %s's group %s has no %s clip%s%s in the cache; its peds are drawn as sprites\n", m->name, m->group,
                    k == G3P_IDLE ? "idle" : k == G3P_WALK ? "walk" : "run", name ? " " : "", name ? name : "");
            return -1;
        }
    }
    g->nrigid = 0;
    for (uint32_t p = 0; p < m->nparts; p++) {
        if (m->parts[p].bone < 0) continue;
        if (g->nrigid == MAX_RIGID) {
            fprintf(stderr, "[3d] peds: %s has more than %d rigid parts; its peds are drawn as sprites\n", m->name, MAX_RIGID);
            return -1;
        }
        g->rigid_bone[g->nrigid] = m->parts[p].bone;
        memcpy(g->rigid_m[g->nrigid], m->parts[p].m, sizeof g->rigid_m[0]);
        g->nrigid++;
    }
    /* The feet: the idle clip's first frame, standing (the cache's box is the bind pose, lying along +x). */
    float lo = posed_min_z(m, g->anim[G3P_IDLE], 0.0f);
    g->foot = -lo;
    if (!(g->foot >= FOOT_MIN && g->foot <= FOOT_MAX)) {
        fprintf(stderr, "[3d] peds: %s's feet are %.2f under its origin at its idle, not a standing ped; its peds are drawn as sprites\n",
                m->name, g->foot);
        return -1;
    }
    if (src != mi) {                                 /* the same file as an earlier model: its buffers */
        if (model_make(dev, src) != 0) return -1;
        pmodel_t *s = &g_pm[src];
        g->vb = [s->vb retain], g->ib = [s->ib retain];
        g->items = malloc(sizeof *g->items * (size_t)(s->nitems ? s->nitems : 1));
        if (!g->items) { [g->vb release], [g->ib release], g->vb = g->ib = nil; return -1; }
        memcpy(g->items, s->items, sizeof *g->items * (size_t)s->nitems), g->nitems = s->nitems;
        g->state = 1;
        return 0;
    }
    size_t nv = 0, ni = 0, ns = 0;
    for (uint32_t p = 0; p < m->nparts; p++) nv += m->parts[p].nverts, ni += m->parts[p].nidx, ns += m->parts[p].nsub;
    g3p_vertex_t *v = malloc(sizeof *v * (nv ? nv : 1));
    uint32_t *ix = malloc(sizeof *ix * (ni ? ni : 1));
    g->items = calloc(ns ? ns : 1, sizeof *g->items);
    if (!v || !ix || !g->items) {
        free(v), free(ix), free(g->items), g->items = NULL;
        fprintf(stderr, "[3d] peds: no memory for %s; drawn as sprites\n", m->name);
        return -1;
    }
    size_t ov = 0, oi = 0;
    int r = 0;
    g->nitems = 0;
    for (uint32_t p = 0; p < m->nparts; p++) {
        const g3p_part_t *pt = &m->parts[p];
        memcpy(v + ov, pt->verts, sizeof *v * pt->nverts);
        if (pt->bone >= 0) {                         /* a rigid part: all its weight on its own matrix, 16 + r */
            for (uint32_t k = 0; k < pt->nverts; k++) {
                memset(v[ov + k].w, 0, 4), memset(v[ov + k].bone, 0, 4);
                v[ov + k].w[0] = 255, v[ov + k].bone[0] = (uint8_t)(G3P_MAX_BONES + r);
            }
            r++;
        }
        for (uint32_t k = 0; k < pt->nidx; k++) ix[oi + k] = (uint32_t)ov + pt->idx[k];
        for (uint32_t s = 0; s < pt->nsub; s++) {
            const g3c_sub_t *sb = &pt->subs[s];
            item_t *it = &g->items[g->nitems++];
            it->first = (uint32_t)oi + sb->first, it->count = sb->count, it->tex = sb->tex;
            for (int c = 0; c < 4; c++) it->rgba[c] = sb->rgba[c] / 255.0f;
        }
        ov += pt->nverts, oi += pt->nidx;
    }
    g->vb = nv ? [dev newBufferWithBytes:v length:sizeof *v * nv options:MTLResourceStorageModeShared] : nil;
    g->ib = ni ? [dev newBufferWithBytes:ix length:sizeof *ix * ni options:MTLResourceStorageModeShared] : nil;
    free(v), free(ix);
    if (!g->vb || !g->ib) {
        [g->vb release], [g->ib release], g->vb = g->ib = nil;
        free(g->items), g->items = NULL, g->nitems = 0;
        fprintf(stderr, "[3d] peds: no GPU buffers for %s; drawn as sprites\n", m->name);
        return -1;
    }
    fprintf(stderr, "[3d] peds: %s (group %s): feet %.2f units under its origin at %s, strides walk %.3f run %.3f units/s "
            "(rate 1 at %.2f and %.2f blocks/s), %d rigid parts\n", m->name, m->group, g->foot, g->anim[G3P_IDLE]->name,
            g->stride[G3P_WALK], g->stride[G3P_RUN], g->stride[G3P_WALK] * V3D_PED_BLOCKS_PER_UNIT,
            g->stride[G3P_RUN] * V3D_PED_BLOCKS_PER_UNIT, g->nrigid);
    g->state = 1;
    return 0;
}

/* The model the table's name stands for, looked up once a name (said once): -1 none. */
static int model_of_name(const char *name) {
    ptrdiff_t i = (name - g_t.names[0]) / G3P_NAME;
    int k = i >= 0 && i < G3P_TABLE_NAMES && name == g_t.names[i] ? (int)i : -1;
    if (k >= 0 && g_name_model[k] != -2) return g_name_model[k];
    const g3p_model_t *m = g3p_model(&g_c, name);
    int r = m ? (int)(m - g_c.models) : -1;
    if (!m) fprintf(stderr, "[3d] peds: the table names %s, which is not in the cache; those peds are drawn as sprites\n", name);
    if (k >= 0) g_name_model[k] = (int16_t)r;
    return r;
}

/* ---- drawing ---- */
typedef struct { float col[4]; float shade[4]; float sun[4]; float light[4]; } pd_t;   /* the shader's PD */

int gta2_view3d_peds_frame(id<MTLRenderCommandEncoder> enc, const void *u, size_t ulen, double game_t, uint64_t tick, int reset) {
    g_frame_ok = 0, g_bound = 0;
    if (g_exit) return 0;
    if (!g_draw_thread_set) g_draw_thread = pthread_self(), g_draw_thread_set = 1;
    int want = gta_menu_gta2_peds3d();
    if (want != g_want_said) {
        fprintf(stderr, "[3d] peds: %s (the option)\n", want ? "GTA III models" : "sprites");
        g_want_said = want;
    }
    if (!want) {
        if (g_open) cache_close(), fprintf(stderr, "[3d] peds: the GTA III people freed\n");
        g_failed = 0;                                /* turned on again later: tried again */
        return 0;
    }
    if (!g_open && !g_failed) cache_open();
    if (!g_open) return 0;
    if (gpu_init(enc.device) != 0) return 0;
    if (ulen > sizeof g_u) return 0;
    /* the game's time and tick: a new level or view (reset), or either going back, starts the animations anew */
    if (reset || !g_have_t || game_t < g_prev_t || tick < g_tick) g3p_pool_init(&g_pool, TICKS_PER_S), g_dt = 0;
    else g_dt = (float)(game_t - g_prev_t);
    g_prev_t = game_t, g_have_t = 1, g_tick = tick;
    memcpy(g_u, u, ulen), g_ulen = ulen;
    g_rep_frames++;
    g_frame_ok = 1;
    return 1;
}

static void bind_frame(id<MTLRenderCommandEncoder> e) {
    [e setRenderPipelineState:g_pp];
    [e setDepthStencilState:g_ds];
    [e setCullMode:MTLCullModeNone];
    [e setVertexBytes:g_u length:g_ulen atIndex:1];
    [e setFragmentBytes:g_u length:g_ulen atIndex:0];
    [e setFragmentSamplerState:g_smp atIndex:0];
    g_bound = 1;
}

/* A (remap, set) the table has no model for, said once each. */
static void nokey_note(int remap, int set) {
    static uint8_t said[256][4];
    int r = remap & 0xFF, s = set >= 0 && set < 3 ? set : 3;
    if (said[r][s]) return;
    said[r][s] = 1;
    fprintf(stderr, "[3d] peds: no model in the table for remap %d set %d; those peds are drawn as sprites\n", remap, set);
}

int gta2_view3d_peds_draw(id<MTLRenderCommandEncoder> e, const v3d_ped_t *p) {
    if (!g_frame_ok) return 0;
    if (!p->ped) { g_n_unread++; return 0; }
    if (!v3d_ped_gate(p->state)) { g_n_state[p->state >= 0 && p->state < V3D_PED_STATES ? p->state : V3D_PED_STATES]++; return 0; }
    if (p->flags & 0x02000000u) { g_n_hidden++; return 0; }   /* hidden: as sub_004BE060 tests it (0x004BE30B) */
    if (p->in_car) { g_n_car++; return 0; }
    const char *name = g3p_table_pick(&g_t, p->remap, p->set, p->is_player, p->ped);
    if (!name) { g_n_nokey++, nokey_note(p->remap, p->set); return 0; }
    int mi = model_of_name(name);
    if (mi < 0) { g_n_missing++; return 0; }
    id<MTLDevice> dev = e.device;
    if (model_make(dev, mi) != 0) { g_n_nogpu++; return 0; }
    g3p_slot_t *s = g3p_pool_get(&g_pool, p->ped, name, p->tick_pos, g_tick);
    if (!s) { g_n_full++; return 0; }
    const g3p_model_t *m = &g_c.models[mi];
    const pmodel_t *g = &g_pm[mi];

    /* the clip, from the speed over the ground; played at that speed */
    float speed = g3p_speed_note(s, p->tick_pos, g_tick, TICKS_PER_S);
    int clip = g3p_choose_hyst(s->clip, speed, V3D_PED_WALK_MIN, V3D_PED_RUN_MIN, V3D_PED_HYST);
    g3p_step(s, clip, speed, g->stride[clip], V3D_PED_BLOCKS_PER_UNIT, g_dt, g->dur);
    float pal[G3P_MAX_BONES][12], world[G3P_MAX_BONES][12], out[PAL_N][12];
    g3p_pose_full(m, g->anim[s->clip], s->t, s->prev_clip >= 0 ? g->anim[s->prev_clip] : NULL, s->prev_t, s->blend, 1, pal, world);

    /* model to world: GTA III's +X right, +Y forward, +Z up onto the ped's right, its heading and up (as
     * v3d_car_matrix maps a car), scaled, its feet on the ped's z */
    const float sc = V3D_PED_BLOCKS_PER_UNIT, h = p->heading + V3D_PED_YAW;
    float fx = sinf(h), fy = -cosf(h), rx = -fy, ry = fx;
    float w[12] = { sc * rx, sc * fx, 0, p->pos[0], sc * ry, sc * fy, 0, p->pos[1], 0, 0, sc, p->pos[2] + g->foot * sc };
    for (int i = 0; i < G3P_MAX_BONES; i++) m34_mul(w, pal[i], out[i]);
    for (int r = 0; r < g->nrigid; r++) {
        float rm[12];
        g3p_rigid_matrix(world[g->rigid_bone[r]], g->rigid_m[r], rm);
        m34_mul(w, rm, out[G3P_MAX_BONES + r]);
    }

    if (!g_bound) bind_frame(e);
    [e setVertexBuffer:g->vb offset:0 atIndex:0];
    [e setVertexBytes:out length:sizeof out[0] * (size_t)(G3P_MAX_BONES + g->nrigid) atIndex:3];
    pd_t d;
    float sun[3] = { -0.4f, -0.3f, 0.85f }, l = sqrtf(sun[0] * sun[0] + sun[1] * sun[1] + sun[2] * sun[2]);   /* the cars' */
    d.sun[0] = sun[0] / l, d.sun[1] = sun[1] / l, d.sun[2] = sun[2] / l, d.sun[3] = 0;
    d.shade[0] = p->shade[0], d.shade[1] = p->shade[1], d.shade[2] = p->shade[2], d.shade[3] = p->alpha;
    for (int i = 0; i < g->nitems; i++) {
        const item_t *it = &g->items[i];
        id<MTLTexture> t = it->tex != G3C_NO_TEXTURE ? texture(dev, it->tex) : nil;
        memcpy(d.col, it->rgba, sizeof d.col);
        d.light[0] = AMBIENT, d.light[1] = SUN, d.light[2] = t ? 1.0f : 0.0f, d.light[3] = 0;
        [e setFragmentBytes:&d length:sizeof d atIndex:1];
        [e setFragmentTexture:t ? t : g_white atIndex:0];
        [e drawIndexedPrimitives:MTLPrimitiveTypeTriangle indexCount:it->count indexType:MTLIndexTypeUInt32 indexBuffer:g->ib
               indexBufferOffset:(NSUInteger)it->first * 4];
    }
    g_n_model++;
    return 1;
}

void gta2_view3d_peds_end(void) {
    g_frame_ok = 0;
    if (!g_open) return;
    uint32_t t = hle_ticks_ms();
    if (!g_rep_t0) g_rep_t0 = t;
    if (t - g_rep_t0 < 5000 || !g_rep_frames) return;
    double f = (double)g_rep_frames;
    char st[256];
    size_t at = 0;
    uint64_t gated = 0;
    st[0] = 0;
    for (int k = 0; k <= V3D_PED_STATES; k++) {
        gated += g_n_state[k];
        if (!g_n_state[k] || at + 24 >= sizeof st) continue;
        if (k == V3D_PED_STATES) at += (size_t)snprintf(st + at, sizeof st - at, "%sother %.1f", at ? ", " : "", g_n_state[k] / f);
        else at += (size_t)snprintf(st + at, sizeof st - at, "%s%d %.1f", at ? ", " : "", k, g_n_state[k] / f);
    }
    uint64_t kept = gated + g_n_hidden + g_n_car + g_n_nokey + g_n_missing + g_n_nogpu + g_n_full + g_n_unread;
    fprintf(stderr, "[3d] peds: a frame over %llu frames: %.1f GTA III models, sprites %.1f (by state:%s%s; hidden %.1f, in a car %.1f, "
            "no model in the table %.1f, not in the cache %.1f, no GPU model %.1f, pool full %.1f, not read %.1f)\n",
            (unsigned long long)g_rep_frames, g_n_model / f, kept / f, at ? " " : " none", st, g_n_hidden / f, g_n_car / f,
            g_n_nokey / f, g_n_missing / f, g_n_nogpu / f, g_n_full / f, g_n_unread / f);
    g_rep_t0 = t, g_rep_frames = g_n_model = g_n_hidden = g_n_car = g_n_nokey = g_n_missing = g_n_nogpu = g_n_full = g_n_unread = 0;
    memset(g_n_state, 0, sizeof g_n_state);
}

void gta2_view3d_peds_exit(void) {
    g_exit = 1;
    if (g_draw_thread_set && pthread_equal(pthread_self(), g_draw_thread)) {
        cache_close();
        [g_pp release], [g_ds release], [g_smp release], [g_white release];
        g_pp = nil, g_ds = nil, g_smp = nil, g_white = nil, g_gpu = 0;
    } else if (g_open) {
        fprintf(stderr, "[3d] peds: the process leaves from %s; the models are left to its end\n",
                g_draw_thread_set ? "another thread" : "before any 3D frame");
    }
}
