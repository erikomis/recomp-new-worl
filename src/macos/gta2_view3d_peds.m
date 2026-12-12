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
 * People stage 2, Part A (gta2_view3d_peds.h): each ped goes through one
 * dispatch, in this order: 1. the car states (a door: draw_door; the jacked:
 * draw_jacked), 2. the falls (Part B), 3. the combat (Part C), 4. locomotion
 * (draw_loco: stage 1's clips above), 5. anything else, the sprite, counted
 * by state. Every branch poses through the action layer (g3p_act_step, a
 * pose, g3p_act_finish, or g3p_act_hold for the last known pose) and draws
 * with ped_submit; Part A keeps its memory in the slot's user[0] (U_*). The
 * seated (gta2_view3d_peds_seated) sit in the GTA III car the cars drew this
 * frame (gta2_view3d_cars_pose), at its scale, with no shadow.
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
#include "gta2_peds3d_car.h"
#include "gta2_view3d.h"
#include "gta2_view3d_carfit.h"
#include "gta2_view3d_cars.h"
#include "gta2_view3d_peds.h"
#include "gta2_view3d_shadow.h"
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
static const g3p_anim_t *g_car_anim[G3PC_CLIPS][2];  /* Part A's clips by side (g3pc_clip_name), looked up when the cache
                                                       opens; NULL: the cache lacks it (said once), its state keeps the sprite */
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
/* ...people stage 2, Part A: the models at a door (on the 3D car, at the GTA2 door point), the jacked, the held poses; the
 * sprites for a missing clip or no scale; the seated drawn (drivers, passengers, of them shuffling) and not (no seat,
 * past 3, the car not a model, no model or clip for the ped) */
static uint64_t g_n_door3d, g_n_doorfb, g_n_jacked, g_n_hold, g_n_clipmiss, g_n_noscale, g_n_seat_drv, g_n_seat_pas,
    g_n_shuffle, g_n_seat_none, g_n_seat_past, g_n_seat_nocar, g_n_seat_nomodel;

/* Part A's memory in a slot's user[0] (a slot reset zeroes it): */
#define U_PULLED 0x01u       /* the ped pulled a driver out (a pull-out seen in state 6 or 9): state 6's get-in follows one */
#define U_RHS 0x02u          /* its last door was on the model's right (RHS) */
#define U_SEAT_SHIFT 2       /* bits 2..4: its last seat (the model's G3PC_SEAT_*) + 1; 0 none */
#define U_SHUFFLED 0x20u     /* seated as the driver after a right door: CAR_shuffle_RHS has played */
#define U_SEATED 0x40u       /* seated on its last frame */
#define U_ST18 0x80u         /* in state 18 on its last frame (hidden, transitional: a ped created at a jack, the trace) */
#define U_JACKED 0x100u      /* thrown out of its car: state 8 plays car_jackedLHS */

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
    memset(g_car_anim, 0, sizeof g_car_anim);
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

/* People stage 2's clips (final review, Important 2): Part A's are every g3pc_clip_name (Parts B and C add their own
 * lists here). A cache converted before they joined pedclips.txt lacks them: said once, by name, with "convert again";
 * a state whose clip is missing then keeps its sprite (counted "clip missing"), never another clip. */
static void stage2_clips(const char *dir) {
    static int said;
    const char *names[2 * G3PC_CLIPS];
    char buf[512];
    int n = 0;
    for (int c = 0; c < G3PC_CLIPS; c++)
        for (int r = 0; r < 2; r++) {
            const char *nm = g3pc_clip_name(c, r);
            int dup = 0;
            for (int k = 0; k < n; k++) dup |= !strcmp(names[k], nm);   /* CAR_sit, CAR_sitp, CAR_shuffle_RHS: one side */
            if (!dup) names[n++] = nm;
            g_car_anim[c][r] = g3p_anim(&g_c, nm);
        }
    if (g3p_missing(&g_c, names, n, buf, sizeof buf) > 0 && !said++)
        fprintf(stderr, "[3d] peds: the cache lacks %s; convert again for people stage 2 (python3 tools/gta3_xbox_peds.py "
                "convert <iso> %s); those states keep their sprites\n", buf, dir);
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
    stage2_clips(dir);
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

/* The model of a key (the table's pick, stable by key), looked up in the cache and made on the GPU: its index, or -1
 * no model in the table (said once), -2 not in the cache, -3 no GPU model. */
static int pick_model(id<MTLDevice> dev, int remap, int set, int is_player, uint32_t key, const char **name_out) {
    const char *name = g3p_table_pick(&g_t, remap, set, is_player, key);
    if (!name) { nokey_note(remap, set); return -1; }
    int mi = model_of_name(name);
    if (mi < 0) return -2;
    if (model_make(dev, mi) != 0) return -3;
    *name_out = name;
    return mi;
}

/* The skin draw of model mi posed (pal, world: g3p_act_finish's or g3p_act_hold's) at w (model to world, 3x4), lit by
 * shade and faded by alpha, and GTA III's blob under the feet at shadow (NULL: none, a seated ped), turned to heading.
 * Every branch's last step. */
static void ped_submit(id<MTLRenderCommandEncoder> e, int mi, float pal[G3P_MAX_BONES][12], float world[G3P_MAX_BONES][12],
                       const float w[12], const float shade[3], float alpha, const float *shadow, float heading) {
    const pmodel_t *g = &g_pm[mi];
    id<MTLDevice> dev = e.device;
    float out[PAL_N][12];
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
    d.shade[0] = shade[0], d.shade[1] = shade[1], d.shade[2] = shade[2], d.shade[3] = alpha;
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
    if (shadow) gta2_view3d_shadow_ped(shadow, heading, alpha);   /* GTA III's blob under the feet (gta2_view3d_shadow.h) */
}

/* A ped's model-to-world in a GTA III car: the car's matrix as drawn (column-major 4x4) times T(at) S(k), at in the car
 * model's units, made the people's 3x4 rows once here (Ruling A4's crossing: v3d_rows34_of_mat44). */
static void car_place(const v3d_car_pose_t *pose, const float at[3], float k, float w[12]) {
    float c[12], ts[12] = { k, 0, 0, at[0], 0, k, 0, at[1], 0, 0, k, at[2] };
    v3d_rows34_of_mat44(pose->m, c);
    m34_mul(c, ts, w);
}

/* One sprite of state st kept, counted by state (as stage 1). */
static void count_state(int st) { g_n_state[st >= 0 && st < V3D_PED_STATES ? st : V3D_PED_STATES]++; }

/* 4. Locomotion (states 0, 1, 2 and 5): stage 1's clip from the speed over the ground, through the action layer
 * (G3P_ACT_LOCO), at the scale off a car (V3D_PED_BLOCKS_PER_UNIT, blended back from a car's). */
static int draw_loco(id<MTLRenderCommandEncoder> e, const v3d_ped_t *p, int mi, g3p_slot_t *s) {
    const g3p_model_t *m = &g_c.models[mi];
    const pmodel_t *g = &g_pm[mi];
    float sc = g3p_scale_step(s, V3D_PED_BLOCKS_PER_UNIT, g_dt);
    if (!(sc > 0.0f)) { g_n_noscale++; return 0; }
    /* the clip, from the speed over the ground; played at that speed */
    float speed = g3p_speed_note(s, p->tick_pos, g_tick, TICKS_PER_S);
    int clip = g3p_choose_hyst(s->clip, speed, V3D_PED_WALK_MIN, V3D_PED_RUN_MIN, V3D_PED_HYST);
    g3p_step(s, clip, speed, g->stride[clip], sc, g_dt, g->dur);
    g3p_act_step(s, G3P_ACT_LOCO, g_dt);
    g3p_locals_t l;
    g3p_slot_locals(m, s, g->anim, &l);
    /* model to world: GTA III's +X right, +Y forward, +Z up onto the ped's right, its heading and up (as
     * v3d_car_matrix maps a car), scaled, its feet on the ped's z */
    float wn[12], w[12], pal[G3P_MAX_BONES][12], world[G3P_MAX_BONES][12];
    g3p_world_matrix(p->heading + V3D_PED_YAW, p->pos, g->foot, sc, wn);
    g3p_act_finish(m, s, &l, G3P_ROOT_DROP_XY, wn, pal, world, w);
    s->user[0] = 0;                                  /* off any car */
    ped_submit(e, mi, pal, world, w, p->shade, p->alpha, p->pos, p->heading);
    g_n_model++;
    return 1;
}

/* 1. A car's door (states 6, 7, 9, with p->car): the clip and phase from the game (g3pc_door_phase); the side and seat
 * from the door's place in the car's CARI list (g3pc_door_map, g3pc_flip_door for a turned model, g3pc_seat_of_door).
 * With the car drawn as a GTA III model that has that door and seat, the ped is anchored in the car (g3pc_anchor: the
 * get-in's last root, or the get-out's first, on the seat) at the car's scale; else (decision 6) the same clip at the
 * CARI door point, facing the car, at V3D_PED_BLOCKS_PER_UNIT. A frame that is no door frame holds the last pose. */
static int draw_door(id<MTLRenderCommandEncoder> e, const v3d_ped_t *p, int mi, g3p_slot_t *s) {
    const g3p_model_t *m = &g_c.models[mi];
    const pmodel_t *g = &g_pm[mi];
    uint32_t u = s->user[0];
    int clip = -1, st = p->state, exit = st == 7;
    float phase = 0;
    int rc = g3pc_door_phase(st, p->frame, p->ticks, p->per, (u & U_PULLED) != 0, &clip, &phase);
    int gcar = g3pc_door_map(p->ndoors, p->doors_rx, p->doors_ry, p->door), seat = -1;
    v3d_car_pose_t pose;
    float seatp[3];
    int anchored = 0;
    if (gta2_view3d_cars_pose(p->car, &pose) && pose.scale_frame > 0.0f) {
        int gm = g3pc_flip_door(gcar, pose.flip);
        seat = g3pc_seat_of_door(gm);
        anchored = gm >= 0 && (pose.model->door_mask >> gm & 1u) && g3pc_seat_pos(pose.model, seat, seatp) == 0;
    }
    int side = anchored ? g3pc_side_of_seat(seat)
             : gcar >= 0 ? g3pc_side_of_seat(g3pc_seat_of_door(gcar))
             : p->door_pt_ok && p->door_rx < 0;      /* a marker door or none: by its CARI point (-rx the car's right) */
    const g3p_anim_t *a = rc == 0 ? g_car_anim[clip][side] : NULL;
    const g3p_anim_t *ref = anchored ? g_car_anim[exit ? G3PC_GETOUT : G3PC_GETIN][side] : NULL;
    if ((rc == 0 && !a) || (anchored && !ref)) { g_n_clipmiss++; return 0; }
    float sc = g3p_scale_step(s, anchored ? pose.scale : V3D_PED_BLOCKS_PER_UNIT, g_dt);
    if (!(sc > 0.0f)) { g_n_noscale++; return 0; }
    float wn[12];
    if (anchored) {
        float root[3], anchor[3];
        g3p_root_at(m, ref, exit ? 0.0f : ref->duration, G3P_HOLD, root);
        seatp[2] += V3D_SEAT_LIFT;
        g3pc_anchor(seatp, root, anchor);
        car_place(&pose, anchor, sc / pose.scale_frame, wn);   /* k: the ped's world size is exactly the slot's scale */
    } else {
        float at[3] = { p->pos[0], p->pos[1], p->pos[2] }, h = p->car_ok ? p->car_heading : p->heading;
        if (p->car_ok && p->door_pt_ok) {            /* the CARI point: +rx the car's left, +ry its nose, 64 a block */
            float fx = sinf(h), fy = -cosf(h), rx = cosf(h), ry = sinf(h);   /* forward and right on the y-down map */
            float l = -p->door_rx / 64.0f, f = p->door_ry / 64.0f;
            at[0] = p->car_pos[0] + l * rx + f * fx, at[1] = p->car_pos[1] + l * ry + f * fy, at[2] = p->car_pos[2];
        }
        g3p_world_matrix(h + V3D_PED_YAW, at, g->foot, sc, wn);
    }
    float w[12], pal[G3P_MAX_BONES][12], world[G3P_MAX_BONES][12];
    if (rc != 0) {                                   /* no door frame: the last known pose, at the door's place now */
        if (g3p_act_hold(m, s, wn, pal, world) != 0) { count_state(st); return 0; }
        memcpy(w, wn, sizeof w);
        g_n_hold++;
    } else {
        if (clip == G3PC_PULLOUT) u |= U_PULLED;
        g3p_act_t act = { a, g3p_once_time(a, phase), G3P_HOLD, NULL, 0.0f, G3P_HOLD, G3P_ROOT_KEEP };
        g3p_act_step(s, g3p_act_key(&act), g_dt);
        g3p_locals_t l;
        g3p_act_locals(m, &act, &l);
        g3p_act_finish(m, s, &l, G3P_ROOT_KEEP, wn, pal, world, w);
    }
    s->user[0] = (st == 7 ? 0u : (u & U_PULLED)) | (side ? U_RHS : 0u) |
                 (anchored ? (uint32_t)(seat + 1) << U_SEAT_SHIFT : 0u);
    ped_submit(e, mi, pal, world, w, p->shade, p->alpha, p->pos, p->heading);
    if (anchored) g_n_door3d++;
    else g_n_doorfb++;
    g_n_model++;
    return 1;
}

/* 1. The driver thrown out (state 8 after a seat, after state 18, or first seen in it): car_jackedLHS (the driver's
 * side, door 0), phased by the game's 4 frames, its root's x and y dropped at the ped's GTA2 place: the game throws
 * the victim at once (the trace). */
static int draw_jacked(id<MTLRenderCommandEncoder> e, const v3d_ped_t *p, int mi, g3p_slot_t *s) {
    const g3p_model_t *m = &g_c.models[mi];
    const pmodel_t *g = &g_pm[mi];
    const g3p_anim_t *a = g_car_anim[G3PC_JACKED][0];
    if (!a) { g_n_clipmiss++; return 0; }
    float sc = g3p_scale_step(s, V3D_PED_BLOCKS_PER_UNIT, g_dt);
    if (!(sc > 0.0f)) { g_n_noscale++; return 0; }
    float wn[12], w[12], pal[G3P_MAX_BONES][12], world[G3P_MAX_BONES][12];
    g3p_world_matrix(p->heading + V3D_PED_YAW, p->pos, g->foot, sc, wn);
    float ph = g3p_game_phase(p->frame, (float)p->ticks, p->per, 4);
    if (ph < 0.0f) {                                 /* the frame clock unread: the last known pose */
        if (g3p_act_hold(m, s, wn, pal, world) != 0) { count_state(p->state); return 0; }
        memcpy(w, wn, sizeof w);
        g_n_hold++;
    } else {
        g3p_act_t act = { a, g3p_once_time(a, ph), G3P_HOLD, NULL, 0.0f, G3P_HOLD, G3P_ROOT_DROP_XY };
        g3p_act_step(s, g3p_act_key(&act), g_dt);
        g3p_locals_t l;
        g3p_act_locals(m, &act, &l);
        g3p_act_finish(m, s, &l, G3P_ROOT_DROP_XY, wn, pal, world, w);
    }
    s->user[0] = U_JACKED;
    ped_submit(e, mi, pal, world, w, p->shade, p->alpha, p->pos, p->heading);
    g_n_jacked++, g_n_model++;
    return 1;
}

int gta2_view3d_peds_draw(id<MTLRenderCommandEncoder> e, const v3d_ped_t *p) {
    if (!g_frame_ok) return 0;
    if (!p->ped) { g_n_unread++; return 0; }
    int st = p->state;
    int loco = v3d_ped_gate(st), door = (st == 6 || st == 7 || st == 9) && p->car, st8 = st == 8, st18 = st == 18;
    if (!loco && !door && !st8 && !st18) { count_state(st); return 0; }
    if (!st18 && (p->flags & 0x02000000u)) { g_n_hidden++; return 0; }   /* hidden: as sub_004BE060 tests it (0x004BE30B) */
    if (!st18 && !door && p->in_car) { g_n_car++; return 0; }
    const char *name = NULL;
    int mi = pick_model(e.device, p->remap, p->set, p->is_player, p->ped, &name);
    if (mi < 0) {
        if (mi == -1) g_n_nokey++;
        else if (mi == -2) g_n_missing++;
        else g_n_nogpu++;
        return 0;
    }
    g3p_slot_t *s = g3p_pool_get(&g_pool, p->ped, name, p->tick_pos, g_tick);
    if (!s) { g_n_full++; return 0; }

    /* 1. the car states (Part A) */
    if (door) return draw_door(e, p, mi, s);
    if (st8 && ((s->user[0] & (U_SEATED | U_ST18 | U_JACKED)) || !s->act_have)) return draw_jacked(e, p, mi, s);
    if (st18) { s->user[0] = U_ST18; count_state(st); return 0; }   /* noted for the jack that follows; still the sprite */
    /* 2. the falls (Part B) and 3. the combat (Part C) go here */
    /* 4. locomotion */
    if (loco) return draw_loco(e, p, mi, s);
    /* 5. anything else: the sprite, counted by state */
    s->user[0] = 0;
    count_state(st);
    return 0;
}

/* A seated ped (decisions 3, 5, 9): CAR_sit for the driver, CAR_sitp for a passenger, its root kept, its origin on the
 * model's seat (+ V3D_SEAT_LIFT) in the GTA III car as drawn, at the car's scale; its slot the key's
 * (g3pc_seated_key), so the tick it sits takes over the door's pose, place and scale with a fade. A driver whose last
 * door was the model's right (RHS) plays CAR_shuffle_RHS first (decision 2b: anchored at the driver seat - its root's
 * end, on the game's clock since it sat), then sits. No shadow: the car's covers it. */
int gta2_view3d_peds_seated(id<MTLRenderCommandEncoder> e, const v3d_seated_t *q) {
    if (!g_frame_ok) return 0;
    v3d_car_pose_t pose;
    if (!gta2_view3d_cars_pose(q->car, &pose) || !(pose.scale_frame > 0.0f)) { g_n_seat_nocar++; return 0; }
    if (q->seat == V3D_SEAT_PAST) { g_n_seat_past++; return 0; }
    int ms = g3pc_flip_seat(q->seat, pose.flip), driver = q->seat == G3PC_SEAT_DRIVER;
    float seatp[3];
    if (ms < 0 || g3pc_seat_pos(pose.model, ms, seatp) != 0) { g_n_seat_none++; return 0; }
    const char *name = NULL;
    int mi = pick_model(e.device, q->remap, q->set, q->is_player, q->key, &name);
    const g3p_anim_t *sit = g_car_anim[driver ? G3PC_SIT : G3PC_SITP][0], *sh = g_car_anim[G3PC_SHUFFLE][1];
    if (mi < 0 || !sit) { g_n_seat_nomodel++; return 0; }
    const g3p_model_t *m = &g_c.models[mi];
    float wp[3];                                     /* the seat in the world: the slot's place (a jump resets it) */
    for (int r = 0; r < 3; r++) wp[r] = pose.m[r] * seatp[0] + pose.m[4 + r] * seatp[1] + pose.m[8 + r] * seatp[2] + pose.m[12 + r];
    g3p_slot_t *s = g3p_pool_get(&g_pool, q->key, name, wp, g_tick);
    float sc = s ? g3p_scale_step(s, pose.scale, g_dt) : 0.0f;
    if (!(sc > 0.0f)) { g_n_seat_nomodel++; return 0; }
    uint32_t u = s->user[0];
    int shuffle = 0;
    if (driver && ms == G3PC_SEAT_DRIVER && (u & U_RHS) && !(u & U_SHUFFLED)) {
        if (!sh) { g_n_seat_nomodel++; return 0; }   /* the cache lacks it (said once): never another clip */
        g3p_act_t sa = { sh, 0.0f, G3P_HOLD, NULL, 0.0f, G3P_HOLD, G3P_ROOT_KEEP };
        if (s->act_key == g3p_act_key(&sa) && s->act_age >= sh->duration) u |= U_SHUFFLED;   /* played through: it sits */
        else shuffle = 1;
    }
    float anchor[3] = { seatp[0], seatp[1], seatp[2] + V3D_SEAT_LIFT };
    g3p_act_t act = { sit, 0.0f, G3P_LOOP, NULL, 0.0f, G3P_LOOP, G3P_ROOT_KEEP };
    if (shuffle) {
        float re[3];
        g3p_root_at(m, sh, sh->duration, G3P_HOLD, re);
        g3pc_anchor(anchor, re, anchor);
        act.a = sh, act.mode = G3P_HOLD;
    }
    g3p_act_step(s, g3p_act_key(&act), g_dt);
    act.t = s->act_age;                              /* the shuffle on the game's clock since it began; the sit looped */
    g3p_locals_t l;
    g3p_act_locals(m, &act, &l);
    float wn[12], w[12], pal[G3P_MAX_BONES][12], world[G3P_MAX_BONES][12];
    car_place(&pose, anchor, sc / pose.scale_frame, wn);
    g3p_act_finish(m, s, &l, G3P_ROOT_KEEP, wn, pal, world, w);
    s->user[0] = (u & (U_RHS | U_SHUFFLED)) | U_SEATED | (uint32_t)(ms + 1) << U_SEAT_SHIFT;
    ped_submit(e, mi, pal, world, w, q->shade, q->alpha, NULL, 0.0f);
    if (shuffle) g_n_shuffle++;
    if (driver) g_n_seat_drv++;
    else g_n_seat_pas++;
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
    uint64_t kept = gated + g_n_hidden + g_n_car + g_n_nokey + g_n_missing + g_n_nogpu + g_n_full + g_n_clipmiss + g_n_noscale +
                    g_n_unread;
    fprintf(stderr, "[3d] peds: a frame over %llu frames: %.1f GTA III models (at a door %.1f on the 3D car, %.1f at the GTA2 "
            "door point (door fallback); victims %.1f; holds %.1f), sprites %.1f (by state:%s%s; hidden %.1f, in a car %.1f, "
            "no model in the table %.1f, not in the cache %.1f, no GPU model %.1f, pool full %.1f, clip missing %.1f, "
            "no scale %.1f, not read %.1f); seated %.1f drivers, %.1f passengers (shuffles %.1f); not seated: no seat %.1f, "
            "past 3 %.1f, the car not a model %.1f, no model or clip %.1f\n",
            (unsigned long long)g_rep_frames, g_n_model / f, g_n_door3d / f, g_n_doorfb / f, g_n_jacked / f, g_n_hold / f,
            kept / f, at ? " " : " none", st, g_n_hidden / f, g_n_car / f, g_n_nokey / f, g_n_missing / f, g_n_nogpu / f,
            g_n_full / f, g_n_clipmiss / f, g_n_noscale / f, g_n_unread / f, g_n_seat_drv / f, g_n_seat_pas / f,
            g_n_shuffle / f, g_n_seat_none / f, g_n_seat_past / f, g_n_seat_nocar / f, g_n_seat_nomodel / f);
    g_rep_t0 = t, g_rep_frames = g_n_model = g_n_hidden = g_n_car = g_n_nokey = g_n_missing = g_n_nogpu = g_n_full = g_n_unread = 0;
    g_n_door3d = g_n_doorfb = g_n_jacked = g_n_hold = g_n_clipmiss = g_n_noscale = 0;
    g_n_seat_drv = g_n_seat_pas = g_n_shuffle = g_n_seat_none = g_n_seat_past = g_n_seat_nocar = g_n_seat_nomodel = 0;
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
