/*
 * gta2_view3d_shaders.metal.h - GTA2 in 3D: the city's shaders, as a C
 * string compiled at run time (as gta2_metal_present.m embeds its own).
 * Included by gta2_view3d.m only.
 *
 * A vertex (v3d_vert_t in gta2_view3d.m): its place in blocks, its tile's
 * texel coordinates (0..1 across the tile), and info: the tile (bits 0-9),
 * a lid's light level (10-11), the face's kind (12-14, V3D_LID..V3D_BOTTOM)
 * and the flat bit (15). The tiles are one 64x64 texture array, a slice a
 * tile, alpha 0 where a texel is index 0 (seen through on flat faces only).
 *
 * The uniforms (U): the view and projection, the eye (for the fog), the fog
 * (start, end, on), the sky's colour (the fog's), the lids' light levels and
 * the sides' shade by kind, misc: x, y map the 0..1 texel coordinates into
 * the tile as d3ddll does (63 texels of 64, see gta2_view3d.m), and the
 * tint: the game's own colour of its lit tiles (their vertex colour), which
 * the light level and the side's shade scale.
 *
 * The _id fragment functions also write each pixel's face class (1 + kind *
 * 4 + light, + 32 on a flat face, 0 nothing) into a second target, for the top-down check;
 * v3d_mask_* fill the sprites' screen triangles there with 255; v3d_shade_*
 * draw the game's tile triangles with their vertex colours (the game's
 * lighting, pixel by pixel); v3d_cmp compares the game's own picture with
 * the 3D one lit by it, by class.
 */
#ifndef GTA2_VIEW3D_SHADERS_METAL_H
#define GTA2_VIEW3D_SHADERS_METAL_H

static const char *k_v3d_src =
"#include <metal_stdlib>\n"
"using namespace metal;\n"
"struct V { packed_float3 p; packed_float2 uv; uint info; };\n"
"struct U { float4x4 vp; float4 eye; float4 fog; float4 sky; float4 lid; float4 side; float4 misc; float4 tint; };\n"
"struct VO { float4 pos [[position]]; float2 uv; float dist; uint tile [[flat]]; float3 shade [[flat]]; uint id [[flat]]; };\n"
"vertex VO v3d_vs(uint vid [[vertex_id]], const device V *v [[buffer(0)]], constant U &u [[buffer(1)]]) {\n"
"    V a = v[vid];\n"
"    float3 p = float3(a.p);\n"
"    uint tile = a.info & 0x3FFu, light = (a.info >> 10) & 3u, kind = (a.info >> 12) & 7u;\n"
"    VO o;\n"
"    o.pos = u.vp * float4(p, 1);\n"
"    o.uv = float2(a.uv) * u.misc.x + u.misc.y;\n"
"    o.dist = distance(p, u.eye.xyz);\n"
"    o.tile = tile;\n"
"    o.shade = u.tint.rgb * (kind == 0u ? u.lid[light] : u.side[min(kind, 4u) - 1u]);\n"
"    o.id = 1u + kind * 4u + light + ((a.info >> 15) & 1u) * 32u;\n"
"    return o;\n"
"}\n"
"static float4 lit(VO in, float4 c, constant U &u) {\n"
"    float3 rgb = c.rgb * in.shade;\n"
"    if (u.fog.z > 0) rgb = mix(rgb, u.sky.rgb, saturate((in.dist - u.fog.x) / (u.fog.y - u.fog.x)));\n"
"    return float4(rgb, 1);\n"
"}\n"
"fragment float4 v3d_fs(VO in [[stage_in]], texture2d_array<float> t [[texture(0)]], sampler s [[sampler(0)]],\n"
"                       constant U &u [[buffer(0)]]) {\n"
"    return lit(in, t.sample(s, in.uv, in.tile), u);\n"
"}\n"
"fragment float4 v3d_fs_alpha(VO in [[stage_in]], texture2d_array<float> t [[texture(0)]], sampler s [[sampler(0)]],\n"
"                             constant U &u [[buffer(0)]]) {\n"
"    float4 c = t.sample(s, in.uv, in.tile);\n"
"    if (c.a < 0.5f) discard_fragment();\n"
"    return lit(in, c, u);\n"
"}\n"
"struct FO { float4 c [[color(0)]]; uint id [[color(1)]]; };\n"
"fragment FO v3d_fs_id(VO in [[stage_in]], texture2d_array<float> t [[texture(0)]], sampler s [[sampler(0)]],\n"
"                      constant U &u [[buffer(0)]]) {\n"
"    FO o; o.c = lit(in, t.sample(s, in.uv, in.tile), u); o.id = in.id; return o;\n"
"}\n"
"fragment FO v3d_fs_id_alpha(VO in [[stage_in]], texture2d_array<float> t [[texture(0)]], sampler s [[sampler(0)]],\n"
"                            constant U &u [[buffer(0)]]) {\n"
"    float4 c = t.sample(s, in.uv, in.tile);\n"
"    if (c.a < 0.5f) discard_fragment();\n"
"    FO o; o.c = lit(in, c, u); o.id = in.id; return o;\n"
"}\n"
/* The sprites' triangles, in the game's screen pixels, masked out of the check. */
"struct MO { float4 pos [[position]]; };\n"
"vertex MO v3d_mask_vs(uint vid [[vertex_id]], const device packed_float2 *v [[buffer(0)]], constant float2 &size [[buffer(1)]]) {\n"
"    float2 p = float2(v[vid]);\n"
"    MO o; o.pos = float4(p.x / size.x * 2 - 1, 1 - p.y / size.y * 2, 0, 1); return o;\n"
"}\n"
"fragment FO v3d_mask_fs(MO in [[stage_in]]) { FO o; o.c = float4(0); o.id = 255u; return o; }\n"
/* The game's own lighting of its tiles: their triangles with their vertex
 * colours, in the order drawn (the last one at a pixel is the one shown). */
"struct SV { packed_float2 p; packed_float3 c; };\n"
"struct SO { float4 pos [[position]]; float3 c; };\n"
"vertex SO v3d_shade_vs(uint vid [[vertex_id]], const device SV *v [[buffer(0)]], constant float2 &size [[buffer(1)]]) {\n"
"    SV a = v[vid]; float2 p = float2(a.p);\n"
"    SO o; o.pos = float4(p.x / size.x * 2 - 1, 1 - p.y / size.y * 2, 0, 1); o.c = float3(a.c); return o;\n"
"}\n"
"fragment float4 v3d_shade_fs(SO in [[stage_in]]) { return float4(in.c, 1); }\n"
/* c[0]: pixels masked; c[1]: pixels where the game drew no tile; then per
 * class k (0..20), 5 words: pixels, pixels differing by more than 24/255 in
 * a channel, and sums (0..255 a pixel) of the game's shade's luminance, of
 * the game's picture's and of the 3D one's (unlit, times the game's shade). */
"kernel void v3d_cmp(texture2d<float, access::read> a [[texture(0)]], texture2d<float, access::read> b [[texture(1)]],\n"
"                    texture2d<uint, access::read> id [[texture(2)]], texture2d<float, access::read> sh [[texture(3)]],\n"
"                    texture2d<float, access::read> shb [[texture(4)]],\n"
"                    device atomic_uint *c [[buffer(0)]], uint2 g [[thread_position_in_grid]]) {\n"
"    if (g.x >= a.get_width() || g.y >= a.get_height()) return;\n"
"    uint k = id.read(g).r;\n"
"    if (k == 255u) { atomic_fetch_add_explicit(&c[0], 1u, memory_order_relaxed); return; }\n"
"    float4 s = sh.read(g), sb = shb.read(g);\n"
"    if (sb.a >= 0.5f && ((k & 32u) != 0u || s.a < 0.5f)) s = sb;\n"
"    if (s.a < 0.5f) { atomic_fetch_add_explicit(&c[1], 1u, memory_order_relaxed); return; }\n"
"    k = min(k & 31u, 20u);\n"
"    float3 x = a.read(g).rgb, y = saturate(b.read(g).rgb * s.rgb);\n"
"    bool d = any(abs(x - y) * 255.0f > 24.5f);\n"
"    const float3 w = float3(0.299f, 0.587f, 0.114f);\n"
"    device atomic_uint *q = c + 2 + k * 5;\n"
"    atomic_fetch_add_explicit(&q[0], 1u, memory_order_relaxed);\n"
"    if (d) atomic_fetch_add_explicit(&q[1], 1u, memory_order_relaxed);\n"
"    atomic_fetch_add_explicit(&q[2], uint(dot(s.rgb, w) * 255.0f + 0.5f), memory_order_relaxed);\n"
"    atomic_fetch_add_explicit(&q[3], uint(dot(x, w) * 255.0f + 0.5f), memory_order_relaxed);\n"
"    atomic_fetch_add_explicit(&q[4], uint(dot(y, w) * 255.0f + 0.5f), memory_order_relaxed);\n"
"}\n";

#endif
