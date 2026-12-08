/* gta2_view3d_live_test.c: GTA2 in 3D's live target and widened render rectangle, pure C. */
#include <math.h>
#include <stdio.h>
#include <string.h>
#include "gta2_view3d_live.h"

static int fails;
#define CHECK(c, ...) do { if (!(c)) { fprintf(stderr, "FAIL %s:%d ", __func__, __LINE__); fprintf(stderr, __VA_ARGS__); fputc('\n', stderr); fails++; } } while (0)
static int near_(float a, float b, float e) { return fabsf(a - b) < e; }
#define Q(b) ((int32_t)((b) * 16384))

static void test_widen(void) {
    /* a view 10 blocks wide around x 100, 7.5 high around y 50, margins of 1 block */
    int32_t view[4] = { Q(95), Q(105), Q(46.25), Q(53.75) }, margin[4] = { Q(94), Q(106), Q(45.25), Q(54.75) }, v[4], m[4];
    v3d_rect_widen(view, margin, 2.0f, 0, Q(255), v, m);
    CHECK(v[0] == Q(90) && v[1] == Q(110), "x %d %d", v[0], v[1]);
    CHECK(v[2] == Q(42.5) && v[3] == Q(57.5), "y %d %d", v[2], v[3]);
    CHECK(m[0] == Q(89) && m[1] == Q(111) && m[2] == Q(41.5) && m[3] == Q(58.5), "margin %d %d %d %d", m[0], m[1], m[2], m[3]);
    /* at the map's edge: clamped as the game clamps (the margin still a block out) */
    int32_t e[4] = { Q(2), Q(12), Q(10), Q(20) }, em[4] = { Q(1), Q(13), Q(9), Q(21) };
    v3d_rect_widen(e, em, 3.0f, 0, Q(255), v, m);
    CHECK(v[0] == 0 && v[1] == Q(22) && m[0] == Q(-1) && m[1] == Q(23), "edge: %d %d margin %d %d", v[0], v[1], m[0], m[1]);
    /* f = 1: unchanged */
    v3d_rect_widen(view, margin, 1.0f, 0, Q(255), v, m);
    CHECK(!memcmp(v, view, sizeof v) && !memcmp(m, margin, sizeof m), "f 1 changed the rectangles");
}

/* The render camera as guest words: 0x30 of them, the rectangles at +0x20 and +0x78. */
static uint32_t cam[0x30];
static void cam_fill(void) {
    for (int i = 0; i < 0x30; i++) cam[i] = 0xA5000000u + (uint32_t)i;
    int32_t r[8] = { Q(95), Q(105), Q(46.25), Q(53.75), Q(94), Q(106), Q(45.25), Q(54.75) };
    for (int i = 0; i < 8; i++) cam[v3d_rect_off[i] / 4] = (uint32_t)r[i];
}

static void test_hold_release(void) {
    uint32_t before[0x30];
    v3d_rect_hold_t h; memset(&h, 0, sizeof h);
    cam_fill(); memcpy(before, cam, sizeof cam);
    CHECK(v3d_rect_hold(&h, cam, 2.0f, 0, Q(255)) == 1, "not held");
    CHECK((int32_t)cam[0x78 / 4] == Q(90) && (int32_t)cam[0x2C / 4] == Q(58.5), "not widened: %d %d", (int32_t)cam[0x78 / 4], (int32_t)cam[0x2C / 4]);
    for (int i = 0; i < 0x30; i++) {                    /* nothing else written */
        int rect = 0;
        for (int k = 0; k < 8; k++) rect |= v3d_rect_off[k] / 4 == (uint32_t)i;
        if (!rect) CHECK(cam[i] == before[i], "word %d written", i);
    }
    CHECK(v3d_rect_hold(&h, cam, 3.0f, 0, Q(255)) == 0, "held twice");
    CHECK(v3d_rect_release(&h) == 0, "release found changes");
    CHECK(!memcmp(cam, before, sizeof cam), "not restored");
    CHECK(v3d_rect_release(&h) == 0 && !memcmp(cam, before, sizeof cam), "a second release wrote");
    /* f <= 1: no write at all */
    CHECK(v3d_rect_hold(&h, cam, 1.0f, 0, Q(255)) == 0 && !h.held && !memcmp(cam, before, sizeof cam), "f 1 wrote");
    /* a word the game wrote meanwhile is left as the game wrote it, and counted */
    v3d_rect_hold(&h, cam, 2.0f, 0, Q(255));
    cam[0x80 / 4] = 12345;
    CHECK(v3d_rect_release(&h) == 1, "change not counted");
    CHECK(cam[0x80 / 4] == 12345, "the game's write undone");
    CHECK(cam[0x78 / 4] == before[0x78 / 4] && cam[0x24 / 4] == before[0x24 / 4], "the rest not restored");
}

/* F9 in the middle of a frame: the frame that widened restores, whatever the flag says next. */
static void test_toggle_mid_frame(void) {
    uint32_t before[0x30];
    v3d_rect_hold_t h; memset(&h, 0, sizeof h);
    cam_fill(); memcpy(before, cam, sizeof cam);
    int on = 1;
    if (on) v3d_rect_hold(&h, cam, 2.0f, 0, Q(255));     /* draw begin, 3D on */
    on = 0;                                              /* F9 */
    v3d_rect_release(&h);                                /* draw end: released by the hold, not by the flag */
    CHECK(!memcmp(cam, before, sizeof cam), "left widened after F9 mid-frame");
    (void)on;
}

static void test_fade(void) {
    float r[4] = { 90, 110, 40, 60 };
    /* looking north (0, -1): the far edge is y 40 */
    CHECK(near_(v3d_fade_alpha(r, 100, 50, 0, -1, 1.5f), 1, 1e-6f), "middle");
    CHECK(near_(v3d_fade_alpha(r, 100, 41.5f, 0, -1, 1.5f), 1, 1e-5f), "band's start");
    CHECK(near_(v3d_fade_alpha(r, 100, 40.75f, 0, -1, 1.5f), 0.5f, 1e-5f), "band's middle %g", v3d_fade_alpha(r, 100, 40.75f, 0, -1, 1.5f));
    CHECK(near_(v3d_fade_alpha(r, 100, 40, 0, -1, 1.5f), 0, 1e-6f), "edge");
    CHECK(v3d_fade_alpha(r, 100, 39, 0, -1, 1.5f) == 0, "outside");
    /* near the back edge but looking away from it: shown */
    CHECK(near_(v3d_fade_alpha(r, 100, 59.5f, 0, -1, 1.5f), 1, 1e-6f), "back edge");
    /* looking east: the side edge x 110 is the far one */
    CHECK(near_(v3d_fade_alpha(r, 109.25f, 50, 1, 0, 1.5f), 0.5f, 1e-5f), "east");
    /* diagonal (north-east): 0.75 blocks to x 110 along x is 0.75 * sqrt 2 along the ray */
    CHECK(near_(v3d_fade_alpha(r, 109.25f, 50, 1, -1, 1.5f), 0.75f * sqrtf(2) / 1.5f, 1e-4f), "diagonal %g", v3d_fade_alpha(r, 109.25f, 50, 1, -1, 1.5f));
    /* no direction: shown */
    CHECK(v3d_fade_alpha(r, 100, 40.2f, 0, 0, 1.5f) == 1, "no direction");
}

static v3d_place_t pl(float x, float y, float z, float h) { v3d_place_t p = { 1, { x, y, z }, h }; return p; }

static void test_pick(void) {
    v3d_live_in_t in; v3d_target_t t;
    memset(&in, 0, sizeof in);
    CHECK(v3d_pick_target(&in, 0, &t) == V3D_SRC_NONE, "nothing: a source");
    in.ped = pl(10, 20, 2, 1.0f);
    CHECK(v3d_pick_target(&in, 5, &t) == V3D_SRC_PED && t.x == 10 && t.y == 20 && t.heading == 1.0f && !t.in_car && t.speed == 0,
          "on foot: %g %g in_car %d speed %g", t.x, t.y, t.in_car, t.speed);
    in.car = pl(11, 21, 2, 2.0f);
    CHECK(v3d_pick_target(&in, 5, &t) == V3D_SRC_CAR && t.x == 11 && t.heading == 2.0f && t.in_car && t.speed == 5, "in a car");
    /* modes 2 and 3: the aux camera's target over the player's */
    in.aux_ped = pl(30, 40, 2, 0.5f);
    in.mode = 1;
    CHECK(v3d_pick_target(&in, 5, &t) == V3D_SRC_CAR, "mode 1 took the aux camera");
    for (int m = 2; m <= 3; m++) {
        in.mode = m;
        CHECK(v3d_pick_target(&in, 5, &t) == V3D_SRC_AUX_PED && t.x == 30 && !t.in_car, "mode %d: aux ped", m);
    }
    in.aux_car = pl(31, 41, 2, 0.6f);
    CHECK(v3d_pick_target(&in, 5, &t) == V3D_SRC_AUX_CAR && t.x == 31 && t.in_car, "aux ped's car");
    in.aux_obj = pl(50, 60, 3, 0.7f);
    CHECK(v3d_pick_target(&in, 5, &t) == V3D_SRC_AUX_OBJ && t.x == 50 && !t.in_car, "aux object");
    /* mode 2 with no aux target: the render camera's centre, not the player */
    memset(&in.aux_ped, 0, sizeof in.aux_ped), memset(&in.aux_car, 0, sizeof in.aux_car), memset(&in.aux_obj, 0, sizeof in.aux_obj);
    in.centre = pl(70, 80, 2, 0.1f);
    CHECK(v3d_pick_target(&in, 5, &t) == V3D_SRC_CENTRE && t.x == 70, "no aux target: centre");
    /* no ped at all (between lives): the centre */
    in.mode = 0; in.ped.ok = in.car.ok = 0;
    CHECK(v3d_pick_target(&in, 5, &t) == V3D_SRC_CENTRE && t.x == 70, "no ped: centre");
}

static void test_speed(void) {
    v3d_speed_t s; memset(&s, 0, sizeof s);
    float p[3] = { 10, 10, 2 };
    CHECK(v3d_speed_note(&s, 100, V3D_SRC_CAR, p) == 0, "first");
    p[1] -= 0.2f;                                        /* 0.2 blocks in a tick */
    CHECK(near_(v3d_speed_note(&s, 101, V3D_SRC_CAR, p), 0.2f / 0.033f, 1e-3f), "one tick: %g", s.speed);
    CHECK(near_(v3d_speed_note(&s, 101, V3D_SRC_CAR, p), 0.2f / 0.033f, 1e-3f), "the same tick again: kept");
    p[1] -= 0.4f;
    CHECK(near_(v3d_speed_note(&s, 103, V3D_SRC_CAR, p), 0.2f / 0.033f, 1e-3f), "two ticks: %g", s.speed);
    p[1] -= 5;                                           /* a jump */
    CHECK(v3d_speed_note(&s, 104, V3D_SRC_CAR, p) == 0, "jump: %g", s.speed);
    p[1] -= 0.1f;
    CHECK(v3d_speed_note(&s, 105, V3D_SRC_PED, p) == 0, "another source: %g", s.speed);
    CHECK(v3d_speed_note(&s, 3, V3D_SRC_PED, p) == 0, "tick back (a new game)");
}

int main(void) {
    test_widen(); test_hold_release(); test_toggle_mid_frame(); test_fade(); test_pick(); test_speed();
    if (fails) { fprintf(stderr, "%d failure(s)\n", fails); return 1; }
    puts("gta2_view3d_live: all passed");
    return 0;
}
