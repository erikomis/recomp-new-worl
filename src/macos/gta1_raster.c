/*
 * gta1_raster.c - GTA1's block faces, modelled outside the game.
 *
 * sub_0049B328 fills a block face at 16 bits a pixel: a trapezoid with
 * horizontal parallel edges, its 64x64 tile mapped affinely, each texel
 * looked up in the shade table. Its inputs are globals set by sub_00497035:
 *
 *   0x4B8C70, 0x4B8C74  the first and last rows (either way round)
 *   0x4B8C60, 0x4B8C64  the span's left and right x on the first row
 *   0x4B8C68, 0x4B8C6C  the same on the last row
 *   0x4B8C58            the tile's page (64 KB aligned: texel at (v << 8) | u)
 *   0x4B8C84, 0x4B8C88  the tile's u and v in the page, 16.16
 *   0x4B8C80            flags: 0x80 skips texel 0, 0x400000 mirrors u
 *   [0x78C10C]          the shade table: colour at its address with the texel as
 *                       the second byte (its low byte is the face's shade)
 *   0x78E548..0x78E554  the clip rectangle: left, right, top, bottom
 *   0x788100            reciprocals, 32 bits each, by length
 *
 * model_face() computes, instruction for instruction (ror/adc included),
 * which pixels it writes and with what. That is what a GPU renderer has to
 * reproduce. GTA1_RASTER_CHECK=1 checks the model against the game: at the
 * top of sub_0049B328 (tools/patch_gen.py), the model runs, the original
 * runs, and every pixel is compared, written or not. Off, the hook returns at
 * once.
 */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "win32hle.h"

extern uint32_t g_rows_va;

#define G(a) MEM32(a)
#define CLIP_L G(0x0078E548u)
#define CLIP_R G(0x0078E54Cu)
#define CLIP_T G(0x0078E550u)
#define CLIP_B G(0x0078E554u)
#define RECIP(n) G(0x00788100u + 4u * (uint32_t)(n))

typedef struct { int32_t x, y; uint16_t c; } write_t;
static write_t *g_w;
static size_t g_nw, g_capw;
static int g_check = -1, g_in;
static uint64_t g_faces, g_bad_faces, g_pixels, g_bad_pixels, g_report, g_refused;

static void put(int32_t x, int32_t y, uint16_t c) {
    if (g_nw == g_capw) {
        size_t n = g_capw ? g_capw * 2 : 65536;
        write_t *w = realloc(g_w, n * sizeof *w);
        if (!w) return;
        g_w = w, g_capw = n;
    }
    g_w[g_nw++] = (write_t){ x, y, c };
}

/* sub_0049B328, modelled: the writes it makes, into g_w. */
static void model_face(void) {
    int32_t y0 = (int32_t)G(0x004B8C70u), y1 = (int32_t)G(0x004B8C74u);
    int32_t xl0 = (int32_t)G(0x004B8C60u), xr0 = (int32_t)G(0x004B8C64u);
    int32_t xl1 = (int32_t)G(0x004B8C68u), xr1 = (int32_t)G(0x004B8C6Cu);
    int32_t ct = (int32_t)CLIP_T, cb = (int32_t)CLIP_B, cl = (int32_t)CLIP_L, cr = (int32_t)CLIP_R;
    uint32_t flags = G(0x004B8C80u), tex = G(0x004B8C58u), lut = G(0x0078C10Cu);
    g_nw = 0;
    /* the early outs: wholly above, below, right or left of the clip */
    if (y0 < ct && y1 < ct) return;
    if (y0 > cb && y1 > cb) return;
    if (xl0 > cr && xl1 > cr) return;
    if (xr0 < cl && xr1 < cl) return;
    int32_t row = y0, n = y1 - y0, dir;
    if (n > 0) dir = 1;
    else if (n == 0) dir = 0, n = 1;
    else dir = -1, n = -n;
    uint32_t vstep = RECIP(n);
    int32_t end = y1 + dir;
    int32_t dl = (int32_t)(((int64_t)(int32_t)((uint32_t)(xl0 - xl1) << 16)) / n);   /* cdq; idiv */
    int32_t dr = (int32_t)(((int64_t)(int32_t)((uint32_t)(xr1 - xr0) << 16)) / n);
    uint32_t L = ((uint32_t)xl0 << 16) + 0x8000u, R = ((uint32_t)xr0 << 16) + 0x8000u, V = 0x8000u;
    if (y1 < ct) end = ct + dir;
    if (y1 > cb) end = cb + dir;
    if (y0 < ct) {
        uint32_t k = (uint32_t)-(y0 - ct);
        L -= (uint32_t)dl * k, R += (uint32_t)dr * k, V += vstep * k, row = ct;
    }
    if (y0 > cb) {
        uint32_t k = (uint32_t)(y0 - cb);
        L -= (uint32_t)dl * k, R += (uint32_t)dr * k, V += vstep * k, row = cb;
    }
    V += G(0x004B8C88u);
    int transparent = (flags & 0x80u) != 0;
    do {
        uint32_t u24 = 0x8000u + G(0x004B8C84u);
        uint8_t bh = (uint8_t)(V >> 16);
        int32_t left = (int32_t)L >> 16, right = (int32_t)R >> 16;
        uint32_t du = RECIP(right - left);
        if (flags & 0x400000u) du = (uint32_t)-(int32_t)du, u24 += 0x3F0000u;
        if (!(left > cr) && !(right < cl)) {
            if (left < cl) u24 += du * (uint32_t)(cl - left), left = cl;
            if (right > cr) right = cr;
            int32_t count = right - left;
            uint8_t bl = (uint8_t)(u24 >> 16);
            uint32_t eax = (du >> 16) | (du << 16);         /* ror eax, 16 */
            uint32_t ecx = u24 << 16;
            int32_t x = left;
            do {
                uint8_t texel = MEM8((tex & 0xFFFF0000u) | ((uint32_t)bh << 8) | bl);
                uint32_t sum = ecx + eax;
                uint32_t carry = sum < ecx;
                ecx = sum;
                uint16_t c = MEM16((lut & 0xFFFF00FFu) | ((uint32_t)texel << 8));
                bl = (uint8_t)(bl + (uint8_t)eax + carry);   /* adc bl, al */
                if (!transparent || texel) put(x, row, c);
                x++;
            } while (count-- > 0);                           /* dec ebp; jge */
        }
        V += vstep, L -= (uint32_t)dl, R += (uint32_t)dr, row += dir;
    } while (row != end);
}

static uint16_t *g_before;
static size_t g_before_n;
static uint16_t px_at(int32_t x, int32_t y) { return MEM16(MEM32(g_rows_va + 4u * (uint32_t)y) + 2u * (uint32_t)x); }

/* The top of sub_0049B328 (tools/patch_gen.py): 1 when the face was drawn
 * here (the model, the original, the comparison), 0 for the original alone. */
int gta1_raster_face(void) {
    if (g_check < 0) g_check = getenv("GTA1_RASTER_CHECK") != NULL;
    if (!g_check || g_in) return 0;
    int32_t cl = (int32_t)CLIP_L, cr = (int32_t)CLIP_R, ct = (int32_t)CLIP_T, cb = (int32_t)CLIP_B;
    if (cl < 0 || ct < 0 || cr < cl || cb < ct || cr > 8192 || cb > 8192) {
        if (g_refused++ < 3) fprintf(stderr, "[raster] check: a clip of %d..%d x %d..%d, not checked\n", cl, cr, ct, cb);
        return 0;
    }
    size_t w = (size_t)(cr - cl + 1), h = (size_t)(cb - ct + 1);
    if (g_before_n < w * h) {
        free(g_before);
        if (!(g_before = malloc(w * h * 2))) { g_before_n = 0; return 0; }
        g_before_n = w * h;
    }
    for (size_t y = 0; y < h; y++)
        for (size_t x = 0; x < w; x++) g_before[y * w + x] = px_at(cl + (int32_t)x, ct + (int32_t)y);
    model_face();
    g_in = 1;
    hle_call_guest(0x0049B328u, 0, NULL);
    g_in = 0;
    /* What the model wrote must be there; what it did not, must be as before
     * (a written pixel may keep its colour by chance: the model says it is). */
    uint8_t *mark = calloc(w * h, 1);
    uint64_t bad = 0;
    for (size_t i = 0; i < g_nw; i++) {
        int32_t x = g_w[i].x, y = g_w[i].y;
        if (x < cl || x > cr || y < ct || y > cb) { bad++; continue; }
        if (mark) mark[(size_t)(y - ct) * w + (size_t)(x - cl)] = 1;
        if (px_at(x, y) != g_w[i].c) bad++;
    }
    for (size_t y = 0; mark && y < h; y++)
        for (size_t x = 0; x < w; x++)
            if (!mark[y * w + x] && px_at(cl + (int32_t)x, ct + (int32_t)y) != g_before[y * w + x]) bad++;
    free(mark);
    g_faces++, g_pixels += g_nw, g_bad_faces += bad != 0, g_bad_pixels += bad;
    if (g_faces - g_report >= 10000) {
        g_report = g_faces;
        fprintf(stderr, "[raster] check: %llu faces, %llu pixels modelled; %llu faces and %llu pixels differ\n",
                (unsigned long long)g_faces, (unsigned long long)g_pixels,
                (unsigned long long)g_bad_faces, (unsigned long long)g_bad_pixels);
    }
    return 1;
}
