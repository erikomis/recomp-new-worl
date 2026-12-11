/*
 * gta2_view3d_shadow.m - GTA III's blob shadows for GTA2's 3D view (see gta2_view3d_shadow.h).
 *
 * Cars and people queue a quad each while they are drawn (gta2_view3d_cars.m, gta2_view3d_peds.m);
 * gta2_view3d_draw_sprites flushes the queue before its blended sprites. One pipeline, SRCALPHA /
 * INVSRCALPHA, depth tested and not written; the colour is black, the alpha the texture's times
 * V3D_SHADOW_STRENGTH times the sprite's fade times the city's fog. The vertices go to the GPU in
 * setVertexBytes chunks: nothing is allocated per frame. No ARC.
 */
#import <Metal/Metal.h>
#include <stdio.h>
#include <string.h>
#include <strings.h>
#include "gta2_cars3d.h"
#include "gta2_view3d_cars.h"
#include "gta2_view3d_shadow.h"

int gta_menu_gta2_fx3d(void);                                     /* 1 GTA III effects (F10 "3D effects"; gta_menu.c) */

#define MAX_SHADOWS 1024                                          /* a frame's cars and people; the rest have none */
#define CHUNK_QUADS 28                                            /* 28 quads * 6 vertices * 24 bytes: under setVertexBytes' 4 KB */

typedef struct { float p[3]; float uv[2]; float a; } sv_t;       /* the shader's SHV: packed_float3, packed_float2, float */
typedef struct { sv_t v[4]; uint8_t ped; } shquad_t;

static shquad_t g_q[MAX_SHADOWS];
static int g_nq, g_lost;
static id<MTLRenderPipelineState> g_pp;
static id<MTLDepthStencilState> g_ds;
static id<MTLSamplerState> g_smp;
static int g_gpu;                                                 /* 1 made, -1 could not be */
static id<MTLTexture> g_tex_car, g_tex_ped;                       /* the cars' cache's (owned there), valid for the frame */
static uint8_t g_u[256];
static size_t g_ulen;
static const v3d_dmap_t *g_map;
static int g_frame_ok;
static int g_said_old;

static const char *k_src =
"#include <metal_stdlib>\n"
"using namespace metal;\n"
"struct U { float4x4 vp; float4 eye; float4 fog; float4 sky; float4 lid; float4 side; float4 misc; float4 tint; };\n"
"struct SHV { packed_float3 p; packed_float2 uv; float a; };\n"
"struct SHO { float4 pos [[position]]; float2 uv; float a; float dist; };\n"
"vertex SHO v3d_shad_vs(uint vid [[vertex_id]], constant SHV *v [[buffer(0)]], constant U &u [[buffer(1)]]) {\n"
"    SHV a = v[vid]; float3 p = float3(a.p);\n"
"    SHO o; o.pos = u.vp * float4(p, 1); o.uv = float2(a.uv); o.a = a.a; o.dist = distance(p, u.eye.xyz); return o;\n"
"}\n"
"fragment float4 v3d_shad_fs(SHO in [[stage_in]], texture2d<float> t [[texture(0)]], sampler s [[sampler(0)]], constant U &u [[buffer(0)]]) {\n"
"    float fog = u.fog.z > 0 ? saturate((in.dist - u.fog.x) / (u.fog.y - u.fog.x)) : 0.0f;\n"
"    return float4(0, 0, 0, t.sample(s, in.uv).a * in.a * (1 - fog));\n"
"}\n";

static int gpu_init(id<MTLDevice> dev) {
    if (g_gpu) return g_gpu > 0 ? 0 : -1;
    g_gpu = -1;
    @autoreleasepool {
        NSError *err = nil;
        id<MTLLibrary> lib = [dev newLibraryWithSource:[NSString stringWithUTF8String:k_src] options:nil error:&err];
        if (!lib) {
            fprintf(stderr, "[3d] shadows: the shaders did not compile: %s; the cars keep the rectangle\n",
                    err ? err.localizedDescription.UTF8String : "?");
            return -1;
        }
        id<MTLFunction> v = [lib newFunctionWithName:@"v3d_shad_vs"], f = [lib newFunctionWithName:@"v3d_shad_fs"];
        MTLRenderPipelineDescriptor *d = [[MTLRenderPipelineDescriptor alloc] init];
        d.vertexFunction = v, d.fragmentFunction = f;
        d.colorAttachments[0].pixelFormat = MTLPixelFormatBGRA8Unorm;
        d.depthAttachmentPixelFormat = MTLPixelFormatDepth32Float;
        d.colorAttachments[0].blendingEnabled = YES;
        d.colorAttachments[0].sourceRGBBlendFactor = d.colorAttachments[0].sourceAlphaBlendFactor = MTLBlendFactorSourceAlpha;
        d.colorAttachments[0].destinationRGBBlendFactor = d.colorAttachments[0].destinationAlphaBlendFactor = MTLBlendFactorOneMinusSourceAlpha;
        g_pp = v && f ? [dev newRenderPipelineStateWithDescriptor:d error:&err] : nil;
        if (!g_pp) fprintf(stderr, "[3d] shadows: pipeline: %s\n", err ? err.localizedDescription.UTF8String : "?");
        [d release], [v release], [f release], [lib release];
        MTLDepthStencilDescriptor *dd = [[MTLDepthStencilDescriptor alloc] init];
        dd.depthCompareFunction = MTLCompareFunctionLess, dd.depthWriteEnabled = NO;
        g_ds = [dev newDepthStencilStateWithDescriptor:dd];
        [dd release];
        MTLSamplerDescriptor *sd = [[MTLSamplerDescriptor alloc] init];
        sd.minFilter = sd.magFilter = MTLSamplerMinMagFilterLinear, sd.mipFilter = MTLSamplerMipFilterLinear;
        sd.sAddressMode = sd.tAddressMode = MTLSamplerAddressModeClampToEdge;
        g_smp = [dev newSamplerStateWithDescriptor:sd];
        [sd release];
    }
    if (!g_pp || !g_ds || !g_smp) return -1;
    g_gpu = 1;
    return 0;
}

int gta2_view3d_shadow_frame(id<MTLRenderCommandEncoder> enc, const void *u, size_t ulen, const v3d_dmap_t *map) {
    g_nq = 0, g_frame_ok = 0, g_tex_car = g_tex_ped = nil;
    if (!gta_menu_gta2_fx3d() || !map) return 0;        /* no map (not live yet): today's drawing, the rectangle stays */
    if (ulen > sizeof g_u) {
        static int said;
        if (!said) said = 1, fprintf(stderr, "[3d] shadows: the frame's uniforms are %zu bytes, over the %zu kept; no GTA III shadows, "
                                     "the cars keep the rectangle\n", ulen, sizeof g_u);
        return 0;
    }
    const g3c_cache_t *c = gta2_view3d_cars_cache();
    if (!c) return 0;                                  /* said by the cars: no folder, or a broken one */
    int ic = -1, ip = -1;
    for (uint32_t i = 0; i < c->ntextures; i++) {
        if (!strcasecmp(c->textures[i].name, "shad_car")) ic = (int)i;
        else if (!strcasecmp(c->textures[i].name, "shad_ped")) ip = (int)i;
    }
    if (ic < 0 || ip < 0) {                            /* an old cache: today's drawing */
        if (!g_said_old)
            g_said_old = 1, fprintf(stderr, "[3d] cars: convert again for GTA III shadows (the cache has no %s); "
                                    "the cars keep the dark rectangle\n", ic < 0 && ip < 0 ? "shad_car or shad_ped" : ic < 0 ? "shad_car" : "shad_ped");
        return 0;
    }
    if (gpu_init(enc.device) != 0) return 0;
    g_tex_car = gta2_view3d_cars_texture(enc.device, (uint32_t)ic);
    g_tex_ped = gta2_view3d_cars_texture(enc.device, (uint32_t)ip);
    if (!g_tex_car || !g_tex_ped) return 0;
    memcpy(g_u, u, ulen), g_ulen = ulen;
    g_map = map;
    g_frame_ok = 1;
    return 1;
}

static void put(float cx, float cy, float z, float heading, float hl, float hw, float alpha, int ped) {
    if (!g_frame_ok || !g_map) return;
    if (g_nq == MAX_SHADOWS) { g_lost++; return; }
    float c[4][3];
    if (v3d_shadow_quad(g_map, cx, cy, z, heading, hl, hw, c) != 0) return;       /* no ground: no shadow */
    static const float uv[4][2] = { { 0, 0 }, { 0, 1 }, { 1, 1 }, { 1, 0 } };    /* the texture's top at the front */
    shquad_t *q = &g_q[g_nq++];
    for (int i = 0; i < 4; i++) {
        memcpy(q->v[i].p, c[i], sizeof c[i]), memcpy(q->v[i].uv, uv[i], sizeof uv[i]);
        q->v[i].a = V3D_SHADOW_STRENGTH * alpha;
    }
    q->ped = (uint8_t)ped;
}

void gta2_view3d_shadow_car(float cx, float cy, float z, float heading, float half_len, float half_wid, float alpha) {
    put(cx, cy, z, heading, half_len + V3D_SHADOW_CAR_MARGIN, half_wid + V3D_SHADOW_CAR_MARGIN, alpha, 0);
}

void gta2_view3d_shadow_ped(const float feet[3], float heading, float alpha) {
    put(feet[0], feet[1], feet[2], heading, V3D_SHADOW_PED * 0.5f, V3D_SHADOW_PED * 0.5f, alpha, 1);
}

void gta2_view3d_shadow_flush(id<MTLRenderCommandEncoder> e) {
    if (!g_frame_ok) return;
    if (g_lost) {
        static int said;
        if (!said) said = 1, fprintf(stderr, "[3d] shadows: more than %d in a frame; the rest have none\n", MAX_SHADOWS);
        g_lost = 0;
    }
    if (!g_nq) return;
    [e setRenderPipelineState:g_pp];
    [e setDepthStencilState:g_ds];
    [e setCullMode:MTLCullModeNone];
    [e setVertexBytes:g_u length:g_ulen atIndex:1];
    [e setFragmentBytes:g_u length:g_ulen atIndex:0];
    [e setFragmentSamplerState:g_smp atIndex:0];
    for (int pass = 0; pass < 2; pass++) {              /* the cars', then the people's: one texture each */
        [e setFragmentTexture:pass ? g_tex_ped : g_tex_car atIndex:0];
        sv_t buf[CHUNK_QUADS * 6];
        int n = 0;
        for (int k = 0; k <= g_nq; k++) {
            if (k == g_nq || n == CHUNK_QUADS * 6) {
                if (n) [e setVertexBytes:buf length:sizeof buf[0] * (size_t)n atIndex:0],
                       [e drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:(NSUInteger)n];
                n = 0;
                if (k == g_nq) break;
            }
            if (g_q[k].ped != pass) continue;
            const sv_t *v = g_q[k].v;
            buf[n++] = v[0], buf[n++] = v[1], buf[n++] = v[2];
            buf[n++] = v[0], buf[n++] = v[2], buf[n++] = v[3];
        }
    }
    g_nq = 0;
}

void gta2_view3d_shadow_exit(void) {
    [g_pp release], [g_ds release], [g_smp release];
    g_pp = nil, g_ds = nil, g_smp = nil, g_gpu = 0, g_frame_ok = 0, g_tex_car = g_tex_ped = nil;
}
