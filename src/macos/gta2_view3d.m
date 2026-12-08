/*
 * gta2_view3d.m - GTA2 in 3D (--3d): the option, its hooks, and what moves.
 * See gta2_view3d.h.
 *
 * The world phase of a frame runs from gta2_view3d_draw_begin (the top of
 * sub_00461960) to gta2_view3d_draw_end (0x0045A619, before the HUD). With
 * the 3D view on, d3d_metal.m hands every triangle of that phase to
 * tri_hook (hle_metal_tri_hook), and none of them is drawn: the flat world
 * is left undrawn, for the 3D pass to replace. A triangle drawn inside
 * sub_004BE060 (from gta2_view3d_sprite at its top to gta2_view3d_sprite_end
 * on its way out) is the sprite's: its shadow (the soft shadows'
 * recognition) is dropped, its first quad is the sprite's image, whose
 * texels are copied, in the command stream's order, into a per-frame atlas,
 * and any further quad is counted and dropped. Every other triangle of the
 * phase is a tile. (The window is the call itself, not "until the next
 * sprite": the game draws its layers in turn, so a layer's tiles follow the
 * sprites of the layer below; and sprites are drawn with the perspective
 * of their layer, rhw as the tiles', so rhw tells nothing. Seen with
 * GTA2_3D_CHECK=trace.) The sprite's place and heading are read at the
 * call, after gta2_fps_sprite has interpolated them for --fps.
 *
 * Sprite fields, from GTA 2 Recompiled (MIT, commit f0dbee9, docs/re/
 * framerate.md and minimap.md), checked in the lift: x, y, z at +0x14,
 * +0x18, +0x1C in Q14 (16384 a block) and the Ang16 heading at +0x00 (1440 a
 * turn), all read by sub_004BE060 (0x004BE159..0x004BE168, the word at +0
 * with them) and written back by gta2_fps.c.
 *
 * The kind: +0x30 is the sprite's type, the group of the style's sprites it
 * is drawn from. Checked here in the lift:
 *  - sub_004BA230 (0x004BA234) passes [sprite+0x30] and the word at +0x22 to
 *    sub_004BF2A0, which takes type - 2 (0x004BF2A4) through the jump table
 *    at 0x004BF314 (read from gta2.exe: 0x4BF2B3, 0x4BF2C1, 0x4BF2D0,
 *    0x4BF2DF, 0x4BF2EE, 0x4BF2FD, 0x4BF2D0) to word 0, 1, 2, 3, 4, 5, 2 of
 *    [style+0x14], plus the frame: types 2..8 to groups 0..5, 2.
 *  - [style+0x14] is the style's SPRB chunk (sub_004C05DD: tag "SPRB" at
 *    0x005754D0; sub_004BFE70 copies its 6 words, 0x004BFEF2..0x004BFEFF, and
 *    sub_004BF7B0 turns the counts into first indices). SPRB's groups are
 *    car, ped, code object, map object, user, font (tools/gta2_assets.py
 *    GROUPS, which checks the font group against FONB).
 *  - sub_0040FEB0: type 2 -> the owner at [sprite+8] (0x0040FEB0..0x0040FEB9),
 *    which sub_004BE060 uses as the car (0x004BE1F9, then car+8 at
 *    0x004BE224); minimap.md has the car's sprite at car+0x50.
 *  - sub_0040FEA0: type 3 -> the owner at [sprite+8], which sub_004BE060
 *    uses as the ped (0x004BE2ED, its +0x21C flag 0x2000000 at 0x004BE30B).
 * So 2 is a car, 3 a ped, 4, 5 and 8 objects (code and map objects); 6
 * (user) and 7 (font) are counted as objects and logged once if met. No
 * field was found that tells a decal from another object: decals are kind
 * 0, logged once.
 *
 * The quads, from sub_004BE060: the shadow (0x004BE43B, flags 0x2180,
 * colour 0xA0000000), the sprite (0x004BE458), and for a car with
 * [0x595011] set one more quad of another sprite (0x004BE50B, flags 0x80),
 * which is counted among the other draws and not kept.
 */
#import <Metal/Metal.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "win32hle.h"
#include "d3d_raster.h"
#include "gta2_hle_extensions.h"
#include "gta2_view3d.h"
#include "gta2_view3d_cam.h"
#include "gta2_view3d_map.h"

#define GAME_VA 0x005EB4FCu                  /* nonzero in a game */

int g_gta2_3d_want;

void gta_menu_save(void);

int gta2_view3d_on(void) {
    if (!g_gta2_3d_want) return 0;
    if (getenv("GTA2_SOFTWARE_D3D") || !hle_metal_device()) {
        static int said;
        if (!said) said = 1, fprintf(stderr, "[3d] the software renderer has no 3D view; shown in 2D\n");
        return 0;
    }
    return MEM32(GAME_VA) != 0;
}

void gta2_view3d_toggle(void) {
    g_gta2_3d_want = !g_gta2_3d_want;
    fprintf(stderr, "[3d] %s\n", g_gta2_3d_want ? "on" : "off");
    gta_menu_save();
}

/* ---- what moves: the sprites of a frame ---- */
typedef struct { float pos[3]; float heading; int kind; /* 0 object 1 car 2 ped 3 decal */
                 uint16_t atlas_rect[4]; float uv[4][2]; uint32_t flags; float shade; int blend; } v3d_sprite_t;
enum { K_OBJECT, K_CAR, K_PED, K_DECAL };
/* flags: the image is mirrored on screen (the game's corners map it with the
 * other handedness); the draw uses the colour key; a car's second image is
 * composited over it (V3D_OVERLAID: sub_004BE060 draws a second quad on the
 * same corners, 0x004BE466..0x004BE50B, when [0x595011] is set: a sprite
 * from sub_0044B0C0(car+8), remapped by the car's colours, turned into a
 * texture by sub_004C2BA0, the car's deltas - damage, doors, lights. It is
 * copied over the body's rect where it shows, so a car is one rect as the
 * game shows it; the body's shade applies to both, while the game draws the
 * second unlit). atlas_rect: x, y, w, h in the atlas. The atlas outside a
 * frame's atlas_rects holds stale texels of earlier frames (it is never
 * cleared, nor the texel gaps between rects): sample inside atlas_rect only,
 * nearest or half a texel in. uv: the atlas's
 * coordinates (0..1) of the game's texture corners top-left, top-right,
 * bottom-right, bottom-left of the image. blend: 0 opaque, else the draw's
 * D3DBLEND source | destination << 8. shade: the corners' mean colour, 0..1. */
#define V3D_MIRRORED 1u
#define V3D_KEYED 2u
#define V3D_OVERLAID 4u
#define ATLAS 2048                                   /* BGRA8, row-packed, a frame's sprites */
#define MAX_SPRITES 2048
#define SPR_TYPE 0x30u                               /* see the file comment */

static id<MTLTexture> g_atlas;
static v3d_sprite_t g_spr[MAX_SPRITES];
static int g_nspr;
static int g_phase;                                  /* in the world phase, hook installed */
static int g_state;                                  /* 0 outside a sprite's draw, 1 its quad awaited, 2 its first
                                                        half seen, 3 its quad complete */
static v3d_sprite_t g_pend;                          /* the sprite called last */
static int g_body = -1;                                 /* its entry in g_spr, -1 none */
static float g_body_xy[2];                           /* its quad's first corner on the screen */
static surf_t *g_over_tex;                           /* a car's second quad, being drawn */
static surf_t *g_pend_tex;
static int g_ax, g_ay, g_arow, g_full;               /* the atlas's packing this frame */
static uint64_t g_used_px;

/* GTA2_3D_CHECK=capture: a line every 5 s. */
static int g_check = -1;
static uint32_t g_ck_t0;
static uint64_t g_ck_frames, g_ck_spr, g_ck_kind[4], g_ck_tiles, g_ck_shadows, g_ck_other, g_ck_noimg, g_ck_skipped,
    g_ck_copyfail, g_ck_calls, g_ck_types[10], g_ck_over, g_ck_over_lost;
static int g_tr_edges;                               /* GTA2_3D_CHECK=trace: quads at the screen's edge logged */
static double g_ck_used_max;

static int check_on(void) {
    if (g_check < 0) { const char *e = getenv("GTA2_3D_CHECK"); g_check = e && strstr(e, "capture") != NULL; }
    return g_check;
}

static int kind_of_type(uint32_t t) {
    static int said_user, said_unknown, said_decal;
    if (!said_decal) said_decal = 1, fprintf(stderr, "[3d] kind: no field tells a decal from an object; decals are drawn as objects\n");
    switch (t) {
    case 2: return K_CAR;
    case 3: return K_PED;
    case 4: case 5: case 8: return K_OBJECT;
    case 6: case 7:
        if (!said_user) said_user = 1, fprintf(stderr, "[3d] kind: a %s sprite (type %u) in the world, kept as an object\n",
                                               t == 6 ? "user" : "font", t);
        return K_OBJECT;
    default:
        if (!said_unknown) said_unknown = 1, fprintf(stderr, "[3d] kind: a sprite of unknown type %u, kept as an object\n", t);
        return K_OBJECT;
    }
}

static float minf3(float a, float b, float c) { return fminf(a, fminf(b, c)); }
static float maxf3(float a, float b, float c) { return fmaxf(a, fmaxf(b, c)); }

/* The sprite's quad, its first triangle: three corners of an axis-aligned
 * texture rectangle, which already span both of its u and both of its v. */
/* The texels a quad's first triangle maps, in its texture: (x0, y0, w, h), and the UVs' extent. */
typedef struct { int x0, y0, w, h; float u0, u1, v0, v1; } texrect_t;
static texrect_t tex_rect(const surf_t *t, const rvert_t *a, const rvert_t *b, const rvert_t *c) {
    texrect_t r;
    r.u0 = minf3(a->u, b->u, c->u), r.u1 = maxf3(a->u, b->u, c->u);
    r.v0 = minf3(a->v, b->v, c->v), r.v1 = maxf3(a->v, b->v, c->v);
    int x0 = (int)floorf(r.u0 * (float)t->w + 1e-3f), x1 = (int)ceilf(r.u1 * (float)t->w - 1e-3f);
    int y0 = (int)floorf(r.v0 * (float)t->h + 1e-3f), y1 = (int)ceilf(r.v1 * (float)t->h - 1e-3f);
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x1 > t->w) x1 = t->w;
    if (y1 > t->h) y1 = t->h;
    r.x0 = x0, r.y0 = y0, r.w = x1 - x0, r.h = y1 - y0;
    return r;
}

/* GTA2_3D_CHECK=trace: a sprite's quad with a corner on or past the
 * target's edge, to see whether quads come clipped (partial UVs). */
static void trace_edge(const rstate_t *st, const rvert_t *a, const rvert_t *b, const rvert_t *c) {
    static int on = -1;
    if (on < 0) on = getenv("GTA2_3D_CHECK") && strstr(getenv("GTA2_3D_CHECK"), "trace");
    if (!on || g_tr_edges >= 12 || !st->target) return;
    float W = (float)st->target->w, H = (float)st->target->h;
    const rvert_t *v[3] = { a, b, c };
    int edge = 0;
    for (int i = 0; i < 3; i++) edge |= v[i]->x <= 0 || v[i]->y <= 0 || v[i]->x >= W || v[i]->y >= H;
    if (!edge) return;
    g_tr_edges++;
    fprintf(stderr, "[3d] trace edge: target %.0fx%.0f corners %.1f,%.1f %.1f,%.1f %.1f,%.1f uv %.3f,%.3f %.3f,%.3f %.3f,%.3f\n",
            W, H, a->x, a->y, b->x, b->y, c->x, c->y, a->u, a->v, b->u, b->v, c->u, c->v);
}

static void capture(const rstate_t *st, const rvert_t *a, const rvert_t *b, const rvert_t *c) {
    surf_t *t = st->tex;
    texrect_t r = tex_rect(t, a, b, c);
    int x0 = r.x0, y0 = r.y0, w = r.w, h = r.h;
    float u0 = r.u0, u1 = r.u1, v0 = r.v0, v1 = r.v1;
    trace_edge(st, a, b, c);
    if (w <= 0 || h <= 0) { g_ck_noimg++; return; }
    if (g_full) { g_ck_skipped++; return; }
    if (g_ax + w > ATLAS) g_ax = 0, g_ay += g_arow + 1, g_arow = 0;   /* a texel apart: no bleeding between them */
    if (w > ATLAS || g_ay + h > ATLAS || g_nspr == MAX_SPRITES) { g_full = 1, g_ck_skipped++; return; }
    if (hle_metal_copy_texels(t, x0, y0, w, h, g_atlas, g_ax, g_ay)) {
        static int said;
        if (!said) said = 1, fprintf(stderr, "[3d] capture: a sprite's texels could not be copied (%dx%d at %d,%d of %dx%d); left out\n",
                                     w, h, x0, y0, t->w, t->h);
        g_ck_copyfail++;
        return;
    }
    g_body = g_nspr, g_body_xy[0] = a->x, g_body_xy[1] = a->y;
    v3d_sprite_t *s = &g_spr[g_nspr++];
    *s = g_pend;
    s->atlas_rect[0] = (uint16_t)g_ax, s->atlas_rect[1] = (uint16_t)g_ay, s->atlas_rect[2] = (uint16_t)w, s->atlas_rect[3] = (uint16_t)h;
    float au0 = ((float)g_ax + u0 * (float)t->w - (float)x0) / ATLAS, au1 = ((float)g_ax + u1 * (float)t->w - (float)x0) / ATLAS;
    float av0 = ((float)g_ay + v0 * (float)t->h - (float)y0) / ATLAS, av1 = ((float)g_ay + v1 * (float)t->h - (float)y0) / ATLAS;
    s->uv[0][0] = au0, s->uv[0][1] = av0, s->uv[1][0] = au1, s->uv[1][1] = av0;
    s->uv[2][0] = au1, s->uv[2][1] = av1, s->uv[3][0] = au0, s->uv[3][1] = av1;
    float ds = (b->x - a->x) * (c->y - a->y) - (b->y - a->y) * (c->x - a->x);
    float dt = (b->u - a->u) * (c->v - a->v) - (b->v - a->v) * (c->u - a->u);
    s->flags = (ds * dt < 0 ? V3D_MIRRORED : 0) | (st->colorkey ? V3D_KEYED : 0);
    s->shade = (a->r + a->g + a->b + b->r + b->g + b->b + c->r + c->g + c->b) / 9.0f;
    s->blend = st->blend ? (st->srcblend | st->dstblend << 8) : 0;
    g_ax += w + 1;
    if (h > g_arow) g_arow = h;
    g_used_px += (uint64_t)w * (uint64_t)h;
    g_ck_kind[s->kind]++;
}

/* A car's second quad, on the body's corners: its texels over the body's rect. */
static void capture_over(const rstate_t *st, const rvert_t *a, const rvert_t *b, const rvert_t *c) {
    v3d_sprite_t *s = &g_spr[g_body];
    texrect_t r = tex_rect(st->tex, a, b, c);
    if (r.w != s->atlas_rect[2] || r.h != s->atlas_rect[3]) {
        static int said;
        if (!said) said = 1, fprintf(stderr, "[3d] capture: a car's second image is %dx%d, its body %dx%d; left out\n", r.w, r.h,
                                     s->atlas_rect[2], s->atlas_rect[3]);
        g_ck_over_lost++;
        return;
    }
    if (hle_metal_copy_texels_over(st->tex, r.x0, r.y0, r.w, r.h, g_atlas, s->atlas_rect[0], s->atlas_rect[1])) {
        static int said;
        if (!said) said = 1, fprintf(stderr, "[3d] capture: a car's second image could not be copied; left out\n");
        g_ck_over_lost++;
        return;
    }
    s->flags |= V3D_OVERLAID;
    g_ck_over++;
}

/* Every triangle of the world phase: none is drawn (1). */
/* GTA2_3D_ATLAS_DUMP: the frame dumped (its tiles drawn, so that a pass is
 * drawing at the world's end for hle_metal_at_target) and its rows. */
static int g_dump_frame, g_dump_rows;
/* GTA2_3D_CHECK=trace: one frame's triangles, the world phase's and the
 * ones after it up to the next frame, and its sprite calls (a diagnostic). */
static int g_tr, g_tr_lines;
static uint64_t g_tr_frames;
static int tri_hook(const void *vst, const void *va, const void *vb, const void *vc) {
    const rstate_t *st = vst;
    const rvert_t *a = va, *b = vb, *c = vc;
    if (g_tr == 1 && g_tr_lines++ < 1500)
        fprintf(stderr, "[3d] trace tri %s state %d rhw %g %g %g z %g xy %.0f,%.0f tex %p %dx%d blend %d %d/%d key %d "
                "rgba %.2f %.2f %.2f %.2f uv %.3f,%.3f %.3f,%.3f %.3f,%.3f shadow %d\n", g_phase ? "world" : "after",
                g_state, a->rhw, b->rhw, c->rhw, a->z, a->x, a->y, (void *)st->tex, st->tex ? st->tex->w : 0,
                st->tex ? st->tex->h : 0, st->blend, st->srcblend, st->dstblend, st->colorkey, a->r, a->g, a->b, a->a, a->u,
                a->v, b->u, b->v, c->u, c->v, hle_metal_is_sprite_shadow(st, a, b, c));
    if (!g_phase) return 0;                          /* the trace frame, after the world phase: drawn */
    if (g_state == 0) { g_ck_tiles++; return !g_dump_frame; }
    if (hle_metal_is_sprite_shadow(st, a, b, c)) { g_ck_shadows++; return 1; }
    if (g_state == 1 && st->tex) {
        g_pend_tex = st->tex, g_state = 2;
        capture(st, a, b, c);
        return 1;
    }
    if (g_state == 2 && st->tex == g_pend_tex) { g_state = 3; return 1; }   /* the quad's other half */
    /* A car's second quad (0x004BE50B): another texture on the body's corners
     * (the same vertices, 0x66FE18), once the body is in the atlas. */
    if (g_state == 3 && g_body >= 0 && g_spr[g_body].kind == K_CAR && st->tex && st->tex != g_pend_tex &&
        a->x == g_body_xy[0] && a->y == g_body_xy[1]) {
        g_over_tex = st->tex, g_state = 4;
        capture_over(st, a, b, c);
        return 1;
    }
    if (g_state == 4 && st->tex == g_over_tex) { g_state = 5; return 1; }  /* its other half */
    g_ck_other++;
    return 1;
}

static void sprite_done(void) {
    if (g_state == 1) g_ck_noimg++;                  /* called, but drew no quad (off the screen, say) */
    g_state = 0;
}

static void check_tick(void) {
    if (!check_on()) return;
    uint32_t t = hle_ticks_ms();
    if (!g_ck_t0) g_ck_t0 = t;
    if (t - g_ck_t0 < 5000 || !g_ck_frames) return;
    double f = (double)g_ck_frames;
    fprintf(stderr, "[3d] capture: %.0f sprites (cars %.0f, peds %.0f, objects %.0f), %.0f tiles dropped, atlas used %.1f%%\n",
            g_ck_spr / f, g_ck_kind[K_CAR] / f, g_ck_kind[K_PED] / f, (g_ck_kind[K_OBJECT] + g_ck_kind[K_DECAL]) / f,
            g_ck_tiles / f, g_ck_used_max);
    fprintf(stderr, "[3d] capture detail: per frame over %llu frames: %.1f sprite calls, %.1f copies, %.1f shadows dropped, "
            "%.1f car images composited (%.1f left out), %.1f other sprite triangles dropped, %.1f calls without a quad, %.1f skipped (atlas full), %.1f copies failed; "
            "types 2..8: %.1f %.1f %.1f %.1f %.1f %.1f %.1f, other %.1f\n",
            (unsigned long long)g_ck_frames, g_ck_calls / f, g_ck_spr / f, g_ck_shadows / f, g_ck_over / f, g_ck_over_lost / f, g_ck_other / f, g_ck_noimg / f,
            g_ck_skipped / f, g_ck_copyfail / f, g_ck_types[2] / f, g_ck_types[3] / f, g_ck_types[4] / f, g_ck_types[5] / f,
            g_ck_types[6] / f, g_ck_types[7] / f, g_ck_types[8] / f, (g_ck_types[0] + g_ck_types[1] + g_ck_types[9]) / f);
    g_ck_t0 = t, g_ck_frames = g_ck_spr = g_ck_tiles = g_ck_shadows = g_ck_other = g_ck_noimg = g_ck_skipped = 0;
    g_ck_copyfail = g_ck_calls = g_ck_over = g_ck_over_lost = 0, g_ck_used_max = 0;
    memset(g_ck_kind, 0, sizeof g_ck_kind), memset(g_ck_types, 0, sizeof g_ck_types);
}

/* GTA2_3D_ATLAS_DUMP=FILE.ppm: once, a frame's atlas (its used rows) over
 * magenta where it is transparent, from the GPU after the frame's copies (a
 * diagnostic: hle_metal_at_target, when a pass is drawing). */
static void dump_atlas(void *cmdbuf, void *color, const uint32_t bits[4]) {
    (void)color, (void)bits;
    const char *path = getenv("GTA2_3D_ATLAS_DUMP");
    int h = g_dump_rows;
    g_dump_rows = 0;                                 /* called */
    if (!path || h <= 0 || !g_atlas) return;
    id<MTLCommandBuffer> c = (id<MTLCommandBuffer>)cmdbuf;
    id<MTLBuffer> buf = [[g_atlas device] newBufferWithLength:(NSUInteger)ATLAS * 4 * (NSUInteger)h options:MTLResourceStorageModeShared];
    id<MTLBlitCommandEncoder> b = [c blitCommandEncoder];
    [b copyFromTexture:g_atlas sourceSlice:0 sourceLevel:0 sourceOrigin:MTLOriginMake(0, 0, 0) sourceSize:MTLSizeMake(ATLAS, (NSUInteger)h, 1)
              toBuffer:buf destinationOffset:0 destinationBytesPerRow:ATLAS * 4 destinationBytesPerImage:(NSUInteger)ATLAS * 4 * (NSUInteger)h];
    [b endEncoding];
    char *file = strdup(path);
    int n = g_nspr;
    [c addCompletedHandler:^(id<MTLCommandBuffer> done) {
        (void)done;
        FILE *f = fopen(file, "wb");
        if (f) {
            const uint8_t *px = buf.contents;
            fprintf(f, "P6\n%d %d\n255\n", ATLAS, h);
            for (size_t i = 0; i < (size_t)ATLAS * (size_t)h; i++) {
                const uint8_t *q = px + 4 * i;                   /* B G R A */
                unsigned a = q[3];
                uint8_t rgb[3] = { (uint8_t)((q[2] * a + 255 * (255 - a)) / 255), (uint8_t)(q[1] * a / 255),
                                   (uint8_t)((q[0] * a + 255 * (255 - a)) / 255) };
                fwrite(rgb, 1, 3, f);
            }
            fclose(f);
            fprintf(stderr, "[3d] atlas dump: %d sprites (%d rows) written to %s\n", n, h, file);
        }
        [buf release];
        free(file);
    }];
}

static void atlas_free(void) {
    [g_atlas release];
    g_atlas = nil;
}

void gta2_view3d_draw_begin(void) {
    hle_metal_tri_hook = NULL, g_phase = 0;
    if (g_tr == 1) g_tr = 2;
    if (!g_tr && ++g_tr_frames == 400 && getenv("GTA2_3D_CHECK") && strstr(getenv("GTA2_3D_CHECK"), "trace")) g_tr = 1;
    if (!gta2_view3d_on()) {                         /* off, or not in a game: no hook */
        if (g_atlas && !g_gta2_3d_want) atlas_free();   /* turned off: the atlas goes (kept across the frontend) */
        return;
    }
    if (!g_atlas) {
        id<MTLDevice> dev = (id<MTLDevice>)hle_metal_device();
        MTLTextureDescriptor *d = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatBGRA8Unorm
                                                                                     width:ATLAS height:ATLAS mipmapped:NO];
        d.usage = MTLTextureUsageShaderRead | MTLTextureUsageShaderWrite, d.storageMode = MTLStorageModePrivate;
        g_atlas = dev ? [dev newTextureWithDescriptor:d] : nil;
        if (!g_atlas) {
            static int said;
            if (!said) said = 1, fprintf(stderr, "[3d] capture: no %dx%d atlas; the world is drawn in 2D\n", ATLAS, ATLAS);
            return;
        }
    }
    static int dump_chosen;
    static uint64_t frames;
    if (!dump_chosen && ++frames > 600 && g_nspr >= 6 && getenv("GTA2_3D_ATLAS_DUMP"))   /* the last frame's count */
        dump_chosen = 1, g_dump_frame = 1;
    g_nspr = 0, g_state = 0, g_ax = g_ay = g_arow = g_full = 0, g_used_px = 0;
    g_phase = 1;
    hle_metal_tri_hook = tri_hook;
}

void gta2_view3d_draw_end(void) {
    hle_metal_tri_hook = g_tr == 1 && g_phase ? tri_hook : NULL;   /* the trace frame: the rest of it too */
    if (!g_phase) return;
    g_phase = 0;
    sprite_done();
    g_state = 0;
    if (g_full) {
        static uint32_t last;
        uint32_t t = hle_ticks_ms();
        if (!last || t - last >= 5000)
            last = t, fprintf(stderr, "[3d] capture: the %dx%d atlas is full; this frame's sprites after the %dth were left out\n",
                              ATLAS, ATLAS, g_nspr);
    }
    if (g_dump_frame) {
        g_dump_frame = 0, g_dump_rows = g_ay + g_arow;
        hle_metal_at_target(dump_atlas);
        if (g_dump_rows) fprintf(stderr, "[3d] atlas dump: no pass was drawing at the world's end; nothing written\n");
    }
    g_ck_frames++, g_ck_spr += (uint64_t)g_nspr;
    double used = 100.0 * (double)g_used_px / ((double)ATLAS * ATLAS);
    if (used > g_ck_used_max) g_ck_used_max = used;
    check_tick();
}

void gta2_view3d_sprite(uint32_t spr) {
    if (!g_phase) return;
    sprite_done();
    uint32_t type = MEM32(spr + SPR_TYPE);
    memset(&g_pend, 0, sizeof g_pend);
    for (int i = 0; i < 3; i++) g_pend.pos[i] = (float)(int32_t)MEM32(spr + 0x14 + 4 * (uint32_t)i) / 16384.0f;
    g_pend.heading = v3d_heading_of_ang16(MEM16(spr));
    g_pend.kind = kind_of_type(type);
    g_pend_tex = g_over_tex = NULL, g_body = -1;
    g_ck_calls++, g_ck_types[type <= 8 ? type : 9]++;
    if (g_tr == 1 && g_tr_lines++ < 1500)
        fprintf(stderr, "[3d] trace sprite %08X type %u pos %.2f %.2f %.2f\n", spr, type, g_pend.pos[0], g_pend.pos[1], g_pend.pos[2]);
    g_state = 1;
}

void gta2_view3d_sprite_end(void) {
    if (g_phase) sprite_done();
}

/* The process is leaving (gta2_main.c's hle_on_exit): the atlas goes. */
void gta2_view3d_shutdown(void) {
    hle_metal_tri_hook = NULL, g_phase = 0;
    if (g_atlas) atlas_free();
}

int gta2_view3d_skip_arrows(void) { if (!gta2_view3d_on()) return 0; return 0; }

/* The map the game keeps in memory, [[0x662C08]]: sub_004653C0 (recomp_0011.c, "mov eax, [esi+0x40008]" at
 * 0x004653D6) reads the column words through a POINTER at +0x40008, and (0x004653FA, "mov ecx, [esi+0x4000c]")
 * the 12-byte blocks through a POINTER at +0x4000C: block n is at [+0x4000C] + 12*n. sub_004646A0 stores both
 * (0x0046476F and 0x00464818). The lookup is base[y*256+x] (sub_0042A830: (y<<8)+x, in dwords), then the
 * column's height (byte 0) and offset (byte 1): z >= height or z < offset is air, else the block number is the
 * word at colwords[i + 1 + z - offset]. The pointers are guest addresses; the host address is the guest's
 * through MEM32, as everywhere in this file. Nothing here is copied: v3d_dmap_t looks at the live map. */
int v3d_dmap_from_guest(uint32_t dmap_va, v3d_dmap_t *out) {
    if (!dmap_va || !out) return -1;
    uint32_t cw = MEM32(dmap_va + 0x40008), bl = MEM32(dmap_va + 0x4000C);
    if (!cw || !bl) return -1;
    out->base = (const uint32_t *)(const void *)&MEM32(dmap_va);
    out->ncol = MEM32(dmap_va + 0x40000);
    out->nblocks = MEM32(dmap_va + 0x40004);
    out->colwords = (const uint32_t *)(const void *)&MEM32(cw);
    out->blocks = (const uint8_t *)(const void *)&MEM32(bl);
    out->owned = NULL;
    return 0;
}
