/*
 * gta2_view3d_radar.c - GTA2 in 3D: GTA III's radar, pure C (gta2_view3d_radar.h).
 */
#include <string.h>

#include "gta2_view3d_radar.h"

void v3d_radar_chunk_matrix(int ci, float vp[16]) {
    float cx = (float)(ci % 16), cy = (float)(ci / 16);
    const float s = 2.0f / 16.0f;                    /* 16 blocks over clip -1..1 */
    memset(vp, 0, 16 * sizeof(float));
    vp[0] = s, vp[12] = -2.0f * cx - 1.0f;           /* x: 16 cx -> -1, 16 cx + 16 -> +1 */
    vp[5] = -s, vp[13] = 2.0f * cy + 1.0f;           /* y: 16 cy (north) -> +1, 16 cy + 16 -> -1 */
    vp[10] = -1.0f / 8.0f, vp[14] = 1.0f;            /* depth: z 8 -> 0, z 0 -> 1 */
    vp[15] = 1.0f;                                   /* orthographic: w 1 */
}

void v3d_radar_square(int ci, int px[4]) {
    px[0] = ci % 16 * V3D_RADAR_SQUARE, px[1] = ci / 16 * V3D_RADAR_SQUARE;
    px[2] = px[3] = V3D_RADAR_SQUARE;
}

void v3d_radar_dirty_all(v3d_radar_dirty_t *d) {
    memset(d->dirty, 1, sizeof d->dirty);
    d->ndirty = V3D_NCHUNK, d->ready = 0;
}

void v3d_radar_dirty_mark(v3d_radar_dirty_t *d, int ci) {
    if (ci < 0 || ci >= V3D_NCHUNK || d->dirty[ci]) return;
    d->dirty[ci] = 1, d->ndirty++;
}

int v3d_radar_dirty_take(v3d_radar_dirty_t *d, int max, int out[]) {
    int n = 0;
    for (int i = 0; i < V3D_NCHUNK && n < max && d->ndirty > 0; i++)
        if (d->dirty[i]) d->dirty[i] = 0, d->ndirty--, out[n++] = i;
    if (d->ndirty == 0) d->ready = 1;
    return n;
}
