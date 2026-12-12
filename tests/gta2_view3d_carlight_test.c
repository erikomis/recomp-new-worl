/* The car lights' rules (gta2_view3d_carlight.c): which delta bits are lit lamps, and where a lamp sits on the GTA III
 * model. Silent unless something fails. */
#include <math.h>
#include <stdio.h>
#include <string.h>
#include "gta2_cars3d.h"
#include "gta2_view3d_carlight.h"

static int failures;
#define CHECK(c) do { if (!(c)) { fprintf(stderr, "FAIL line %d: %s\n", __LINE__, #c); failures++; } } while (0)
#define NEAR(a, b) (fabsf((float)(a) - (float)(b)) < 1e-6f)
#define BIT(n) (1u << (n))
#define CL(n) (1u << (n))

/* each bit gives its light, and nothing else */
static void test_lit_bits(void) {
    static const struct { int bit; int light; } t[] = {
        { 6, V3D_CL_HEAD_L }, { 23, V3D_CL_HEAD_R }, { 5, V3D_CL_BRAKE_L }, { 22, V3D_CL_BRAKE_R },
        { 15, V3D_CL_ROOF_A }, { 16, V3D_CL_ROOF_B }, { 17, V3D_CL_REAR_R }, { 18, V3D_CL_REAR_L },
    };
    for (size_t i = 0; i < sizeof t / sizeof *t; i++) {
        CHECK(v3d_carlight_lit(BIT(t[i].bit), 12) == CL(t[i].light));
        CHECK(v3d_carlight_lit(BIT(t[i].bit), -1) == CL(t[i].light));   /* a key past 255: no model, every light */
    }
    uint32_t all = BIT(5) | BIT(6) | BIT(15) | BIT(16) | BIT(17) | BIT(18) | BIT(22) | BIT(23);
    CHECK(v3d_carlight_lit(all, 12) == (1u << V3D_CL_N) - 1);
    /* the dents, the windscreen and the doors' frames are no light */
    uint32_t other = 0x1Fu | BIT(7) | BIT(8) | BIT(9) | BIT(10) | BIT(11) | BIT(12) | BIT(13) | BIT(14) | BIT(19) | BIT(20) |
                     BIT(21) | BIT(24) | BIT(25) | BIT(26) | BIT(27) | BIT(28) | BIT(29) | BIT(30) | BIT(31);
    CHECK(v3d_carlight_lit(other, 12) == 0);
    CHECK(v3d_carlight_lit(0, 12) == 0);
}

/* The pop-up model (CARI +0x0D & 2; model 46 in wil), by the trace (cardetail Task 1, ruling CD1): its lit lamp is
 * 6/23 like every model's; 11..14/28..31 are the lamp rising (and the doors 2/3 frames on any other model), never a
 * light. No pop-up flag is needed for it (CD5). */
static void test_lit_popup(void) {
    uint32_t heads = CL(V3D_CL_HEAD_L) | CL(V3D_CL_HEAD_R);
    CHECK(v3d_carlight_lit(BIT(11) | BIT(28), 46) == 0);
    for (int b = 11; b <= 14; b++) CHECK(v3d_carlight_lit(BIT(b) | BIT(b + 17), 46) == 0);
    CHECK(v3d_carlight_lit(BIT(6) | BIT(23), 46) == heads);
    CHECK(v3d_carlight_lit(BIT(6), 46) == CL(V3D_CL_HEAD_L));
}

/* the mask is the truth: a front-left dent the game drew without bit 6 is a broken lamp */
static void test_lit_broken(void) {
    uint32_t m = G3C_DENT_FL | BIT(23) | BIT(5) | BIT(22);
    uint32_t lit = v3d_carlight_lit(m, 18);
    CHECK(!(lit & CL(V3D_CL_HEAD_L)));
    CHECK(lit == (CL(V3D_CL_HEAD_R) | CL(V3D_CL_BRAKE_L) | CL(V3D_CL_BRAKE_R)));
}

/* model 19's 11..20 are a display, model 67's 15 its roof decal: no light; 67's 16 (the siren's phase B) stays one */
static void test_lit_not_light(void) {
    uint32_t r = BIT(15) | BIT(16) | BIT(17) | BIT(18);
    CHECK(v3d_carlight_lit(r, 19) == 0);
    CHECK(v3d_carlight_lit(r | BIT(6) | BIT(5), 19) == (CL(V3D_CL_HEAD_L) | CL(V3D_CL_BRAKE_L)));
    CHECK(v3d_carlight_lit(r, 67) == (CL(V3D_CL_ROOF_B) | CL(V3D_CL_REAR_R) | CL(V3D_CL_REAR_L)));
    CHECK(v3d_carlight_lit(r, 68) == (CL(V3D_CL_ROOF_A) | CL(V3D_CL_ROOF_B) | CL(V3D_CL_REAR_R) | CL(V3D_CL_REAR_L)));
    CHECK(v3d_carlight_not_light(19) == (CL(V3D_CL_ROOF_A) | CL(V3D_CL_ROOF_B) | CL(V3D_CL_REAR_R) | CL(V3D_CL_REAR_L)));
    CHECK(v3d_carlight_not_light(67) == CL(V3D_CL_ROOF_A));
    CHECK(v3d_carlight_not_light(12) == 0 && v3d_carlight_not_light(-1) == 0 && v3d_carlight_not_light(256) == 0);
}

static void model(g3c_model_t *m, int head, int tail) {
    memset(m, 0, sizeof *m);
    m->has_headlights = head, m->has_taillights = tail;
    m->headlights[0] = 0.74f, m->headlights[1] = 2.10f, m->headlights[2] = 0.11f;
    m->taillights[0] = -0.70f, m->taillights[1] = -2.30f, m->taillights[2] = 0.25f;   /* a side as given: either sign */
}

static int at(const float p[3], float x, float y, float z) { return NEAR(p[0], x) && NEAR(p[1], y) && NEAR(p[2], z); }

static void test_point_side(void) {
    g3c_model_t m;
    float p[3];
    model(&m, 1, 1);
    CHECK(v3d_carlight_point(&m, V3D_CL_HEAD_L, 0, p) == 1 && at(p, -0.74f, 2.10f, 0.11f));
    CHECK(v3d_carlight_point(&m, V3D_CL_HEAD_R, 0, p) == 1 && at(p, 0.74f, 2.10f, 0.11f));
    CHECK(v3d_carlight_point(&m, V3D_CL_BRAKE_L, 0, p) == 1 && at(p, -0.70f, -2.30f, 0.25f));
    CHECK(v3d_carlight_point(&m, V3D_CL_BRAKE_R, 0, p) == 1 && at(p, 0.70f, -2.30f, 0.25f));
    m.headlights[0] = -0.74f;                        /* the given side's sign does not matter */
    CHECK(v3d_carlight_point(&m, V3D_CL_HEAD_L, 0, p) == 1 && at(p, -0.74f, 2.10f, 0.11f));
    /* the roof and rear lights have no dummy (Task 6 takes them from GTA2's picture), nor a light out of range */
    CHECK(v3d_carlight_point(&m, V3D_CL_ROOF_A, 0, p) == 0 && v3d_carlight_point(&m, V3D_CL_REAR_L, 0, p) == 0);
    CHECK(v3d_carlight_point(&m, -1, 0, p) == 0 && v3d_carlight_point(&m, V3D_CL_N, 0, p) == 0);
    CHECK(v3d_carlight_point(NULL, V3D_CL_HEAD_L, 0, p) == 0);
}

/* a flipped entry turns the model half a turn: the car's front lights are the model's taillights, its left the +x */
static void test_point_flip(void) {
    g3c_model_t m;
    float p[3];
    model(&m, 1, 1);
    CHECK(v3d_carlight_point(&m, V3D_CL_HEAD_L, 1, p) == 1 && at(p, 0.70f, -2.30f, 0.25f));
    CHECK(v3d_carlight_point(&m, V3D_CL_HEAD_R, 1, p) == 1 && at(p, -0.70f, -2.30f, 0.25f));
    CHECK(v3d_carlight_point(&m, V3D_CL_BRAKE_L, 1, p) == 1 && at(p, 0.74f, 2.10f, 0.11f));
    CHECK(v3d_carlight_point(&m, V3D_CL_BRAKE_R, 1, p) == 1 && at(p, -0.74f, 2.10f, 0.11f));
}

static void test_point_missing(void) {
    g3c_model_t m;
    float p[3] = { 9, 9, 9 };
    model(&m, 1, 0);
    CHECK(v3d_carlight_point(&m, V3D_CL_BRAKE_L, 0, p) == 0 && v3d_carlight_point(&m, V3D_CL_BRAKE_R, 0, p) == 0);
    CHECK(at(p, 9, 9, 9));                           /* out untouched */
    CHECK(v3d_carlight_point(&m, V3D_CL_HEAD_L, 0, p) == 1);
    CHECK(v3d_carlight_point(&m, V3D_CL_HEAD_L, 1, p) == 0);   /* flipped, the front lights are the missing taillights */
    model(&m, 0, 1);
    CHECK(v3d_carlight_point(&m, V3D_CL_HEAD_R, 0, p) == 0 && v3d_carlight_point(&m, V3D_CL_BRAKE_R, 1, p) == 0);
}

/* a lamp's corona intensity: the frame's brightness times the car's fade, the brake's times its gain; 0 (nothing
 * queued, nothing counted) for a faded-out car, a dark frame, a bad number or a light that is not a head or brake */
static void test_intensity(void) {
    CHECK(NEAR(v3d_carlight_intensity(V3D_CL_HEAD_L, 0.5f, 0.8f), 0.4f));
    CHECK(NEAR(v3d_carlight_intensity(V3D_CL_HEAD_R, 1.0f, 1.0f), 1.0f));
    CHECK(NEAR(v3d_carlight_intensity(V3D_CL_BRAKE_L, 0.5f, 0.8f), 0.4f * V3D_CL_BRAKE_GAIN));
    CHECK(NEAR(v3d_carlight_intensity(V3D_CL_BRAKE_R, 0.3f, 1.0f), 0.3f * V3D_CL_BRAKE_GAIN));
    CHECK(v3d_carlight_intensity(V3D_CL_HEAD_L, 0.3f, 0.0f) == 0);   /* outside the draw rectangle: alpha 0 */
    CHECK(v3d_carlight_intensity(V3D_CL_BRAKE_L, 0.3f, 0.0f) == 0);
    CHECK(v3d_carlight_intensity(V3D_CL_HEAD_L, 0.0f, 1.0f) == 0);
    CHECK(v3d_carlight_intensity(V3D_CL_HEAD_L, 0.3f, -0.5f) == 0);
    CHECK(v3d_carlight_intensity(V3D_CL_HEAD_L, NAN, 1.0f) == 0 && v3d_carlight_intensity(V3D_CL_HEAD_L, 1.0f, NAN) == 0);
    CHECK(v3d_carlight_intensity(V3D_CL_ROOF_A, 1.0f, 1.0f) == 0 && v3d_carlight_intensity(-1, 1, 1) == 0 &&
          v3d_carlight_intensity(V3D_CL_N, 1, 1) == 0);
}

int main(void) {
    test_lit_bits();
    test_lit_popup();
    test_lit_broken();
    test_lit_not_light();
    test_point_side();
    test_point_flip();
    test_point_missing();
    test_intensity();
    if (failures) fprintf(stderr, "gta2_view3d_carlight: %d failures\n", failures);
    return failures ? 1 : 0;
}
