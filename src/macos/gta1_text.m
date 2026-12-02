/*
 * gta1_text.m - GTA1's HUD letters drawn anew in HD, in the style of the
 * game's own (F10's HUD text, --hud-text hd).
 *
 * The HUD's text (the zone's name, the pager's messages, the score) is
 * drawn a glyph at a time by sub_00489683 (16-bit) or sub_004896D8 (the
 * same, clipped at the left and right): (glyph, w, h, dst, pitch[, left,
 * right]). Each texel but 0 is the colour at the current CLUT ([0x78C10C])
 * with the texel as the second byte. tools/patch_gen.py hooks both; the hook
 * records the glyph when it is one of the current font's ([0x513228]: +0 the
 * glyph count, +2 the first character, +4 the kind, +0x10 eight bytes a
 * glyph, the glyph's texels first), with its place in the frame, the CLUT,
 * its character and the pixels under it before it is drawn. The game's blit
 * then runs as always.
 *
 * gta1_present.m composes the frame again from the city kept before the HUD.
 * With HD text on, it first puts back the pixels under each glyph (the last
 * drawn first), so the frame is the HUD without its letters; then, after
 * the HUD is enlarged, each letter is drawn anew over its place:
 *
 *   - the character, from the glyph's index in its font (+2 the first;
 *     those past 0x7F through the game's table at 0x4B0980; the numbers'
 *     fonts start at 0: the digits, then 10 the multiplier's x), in Arial
 *     Rounded Bold, which is close to the game's rounded bold letters;
 *   - fitted to the box the glyph's texels fill, as tall as it, centred;
 *   - coloured as the glyph is: where its edge texels are much darker than
 *     its inside, that dark colour is an outline round the letter, a texel
 *     wide; the inside's colours, row by row, are a gradient down it.
 *
 * Each letter is made once (CoreText into a bitmap, K pixels a texel) for
 * its texels and colours, and kept. A glyph that cannot be made is left as
 * the game drew it. Built without ARC.
 */
#import <Metal/Metal.h>
#import <CoreText/CoreText.h>
#import <CoreGraphics/CoreGraphics.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "win32hle.h"
#include "gta1_text.h"

extern uint32_t g_rows_va;
#define FONT_CUR  0x00513228u                /* the font text is drawn in */
#define CLUT_CUR  0x0078C10Cu                /* the CLUT the blit colours by */
#define ACCENTS   0x004B0980u                /* characters past 0x7F -> glyph codes (sub_004308D0) */
#define MAXG      4096                       /* glyphs a frame */
#define K         8                          /* HD pixels a texel */
#define CACHE     1024                       /* letters made */

typedef struct {
    int x, y, w, h, cl, cr;                  /* the cell in the frame; columns not drawn */
    uint32_t page, src, lut;
    uint16_t ch;
    uint64_t key;
    size_t bg;                               /* its pixels under it, in g_bg: (w - cl - cr) x h */
    int ok;                                  /* made: unpainted and drawn anew */
} glyph_t;
static glyph_t g_g[MAXG];
static int g_n, g_on, g_live;
static uint16_t *g_bg;
static size_t g_bg_n, g_bg_cap;
static struct { uint64_t key; id<MTLTexture> tex; int none; } g_cache[CACHE];
static int g_cached;
static id<MTLRenderPipelineState> g_pipe;
static id<MTLSamplerState> g_smp;
static CTFontRef g_font;
static uint64_t g_recorded, g_made, g_failed, g_frames, g_glyphs_drawn, g_flushes, g_check_px, g_check_bad;
static int g_check = -1;                     /* GTA1_TEXT_CHECK: each frame's glyphs against the frame */

void gta1_text_set(int on) { g_on = on != 0; }
int gta1_text_on(void) { return g_on; }
void gta1_text_begin(void) { g_n = 0, g_bg_n = 0, g_live = 1; }

static uint64_t fnv(uint64_t h, const void *p, size_t n) {
    const uint8_t *b = p;
    for (size_t i = 0; i < n; i++) h = (h ^ b[i]) * 0x100000001B3ull;
    return h;
}
static uint16_t clut(uint32_t lut, uint8_t t) { return MEM16(lut + ((uint32_t)t << 8)); }

/* The top of sub_00489683 / sub_004896D8 (tools/patch_gen.py): the glyph
 * about to be drawn, if it is a letter of the current font. */
void gta1_text_glyph(int clipped) {
    if (!g_on || !g_live || g_n == MAXG) return;
    uint32_t src = MEM32(g_esp + 4), dst = MEM32(g_esp + 16);
    int w = (int)MEM32(g_esp + 8), h = (int)MEM32(g_esp + 12), pitch = (int)MEM32(g_esp + 20);
    int cl = clipped ? (int)MEM32(g_esp + 24) : 0, cr = clipped ? (int)MEM32(g_esp + 28) : 0;
    if (w <= 0 || h <= 0 || w > 128 || h > 128 || cl < 0 || cr < 0 || cl + cr >= w) return;
    uint32_t f = MEM32(FONT_CUR);
    if (!f || MEM32(f + 4) == 1) return;     /* none, or the other kind */
    int n = MEM8(f), idx = -1;
    for (int i = 0; i < n; i++) if (MEM32(f + 0x10 + 8u * (uint32_t)i) == src) { idx = i; break; }
    if (idx < 0) return;                     /* not a letter */
    uint32_t page = MEM32(g_rows_va), row = MEM32(g_rows_va + 4) - page;
    if (row != (uint32_t)pitch * 2 || dst < page) return;
    uint32_t off = dst - page;
    int vis = w - cl - cr;
    if (g_bg_n + (size_t)vis * h > g_bg_cap) {
        size_t c = g_bg_cap ? g_bg_cap * 2 : 65536;
        while (c < g_bg_n + (size_t)vis * h) c *= 2;
        uint16_t *b = realloc(g_bg, c * 2);
        if (!b) return;
        g_bg = b, g_bg_cap = c;
    }
    glyph_t *g = &g_g[g_n];
    g->x = (int)(off % row) / 2 - cl, g->y = (int)(off / row), g->w = w, g->h = h, g->cl = cl, g->cr = cr;
    g->page = page, g->src = src, g->lut = MEM32(CLUT_CUR), g->bg = g_bg_n, g->ok = 0;
    uint32_t first = MEM16(f + 2), code = (uint32_t)idx + first, ch = code;
    if (first == 0)                          /* the numbers' fonts (score, multiplier): 0..9, then the x */
        ch = code < 10 ? '0' + code : code == 10 ? 'x' : 0;
    else if (code < 0x20 || code > 0x7E) {   /* a character past 0x7F: the one the game's table gives this code */
        ch = 0;
        for (uint32_t c = 0x80; c < 0x100 && !ch; c++) if (MEM16(ACCENTS + 2 * c) == code) ch = c;
    }
    g->ch = (uint16_t)ch;
    uint64_t k = fnv(0xCBF29CE484222325ull, &g->w, sizeof g->w * 2);
    k = fnv(k, &g->ch, sizeof g->ch);
    for (int i = 0; i < w * h; i++) {        /* its texels and the colours they are drawn in */
        uint8_t t = MEM8(src + (uint32_t)i);
        uint16_t c = t ? clut(g->lut, t) : 0;
        k = fnv(k, &t, 1), k = fnv(k, &c, 2);
    }
    g->key = k;
    for (int yy = 0; yy < h; yy++)           /* what it is drawn over */
        for (int xx = 0; xx < vis; xx++) g_bg[g_bg_n++] = MEM16(dst + (uint32_t)(yy * pitch + xx) * 2);
    g_n++, g_recorded++;
}

int gta1_text_count(const void *page, int w, int h) {
    if (!g_on || !g_live || !g_n) return 0;
    g_live = 0;                              /* this frame's, taken once */
    if ((const void *)&MEM8(g_g[0].page) != page) return 0;
    for (int i = 0; i < g_n; i++) {
        glyph_t *g = &g_g[i];
        if (g->x + g->cl < 0 || g->y < 0 || g->x + g->w - g->cr > w || g->y + g->h > h) g->key = 0;   /* off the frame: left */
    }
    if (g_check < 0) g_check = getenv("GTA1_TEXT_CHECK") != NULL;
    if (g_check) {                           /* each glyph's texels are in the frame as the blit drew them */
        uint32_t row = MEM32(g_rows_va + 4) - MEM32(g_rows_va);
        uint64_t bad = 0, px = 0;
        for (int i = 0; i < g_n; i++) {
            const glyph_t *g = &g_g[i];
            if (!g->key) continue;
            for (int yy = 0; yy < g->h; yy++)
                for (int xx = g->cl; xx < g->w - g->cr; xx++) {
                    uint8_t t = MEM8(g->src + (uint32_t)(yy * g->w + xx));
                    if (!t) continue;
                    int later = 0;               /* a glyph drawn after it over this pixel */
                    for (int j = i + 1; j < g_n && !later; j++) {
                        const glyph_t *o = &g_g[j];
                        int ox = g->x + xx - o->x, oy = g->y + yy - o->y;
                        later = ox >= o->cl && ox < o->w - o->cr && oy >= 0 && oy < o->h && MEM8(o->src + (uint32_t)(oy * o->w + ox));
                    }
                    if (later) continue;
                    px++;
                    if (MEM16(g->page + (uint32_t)(g->y + yy) * row + (uint32_t)(g->x + xx) * 2) != clut(g->lut, t)) bad++;
                }
        }
        g_check_px += px, g_check_bad += bad;
        if (bad || (g_frames % 200) == 0)
            fprintf(stderr, "[text] check: frame %llu, %d glyphs, %llu of their pixels, %llu not as drawn\n",
                    (unsigned long long)g_frames, g_n, (unsigned long long)px, (unsigned long long)bad);
    }
    g_frames++;
    return g_n;
}
void gta1_text_cell(int i, int *x, int *y, int *w, int *h, int *cl, int *cr) {
    const glyph_t *g = &g_g[i];
    *x = g->x, *y = g->y, *w = g->w, *h = g->h, *cl = g->cl, *cr = g->cr;
}

/* ---- a letter made ---------------------------------------------------- */

static float lum(const float *c) { return 0.3f * c[0] + 0.59f * c[1] + 0.11f * c[2]; }

/* The glyph's letter in HD: w * K x h * K, premultiplied RGBA. nil if it has
 * no shape to draw (a space, a character the font lacks). */
static id<MTLTexture> make(id<MTLDevice> dev, const glyph_t *g) {
    int w = g->w, h = g->h, n = w * h;
    if (!g->ch) return nil;
    if (!g_font) g_font = CTFontCreateWithName(CFSTR("ArialRoundedMTBold"), 100, NULL);
    if (!g_font) return nil;
    uint8_t *m = calloc((size_t)n, 1);
    float (*c)[3] = calloc((size_t)n, sizeof *c);
    if (!m || !c) { free(m), free(c); return nil; }
    int bx0 = w, by0 = h, bx1 = -1, by1 = -1;
    for (int i = 0; i < n; i++) {
        uint8_t t = MEM8(g->src + (uint32_t)i);
        if (!t) continue;
        uint16_t v = clut(g->lut, t);
        m[i] = 1;
        c[i][0] = ((v >> 11) & 31) / 31.0f, c[i][1] = ((v >> 5) & 63) / 63.0f, c[i][2] = (v & 31) / 31.0f;
        int x = i % w, y = i / w;
        if (x < bx0) bx0 = x;
        if (x > bx1) bx1 = x;
        if (y < by0) by0 = y;
        if (y > by1) by1 = y;
    }
    id<MTLTexture> tex = nil;
    if (bx1 < 0) goto out;
    /* its edge against its inside: an outline where the edge is much darker */
    float in_l = 0, edge_l = 0, out_c[3] = { 0, 0, 0 };
    int in_n = 0, edge_n = 0, dark_n = 0;
    for (int i = 0; i < n; i++) {
        if (!m[i]) continue;
        int x = i % w, y = i / w;
        int edge = x == 0 || y == 0 || x == w - 1 || y == h - 1 || !m[i - 1] || !m[i + 1] || !m[i - w] || !m[i + w];
        if (edge) edge_l += lum(c[i]), edge_n++;
        else in_l += lum(c[i]), in_n++;
    }
    int outline = in_n && edge_n && edge_l / edge_n < 0.6f * (in_l / in_n);
    float cut = outline ? 0.6f * (in_l / in_n) : -1;
    if (outline)
        for (int i = 0; i < n; i++)
            if (m[i] && lum(c[i]) < cut) out_c[0] += c[i][0], out_c[1] += c[i][1], out_c[2] += c[i][2], dark_n++;
    if (dark_n) out_c[0] /= dark_n, out_c[1] /= dark_n, out_c[2] /= dark_n;
    /* the inside's colour row by row; a row with none takes the nearest's */
    int rows = by1 - by0 + 1;
    CGFloat *stops = calloc((size_t)rows * 4, sizeof *stops);
    CGFloat *at = calloc((size_t)rows, sizeof *at);
    int *have = calloc((size_t)rows, sizeof *have);
    if (!stops || !at || !have) { free(stops), free(at), free(have); goto out; }
    for (int r = 0; r < rows; r++) {
        float s[3] = { 0, 0, 0 };
        int k = 0;
        for (int x = 0; x < w; x++) {
            int i = (by0 + r) * w + x;
            if (m[i] && lum(c[i]) >= cut) s[0] += c[i][0], s[1] += c[i][1], s[2] += c[i][2], k++;
        }
        if (k) stops[4 * r] = s[0] / k, stops[4 * r + 1] = s[1] / k, stops[4 * r + 2] = s[2] / k, stops[4 * r + 3] = 1, have[r] = 1;
        at[r] = rows > 1 ? (CGFloat)r / (rows - 1) : 0;
    }
    for (int r = 0; r < rows; r++) {
        if (have[r]) continue;
        int best = -1;
        for (int d = 1; d < rows && best < 0; d++) {
            if (r - d >= 0 && have[r - d]) best = r - d;
            else if (r + d < rows && have[r + d]) best = r + d;
        }
        if (best < 0) { stops[4 * r] = out_c[0], stops[4 * r + 1] = out_c[1], stops[4 * r + 2] = out_c[2]; }
        else memcpy(&stops[4 * r], &stops[4 * best], 3 * sizeof *stops);
        stops[4 * r + 3] = 1;
    }
    /* the character's shape, fitted into the box the texels fill */
    UniChar u = g->ch;
    if (g->ch >= 0x80) {                     /* the game's characters past 0x7F are Windows-1252's */
        uint8_t b = (uint8_t)g->ch;
        CFStringRef str = CFStringCreateWithBytes(NULL, &b, 1, kCFStringEncodingWindowsLatin1, false);
        if (str && CFStringGetLength(str) == 1) u = CFStringGetCharacterAtIndex(str, 0);
        if (str) CFRelease(str);
    }
    CGGlyph gl = 0;
    CGPathRef shape = NULL;
    if (CTFontGetGlyphsForCharacters(g_font, &u, &gl, 1) && gl) shape = CTFontCreatePathForGlyph(g_font, gl, NULL);
    if (shape && !CGRectIsEmpty(CGPathGetPathBoundingBox(shape))) {
        CGRect pb = CGPathGetPathBoundingBox(shape);
        float inset = outline ? 1 : 0;
        CGFloat tx0 = (bx0 + inset) * K, tx1 = (bx1 + 1 - inset) * K, ty0 = (by0 + inset) * K, ty1 = (by1 + 1 - inset) * K;
        if (tx1 - tx0 < K) tx0 = bx0 * K, tx1 = (bx1 + 1) * K;
        if (ty1 - ty0 < K) ty0 = by0 * K, ty1 = (by1 + 1) * K;
        CGFloat s = (ty1 - ty0) / pb.size.height;
        if (pb.size.width * s > (tx1 - tx0) * 1.25) s = (tx1 - tx0) * 1.25 / pb.size.width;
        CGFloat cx = (tx0 + tx1) / 2, cy = (ty0 + ty1) / 2;
        CGFloat px = CGRectGetMidX(pb), py = CGRectGetMidY(pb);
        int W = w * K, H = h * K;
        CGColorSpaceRef cs = CGColorSpaceCreateDeviceRGB();
        CGContextRef ctx = CGBitmapContextCreate(NULL, (size_t)W, (size_t)H, 8, (size_t)W * 4, cs,
                                                 kCGImageAlphaPremultipliedLast | kCGBitmapByteOrder32Big);
        if (ctx) {
            /* y down, as the frame: the path's y up turned over about its middle */
            CGContextTranslateCTM(ctx, 0, H);
            CGContextScaleCTM(ctx, 1, -1);
            CGAffineTransform t = CGAffineTransformMake(s, 0, 0, -s, cx - s * px, cy + s * py);
            CGPathRef p = CGPathCreateCopyByTransformingPath(shape, &t);
            if (outline) {
                CGContextAddPath(ctx, p);
                CGContextSetRGBStrokeColor(ctx, out_c[0], out_c[1], out_c[2], 1);
                CGContextSetLineWidth(ctx, 2 * K);
                CGContextSetLineJoin(ctx, kCGLineJoinRound);
                CGContextStrokePath(ctx);
            }
            CGGradientRef gr = CGGradientCreateWithColorComponents(cs, stops, at, (size_t)rows);
            CGContextSaveGState(ctx);
            CGContextAddPath(ctx, p);
            CGContextClip(ctx);
            if (gr) CGContextDrawLinearGradient(ctx, gr, CGPointMake(0, (by0 + 0.5) * K), CGPointMake(0, (by1 + 0.5) * K),
                                                kCGGradientDrawsBeforeStartLocation | kCGGradientDrawsAfterEndLocation);
            CGContextRestoreGState(ctx);
            if (gr) CGGradientRelease(gr);
            CGPathRelease(p);
            MTLTextureDescriptor *d = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatRGBA8Unorm
                                                                                         width:(NSUInteger)W height:(NSUInteger)H mipmapped:NO];
            d.usage = MTLTextureUsageShaderRead;
            tex = [dev newTextureWithDescriptor:d];
            if (tex) [tex replaceRegion:MTLRegionMake2D(0, 0, (NSUInteger)W, (NSUInteger)H) mipmapLevel:0
                              withBytes:CGBitmapContextGetData(ctx) bytesPerRow:(NSUInteger)W * 4];
            CGContextRelease(ctx);
        }
        CGColorSpaceRelease(cs);
    }
    if (shape) CGPathRelease(shape);
    free(stops), free(at), free(have);
out:
    free(m), free(c);
    return tex;
}

/* The glyph's letter: made once for its texels and colours. nil: left as drawn. */
static id<MTLTexture> letter(id<MTLDevice> dev, const glyph_t *g) {
    if (!g->key) return nil;
    unsigned at = (unsigned)(g->key % CACHE);
    for (int probe = 0; probe < CACHE; probe++, at = (at + 1) % CACHE) {
        if (g_cache[at].key == g->key) return g_cache[at].tex;
        if (!g_cache[at].key) break;
    }
    if (g_cached >= CACHE * 3 / 4) {         /* full: begun again */
        for (int i = 0; i < CACHE; i++) [g_cache[i].tex release], g_cache[i].tex = nil, g_cache[i].key = 0;
        g_cached = 0, g_flushes++;
        at = (unsigned)(g->key % CACHE);
    }
    while (g_cache[at].key) at = (at + 1) % CACHE;
    id<MTLTexture> t = make(dev, g);
    g_cache[at].key = g->key, g_cache[at].tex = t, g_cached++;
    if (t) g_made++;
    else g_failed++;
    return t;
}

void gta1_text_unpaint(void *frame) {
    id<MTLTexture> f = (id<MTLTexture>)frame;
    if (!f) return;
    @autoreleasepool {
        for (int i = 0; i < g_n; i++) g_g[i].ok = letter(f.device, &g_g[i]) != nil;
        for (int i = g_n - 1; i >= 0; i--) {     /* the last drawn first: what was under the first comes back */
            const glyph_t *g = &g_g[i];
            if (!g->ok) continue;
            int vis = g->w - g->cl - g->cr;
            [f replaceRegion:MTLRegionMake2D((NSUInteger)(g->x + g->cl), (NSUInteger)g->y, (NSUInteger)vis, (NSUInteger)g->h)
                 mipmapLevel:0 withBytes:g_bg + g->bg bytesPerRow:(NSUInteger)vis * 2];
        }
    }
}

static const char *k_src =
"#include <metal_stdlib>\n"
"using namespace metal;\n"
"struct VO { float4 pos [[position]]; float2 uv; };\n"
"vertex VO tx_vs(uint vid [[vertex_id]], constant float4 *q [[buffer(0)]], constant float2 &size [[buffer(1)]]) {\n"
"    float2 c = float2(vid & 1, vid >> 1);\n"             /* q[0]: x0 y0 x1 y1; q[1]: u0 v0 u1 v1 */
"    float2 p = mix(q[0].xy, q[0].zw, c), t = mix(q[1].xy, q[1].zw, c);\n"
"    VO o; o.pos = float4(p.x / size.x * 2 - 1, 1 - p.y / size.y * 2, 0, 1); o.uv = t; return o;\n"
"}\n"
"fragment float4 tx_fs(VO in [[stage_in]], texture2d<float> t [[texture(0)]], sampler s [[sampler(0)]]) {\n"
"    return t.sample(s, in.uv);\n"                         /* premultiplied */
"}\n";

static int pipe_for(id<MTLDevice> dev) {
    if (g_pipe) return 0;
    NSError *err = nil;
    id<MTLLibrary> lib = [dev newLibraryWithSource:[NSString stringWithUTF8String:k_src] options:nil error:&err];
    if (!lib) { fprintf(stderr, "[text] shaders: %s\n", err ? err.localizedDescription.UTF8String : "?"); return -1; }
    MTLRenderPipelineDescriptor *d = [[MTLRenderPipelineDescriptor alloc] init];
    id<MTLFunction> vs = [lib newFunctionWithName:@"tx_vs"], fs = [lib newFunctionWithName:@"tx_fs"];
    d.vertexFunction = vs, d.fragmentFunction = fs;
    d.colorAttachments[0].pixelFormat = MTLPixelFormatBGRA8Unorm;
    d.colorAttachments[0].blendingEnabled = YES;
    d.colorAttachments[0].sourceRGBBlendFactor = MTLBlendFactorOne;
    d.colorAttachments[0].destinationRGBBlendFactor = MTLBlendFactorOneMinusSourceAlpha;
    d.colorAttachments[0].sourceAlphaBlendFactor = MTLBlendFactorOne;
    d.colorAttachments[0].destinationAlphaBlendFactor = MTLBlendFactorOneMinusSourceAlpha;
    g_pipe = [dev newRenderPipelineStateWithDescriptor:d error:&err];
    [d release], [vs release], [fs release], [lib release];
    MTLSamplerDescriptor *sd = [[MTLSamplerDescriptor alloc] init];
    sd.minFilter = sd.magFilter = MTLSamplerMinMagFilterLinear;
    sd.sAddressMode = sd.tAddressMode = MTLSamplerAddressModeClampToEdge;
    g_smp = [dev newSamplerStateWithDescriptor:sd];
    [sd release];
    return g_pipe && g_smp ? 0 : -1;
}

int gta1_text_draw(void *cmdbuf, void *target, const float *out) {
    id<MTLCommandBuffer> c = (id<MTLCommandBuffer>)cmdbuf;
    id<MTLTexture> t = (id<MTLTexture>)target;
    if (!c || !t || pipe_for(t.device) != 0) return -1;
    MTLRenderPassDescriptor *pd = [MTLRenderPassDescriptor renderPassDescriptor];
    pd.colorAttachments[0].texture = t;
    pd.colorAttachments[0].loadAction = MTLLoadActionLoad;
    pd.colorAttachments[0].storeAction = MTLStoreActionStore;
    id<MTLRenderCommandEncoder> e = [c renderCommandEncoderWithDescriptor:pd];
    float size[2] = { (float)t.width, (float)t.height };
    [e setRenderPipelineState:g_pipe];
    [e setVertexBytes:size length:sizeof size atIndex:1];
    [e setFragmentSamplerState:g_smp atIndex:0];
    for (int i = 0; i < g_n; i++) {
        const glyph_t *g = &g_g[i];
        if (!g->ok) continue;
        id<MTLTexture> tex = letter(t.device, g);
        if (!tex) continue;
        const float *o = out + 4 * i;
        float u0 = (float)g->cl / g->w, u1 = (float)(g->w - g->cr) / g->w;   /* the columns drawn */
        float q[8] = { o[0] + (o[2] - o[0]) * u0, o[1], o[0] + (o[2] - o[0]) * u1, o[3], u0, 0, u1, 1 };
        [e setVertexBytes:q length:sizeof q atIndex:0];
        [e setFragmentTexture:tex atIndex:0];
        [e drawPrimitives:MTLPrimitiveTypeTriangleStrip vertexStart:0 vertexCount:4];
        g_glyphs_drawn++;
    }
    [e endEncoding];
    return 0;
}

void gta1_text_report(void) {
    if (!g_recorded) return;
    fprintf(stderr, "[text] %llu glyphs recorded, %llu frames drawn anew (%llu letters), %llu letters made, %llu without a shape%s\n",
            (unsigned long long)g_recorded, (unsigned long long)g_frames, (unsigned long long)g_glyphs_drawn,
            (unsigned long long)g_made, (unsigned long long)g_failed, g_flushes ? ", the cache begun again" : "");
    if (g_check_px) fprintf(stderr, "[text] check: %llu glyph pixels, %llu not as drawn\n",
                            (unsigned long long)g_check_px, (unsigned long long)g_check_bad);
}
