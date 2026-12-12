/* The car lights' rules (see gta2_view3d_carlight.h). Pure C. */
#include <math.h>
#include <stddef.h>
#include "gta2_view3d_carlight.h"

#define CL(n) (1u << (n))

/* Each light's delta bit (the bit table in the header). */
static const uint8_t k_bit[V3D_CL_N] = { 6, 23, 5, 22, 15, 16, 17, 18 };

/* V3D_CARLIGHT_NOT_LIGHT[]: the models whose bits of a light are no light (v3d_carlight_not_light). */
static const struct { int model; uint32_t lights; } V3D_CARLIGHT_NOT_LIGHT[] = {
    { 19, CL(V3D_CL_ROOF_A) | CL(V3D_CL_ROOF_B) | CL(V3D_CL_REAR_R) | CL(V3D_CL_REAR_L) },   /* the GT-A1's display */
    { 67, CL(V3D_CL_ROOF_A) },                                                                 /* the TV van's dish */
};

uint32_t v3d_carlight_not_light(int model) {
    for (size_t i = 0; i < sizeof V3D_CARLIGHT_NOT_LIGHT / sizeof *V3D_CARLIGHT_NOT_LIGHT; i++)
        if (V3D_CARLIGHT_NOT_LIGHT[i].model == model) return V3D_CARLIGHT_NOT_LIGHT[i].lights;
    return 0;
}

uint32_t v3d_carlight_lit(uint32_t deltas, int model) {
    uint32_t lit = 0;
    for (int l = 0; l < V3D_CL_N; l++)
        if (deltas >> k_bit[l] & 1u) lit |= CL(l);
    return lit & ~v3d_carlight_not_light(model);
}

int v3d_carlight_point(const g3c_model_t *m, int light, int flip, float out[3]) {
    if (!m || light < V3D_CL_HEAD_L || light > V3D_CL_BRAKE_R) return 0;
    int head = light == V3D_CL_HEAD_L || light == V3D_CL_HEAD_R, left = light == V3D_CL_HEAD_L || light == V3D_CL_BRAKE_L;
    /* turned half a turn, the car's front is the model's back and its left the model's right */
    int front_dummy = flip ? !head : head, minus_x = flip ? !left : left;
    if (!(front_dummy ? m->has_headlights : m->has_taillights)) return 0;
    const float *p = front_dummy ? m->headlights : m->taillights;
    float x = fabsf(p[0]);
    out[0] = minus_x ? -x : x, out[1] = p[1], out[2] = p[2];
    return 1;
}

float v3d_carlight_intensity(int light, float bright, float alpha) {
    if (light < V3D_CL_HEAD_L || light > V3D_CL_BRAKE_R) return 0;
    float i = bright * alpha * (light >= V3D_CL_BRAKE_L ? V3D_CL_BRAKE_GAIN : 1.0f);
    return i > 0 ? i : 0;                            /* NaN fails the test too */
}
