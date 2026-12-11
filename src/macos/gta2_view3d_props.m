/*
 * gta2_view3d_props.m - GTA2 in 3D (mode B): the street props drawn with the
 * user's own GTA III models. See gta2_view3d_props.h.
 *
 * Stage 1, the lamps (the spec's "No jogo: mobília de ladrilho"):
 *  - the placement is gta2_props3d.c's (g3o_place_map): the table's tiles on
 *    the map's floating lids become instances of GTA III models, and the faces
 *    it hides (the replaced lid, GTA2's own pole sides) are left out of the
 *    chunks' meshes through v3d_chunk_faces_skip (gta2_view3d.m's
 *    chunk_build);
 *  - it runs at a level's (or the view's) first map, again whenever a chunk's
 *    hash changes (a block destroyed, a mission's map change), and when the
 *    option or the cache changes; every chunk whose hidden faces changed is
 *    made again (the old skips kept and compared chunk by chunk: an instance
 *    names only the chunks of its tiles, but GTA2's pole may stand in
 *    another);
 *  - the drawing: each model's atomic has its GPU buffers, made once (the
 *    vertices as the cache has them, the indices widened to 32 bits), and
 *    each placement its instance buffer (the 3x4 and the light level at the
 *    foot), grouped by model and atomic. A frame draws, per model and atomic,
 *    the instances within the view's fog end, one instanced draw per material
 *    (its texture), the solid materials first, then the see-through ones (a
 *    material alpha under 255 or a texture with alpha, as the cars take
 *    them) blended far first, without writing the depth;
 *  - the light: the cars' rule without the sun (the props have no normals):
 *    the prelight plus the cars' ambient (0.55), times the scene's tint and
 *    the light level of the ground's lid at the foot (the lid word's bits
 *    10-11, the city's own lid levels);
 *  - the logs: a line at the cache's open (and once, the models the table
 *    names that the cache lacks), a line a level with the props placed and the
 *    tiles kept by reason, and every 5 s under GTA2_3D_CHECK=props the props
 *    drawn a frame.
 *
 * Resources: the cache, the table, the placement's pool (sized once, at the
 * open) and the models' buffers live while the option is on, opened at start
 * (gta2_main.c) or at the first map after the option turns on, and freed when
 * it turns off, all on the drawing thread but the start. If the cache, a
 * model's buffers or the GPU fail, everything goes and the tiles come back
 * (the chunks they were hidden in made again). Nothing is allocated a frame:
 * the lists of the instances drawn are the pool's, sized at the open.
 */
#import <Metal/Metal.h>
#include <limits.h>
#include <math.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include "win32hle.h"
#include "gta2_hle_extensions.h"
#include "gta2_props3d.h"
#include "gta2_view3d.h"
#include "gta2_view3d_cars.h"
#include "gta2_view3d_peds.h"                  /* V3D_PED_BLOCKS_PER_UNIT */
#include "gta2_view3d_props.h"
#include "gta2_view3d_shaders.metal.h"

int gta_menu_gta2_props3d(void);                                  /* gta_menu.c: 1 GTA III models, 0 tiles */
const char *gta_menu_gta2_props3d_dir(char *buf, size_t n);       /* ...the cache folder */
const char *gta_menu_gta2_dir(char *buf, size_t n);               /* ...the ini's folder */

#define AMBIENT 0.55f                                /* the cars' (gta2_view3d_cars.m): prelight + this */
#define POOL 16384                                   /* instances a placement can hold (wil places 706 lamps) */
#define CELLS (256 * 256 * 8)                        /* g3o_place_t's skip: a byte a block, ((y * 256) + x) * 8 + z */
#define VIS_MAX 1024                                 /* instances a draw: their list goes by setVertexBytes (4 KB) */

typedef struct {
    int state[G3O_MAX_ATOMICS];                      /* 0 not made, 1 made, -1 could not be */
    id<MTLBuffer> vb[G3O_MAX_ATOMICS], ib[G3O_MAX_ATOMICS];
    uint8_t *trans[G3O_MAX_ATOMICS];                 /* a sub-mesh's material is see-through */
    int any_trans[G3O_MAX_ATOMICS];
} gmodel_t;
typedef struct { int mi, atomic; uint32_t first, count, nvis; } group_t;   /* instances [first, first + count) of the buffer */
typedef struct { float r[12]; float misc[4]; } ginst_t;                    /* the shader's OI: 64 bytes */
typedef struct { float d; uint32_t i; } far_t;
typedef struct { float col[4]; float light[4]; } od_t;                     /* the shader's OD */

static g3o_cache_t g_c;
static g3o_table_t g_t;
static g3o_place_t g_p;
static uint8_t *g_skip_old;                          /* the skips before a placement, for the chunks to make again */
static int g_open;                                   /* the cache, the table and the pool */
static int g_placed;                                 /* g_p's skips are the meshes' (the placement drawn) */
static int g_failed;                                 /* the cache, the GPU or a model could not be: said; tried again once the option was off */
static int g_want_said = -1;
static int g_exit;
static pthread_t g_draw_thread;
static int g_draw_thread_set;
static gmodel_t *g_gm;
static id<MTLTexture> *g_tex;
static int8_t *g_tex_state;                          /* 0 not made, 1 made, -1 could not be */
static uint32_t *g_gcount;                           /* [nmodels * 2]: instances by model and atomic, then where they go */
static group_t *g_groups;
static int g_ngroups;
static float (*g_pos)[4];                            /* an instance's centre and radius (blocks), in the buffer's order */
static far_t *g_far;
static uint32_t *g_vis;
static id<MTLBuffer> g_inst;
static id<MTLRenderPipelineState> g_pp_solid, g_pp_blend;
static id<MTLDepthStencilState> g_ds_write, g_ds_test;
static id<MTLSamplerState> g_smp;
static id<MTLTexture> g_white;
static int g_gpu;                                    /* 1 made, -1 could not be */

/* GTA2_3D_CHECK=props: the 5 s line's counts. */
static uint32_t g_rep_t0;
static uint64_t g_rep_frames, g_n_drawn, g_n_far, g_n_draws;

static int check_on(void) {
    static int on = -1;
    if (on < 0) on = getenv("GTA2_3D_CHECK") && strstr(getenv("GTA2_3D_CHECK"), "props");
    return on;
}
static double now_s(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return (double)t.tv_sec + t.tv_nsec * 1e-9; }
static int exists(const char *path) { struct stat st; return stat(path, &st) == 0; }

/* ---- the cache ---- */

static void gpu_models_free(void) {
    for (uint32_t i = 0; g_gm && i < g_c.nmodels; i++)
        for (int a = 0; a < G3O_MAX_ATOMICS; a++) [g_gm[i].vb[a] release], [g_gm[i].ib[a] release], free(g_gm[i].trans[a]);
    free(g_gm), g_gm = NULL;
    for (uint32_t i = 0; g_tex && i < g_c.ntextures; i++) [g_tex[i] release];
    free(g_tex), g_tex = NULL;
    free(g_tex_state), g_tex_state = NULL;
}

static void cache_close(void) {
    if (!g_open) return;
    gpu_models_free();
    [g_inst release], g_inst = nil;
    free(g_skip_old), free(g_gcount), free(g_groups), free(g_pos), free(g_far), free(g_vis);
    g_skip_old = NULL, g_gcount = NULL, g_groups = NULL, g_pos = NULL, g_far = NULL, g_vis = NULL;
    g3o_place_free(&g_p);
    g3o_table_free(&g_t);
    g3o_close(&g_c);
    g_open = 0, g_placed = 0, g_ngroups = 0;
}

/* The models the table names that the cache lacks, said once at the open (their tiles stay: `nomodel`). An index.txt cut
 * at a line's end reads as a shorter cache, so this is where a cut cache shows. */
static void say_missing(void) {
    char list[400];
    size_t at = 0;
    uint32_t n = 0;
    list[0] = 0;
    for (uint32_t i = 0; i < g_t.ntiles + g_t.nobjs; i++) {
        int nm = i < g_t.ntiles ? g_t.tiles[i].nmodels : g_t.objs[i - g_t.ntiles].pose == G3O_OBJ_HIDE ? 0 : 1;
        for (int k = 0; k < nm; k++) {
            const char *name = i < g_t.ntiles ? g_t.tiles[i].models[k] : g_t.objs[i - g_t.ntiles].model;
            if (g3o_model(&g_c, name) || strstr(list, name)) continue;   /* a name said once (a substring match only ever says fewer) */
            n++;
            if (at + strlen(name) + 8 < sizeof list) at += (size_t)snprintf(list + at, sizeof list - at, "%s%s", at ? ", " : "", name);
            else if (at >= 3 && at + 5 < sizeof list && strcmp(list + at - 3, "...")) at += (size_t)snprintf(list + at, sizeof list - at, ", ...");
        }
    }
    if (n) fprintf(stderr, "[3d] props: the table names %u model%s the cache lacks: %s; their tiles stay\n", n, n == 1 ? "" : "s", list);
}

static void cache_open(void) {
    char dir[PATH_MAX], idir[PATH_MAX], table[PATH_MAX], why[512];
    if (!gta_menu_gta2_props3d_dir(dir, sizeof dir)) {
        fprintf(stderr, "[3d] props: no folder for the GTA III models (no ini path); the map's tiles are drawn\n");
        g_failed = 1;
        return;
    }
    snprintf(table, sizeof table, "%s/gta2-gta3-props.txt", dir);
    if (!exists(table) && gta_menu_gta2_dir(idir, sizeof idir)) snprintf(table, sizeof table, "%s/gta2-gta3-props.txt", idir);
    if (g3o_open(&g_c, dir, why, sizeof why) != 0) {
        fprintf(stderr, "[3d] props: %s; the map's tiles are drawn (convert your own GTA III Xbox disc: "
                "python3 tools/gta3_xbox_props.py convert <iso> %s)\n", why, dir);
        g_failed = 1;
        return;
    }
    if (g3o_table_load(&g_t, table, why, sizeof why) != 0) {
        fprintf(stderr, "[3d] props: the table: %s; the map's tiles are drawn\n", why);
        g3o_close(&g_c);
        g_failed = 1;
        return;
    }
    uint32_t nm = g_c.nmodels ? g_c.nmodels : 1, nt = g_c.ntextures ? g_c.ntextures : 1;
    g_gm = calloc(nm, sizeof *g_gm);
    g_tex = calloc(nt, sizeof *g_tex);
    g_tex_state = calloc(nt, 1);
    g_gcount = calloc((size_t)nm * G3O_MAX_ATOMICS, sizeof *g_gcount);
    g_groups = calloc((size_t)nm * G3O_MAX_ATOMICS, sizeof *g_groups);
    g_skip_old = calloc(CELLS, 1);
    g_pos = calloc(POOL, sizeof *g_pos);
    g_far = calloc(POOL, sizeof *g_far);
    g_vis = calloc(POOL, sizeof *g_vis);
    int pool = g3o_place_init(&g_p, POOL);
    g_open = 1;                                      /* cache_close frees what was made */
    if (!g_gm || !g_tex || !g_tex_state || !g_gcount || !g_groups || !g_skip_old || !g_pos || !g_far || !g_vis || pool != 0) {
        cache_close();
        fprintf(stderr, "[3d] props: no memory for the models' state and the placement; the map's tiles are drawn\n");
        g_failed = 1;
        return;
    }
    g_failed = 0;
    fprintf(stderr, "[3d] props: GTA III models from %s: %u models, %u textures (disc %.12s...); the table %s, %u tile lines, "
            "%u object lines; %.4f blocks a GTA III unit\n", dir, g_c.nmodels, g_c.ntextures, g_c.sha256, table, g_t.ntiles,
            g_t.nobjs, V3D_PED_BLOCKS_PER_UNIT);
    say_missing();
}

void gta2_view3d_props_start(void) {
    if (!g_gta2_3d_want) return;                     /* read at the first 3D frame, if F9 turns the view on */
    if (gta_menu_gta2_props3d()) cache_open();
    else fprintf(stderr, "[3d] props: tiles (the option: [game] props3d=tiles)\n");
    g_want_said = gta_menu_gta2_props3d();
}

/* ---- the GPU ---- */

static int gpu_init(id<MTLDevice> dev) {
    if (g_gpu) return g_gpu > 0 ? 0 : -1;
    g_gpu = -1;
    if (!dev) return -1;
    @autoreleasepool {
        NSError *err = nil;
        id<MTLLibrary> lib = [dev newLibraryWithSource:[NSString stringWithUTF8String:k_v3d_props_src] options:nil error:&err];
        if (!lib) {
            fprintf(stderr, "[3d] props: the shaders did not compile: %s\n", err ? err.localizedDescription.UTF8String : "?");
            return -1;
        }
        id<MTLFunction> v = [lib newFunctionWithName:@"v3d_prop_vs"], f = [lib newFunctionWithName:@"v3d_prop_fs"];
        for (int t = 0; t < 2; t++) {
            MTLRenderPipelineDescriptor *d = [[MTLRenderPipelineDescriptor alloc] init];
            d.vertexFunction = v, d.fragmentFunction = f;
            d.colorAttachments[0].pixelFormat = MTLPixelFormatBGRA8Unorm;
            d.depthAttachmentPixelFormat = MTLPixelFormatDepth32Float;
            if (t) {
                d.colorAttachments[0].blendingEnabled = YES;
                d.colorAttachments[0].sourceRGBBlendFactor = d.colorAttachments[0].sourceAlphaBlendFactor = MTLBlendFactorSourceAlpha;
                d.colorAttachments[0].destinationRGBBlendFactor = d.colorAttachments[0].destinationAlphaBlendFactor =
                    MTLBlendFactorOneMinusSourceAlpha;
            }
            id<MTLRenderPipelineState> p = v && f ? [dev newRenderPipelineStateWithDescriptor:d error:&err] : nil;
            if (!p) fprintf(stderr, "[3d] props: pipeline: %s\n", err ? err.localizedDescription.UTF8String : "?");
            if (t) g_pp_blend = p; else g_pp_solid = p;
            [d release];
        }
        [v release], [f release], [lib release];
        MTLDepthStencilDescriptor *dd = [[MTLDepthStencilDescriptor alloc] init];
        dd.depthCompareFunction = MTLCompareFunctionLess, dd.depthWriteEnabled = YES;
        g_ds_write = [dev newDepthStencilStateWithDescriptor:dd];
        dd.depthWriteEnabled = NO;
        g_ds_test = [dev newDepthStencilStateWithDescriptor:dd];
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
    if (!g_pp_solid || !g_pp_blend || !g_ds_write || !g_ds_test || !g_smp || !g_white) return -1;
    g_gpu = 1;
    return 0;
}

/* The cache's texture i on the GPU, made at its first use; nil if it cannot be (said once a kind): drawn untextured. */
static id<MTLTexture> texture(id<MTLDevice> dev, uint32_t i) {
    if (i >= g_c.ntextures) return nil;
    if (g_tex_state[i]) return g_tex_state[i] > 0 ? g_tex[i] : nil;
    g_tex_state[i] = -1;
    id<MTLTexture> x = gta2_view3d_g3_texture_make(dev, &g_c.textures[i], "props");
    if (!x) return nil;
    g_tex[i] = x, g_tex_state[i] = 1;
    return x;
}

/* A model's atomic on the GPU: its vertices as the cache has them, its indices as 32 bits. -1 if it cannot be (said). */
static int model_make(id<MTLDevice> dev, int mi, int ai) {
    gmodel_t *g = &g_gm[mi];
    if (g->state[ai]) return g->state[ai] > 0 ? 0 : -1;
    g->state[ai] = -1;
    const g3o_model_t *m = &g_c.models[mi];
    const g3o_atomic_t *a = &m->atomics[ai];
    uint32_t *ix = malloc(sizeof *ix * (a->nidx ? a->nidx : 1));
    g->trans[ai] = calloc(a->nsub ? a->nsub : 1, 1);
    if (!ix || !g->trans[ai] || !a->nverts || !a->nidx) {
        free(ix), free(g->trans[ai]), g->trans[ai] = NULL;
        fprintf(stderr, "[3d] props: %s's atomic %d has no geometry or no memory for it\n", m->name, ai);
        return -1;
    }
    for (uint32_t k = 0; k < a->nidx; k++) ix[k] = a->idx[k];
    g->vb[ai] = [dev newBufferWithBytes:a->verts length:sizeof *a->verts * a->nverts options:MTLResourceStorageModeShared];
    g->ib[ai] = [dev newBufferWithBytes:ix length:sizeof *ix * a->nidx options:MTLResourceStorageModeShared];
    free(ix);
    if (!g->vb[ai] || !g->ib[ai]) {
        [g->vb[ai] release], [g->ib[ai] release], g->vb[ai] = g->ib[ai] = nil;
        fprintf(stderr, "[3d] props: no GPU buffers for %s\n", m->name);
        return -1;
    }
    for (uint32_t s = 0; s < a->nsub; s++) {
        const g3c_sub_t *sb = &a->subs[s];
        g->trans[ai][s] = sb->rgba[3] < 255 || (sb->tex < g_c.ntextures && (g_c.textures[sb->tex].flags & 1));
        g->any_trans[ai] |= g->trans[ai][s];
    }
    g->state[ai] = 1;
    return 0;
}

/* The light level (0..3) of the ground's lid at an instance's foot: the block whose top the model's base stands on. */
static int foot_light(const v3d_dmap_t *m, const g3o_inst_t *in) {
    float x = in->m[3], y = in->m[7], z = in->m[11] + in->m[10] * in->model->bbox_min[2];
    int lv = (int)ceilf(z - 1e-3f) - 1;
    if (!(x >= 0 && y >= 0 && x < 256 && y < 256) || lv < 0 || lv > 7) return 0;
    const uint8_t *b = v3d_block(m, (int)x, (int)y, lv);
    unsigned lid = b ? (unsigned)(b[8] | b[9] << 8) : 0;
    return lid & 0x3FF ? (int)(lid >> 10 & 3) : 0;
}

/* The placement's instances on the GPU, grouped by model and atomic, and their models' buffers. -1 if any cannot be
 * (said): the caller takes the props away. */
static int instances_make(id<MTLDevice> dev, const v3d_dmap_t *m) {
    uint32_t nk = g_c.nmodels * G3O_MAX_ATOMICS, n = g_p.n;
    [g_inst release], g_inst = nil;
    g_ngroups = 0;
    memset(g_gcount, 0, sizeof *g_gcount * nk);
    for (uint32_t i = 0; i < n; i++) g_gcount[(uint32_t)(g_p.inst[i].model - g_c.models) * G3O_MAX_ATOMICS + (uint32_t)g_p.inst[i].atomic]++;
    uint32_t at = 0;
    for (uint32_t k = 0; k < nk; k++) {
        if (!g_gcount[k]) continue;
        int mi = (int)(k / G3O_MAX_ATOMICS), ai = (int)(k % G3O_MAX_ATOMICS);
        if (model_make(dev, mi, ai) != 0) return -1;
        g_groups[g_ngroups++] = (group_t){ mi, ai, at, g_gcount[k], 0 };
        uint32_t c = g_gcount[k];
        g_gcount[k] = at, at += c;                   /* now where the next of them goes */
    }
    if (!n) return 0;
    g_inst = [dev newBufferWithLength:sizeof(ginst_t) * n options:MTLResourceStorageModeShared];
    if (!g_inst) {
        fprintf(stderr, "[3d] props: no GPU buffer for %u instances\n", n);
        return -1;
    }
    ginst_t *gi = (ginst_t *)g_inst.contents;
    for (uint32_t i = 0; i < n; i++) {
        const g3o_inst_t *in = &g_p.inst[i];
        const g3o_model_t *md = in->model;
        uint32_t slot = g_gcount[(uint32_t)(md - g_c.models) * G3O_MAX_ATOMICS + (uint32_t)in->atomic]++;
        memcpy(gi[slot].r, in->m, sizeof gi[slot].r);
        gi[slot].misc[0] = (float)foot_light(m, in), gi[slot].misc[1] = gi[slot].misc[2] = gi[slot].misc[3] = 0;
        float c[3], h = 0;
        for (int r = 0; r < 3; r++) {
            float mc = 0.5f * (md->bbox_min[r] + md->bbox_max[r]), e = md->bbox_max[r] - md->bbox_min[r];
            c[r] = mc, h += e * e;
        }
        for (int r = 0; r < 3; r++) g_pos[slot][r] = in->m[4 * r] * c[0] + in->m[4 * r + 1] * c[1] + in->m[4 * r + 2] * c[2] + in->m[4 * r + 3];
        g_pos[slot][3] = 0.5f * sqrtf(h) * in->m[10];
    }
    return 0;
}

/* dirty[ci] set for each chunk whose skips differ between a and b (b NULL: none hidden); how many were not set before. */
static int chunks_changed(const uint8_t *a, const uint8_t *b, uint8_t dirty[V3D_NCHUNK]) {
    static const uint8_t zero[V3D_CHUNK * 8];
    int n = 0;
    for (int ci = 0; ci < V3D_NCHUNK; ci++) {
        int cx = ci % 16, cy = ci / 16, diff = 0;
        for (int y = cy * V3D_CHUNK; y < cy * V3D_CHUNK + V3D_CHUNK && !diff; y++) {
            size_t o = ((size_t)y * 256 + (size_t)cx * V3D_CHUNK) * 8;
            diff = memcmp(a + o, b ? b + o : zero, V3D_CHUNK * 8) != 0;
        }
        if (diff && !dirty[ci]) dirty[ci] = 1, n++;
    }
    return n;
}

/* Everything taken away (the option off, or a failure): the chunks whose faces were hidden marked, then the cache
 * closed, so that they are made again with the tiles. */
static int drop(uint8_t dirty[V3D_NCHUNK]) {
    int n = g_open && g_placed ? chunks_changed(g_p.skip, NULL, dirty) : 0;
    cache_close();
    return n;
}

static int place(const v3d_dmap_t *m, int anew, uint8_t dirty[V3D_NCHUNK]) {
    id<MTLDevice> dev = (id<MTLDevice>)hle_metal_device();
    int first = !g_placed;
    uint32_t was = g_placed ? g_p.n : 0;
    if (g_placed) memcpy(g_skip_old, g_p.skip, CELLS);
    else memset(g_skip_old, 0, CELLS);
    const char *st = v3d_style_name();
    double t0 = now_s();
    g3o_place_map(&g_p, m, &g_t, st, &g_c);
    double ms = (now_s() - t0) * 1000.0;
    if (instances_make(dev, m) != 0) {
        g_placed = 1;                                /* the skips just made go too: the chunks before them are the old ones' */
        memcpy(g_p.skip, g_skip_old, CELLS);
        int n = drop(dirty);
        g_failed = 1;
        fprintf(stderr, "[3d] props: the GTA III models could not be put on the GPU; the map's tiles are drawn\n");
        return n;
    }
    g_placed = 1;
    int n = chunks_changed(g_skip_old, g_p.skip, dirty);
    if (anew == 2 || first) {
        if (!st)
            fprintf(stderr, "[3d] props: the level's style is not wil, ste or bil; no props placed, the tiles stay\n");
        else
            fprintf(stderr, "[3d] props: %s: %u GTA III props placed; tiles kept: road %u, solid %u, off the map %u, no ground %u, "
                    "height %u, reach %u, no model %u, patch partly refused %u, patch with a tile in no crown %u, pool full %u "
                    "(%.1f ms, %d chunks made again)\n",
                    st, g_p.n, g_p.road, g_p.solid, g_p.offmap, g_p.noground, g_p.height, g_p.reach, g_p.nomodel,
                    g_p.patch_partial, g_p.patch_stray, g_p.full, ms, n);
    } else if (g_p.n != was) {
        fprintf(stderr, "[3d] props: the map changed: %u props placed (%u before), %d chunks made again (%.1f ms)\n", g_p.n, was, n, ms);
    }
    return n;
}

int gta2_view3d_props_map(const v3d_dmap_t *m, int anew, uint8_t dirty[V3D_NCHUNK]) {
    if (g_exit) return 0;
    if (!g_draw_thread_set) g_draw_thread = pthread_self(), g_draw_thread_set = 1;
    int want = gta_menu_gta2_props3d();
    if (want != g_want_said) {
        fprintf(stderr, "[3d] props: %s (the option)\n", want ? "GTA III models" : "tiles");
        g_want_said = want;
    }
    if (!want) {
        int n = 0;
        if (g_open) n = drop(dirty), fprintf(stderr, "[3d] props: the GTA III models freed; the map's tiles are back (%d chunks made again)\n", n);
        g_failed = 0;                                /* turned on again later: tried again */
        return n;
    }
    if (!g_open && !g_failed) cache_open();
    if (!g_open || !m) return 0;
    if (g_placed && !anew) return 0;
    if (gpu_init((id<MTLDevice>)hle_metal_device()) != 0) {
        int n = drop(dirty);
        g_failed = 1;
        fprintf(stderr, "[3d] props: no GPU pipeline; the map's tiles are drawn\n");
        return n;
    }
    return place(m, anew, dirty);
}

v3d_face_skip_fn gta2_view3d_props_skip(void **ctx) {
    if (g_open && g_placed && !g_exit) { *ctx = &g_p; return g3o_skip; }
    *ctx = NULL;
    return NULL;
}

/* ---- drawing ---- */

static int far_first(const void *a, const void *b) {
    float x = ((const far_t *)a)->d, y = ((const far_t *)b)->d;
    return x < y ? 1 : x > y ? -1 : 0;
}

/* A group's materials of one kind (solid, or see-through), for its instances listed in g_vis. */
static void draw_group(id<MTLRenderCommandEncoder> e, id<MTLDevice> dev, const group_t *g, int trans) {
    const gmodel_t *gm = &g_gm[g->mi];
    const g3o_atomic_t *a = &g_c.models[g->mi].atomics[g->atomic];
    const uint32_t *vis = g_vis + g->first;
    [e setVertexBuffer:gm->vb[g->atomic] offset:0 atIndex:0];
    for (uint32_t off = 0; off < g->nvis; off += VIS_MAX) {
        uint32_t cnt = g->nvis - off < VIS_MAX ? g->nvis - off : VIS_MAX;
        [e setVertexBytes:vis + off length:sizeof *vis * cnt atIndex:3];
        for (uint32_t s = 0; s < a->nsub; s++) {
            const g3c_sub_t *sb = &a->subs[s];
            if (gm->trans[g->atomic][s] != trans || !sb->count) continue;
            id<MTLTexture> t = sb->tex != G3C_NO_TEXTURE ? texture(dev, sb->tex) : nil;
            od_t d = { { sb->rgba[0] / 255.0f, sb->rgba[1] / 255.0f, sb->rgba[2] / 255.0f, sb->rgba[3] / 255.0f },
                       { AMBIENT, t ? 1.0f : 0.0f, trans ? 1.0f : 0.0f, 0 } };
            [e setFragmentBytes:&d length:sizeof d atIndex:1];
            [e setFragmentTexture:t ? t : g_white atIndex:0];
            [e drawIndexedPrimitives:MTLPrimitiveTypeTriangle indexCount:sb->count indexType:MTLIndexTypeUInt32
                         indexBuffer:gm->ib[g->atomic] indexBufferOffset:(NSUInteger)sb->first * 4 instanceCount:cnt];
            g_n_draws++;
        }
    }
}

void gta2_view3d_props_draw(id<MTLRenderCommandEncoder> e, const float eye[3], const void *u, size_t ulen, float far) {
    if (g_exit || !g_open || !g_placed || !g_inst || g_gpu <= 0 || !g_ngroups) return;
    id<MTLDevice> dev = e.device;
    [e setRenderPipelineState:g_pp_solid];
    [e setDepthStencilState:g_ds_write];
    [e setCullMode:MTLCullModeNone];                 /* the matrix mirrors (model +Y is north): drawn both sides, as the cars */
    [e setVertexBytes:u length:ulen atIndex:1];
    [e setFragmentBytes:u length:ulen atIndex:0];
    [e setVertexBuffer:g_inst offset:0 atIndex:2];
    [e setFragmentSamplerState:g_smp atIndex:0];
    int any_trans = 0;
    for (int k = 0; k < g_ngroups; k++) {
        group_t *g = &g_groups[k];
        g->nvis = 0;
        for (uint32_t i = g->first; i < g->first + g->count; i++) {
            float dx = g_pos[i][0] - eye[0], dy = g_pos[i][1] - eye[1], dz = g_pos[i][2] - eye[2];
            float d = sqrtf(dx * dx + dy * dy + dz * dz);
            if (d - g_pos[i][3] > far) { g_n_far++; continue; }
            g_far[g->first + g->nvis] = (far_t){ d, i };
            g_vis[g->first + g->nvis++] = i;
        }
        g_n_drawn += g->nvis;
        if (!g->nvis) continue;
        any_trans |= g_gm[g->mi].any_trans[g->atomic];
        draw_group(e, dev, g, 0);
    }
    if (any_trans) {
        [e setRenderPipelineState:g_pp_blend];
        [e setDepthStencilState:g_ds_test];
        for (int k = 0; k < g_ngroups; k++) {
            group_t *g = &g_groups[k];
            if (!g->nvis || !g_gm[g->mi].any_trans[g->atomic]) continue;
            qsort(g_far + g->first, g->nvis, sizeof *g_far, far_first);
            for (uint32_t i = 0; i < g->nvis; i++) g_vis[g->first + i] = g_far[g->first + i].i;
            draw_group(e, dev, g, 1);
        }
    }
    g_rep_frames++;
    if (!check_on()) return;
    uint32_t t = hle_ticks_ms();
    if (!g_rep_t0) g_rep_t0 = t;
    if (t - g_rep_t0 < 5000) return;
    double f = (double)g_rep_frames;
    fprintf(stderr, "[3d] props: a frame over %llu frames: %.1f GTA III props drawn of %u placed (%.1f past the fog, %.1f draws)\n",
            (unsigned long long)g_rep_frames, g_n_drawn / f, g_p.n, g_n_far / f, g_n_draws / f);
    g_rep_t0 = t, g_rep_frames = g_n_drawn = g_n_far = g_n_draws = 0;
}

int gta2_view3d_props_object(id<MTLRenderCommandEncoder> e, const v3d_obj_t *o) {
    (void)e, (void)o;
    return 0;                                        /* stage 3 (Task 9): the loose objects keep their cards until then */
}

void gta2_view3d_props_stop(void) {
    g_exit = 1;
    if (g_draw_thread_set && pthread_equal(pthread_self(), g_draw_thread)) {
        cache_close();
        [g_pp_solid release], [g_pp_blend release], [g_ds_write release], [g_ds_test release], [g_smp release], [g_white release];
        g_pp_solid = g_pp_blend = nil, g_ds_write = g_ds_test = nil, g_smp = nil, g_white = nil, g_gpu = 0;
    } else if (g_open) {
        fprintf(stderr, "[3d] props: the process leaves from %s; the models are left to its end\n",
                g_draw_thread_set ? "another thread" : "before any 3D frame");
    }
}
