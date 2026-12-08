/* gta2_view3d_cam.c: the chase camera of GTA2 in 3D. See the header for the frames and units. */
#include <math.h>
#include <string.h>
#include "gta2_view3d_cam.h"

#define PI_F 3.14159265358979323846f
#define FOOT_BACK 4.0f
#define FOOT_UP 1.5f
#define CAR_BACK0 5.0f
#define CAR_BACK1 7.0f
#define CAR_UP 2.0f
#define CAR_MAX_SPEED 10.0f      /* blocks per second at which the car distance tops out */
#define LOOK_AHEAD 1.0f
#define TAU_POS 0.15
#define TAU_YAW 0.2
#define SNAP_DIST 3.0f
#define MARCH_STEP 0.1f
#define MARCH_MARGIN 0.2f
#define NEAR_Z 0.05f
#define FAR_Z 200.0f

/* The place the camera settles at for yaw, before collision. */
static void settled(const v3d_target_t *t, float yaw, float eye[3], float look[3]) {
    float back = FOOT_BACK, up = FOOT_UP;
    if (t->in_car) {
        float k = t->speed / CAR_MAX_SPEED;
        k = k < 0 ? 0 : k > 1 ? 1 : k;
        back = CAR_BACK0 + (CAR_BACK1 - CAR_BACK0) * k;
        up = CAR_UP;
    }
    float fx = sinf(yaw), fy = -cosf(yaw);
    eye[0] = t->x - fx * back; eye[1] = t->y - fy * back; eye[2] = t->z + up;
    look[0] = t->x + fx * LOOK_AHEAD; look[1] = t->y + fy * LOOK_AHEAD; look[2] = t->z;
}

/* March from the target to the eye in steps; stop short of the first solid sample. */
static void collide(const v3d_target_t *t, float eye[3], v3d_solid_fn solid, void *ctx) {
    if (!solid) return;
    float d[3] = { eye[0] - t->x, eye[1] - t->y, eye[2] - t->z };
    float len = sqrtf(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
    if (len <= 0) return;
    int n = (int)(len / MARCH_STEP);
    for (int i = 1; i <= n + 1; i++) {
        float s = i * MARCH_STEP;
        if (s > len) s = len;
        if (solid(ctx, t->x + d[0] * s / len, t->y + d[1] * s / len, t->z + d[2] * s / len)) {
            s = i * MARCH_STEP - MARCH_MARGIN;
            if (s < 0) s = 0;
            eye[0] = t->x + d[0] * s / len; eye[1] = t->y + d[1] * s / len; eye[2] = t->z + d[2] * s / len;
            return;
        }
        if (s >= len) break;
    }
}

void v3d_cam_update(v3d_cam_t *c, const v3d_target_t *t, double dt_s, v3d_solid_fn solid, void *ctx) {
    float dx = t->x - c->tgt[0], dy = t->y - c->tgt[1], dz = t->z - c->tgt[2];
    int snap = !c->have || !(dt_s > 0) || sqrtf(dx * dx + dy * dy + dz * dz) >= SNAP_DIST;
    float yaw, eye[3], look[3];
    if (snap) {
        yaw = t->heading;
    } else {
        float d = remainderf(t->heading - c->yaw, 2 * PI_F);
        yaw = c->yaw + d * (float)(1.0 - exp(-dt_s / TAU_YAW));
    }
    settled(t, yaw, eye, look);
    collide(t, eye, solid, ctx);
    if (snap) {
        memcpy(c->eye, eye, sizeof eye); memcpy(c->look, look, sizeof look);
    } else {
        float a = (float)(1.0 - exp(-dt_s / TAU_POS));
        for (int i = 0; i < 3; i++) {
            c->eye[i] += (eye[i] - c->eye[i]) * a;
            c->look[i] += (look[i] - c->look[i]) * a;
        }
    }
    collide(t, c->eye, solid, ctx);   /* the ray from the target to the shown eye stays clear */
    c->yaw = yaw;
    c->tgt[0] = t->x; c->tgt[1] = t->y; c->tgt[2] = t->z;
    c->have = 1;
}

void v3d_cam_matrices(const v3d_cam_t *c, float aspect, float fovy_deg, float view[16], float proj[16]) {
    float f[3], r[3], u[3], l;
    for (int i = 0; i < 3; i++) f[i] = c->look[i] - c->eye[i];
    l = sqrtf(f[0] * f[0] + f[1] * f[1] + f[2] * f[2]);
    if (l < 1e-6f) { f[0] = sinf(c->yaw); f[1] = -cosf(c->yaw); f[2] = 0; l = 1; }
    for (int i = 0; i < 3; i++) f[i] /= l;
    /* right = up x f with the plain component formulas: for a camera facing north (0,-1,0) that is
     * east (+x), so the picture is not mirrored although the world is left-handed. */
    r[0] = 0 * f[2] - 1 * f[1]; r[1] = 1 * f[0] - 0 * f[2]; r[2] = 0;
    l = sqrtf(r[0] * r[0] + r[1] * r[1]);
    if (l < 1e-6f) { r[0] = cosf(c->yaw); r[1] = sinf(c->yaw); l = 1; }   /* looking straight up or down */
    r[0] /= l; r[1] /= l;
    u[0] = f[1] * r[2] - f[2] * r[1]; u[1] = f[2] * r[0] - f[0] * r[2]; u[2] = f[0] * r[1] - f[1] * r[0];
    const float *rows[3] = { r, u, f };
    memset(view, 0, 16 * sizeof(float));
    for (int row = 0; row < 3; row++) {
        for (int k = 0; k < 3; k++) view[k * 4 + row] = rows[row][k];
        view[12 + row] = -(rows[row][0] * c->eye[0] + rows[row][1] * c->eye[1] + rows[row][2] * c->eye[2]);
    }
    view[15] = 1;
    float t = 1.0f / tanf(fovy_deg * (PI_F / 180.0f) * 0.5f);
    memset(proj, 0, 16 * sizeof(float));
    proj[0] = t / aspect; proj[5] = t;
    proj[10] = FAR_Z / (FAR_Z - NEAR_Z); proj[11] = 1;
    proj[14] = -FAR_Z * NEAR_Z / (FAR_Z - NEAR_Z);
}

float v3d_heading_of_ang16(uint16_t a) {
    return (float)(a % 1440) * (2.0f * PI_F / 1440.0f);
}
