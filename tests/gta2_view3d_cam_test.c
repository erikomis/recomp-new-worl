/* gta2_view3d_cam_test.c: the chase camera of GTA2 in 3D, pure C. */
#include <math.h>
#include <stdio.h>
#include <string.h>
#include "gta2_view3d_cam.h"

static int fails;
#define CHECK(c, ...) do { if (!(c)) { fprintf(stderr, "FAIL %s:%d ", __func__, __LINE__); fprintf(stderr, __VA_ARGS__); fputc('\n', stderr); fails++; } } while (0)
static int near_(float a, float b, float e) { return fabsf(a - b) < e; }
static const float PI = 3.14159265358979f;

static void project(const float v[16], const float p[16], const float w[3], float o[3]);

static void settle(v3d_cam_t *c, const v3d_target_t *t, v3d_solid_fn s, void *ctx) {
    memset(c, 0, sizeof *c);
    v3d_cam_update(c, t, 10.0, s, ctx);
    v3d_cam_update(c, t, 10.0, s, ctx);
}

static void test_behind_on_foot(void) {
    v3d_cam_t c; v3d_target_t t = { 10, 10, 2, 0, 0, 0 };
    settle(&c, &t, NULL, NULL);
    CHECK(near_(c.eye[0], 10, 0.01f) && near_(c.eye[1], 14, 0.01f) && near_(c.eye[2], 3.5f, 0.01f),
          "eye %g %g %g", c.eye[0], c.eye[1], c.eye[2]);
    CHECK(near_(c.look[0], 10, 0.01f) && near_(c.look[1], 9, 0.01f) && near_(c.look[2], 2, 0.01f),
          "look %g %g %g", c.look[0], c.look[1], c.look[2]);
}

static void test_car_speed_distance(void) {
    float want[2] = { 5, 7 }, sp[2] = { 0, 10 };
    for (int i = 0; i < 2; i++) {
        v3d_cam_t c; v3d_target_t t = { 10, 10, 2, 0, sp[i], 1 };
        settle(&c, &t, NULL, NULL);
        float d = hypotf(c.eye[0] - t.x, c.eye[1] - t.y);
        CHECK(near_(d, want[i], 0.01f), "speed %g: distance %g", sp[i], d);
        CHECK(near_(c.eye[2], 4, 0.01f), "car height %g", c.eye[2]);
    }
}

static void test_jump_snaps(void) {
    v3d_cam_t c, s; v3d_target_t t = { 10, 10, 2, 0, 0, 0 };
    settle(&c, &t, NULL, NULL);
    t.x = 15;
    v3d_cam_update(&c, &t, 1.0 / 120, NULL, NULL);
    settle(&s, &t, NULL, NULL);
    CHECK(near_(c.eye[0], s.eye[0], 1e-4f) && near_(c.eye[1], s.eye[1], 1e-4f) && near_(c.eye[2], s.eye[2], 1e-4f),
          "eye %g %g %g", c.eye[0], c.eye[1], c.eye[2]);
    /* a jump snaps with dt 0 as well (a respawn while the game time stands) */
    t.x = 40; CHECK(v3d_cam_update(&c, &t, 0.0, NULL, NULL) == 1, "dt 0: a jump not snapped");
    settle(&s, &t, NULL, NULL);
    CHECK(near_(c.eye[0], s.eye[0], 1e-4f) && near_(c.eye[1], s.eye[1], 1e-4f), "dt 0 jump: eye %g %g", c.eye[0], c.eye[1]);
}

/* The game stands (paused, the quit prompt: the game time does not move, dt 0):
 * the camera holds where it is, even halfway through easing, and reports no
 * snap; a small move of the target while it stands does not move it either. */
static void test_dt0_holds(void) {
    v3d_cam_t c; v3d_target_t t = { 10, 10, 2, 0, 0, 0 };
    settle(&c, &t, NULL, NULL);
    t.x = 11; t.heading = 0.5f;
    v3d_cam_update(&c, &t, 1.0 / 120, NULL, NULL);     /* easing: neither at rest nor at the old place */
    v3d_cam_t was = c;
    for (int i = 0; i < 3; i++) CHECK(v3d_cam_update(&c, &t, 0.0, NULL, NULL) == 0, "dt 0, frame %d: snapped", i);
    CHECK(!memcmp(c.eye, was.eye, sizeof c.eye) && !memcmp(c.look, was.look, sizeof c.look) && c.yaw == was.yaw,
          "dt 0 moved: eye %g %g %g (was %g %g %g), yaw %g (was %g)", c.eye[0], c.eye[1], c.eye[2], was.eye[0], was.eye[1],
          was.eye[2], c.yaw, was.yaw);
    t.x = 11.5f;
    CHECK(v3d_cam_update(&c, &t, -0.01, NULL, NULL) == 0, "dt < 0, a small move: snapped");
    CHECK(!memcmp(c.eye, was.eye, sizeof c.eye) && !memcmp(c.look, was.look, sizeof c.look), "dt < 0, a small move: moved");
    /* the time moves again: it eases on from where it held */
    v3d_cam_update(&c, &t, 1.0 / 120, NULL, NULL);
    CHECK(!near_(c.eye[0], was.eye[0], 1e-6f) && fabsf(c.eye[0] - was.eye[0]) < 0.2f, "after the hold: eye x %g (held %g)", c.eye[0], was.eye[0]);
    /* the first update snaps whatever dt is */
    memset(&c, 0, sizeof c);
    CHECK(v3d_cam_update(&c, &t, 0.0, NULL, NULL) == 1 && c.have, "first update with dt 0 not a snap");
}


static void test_smooth_small_move(void) {
    v3d_cam_t c; v3d_target_t t = { 10, 10, 2, 0, 0, 0 };
    settle(&c, &t, NULL, NULL);
    float x0 = c.eye[0], l0 = c.look[0];
    t.x = 10.1f;
    double dt = 1.0 / 120;
    v3d_cam_update(&c, &t, dt, NULL, NULL);
    float want = 0.1f * (float)(1 - exp(-dt / 0.15));
    CHECK(near_(c.eye[0] - x0, want, 1e-5f), "eye moved %g, want %g", c.eye[0] - x0, want);
    CHECK(near_(c.look[0] - l0, want, 1e-5f), "look moved %g, want %g", c.look[0] - l0, want);
}

static void test_yaw_wrap(void) {
    v3d_cam_t c; v3d_target_t t = { 10, 10, 2, 6.2f, 0, 0 };
    settle(&c, &t, NULL, NULL);
    t.heading = 0.1f;
    double dt = 1.0 / 120;
    v3d_cam_update(&c, &t, dt, NULL, NULL);
    float step = (0.1f + 2 * PI - 6.2f) * (float)(1 - exp(-dt / 0.2));
    CHECK(c.yaw > 6.2f && near_(c.yaw - 6.2f, step, 1e-5f), "yaw %g, step %g, want %g", c.yaw, c.yaw - 6.2f, step);
}

static void test_framerate_independent(void) {
    v3d_cam_t a, b; v3d_target_t t = { 10, 10, 2, 0, 0, 0 };
    settle(&a, &t, NULL, NULL); b = a;
    t.x = 10.5f;   /* a constant target, heading included: yaw feeds the settled place */
    v3d_cam_update(&a, &t, 1.0 / 30, NULL, NULL);
    v3d_cam_update(&b, &t, 1.0 / 60, NULL, NULL);
    v3d_cam_update(&b, &t, 1.0 / 60, NULL, NULL);
    for (int i = 0; i < 3; i++)
        CHECK(near_(a.eye[i], b.eye[i], 1e-4f) && near_(a.look[i], b.look[i], 1e-4f), "axis %d: %g vs %g", i, a.eye[i], b.eye[i]);
    CHECK(near_(a.yaw, b.yaw, 1e-4f), "yaw %g vs %g", a.yaw, b.yaw);
}

static int slab(void *ctx, float x, float y, float z) { (void)ctx; (void)x; (void)z; return y >= 12 && y <= 13; }

static void test_collision(void) {
    v3d_cam_t c; v3d_target_t t = { 10, 10, 2, 0, 0, 0 };
    settle(&c, &t, slab, NULL);
    CHECK(c.eye[1] < 12 && c.eye[1] > 11.5f, "eye y %g", c.eye[1]);
    settle(&c, &t, NULL, NULL);
    CHECK(near_(c.eye[1], 14, 0.01f), "no solid: eye y %g", c.eye[1]);
}

static int wall;
static int wall_fn(void *ctx, float x, float y, float z) { (void)ctx; (void)x; (void)z; return wall && y >= 12 && y <= 13; }

static void test_wall_appears(void) {
    v3d_cam_t c; v3d_target_t t = { 10, 10, 2, 0, 0, 0 };
    wall = 0; settle(&c, &t, wall_fn, NULL);
    CHECK(near_(c.eye[1], 14, 0.01f), "eye y %g", c.eye[1]);
    wall = 1;
    v3d_cam_update(&c, &t, 1.0 / 120, wall_fn, NULL);
    CHECK(c.eye[1] < 12, "eye y %g went past the wall", c.eye[1]);
}

/* Held with a wall come between (dt 0): the collision still runs. */
static void test_dt0_collides(void) {
    v3d_cam_t c; v3d_target_t t = { 10, 10, 2, 0, 0, 0 };
    wall = 0; settle(&c, &t, wall_fn, NULL);
    wall = 1;
    v3d_cam_update(&c, &t, 0.0, wall_fn, NULL);
    CHECK(c.eye[1] < 12, "dt 0: eye y %g past the wall", c.eye[1]);
    wall = 0;
}

/* A wall right behind the player (the fence of wil's start, Task 5's half
 * picture): everything south of y 10.05 solid, the player at y 10 facing
 * north. The eye must stay over the target (at head height at least), look
 * down, and have the target in the picture, not sit at the feet looking level. */
static int behind(void *ctx, float x, float y, float z) { (void)ctx; (void)x; (void)z; return y >= 10.05f; }

static void test_wall_right_behind(void) {
    v3d_cam_t c; v3d_target_t t = { 10, 10, 2, 0, 0, 0 };
    float V[16], P[16], o[3], tp[3] = { 10, 10, 2 };
    settle(&c, &t, behind, NULL);
    CHECK(c.eye[2] >= t.z + 1.0f - 1e-4f, "eye z %g, under the pivot (target z %g)", c.eye[2], t.z);
    CHECK(c.eye[1] < 10.05f, "eye y %g inside the wall", c.eye[1]);
    CHECK(c.look[2] < c.eye[2] - 0.5f, "not looking down: eye z %g, look z %g", c.eye[2], c.look[2]);
    v3d_cam_matrices(&c, 16.0f / 9, 60, V, P);
    project(V, P, tp, o);
    CHECK(fabsf(o[0]) <= 1 && fabsf(o[1]) <= 1 && o[2] > 0 && o[2] < 1, "target off the picture: %g %g %g", o[0], o[1], o[2]);
    /* smoothed frame by frame into the wall: the same */
    wall = 0; settle(&c, &t, wall_fn, NULL);
    for (int i = 0; i < 240; i++) v3d_cam_update(&c, &t, 1.0 / 120, behind, NULL);
    CHECK(c.eye[2] >= t.z + 1.0f - 1e-4f && c.eye[1] < 10.05f, "smoothed: eye %g %g %g", c.eye[0], c.eye[1], c.eye[2]);
    /* in a car: the same pivot */
    t.in_car = 1;
    settle(&c, &t, behind, NULL);
    CHECK(c.eye[2] >= t.z + 1.0f - 1e-4f && c.look[2] < c.eye[2] - 0.5f, "car: eye z %g look z %g", c.eye[2], c.look[2]);
}

/* The snap is reported: the first update, a jump, and not a small step. */
static void test_snap_reported(void) {
    v3d_cam_t c; v3d_target_t t = { 10, 10, 2, 0, 0, 0 };
    memset(&c, 0, sizeof c);
    CHECK(v3d_cam_update(&c, &t, 0.016, NULL, NULL) == 1, "first update not a snap");
    t.x = 10.2f;
    CHECK(v3d_cam_update(&c, &t, 0.016, NULL, NULL) == 0, "small step snapped");
    t.x = 40;   /* a respawn at the hospital */
    CHECK(v3d_cam_update(&c, &t, 0.016, NULL, NULL) == 1, "respawn not snapped");
    v3d_cam_t s; settle(&s, &t, NULL, NULL);
    CHECK(near_(c.eye[0], s.eye[0], 1e-4f) && near_(c.eye[1], s.eye[1], 1e-4f), "no swoop: eye %g %g, settled %g %g",
          c.eye[0], c.eye[1], s.eye[0], s.eye[1]);
}

/* The game's way for an Ang16 a: (sin a, +cos a), y south. Its polar step
 * sub_0041E210 makes (r sin a, r cos a) from the tables of sin and cos of
 * i * 2pi/1440 (0x5D3938, 0x5D6718); the tick logs agree (work/camfix): a walk
 * at 720 goes north, at 372 east, and the car at 0 drives south. */
static void game_way(int a, float f[2]) {
    float r = (float)a * 2 * PI / 1440;
    f[0] = sinf(r); f[1] = cosf(r);
}

static void test_ang16(void) {
    CHECK(near_(v3d_heading_of_ang16(0), PI, 1e-5f), "0, south: %g", v3d_heading_of_ang16(0));
    CHECK(near_(v3d_heading_of_ang16(360), PI / 2, 1e-5f), "360, east: %g", v3d_heading_of_ang16(360));
    CHECK(v3d_heading_of_ang16(720) == 0, "720, north: %g", v3d_heading_of_ang16(720));
    CHECK(near_(v3d_heading_of_ang16(1080), 3 * PI / 2, 1e-5f), "1080, west: %g", v3d_heading_of_ang16(1080));
    CHECK(near_(v3d_heading_of_ang16(1440), PI, 1e-5f), "1440, a turn: %g", v3d_heading_of_ang16(1440));
    for (int a = 0; a < 2 * 1440; a += 5) {             /* every 5, past a turn */
        float h = v3d_heading_of_ang16((uint16_t)a), f[2];
        game_way(a, f);
        CHECK(h >= 0 && h < 2 * PI, "Ang16 %d: heading %g out of [0, 2pi)", a, h);
        CHECK(near_(sinf(h), f[0], 1e-4f) && near_(-cosf(h), f[1], 1e-4f), "Ang16 %d: heading %g faces %g %g, the game %g %g",
              a, h, sinf(h), -cosf(h), f[0], f[1]);
    }
    /* a turn to the right (the walk's right*8: Ang16 720 down to 372) turns the heading clockwise, up */
    CHECK(remainderf(v3d_heading_of_ang16(700) - v3d_heading_of_ang16(720), 2 * PI) > 0, "right turn not clockwise");
}

/* The eye trails the target on every heading the game gives: for Ang16 a, on
 * foot and in a car, the settled eye is behind the target along the game's way
 * (sin a, cos a), not beside it, and the look point ahead; and walking that
 * way frame by frame, eased, it stays behind. */
static void test_behind_every_ang16(void) {
    for (int car = 0; car < 2; car++) {
        for (int a = 0; a < 1440; a += 45) {
            v3d_cam_t c; v3d_target_t t = { 10, 10, 2, v3d_heading_of_ang16((uint16_t)a), car ? 5.0f : 0, car };
            float f[2];
            game_way(a, f);
            settle(&c, &t, NULL, NULL);
            float ex = c.eye[0] - t.x, ey = c.eye[1] - t.y;
            float along = ex * f[0] + ey * f[1], side = -ex * f[1] + ey * f[0];
            float ahead = (c.look[0] - t.x) * f[0] + (c.look[1] - t.y) * f[1];
            CHECK(along < -3.9f && fabsf(side) < 1e-3f && ahead > 0.9f, "%s, Ang16 %d: eye %g along the way, %g aside; look %g ahead",
                  car ? "car" : "on foot", a, along, side, ahead);
        }
    }
    for (int a = 0; a < 1440; a += 360) {               /* south, east, north, west */
        v3d_cam_t c; v3d_target_t t = { 10, 10, 2, v3d_heading_of_ang16((uint16_t)a), 0, 0 };
        float f[2];
        game_way(a, f);
        settle(&c, &t, NULL, NULL);
        for (int i = 0; i < 120; i++) {                 /* 4 s at a tick's step, 1/16 block, as the walk logs */
            t.x += f[0] / 16, t.y += f[1] / 16;
            v3d_cam_update(&c, &t, 1.0 / 30, NULL, NULL);
            float along = (c.eye[0] - t.x) * f[0] + (c.eye[1] - t.y) * f[1];
            if (!(along < -3.5f)) { CHECK(0, "walking at Ang16 %d, frame %d: eye %g along the way", a, i, along); break; }
        }
    }
}

/* clip-space (x/w, y/w, z/w) of a world point */
static void project(const float v[16], const float p[16], const float w[3], float o[3]) {
    float a[4] = { w[0], w[1], w[2], 1 }, e[4], q[4];
    for (int r = 0; r < 4; r++) e[r] = v[r] * a[0] + v[4 + r] * a[1] + v[8 + r] * a[2] + v[12 + r] * a[3];
    for (int r = 0; r < 4; r++) q[r] = p[r] * e[0] + p[4 + r] * e[1] + p[8 + r] * e[2] + p[12 + r] * e[3];
    o[0] = q[0] / q[3]; o[1] = q[1] / q[3]; o[2] = q[2] / q[3];
}

static void test_matrices(void) {
    v3d_cam_t c; v3d_target_t t = { 10, 10, 2, 0.7f, 0, 0 };
    float V[16], P[16], o[3];
    settle(&c, &t, NULL, NULL);
    v3d_cam_matrices(&c, 16.0f / 9, 60, V, P);
    project(V, P, c.look, o);
    CHECK(near_(o[0], 0, 1e-4f) && near_(o[1], 0, 1e-4f) && o[2] > 0 && o[2] < 1, "look -> %g %g %g", o[0], o[1], o[2]);
}

/* Nothing mirrored: on each of the game's four ways (Ang16 0 south, 360 east,
 * 720 north, 1080 west) the ground to the right of the travel (the way turned
 * clockwise seen from above, y south: (-fy, fx)) is right in the picture, the
 * left left, and up up. The way is the game's, not the camera's own heading:
 * with Ang16 0 taken as north this fails on north-south travel. */
static void test_no_mirror(void) {
    static const char *name[4] = { "south", "east", "north", "west" };
    float V[16], P[16], o[3], p[3];
    for (int k = 0; k < 4; k++) {
        v3d_cam_t c; v3d_target_t t = { 10, 10, 2, v3d_heading_of_ang16((uint16_t)(k * 360)), 0, 0 };
        float f[2];
        game_way(k * 360, f);
        settle(&c, &t, NULL, NULL);
        v3d_cam_matrices(&c, 1.5f, 60, V, P);
        for (int s = -1; s <= 1; s += 2) {
            p[0] = c.look[0] - s * f[1]; p[1] = c.look[1] + s * f[0]; p[2] = c.look[2];
            project(V, P, p, o);
            CHECK(s * o[0] > 0, "travelling %s: the %s-hand point at x %g", name[k], s > 0 ? "right" : "left", o[0]);
        }
        p[0] = c.look[0] + f[0]; p[1] = c.look[1] + f[1]; p[2] = c.look[2];   /* ahead: further off, up the picture */
        project(V, P, p, o);
        CHECK(o[1] > 0 && o[2] > 0 && o[2] < 1, "travelling %s: the point ahead at y %g z %g", name[k], o[1], o[2]);
        p[0] = c.look[0]; p[1] = c.look[1]; p[2] = c.look[2] + 1;
        project(V, P, p, o);
        CHECK(o[1] > 0, "travelling %s: point above y %g", name[k], o[1]);
    }
}

int main(void) {
    test_behind_on_foot(); test_car_speed_distance(); test_jump_snaps(); test_smooth_small_move(); test_yaw_wrap(); test_framerate_independent(); test_wall_appears();
    test_collision(); test_ang16(); test_behind_every_ang16(); test_matrices(); test_no_mirror(); test_wall_right_behind(); test_snap_reported();
    test_dt0_holds(); test_dt0_collides();
    if (fails) { fprintf(stderr, "%d failure(s)\n", fails); return 1; }
    puts("gta2_view3d_cam: all passed");
    return 0;
}
