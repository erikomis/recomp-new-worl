/* GTA III's blob shadows in GTA2's 3D view: the corners of a shadow on the map's ground
 * (gta2_view3d_shadow.c), on a hand-built map. Silent unless something fails. */
#include <math.h>
#include <stdio.h>
#include <string.h>
#include "gta2_view3d_shadow.h"

static int failures;
#define CHECK(c) do { if (!(c)) { fprintf(stderr, "FAIL line %d: %s\n", __LINE__, #c); failures++; } } while (0)
#define NEAR(a, b) (fabsf((float)(a) - (float)(b)) < 1e-4f)
#define PI_F 3.14159265358979f

/* A map of 256x256 columns, all air but the ones set. */
static uint32_t base[256 * 256], colwords[64];
static uint8_t blocks[12 * 8];
static uint32_t ncw;
static v3d_dmap_t map;
static void map_init(void) {
    memset(base, 0, sizeof base), memset(colwords, 0, sizeof colwords), memset(blocks, 0, sizeof blocks);
    colwords[0] = 0;                                   /* column 0: height 0, all air */
    ncw = 1;
    map.base = base, map.colwords = colwords, map.blocks = blocks, map.nblocks = 8, map.ncol = 64, map.owned = NULL;
}
static void block(int n, int code, int ground) { blocks[12 * n + 11] = (uint8_t)(code << 2 | ground); }
static void column(int x, int y, int height, const int *b) {
    base[y * 256 + x] = ncw;
    colwords[ncw++] = (uint32_t)height;
    for (int z = 0; z < height; z++) colwords[ncw++] = (uint32_t)b[z];
}

static void test_shadow_flat(void) {
    map_init();
    block(1, 0, 1);                                    /* a flat road block */
    int flat[1] = { 1 };
    column(10, 10, 1, flat);
    float q[4][3];
    /* facing north: the front is up the screen (-y); front-left, rear-left, rear-right, front-right */
    CHECK(v3d_shadow_quad(&map, 10.5f, 10.5f, 1.0f, 0.0f, 0.4f, 0.2f, q) == 0);
    static const float n[4][2] = { { 10.3f, 10.1f }, { 10.3f, 10.9f }, { 10.7f, 10.9f }, { 10.7f, 10.1f } };
    for (int i = 0; i < 4; i++) CHECK(NEAR(q[i][0], n[i][0]) && NEAR(q[i][1], n[i][1]) && NEAR(q[i][2], 1.01f));
    /* facing east (pi/2): the front is +x, its left is -y */
    CHECK(v3d_shadow_quad(&map, 10.5f, 10.5f, 1.0f, PI_F / 2, 0.4f, 0.2f, q) == 0);
    static const float e[4][2] = { { 10.9f, 10.3f }, { 10.1f, 10.3f }, { 10.1f, 10.7f }, { 10.9f, 10.7f } };
    for (int i = 0; i < 4; i++) CHECK(NEAR(q[i][0], e[i][0]) && NEAR(q[i][1], e[i][1]) && NEAR(q[i][2], 1.01f));
    /* counter-clockwise on the screen (x right, y down): the signed area is negative in y-down maths */
    float a = 0;
    for (int i = 0; i < 4; i++) { int j = (i + 1) % 4; a += q[i][0] * q[j][1] - q[j][0] * q[i][1]; }
    CHECK(a < 0);
}

static void test_shadow_slope(void) {
    map_init();
    block(1, 0, 1);
    block(2, 41, 1);                                   /* a 45 degree slope, up: high edge north (-y) */
    int ramp[2] = { 1, 2 };
    column(11, 10, 2, ramp);
    float q[4][3];
    /* a car on the ramp facing up it: the front corners at y 10.1 (1.9 up), the rear ones at 10.9 (1.1) */
    CHECK(v3d_shadow_quad(&map, 11.5f, 10.5f, 1.5f, 0.0f, 0.4f, 0.2f, q) == 0);
    CHECK(NEAR(q[0][2], 1.91f) && NEAR(q[3][2], 1.91f));
    CHECK(NEAR(q[1][2], 1.11f) && NEAR(q[2][2], 1.11f));
    /* across the ramp the corners level out: facing east, y 10.3 and 10.7 */
    CHECK(v3d_shadow_quad(&map, 11.5f, 10.5f, 1.5f, PI_F / 2, 0.4f, 0.2f, q) == 0);
    CHECK(NEAR(q[0][2], 1 + 0.7f + 0.01f) && NEAR(q[1][2], 1 + 0.7f + 0.01f));
    CHECK(NEAR(q[2][2], 1 + 0.3f + 0.01f) && NEAR(q[3][2], 1 + 0.3f + 0.01f));
}

static void test_shadow_no_ground(void) {
    map_init();
    block(1, 0, 1);
    int flat[1] = { 1 };
    column(10, 10, 1, flat);
    float q[4][3];
    CHECK(v3d_shadow_quad(&map, 10.5f, 10.5f, 5.0f, 0.0f, 0.4f, 0.2f, q) == -1);   /* 4 levels up: past the two below z */
    CHECK(v3d_shadow_quad(&map, 40.5f, 40.5f, 1.0f, 0.0f, 0.4f, 0.2f, q) == -1);   /* empty columns */
    CHECK(v3d_shadow_quad(&map, 10.5f, 10.5f, 2.9f, 0.0f, 0.4f, 0.2f, q) == 0);    /* two levels (and a bit) above: still found */
    CHECK(v3d_shadow_quad(&map, 10.9f, 10.5f, 1.0f, PI_F / 2, 0.4f, 0.2f, q) == -1);   /* a corner past the road's block: no ground */
}

int main(void) {
    test_shadow_flat();
    test_shadow_slope();
    test_shadow_no_ground();
    if (failures) { fprintf(stderr, "%d failure(s)\n", failures); return 1; }
    return 0;
}
