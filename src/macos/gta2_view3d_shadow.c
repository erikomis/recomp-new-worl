/* gta2_view3d_shadow.c - the corners of GTA III's blob shadows on the map's ground (pure C; see the .h). */
#include <math.h>
#include "gta2_view3d_shadow.h"

int v3d_shadow_quad(const v3d_dmap_t *m, float cx, float cy, float z, float heading, float half_len, float half_wid,
                    float out[4][3]) {
    float fx = sinf(heading), fy = -cosf(heading);    /* forward: 0 north (y -1), clockwise */
    float rx = -fy, ry = fx;                          /* right */
    static const float k[4][2] = { { -1, +1 }, { -1, -1 }, { +1, -1 }, { +1, +1 } };   /* (right, forward): FL, RL, RR, FR */
    for (int i = 0; i < 4; i++) {
        float w = k[i][0] * half_wid, l = k[i][1] * half_len, g;
        out[i][0] = cx + rx * w + fx * l;
        out[i][1] = cy + ry * w + fy * l;
        if (v3d_ground_z(m, out[i][0], out[i][1], z, &g) != 0) return -1;
        out[i][2] = g + V3D_SHADOW_LIFT;
    }
    return 0;
}
