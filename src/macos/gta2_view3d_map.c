/*
 * gta2_view3d_map.c - GTA2 in 3D: the city's faces from the map's blocks.
 * See gta2_view3d_map.h. Format: https://gtamp.com/gta2/gta2-gmp-map-file-format/
 * (GBH Map Format v8.2). Comments marked INFERRED are guesses the spec does
 * not settle; the later tasks check them against the game's own picture.
 */
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include "gta2_view3d_map.h"

/* ---- reading the map ---- */

static uint32_t rd32(const uint8_t *p) { uint32_t v; memcpy(&v, p, 4); return v; }  /* little-endian host */
static uint16_t rd16(const uint8_t *p) { uint16_t v; memcpy(&v, p, 2); return v; }

int v3d_dmap_from_file(const uint8_t *gmp, size_t n, v3d_dmap_t *out) {
    if (!gmp || !out || n < 6 || memcmp(gmp, "GBMP", 4) != 0) return -1;
    size_t p = 6;                                     /* "GBMP" and a u16 version, then chunks: type[4], u32 size, data */
    while (p + 8 <= n) {
        uint32_t sz = rd32(gmp + p + 4);
        const uint8_t *d = gmp + p + 8;
        if (sz > n - (p + 8)) return -1;
        if (memcmp(gmp + p, "DMAP", 4) == 0) {
            if (sz < 0x40000 + 4) return -1;
            void *copy = NULL;
            if ((uintptr_t)d & 3) {                     /* the arrays are read as u32: a chunk at an odd offset (bil.gmp) is copied */
                copy = malloc(sz);
                if (!copy) return -1;
                memcpy(copy, d, sz);
                d = copy;
            }
            uint32_t ncol = rd32(d + 0x40000);
            if (ncol > (sz - 0x40008) / 4) { free(copy); return -1; }
            size_t at = 0x40004 + 4 * (size_t)ncol;
            if (at + 4 > sz) { free(copy); return -1; }
            uint32_t nb = rd32(d + at);
            if (nb > (sz - at - 4) / 12) { free(copy); return -1; }
            out->base = (const uint32_t *)(const void *)d;
            out->ncol = ncol;
            out->colwords = (const uint32_t *)(const void *)(d + 0x40004);
            out->nblocks = nb;
            out->blocks = d + at + 4;
            out->owned = copy;
            return 0;
        }
        p += 8 + (size_t)sz;
    }
    return -1;
}

void v3d_dmap_free(v3d_dmap_t *m) {
    if (m) { free(m->owned); memset(m, 0, sizeof *m); }
}

const uint8_t *v3d_block(const v3d_dmap_t *m, int x, int y, int z) {
    if (!m || !m->base || (unsigned)x > 255 || (unsigned)y > 255 || (unsigned)z > 7) return NULL;
    uint32_t i = m->base[y * 256 + x];
    if (i >= m->ncol) return NULL;
    uint32_t w = m->colwords[i];
    int height = w & 0xFF, off = (w >> 8) & 0xFF;       /* the lift: z >= height or z < offset is air */
    if (z >= height || z < off) return NULL;
    if (i + 1 + (uint32_t)(z - off) >= m->ncol) return NULL;
    uint32_t b = m->colwords[i + 1 + (z - off)];
    if (b == 0 || b >= m->nblocks) return NULL;         /* block 0 is air */
    return m->blocks + 12 * (size_t)b;
}

/* ---- faces ---- */

enum { L, R, T, B };                                    /* a block's side words, in the file's order; kind = 1 + this */

typedef struct { v3d_face_t *out; size_t cap, n; } fctx;

static int has_tile(unsigned w) { unsigned t = w & 0x3FF; return t != 0 && t != 1023; }  /* 0 none, 1023 the dummy */

static void emit(fctx *c, const float p[4][3], const float uv[4][2], unsigned word, int kind) {
    if (c->n < c->cap) {
        v3d_face_t *f = &c->out[c->n];
        memcpy(f->p, p, sizeof f->p);
        memcpy(f->uv, uv, sizeof f->uv);
        f->tile = (uint16_t)(word & 0x3FF);
        f->light = kind == V3D_LID ? (uint8_t)((word >> 10) & 3) : 0;   /* a side's bits 10-11 are wall and bullet: not drawn */
        f->flat = (uint8_t)((word >> 12) & 1);
        f->two_sided = f->flat;                         /* flat faces are drawn from both sides (spec) */
        f->kind = (uint8_t)kind;
    }
    c->n++;
}

/* The word's flip (bit 13) and rotation (bits 14-15, x90 degrees), on each
 * corner's texel coordinate (u, v): mirrored first (u -> 1 - u), then turned
 * r times by (u, v) -> (v, 1 - u). For a lid, with the corners NW, NE, SE,
 * SW at (0,0), (1,0), (1,1), (0,1), rotation 1 gives each corner the texel
 * coordinate of the corner before it (NW takes SW's). Checked against the
 * game's own picture (Task 5's top-down check): in wil, the road lids around
 * (168..170, 134..137) - tiles 275-278 with rotations 1 and 3, two of them
 * flipped - match the game's picture in this orientation and in none of the
 * other seven (the order the first version inferred, corner i taking corner
 * i + r's after the flip, turned them the other way). */
static void xform(float uv[4][2], unsigned word) {
    int r = (word >> 14) & 3;
    for (int i = 0; i < 4; i++) {
        float u = uv[i][0], v = uv[i][1];
        if (word & 0x2000) u = 1.0f - u;
        for (int k = 0; k < r; k++) { float t = u; u = v; v = 1.0f - t; }
        uv[i][0] = u, uv[i][1] = v;
    }
}

/* A lid or a wall of 3 or 4 points; a triangle repeats its last point. */
static void tri_fix(float p[4][3], float uv[4][2], int n) {
    if (n == 3) { memcpy(p[3], p[2], sizeof p[3]); memcpy(uv[3], uv[2], sizeof uv[3]); }
}

/* A wall on the segment a->b (xy), from z to z+ha at a and z+hb at b. a->b
 * runs left to right as seen from outside, so the corners are
 * counter-clockwise: bottom-a, bottom-b, top-b, top-a. The uv is the tile with
 * its top cut at the wall's height. */
/* The sides whose tile runs from b to a, not a to b (bits 1 << edge: L 1, R 2, T 4, B 8).
 * CHECKED against the game's picture (GTA2_3D_CHECK=topdown, wil, the railing at x 167, y 142..144,
 * a right word 0x167b): the column profiles of the game's wall match ours mirrored within the block
 * (correlation 0.83..0.95 in 7 of 8 columns), not as it was (-0.50..0.08). The bottom side the same,
 * MEASURED (Task 5, work/t5/r11, the same views with GTA2_3D_SIDE_MIRROR 2 and 10): the bottom faces' pixels
 * differing by more than 24/255, as they were / mirrored: ste 53.4% / 18.5% (2.2% of the picture), bil
 * 4.3% / 3.1%, 17.4% / 14.9%, 16.2% / 13.8% (4.9%, 1.0%, 1.0%); wil's views show no bottom face. The left and
 * top sides as they are: the left at x 167 and bil's top faces (1.2% differing) match unmirrored. */
unsigned v3d_side_mirror = V3D_SIDE_MIRROR_DEFAULT;

static void wall(fctx *c, int kind, unsigned word, float ax, float ay, float bx, float by,
                 float z, float ha, float hb, int xf) {
    if (!has_tile(word) || (ha <= 0 && hb <= 0)) return;
    float p[4][3] = { { ax, ay, z }, { bx, by, z }, { bx, by, z + hb }, { ax, ay, z + ha } };
    float uv[4][2] = { { 0, 1 }, { 1, 1 }, { 1, 1 - hb }, { 0, 1 - ha } };
    if (xf & 2) uv[0][0] = uv[3][0] = 1, uv[1][0] = uv[2][0] = 0;   /* mirrored (edge_wall) */
    if (xf & 1) xform(uv, word);
    emit(c, p, uv, word, kind);
}

/* The corners, 0 NW, 1 NE, 2 SE, 3 SW (in the lid's order), and the corners
 * each side runs between, a to b as seen from outside. */
static const int CX[4] = { 0, 1, 1, 0 }, CY[4] = { 0, 0, 1, 1 };
static const int EA[4] = { 3, 1, 0, 2 }, EB[4] = { 0, 2, 1, 3 };   /* L: SW->NW, R: NE->SE, T: NW->NE, B: SE->SW */

static void edge_wall(fctx *c, int e, int kind, unsigned word, float x, float y, float z, const float h[4], int xf) {
    wall(c, kind, word, x + CX[EA[e]], y + CY[EA[e]], x + CX[EB[e]], y + CY[EB[e]], z, h[EA[e]], h[EB[e]],
         (xf ? 1 : 0) | (v3d_side_mirror >> e & 1 ? 2 : 0));
}

/* A free-standing triangle or quad with the normal pointed toward (tx,ty)
 * seen from above: swaps p0 and p1 when it is not. */
static void orient(float p[4][3], float uv[4][2], float tx, float ty) {
    float a[3], b[3];
    for (int i = 0; i < 3; i++) { a[i] = p[1][i] - p[0][i]; b[i] = p[2][i] - p[0][i]; }
    float nx = a[1] * b[2] - a[2] * b[1], ny = a[2] * b[0] - a[0] * b[2];
    float cx = (p[0][0] + p[1][0] + p[2][0]) / 3, cy = (p[0][1] + p[1][1] + p[2][1]) / 3;
    if (nx * (tx - cx) + ny * (ty - cy) < 0) {
        for (int i = 0; i < 3; i++) { float t = p[0][i]; p[0][i] = p[1][i]; p[1][i] = t; }
        for (int i = 0; i < 2; i++) { float t = uv[0][i]; uv[0][i] = uv[1][i]; uv[1][i] = t; }
        memcpy(p[3], p[2], sizeof p[3]); memcpy(uv[3], uv[2], sizeof uv[3]);
    }
}

/* The block's own faces. */
static void block_faces(fctx *c, int x, int y, int z, const uint8_t *blk) {
    unsigned s[4] = { rd16(blk), rd16(blk + 2), rd16(blk + 4), rd16(blk + 6) };
    unsigned lid = rd16(blk + 8);
    int code = blk[11] >> 2;                            /* slope_type bits 2-7 */
    float fx = (float)x, fy = (float)y, fz = (float)z;
    float h[4] = { 1, 1, 1, 1 };                        /* the lid's height above z at NW, NE, SE, SW */
    int mode = 0;                                       /* 0 plain/sloped lid, 1 diagonal wall, 2 diagonal slope, 3 partial box */

    /* 62 and 63 are drawn as a plain block, CHECKED in the lift: sub_00471F20 dispatches on the slope byte & 0xFC
     * (0x00472063..0x004720CC): 0xB4..0xC0 (45-48) to sub_0046EDD0, 0xC4..0xD0 (49-52) to sub_0046EE40, 0xD4..0xF4
     * (53-61) to sub_00471C30, 0x04..0xB0 (1-44) to sub_00471CE0, and the rest - 0, 62 (0xF8) and 63 (0xFC) - to
     * sub_00471D60, the plain block's drawer: its side pairs, then the lid (sub_0046DFE0, at z + 1 whatever the
     * slope byte, which it does not read) when the lid word is not 0. ste's rails at (116-117,128,1) are such a
     * lid under a flat slope (Task 5's first window). */
    if (code >= 62) code = 0;

    if (code >= 1 && code <= 44) {
        /* INFERRED heights (the spec gives no numbers): 26 degrees in two steps, low 0->0.5 and high
         * 0.5->1; 7 degrees in eight steps, step k k/8->(k+1)/8; 45 degrees 0->1. "Up" has its high
         * edge toward -y (north), "down" +y, "left" -x, "right" +x. The low edge gets lo, the high edge hi. */
        int dir; float lo, hi;
        if (code <= 8)       { dir = (code - 1) / 2; lo = 0.5f * ((code - 1) & 1); hi = lo + 0.5f; }
        else if (code <= 40) { dir = (code - 9) / 8; int k = (code - 9) % 8; lo = k / 8.0f; hi = (k + 1) / 8.0f; }
        else                 { dir = code - 41; lo = 0; hi = 1; }
        static const int HI[4][4] = { { 1, 1, 0, 0 }, { 0, 0, 1, 1 }, { 1, 0, 0, 1 }, { 0, 1, 1, 0 } };  /* up, down, left, right */
        for (int i = 0; i < 4; i++) h[i] = HI[dir][i] ? hi : lo;
    } else if (code >= 45 && code <= 48) mode = 1;
    else if (code >= 49 && code <= 52) mode = 2;
    else if (code >= 53) mode = 3;
    int sloped = code >= 1 && code <= 52;               /* flip and rotation are not supported on a slope's sides */

    if (mode == 0) {
        if (has_tile(lid)) {
            float p[4][3], uv[4][2] = { { 0, 0 }, { 1, 0 }, { 1, 1 }, { 0, 1 } };
            for (int i = 0; i < 4; i++) { p[i][0] = fx + CX[i]; p[i][1] = fy + CY[i]; p[i][2] = fz + h[i]; }
            xform(uv, lid);
            emit(c, p, uv, lid, V3D_LID);
        }
        /* INFERRED: a block draws its own side words at its own edge (left at x, right at x+1, top at
         * y, bottom at y+1). On a slope each wall reaches the lid's height at both ends. */
        for (int pair = 0; pair < 2 && !sloped; pair++) {
            int a = pair * 2, b = a + 1;
            if (has_tile(s[a]) && has_tile(s[b]) && (s[a] & 0x1000) && (s[b] & 0x1000)) {
                /* both opposite sides flat: both tiles at both positions (spec) */
                edge_wall(c, a, 1 + a, s[a], fx, fy, fz, h, 1); edge_wall(c, a, 1 + b, s[b], fx, fy, fz, h, 1);
                edge_wall(c, b, 1 + a, s[a], fx, fy, fz, h, 1); edge_wall(c, b, 1 + b, s[b], fx, fy, fz, h, 1);
                s[a] = s[b] = 0;
            } else if (s[a] && s[b] && ((s[a] ^ s[b]) & 0x1000)) {
                /* One side flat, both words set: the game draws the other word again, with the flat bit, at
                 * the flat side's place, facing the other way: its reverse (sub_0046EF10: [0x6633A4] right,
                 * [0x6633C4] left, [0x6633C0] top, [0x6633B0] bottom, sub_00471F20; a right that is flat
                 * moves the corners a block east, 0x0046EF46, and draws the left word with the left's own
                 * sub_0046C2C0, flat bit or'd at 0x0046EF4F). So the flat face is the front, one-sided, and
                 * the other tile its back, and only that: the game's picture shows nothing at the other
                 * word's own edge. bil's church, blocks (42,101..102,3..4): left 0x1D84 flat, right 0x8184,
                 * the cells east empty at z 3..4; the game draws the rose window at x 42 only, where a
                 * face at x 43 would stand in front of the floor (work/t5/r18 dump-bil, 0.3 s). ste's
                 * start: block (110,124,2), top 0x1000 (flat, no tile), bottom 0x037F, a lamp post: the
                 * post stands at y 124, cut, and the game draws no face at y 125 (task 5's black faces).
                 * NOT FOLLOWED (Task 9): a plain block's pairs are drawn by sub_00471D60 (0x00471D60..), which
                 * hands the reverse to its own helpers, sub_00470060 / sub_00470250 (left and right,
                 * 0x00471DA2, 0x00471DD4) and sub_00470440 / sub_00470620 (top and bottom), with the
                 * word's flat bit or'd and two corner offsets ([0x663450] one block, [0x6634B4]); how
                 * those place and map the face was not read out. wil's church sign (158..160,133,5) and
                 * bil's rose windows (42 and 46,101..102,3..4) still differ from the game's picture there;
                 * the reverse drawn unmirrored changed nothing at the sign (work/t9/r1). */
                int fl = (s[a] & 0x1000) ? a : b, ot = fl ^ 1;
                if (has_tile(s[ot])) {
                    size_t n0 = c->n;
                    if (has_tile(s[fl])) edge_wall(c, fl, 1 + fl, s[fl], fx, fy, fz, h, 1);
                    wall(c, 1 + ot, s[ot] | 0x1000, fx + CX[EB[fl]], fy + CY[EB[fl]], fx + CX[EA[fl]], fy + CY[EA[fl]], fz,
                         h[EB[fl]], h[EA[fl]], 1 | (v3d_side_mirror >> ot & 1 ? 2 : 0));
                    for (size_t i = n0; i < c->n && i < c->cap; i++) c->out[i].two_sided = 0;
                    s[fl] = s[ot] = 0;
                }
            }
        }
        for (int e = 0; e < 4; e++) edge_wall(c, e, 1 + e, s[e], fx, fy, fz, h, !sloped);
        return;
    }

    if (mode == 1) {
        /* INFERRED: 45-48 are up-left, up-right, down-left, down-right; the name is the way the diagonal
         * wall faces, so the solid triangle is on the opposite side (up-left keeps SE, up-right SW,
         * down-left NE, down-right NW), with its two right-angle edges as ordinary walls. The diagonal
         * wall takes the left word for the two "left" blocks and the right word for the others (the
         * spec: data from left/right side). */
        static const int M[4] = { 0, 1, 3, 2 };         /* the corner left out: NW, NE, SW, SE */
        int miss = M[code - 45];
        float p[4][3], uv[4][2];
        int k = 0;
        for (int q = 0; q < 4; q++) if (q != miss) {
            p[k][0] = fx + CX[q]; p[k][1] = fy + CY[q]; p[k][2] = fz + 1;
            uv[k][0] = (float)CX[q]; uv[k][1] = (float)CY[q]; k++;
        }
        tri_fix(p, uv, 3);
        xform(uv, lid);
        if (has_tile(lid)) emit(c, p, uv, lid, V3D_LID);
        int right = (miss + 2) & 3, d0 = (miss + 1) & 3, d1 = (miss + 3) & 3;
        float nx = CX[miss] - 0.5f, ny = CY[miss] - 0.5f;
        float ax = fx + CX[d0], ay = fy + CY[d0], bx = fx + CX[d1], by = fy + CY[d1];
        if ((bx - ax) * -ny + (by - ay) * nx < 0) { float t; t = ax; ax = bx; bx = t; t = ay; ay = by; by = t; }
        int left = (miss == 0 || miss == 3);            /* up-left (NW) and down-left (SW) */
        wall(c, left ? V3D_LEFT : V3D_RIGHT, left ? s[L] : s[R], ax, ay, bx, by, fz, 1, 1, 0);
        for (int e = 0; e < 4; e++)                     /* the two edges that meet at the right-angle corner */
            if (EA[e] == right || EB[e] == right) edge_wall(c, e, 1 + e, s[e], fx, fy, fz, h, 0);
        return;
    }

    if (mode == 2) {
        /* INFERRED: 49-52 are up-left, up-right, down-left, down-right: the corner F the slope falls to
         * (NW, NE, SW, SE). A 4-sided one is a plane, 0 at F, 1 at the opposite corner O, 0.5 at the
         * others. Its walls: the spec says only that "the small triangles under a 4-sided slope are not
         * drawn". INFERRED: those are the two edges that touch F (heights 0 to 0.5); the two edges that touch
         * O (0.5 to 1) are not small triangles and are drawn, each as a trapezoid up to the lid. Task 5's
         * top-down check settles whether the spec meant fewer. A 3-sided
         * one (lid tile 1023, a spire) has no lid: it is the triangle A,B,O (the two corners next to O at
         * 0, O at 1) with the walls on the two edges that touch O; the sloped face takes the left word
         * on the west blocks and the right word on the east ones. */
        static const int F[4] = { 0, 1, 3, 2 };
        int f = F[code - 49], o = (f + 2) & 3;
        if ((lid & 0x3FF) != 1023) {
            for (int i = 0; i < 4; i++) h[i] = i == f ? 0.0f : i == o ? 1.0f : 0.5f;
            if (has_tile(lid)) {
                float p[4][3], uv[4][2] = { { 0, 0 }, { 1, 0 }, { 1, 1 }, { 0, 1 } };
                for (int i = 0; i < 4; i++) { p[i][0] = fx + CX[i]; p[i][1] = fy + CY[i]; p[i][2] = fz + h[i]; }
                xform(uv, lid);
                emit(c, p, uv, lid, V3D_LID);
            }
            for (int e = 0; e < 4; e++)
                if (EA[e] == o || EB[e] == o) edge_wall(c, e, 1 + e, s[e], fx, fy, fz, h, 0);
            return;
        }
        for (int i = 0; i < 4; i++) h[i] = i == o ? 1.0f : 0.0f;
        int a = (o + 1) & 3, b = (o + 3) & 3;
        float p[4][3] = { { fx + CX[a], fy + CY[a], fz }, { fx + CX[b], fy + CY[b], fz }, { fx + CX[o], fy + CY[o], fz + 1 }, { 0 } };
        float uv[4][2] = { { 0, 1 }, { 1, 1 }, { 0.5f, 0 }, { 0 } };
        tri_fix(p, uv, 3);
        orient(p, uv, fx + CX[f], fy + CY[f]);
        int west = (f == 0 || f == 3);
        unsigned w = west ? s[L] : s[R];
        if (has_tile(w)) emit(c, p, uv, w, west ? V3D_LEFT : V3D_RIGHT);
        for (int e = 0; e < 4; e++)
            if (EA[e] == o || EB[e] == o) edge_wall(c, e, 1 + e, s[e], fx, fy, fz, h, 0);
        return;
    }

    /* mode 3: partial blocks. INFERRED sizes: 24/64 = 0.375 wide, the centre 16/64 = 0.25 (0.375..0.625);
     * full height. 53-56 left, right, top, bottom; 57-60 corners TL, TR, BR, BL; 61 centre. The lid's
     * uv is the block's own tile window (the box's position in the tile); each side word is drawn on the
     * box's face of that name, its uv across the face. */
    float x0 = 0, x1 = 1, y0 = 0, y1 = 1;
    const float N = 0.375f, FAR = 0.625f;
    switch (code) {
    case 53: x1 = N; break;
    case 54: x0 = FAR; break;
    case 55: y1 = N; break;
    case 56: y0 = FAR; break;
    case 57: x1 = N; y1 = N; break;
    case 58: x0 = FAR; y1 = N; break;
    case 59: x0 = FAR; y0 = FAR; break;
    case 60: x1 = N; y0 = FAR; break;
    default: x0 = N; x1 = FAR; y0 = N; y1 = FAR; break;   /* 61 */
    }
    if (has_tile(lid)) {
        float p[4][3] = { { fx + x0, fy + y0, fz + 1 }, { fx + x1, fy + y0, fz + 1 }, { fx + x1, fy + y1, fz + 1 }, { fx + x0, fy + y1, fz + 1 } };
        float uv[4][2] = { { x0, y0 }, { x1, y0 }, { x1, y1 }, { x0, y1 } };
        xform(uv, lid);
        emit(c, p, uv, lid, V3D_LID);
    }
    wall(c, V3D_LEFT, s[L], fx + x0, fy + y1, fx + x0, fy + y0, fz, 1, 1, 1);
    wall(c, V3D_RIGHT, s[R], fx + x1, fy + y0, fx + x1, fy + y1, fz, 1, 1, 1);
    wall(c, V3D_TOP, s[T], fx + x0, fy + y0, fx + x1, fy + y0, fz, 1, 1, 1);
    wall(c, V3D_BOTTOM, s[B], fx + x1, fy + y1, fx + x0, fy + y1, fz, 1, 1, 1);
}

size_t v3d_chunk_faces(const v3d_dmap_t *m, int cx, int cy, v3d_face_t *out, size_t cap) {
    fctx c = { out, out ? cap : 0, 0 };
    if (!m || (unsigned)cx > 15 || (unsigned)cy > 15) return 0;
    for (int y = cy * V3D_CHUNK; y < (cy + 1) * V3D_CHUNK; y++)
        for (int x = cx * V3D_CHUNK; x < (cx + 1) * V3D_CHUNK; x++)
            for (int z = 0; z < 8; z++) {
                const uint8_t *b = v3d_block(m, x, y, z);
                if (b) block_faces(&c, x, y, z, b);
            }
    return c.n;
}

/* ---- the chunk's hash, and the camera's collision ---- */

static uint64_t fnv(uint64_t h, const void *d, size_t n) {
    const uint8_t *p = d;
    while (n--) { h ^= *p++; h *= 0x100000001B3ull; }
    return h;
}

uint64_t v3d_chunk_hash(const v3d_dmap_t *m, int cx, int cy) {
    uint64_t h = 0xCBF29CE484222325ull;
    if (!m || (unsigned)cx > 15 || (unsigned)cy > 15) return h;
    for (int y = cy * V3D_CHUNK; y < (cy + 1) * V3D_CHUNK; y++)
        for (int x = cx * V3D_CHUNK; x < (cx + 1) * V3D_CHUNK; x++) {
            uint32_t i = m->base[y * 256 + x];
            if (i >= m->ncol) { h = fnv(h, &i, 4); continue; }
            uint32_t w = m->colwords[i];
            int n = (int)(w & 0xFF) - (int)((w >> 8) & 0xFF);
            if (n < 0 || i + 1 + (uint32_t)n > m->ncol) n = 0;
            h = fnv(h, m->colwords + i, 4 * (size_t)(1 + n));
            for (int k = 0; k < n; k++) {
                uint32_t b = m->colwords[i + 1 + k];
                if (b < m->nblocks) h = fnv(h, m->blocks + 12 * (size_t)b, 12);
            }
        }
    return h;
}

/* What stops the camera. A block of ground type road, pavement or field is
 * solid: a slope (1-44) up to its lid's height there, the rest whole (a
 * diagonal or partial block too: INFERRED, cheap). A block of ground type 0 is
 * air the peds walk through, as the game has it: the cell a fence or a sign
 * stands in is such a block (wil's start, x 159 y 139 z 2: a flat side with
 * the wall bit, the reverse graphic on the opposite side). Counting every
 * block made the camera collapse onto the player wherever the player stood in
 * one. In an air block only a side that is a wall (bit 10) and not flat, with
 * a non-flat opposite, stops the camera, within WALL_BAND of its edge, so that
 * a ray across it (steps of 0.1) has a sample in the band. */
#define WALL_BAND 0.12f
int v3d_solid(const v3d_dmap_t *m, float x, float y, float z) {
    if (z < 0) return 1;                                /* below the map: the ground */
    if (x < 0 || y < 0 || x >= 256 || y >= 256 || z >= 8) return 0;
    const uint8_t *b = v3d_block(m, (int)x, (int)y, (int)z);
    if (!b) return 0;
    float fx = x - floorf(x), fy = y - floorf(y), fz = z - floorf(z);
    int code = b[11] >> 2;
    if (b[11] & 3) {
        if (code < 1 || code > 44) return 1;
        int dir; float lo, hi;                          /* the heights as block_faces infers them */
        if (code <= 8)       { dir = (code - 1) / 2; lo = 0.5f * ((code - 1) & 1); hi = lo + 0.5f; }
        else if (code <= 40) { dir = (code - 9) / 8; int k = (code - 9) % 8; lo = k / 8.0f; hi = (k + 1) / 8.0f; }
        else                 { dir = code - 41; lo = 0; hi = 1; }
        float t = dir == 0 ? 1 - fy : dir == 1 ? fy : dir == 2 ? 1 - fx : fx;   /* up, down, left, right: 1 at the high edge */
        return fz < lo + (hi - lo) * t;
    }
    for (int e = 0; e < 4; e++) {
        unsigned w = rd16(b + 2 * e), o = rd16(b + 2 * (e ^ 1));
        if (!has_tile(w) || !(w & 0x400) || (w & 0x1000) || (o & 0x1000)) continue;
        float d = e == L ? fx : e == R ? 1 - fx : e == T ? fy : 1 - fy;
        if (d < WALL_BAND) return 1;
    }
    return 0;
}
