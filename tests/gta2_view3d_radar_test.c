/* gta2_view3d_radar_test.c: the radar's map texture for GTA2 in 3D, pure C: a chunk's top-down matrix, its square in the
 * map, and which squares are drawn when. */
#include <math.h>
#include <stdio.h>
#include <string.h>
#include "gta2_view3d_radar.h"

static int fails;
#define CHECK(c, ...) do { if (!(c)) { fprintf(stderr, "FAIL %s:%d ", __func__, __LINE__); fprintf(stderr, __VA_ARGS__); fputc('\n', stderr); fails++; } } while (0)

/* p through the column-major matrix m (m[col * 4 + row]), divided by w. */
static void project(const float m[16], float x, float y, float z, float out[3]) {
    float c[4];
    for (int r = 0; r < 4; r++) c[r] = m[r] * x + m[4 + r] * y + m[8 + r] * z + m[12 + r];
    for (int r = 0; r < 3; r++) out[r] = c[r] / c[3];
}

static void test_chunk_matrix_corners(void) {
    float m[16], a[3], b[3];
    v3d_radar_chunk_matrix(17, m);                   /* cx 1, cy 1: blocks 16..32 by 16..32 */
    for (float z = 0; z <= 8; z += 2) {
        project(m, 16, 16, z, a);
        CHECK(fabsf(a[0] + 1) < 1e-5f && fabsf(a[1] - 1) < 1e-5f, "(16,16,%g) -> %g,%g, want -1,+1 (north at the top)", z, a[0], a[1]);
        project(m, 32, 32, z, b);
        CHECK(fabsf(b[0] - 1) < 1e-5f && fabsf(b[1] + 1) < 1e-5f, "(32,32,%g) -> %g,%g, want +1,-1", z, b[0], b[1]);
        CHECK(a[2] >= 0 && a[2] <= 1, "depth at z %g: %g, out of 0..1", z, a[2]);
    }
    project(m, 24, 20, 8, a);
    CHECK(fabsf(a[2]) < 1e-5f, "depth at z 8: %g, want 0", a[2]);
    project(m, 24, 20, 0, a);
    CHECK(fabsf(a[2] - 1) < 1e-5f, "depth at z 0: %g, want 1", a[2]);
    project(m, 24, 20, 7, a), project(m, 24, 20, 1, b);
    CHECK(a[2] < b[2], "z 7 depth %g not less than z 1's %g: the higher lid must win with Less", a[2], b[2]);
    project(m, 24, 24, 3, a);                        /* the chunk's middle */
    CHECK(fabsf(a[0]) < 1e-5f && fabsf(a[1]) < 1e-5f, "(24,24) -> %g,%g, want 0,0", a[0], a[1]);
    v3d_radar_chunk_matrix(0, m);                    /* the first chunk: blocks 0..16 */
    project(m, 0, 0, 4, a), project(m, 16, 16, 4, b);
    CHECK(fabsf(a[0] + 1) < 1e-5f && fabsf(a[1] - 1) < 1e-5f && fabsf(b[0] - 1) < 1e-5f && fabsf(b[1] + 1) < 1e-5f,
          "chunk 0: (0,0) -> %g,%g and (16,16) -> %g,%g", a[0], a[1], b[0], b[1]);
}

static void test_square(void) {
    int px[4];
    v3d_radar_square(255, px);
    CHECK(px[0] == 1920 && px[1] == 1920 && px[2] == 128 && px[3] == 128, "chunk 255: %d,%d %dx%d", px[0], px[1], px[2], px[3]);
    v3d_radar_square(0, px);
    CHECK(px[0] == 0 && px[1] == 0 && px[2] == 128 && px[3] == 128, "chunk 0: %d,%d %dx%d", px[0], px[1], px[2], px[3]);
    v3d_radar_square(17, px);                        /* cx 1, cy 1 */
    CHECK(px[0] == 128 && px[1] == 128, "chunk 17: %d,%d", px[0], px[1]);
    v3d_radar_square(18, px);                        /* cx 2, cy 1: x first */
    CHECK(px[0] == 256 && px[1] == 128, "chunk 18: %d,%d", px[0], px[1]);
    CHECK(V3D_RADAR_SQUARE * 16 == V3D_RADAR_TEX && V3D_RADAR_PX_PER_BLOCK * 16 == V3D_RADAR_SQUARE,
          "16 squares of 16 blocks fill the map: %d, %d, %d", V3D_RADAR_TEX, V3D_RADAR_SQUARE, V3D_RADAR_PX_PER_BLOCK);
}

static void test_dirty_level_change(void) {
    v3d_radar_dirty_t d;
    memset(&d, 0x5A, sizeof d);                      /* whatever was there: all must not depend on it */
    v3d_radar_dirty_all(&d);
    CHECK(d.ready == 0 && d.ndirty == V3D_NCHUNK, "after all: ready %d, %d dirty", d.ready, d.ndirty);
    int out[V3D_NCHUNK], n;
    for (int i = 0; i < V3D_NCHUNK - 1; i++) {
        n = v3d_radar_dirty_take(&d, 1, out);
        CHECK(n == 1 && out[0] == i, "take %d: %d taken, chunk %d", i, n, n ? out[0] : -1);
        if (d.ready) { CHECK(0, "ready after %d of %d squares: the old map would show", i + 1, V3D_NCHUNK); break; }
    }
    n = v3d_radar_dirty_take(&d, 1, out);
    CHECK(n == 1 && out[0] == V3D_NCHUNK - 1 && d.ready == 1, "the 256th: %d taken, ready %d", n, d.ready);
    CHECK(v3d_radar_dirty_take(&d, V3D_NCHUNK, out) == 0 && d.ready == 1, "nothing left: ready stays");
    v3d_radar_dirty_mark(&d, 40);                    /* a garage door: one square, the map still whole */
    CHECK(d.ready == 1 && d.ndirty == 1, "mark after ready: ready %d, %d dirty", d.ready, d.ndirty);
    n = v3d_radar_dirty_take(&d, 8, out);
    CHECK(n == 1 && out[0] == 40 && d.ready == 1 && d.ndirty == 0, "the marked one: %d taken, ready %d", n, d.ready);
    v3d_radar_dirty_all(&d);                         /* another level: hidden again until whole */
    CHECK(d.ready == 0, "all again: ready %d", d.ready);
    n = v3d_radar_dirty_take(&d, V3D_NCHUNK, out);
    CHECK(n == V3D_NCHUNK && d.ready == 1, "all in one take: %d, ready %d", n, d.ready);
    for (int i = 0; i < n; i++) if (out[i] != i) { CHECK(0, "out[%d] = %d", i, out[i]); break; }
}

static void test_dirty_take_order(void) {
    v3d_radar_dirty_t d;
    v3d_radar_dirty_all(&d);
    int out[V3D_NCHUNK];
    CHECK(v3d_radar_dirty_take(&d, V3D_NCHUNK, out) == V3D_NCHUNK, "the whole map first");
    v3d_radar_dirty_mark(&d, 9), v3d_radar_dirty_mark(&d, 3), v3d_radar_dirty_mark(&d, 3);
    CHECK(d.ndirty == 2, "9, 3, 3: %d dirty, want 2", d.ndirty);
    int n = v3d_radar_dirty_take(&d, 1, out);
    CHECK(n == 1 && out[0] == 3, "max 1: %d taken, first %d", n, n ? out[0] : -1);
    n = v3d_radar_dirty_take(&d, 4, out);
    CHECK(n == 1 && out[0] == 9 && d.ndirty == 0, "the rest: %d taken, %d", n, n ? out[0] : -1);
    v3d_radar_dirty_mark(&d, 9), v3d_radar_dirty_mark(&d, 3), v3d_radar_dirty_mark(&d, 3);
    n = v3d_radar_dirty_take(&d, 4, out);
    CHECK(n == 2 && out[0] == 3 && out[1] == 9, "9, 3, 3: %d taken, [%d, %d], want [3, 9]", n, out[0], out[1]);
    v3d_radar_dirty_mark(&d, -1), v3d_radar_dirty_mark(&d, V3D_NCHUNK);   /* not a chunk: ignored */
    CHECK(d.ndirty == 0, "out of range marks: %d dirty", d.ndirty);
    CHECK(v3d_radar_dirty_take(&d, 0, out) == 0, "max 0 takes nothing");
}

int main(void) {
    test_chunk_matrix_corners();
    test_square();
    test_dirty_level_change();
    test_dirty_take_order();
    if (fails) { fprintf(stderr, "gta2_view3d_radar: %d failures\n", fails); return 1; }
    printf("gta2_view3d_radar: the chunk matrix, the squares and the dirty squares check out\n");
    return 0;
}
