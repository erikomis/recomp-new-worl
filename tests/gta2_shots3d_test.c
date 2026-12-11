/* GTA3 shots for GTA2's 3D view: the axis, the ribbon, the mean colour and the
 * textures each kind needs (src/macos/gta2_shots3d.c). Run under ASan/UBSan by CMake. */
#include "gta2_shots3d.h"
#include "gta2_fx3d.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

static int failures;
#define CHECK(c) do { if (!(c)) { printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); failures++; } } while (0)
#define NEAR(a, b) (fabsf((a) - (b)) < 1e-5f)

static int finite4(const float q[4][3])
{
    int i, k;
    for (i = 0; i < 4; i++)
        for (k = 0; k < 3; k++)
            if (!isfinite(q[i][k])) return 0;
    return 1;
}
static float dist3(const float a[3], const float b[3])
{
    return sqrtf((a[0] - b[0]) * (a[0] - b[0]) + (a[1] - b[1]) * (a[1] - b[1]) + (a[2] - b[2]) * (a[2] - b[2]));
}

/* A 4x32 image drawn northward: corner 0 -> 3 is its long side, forward. */
static void test_axis(void)
{
    const float c[4][3] = { { -0.03125f, 0, 2 }, { 0.03125f, 0, 2 }, { 0.03125f, 0.5f, 2 }, { -0.03125f, 0.5f, 2 } };
    float axis[3] = { 9, 9, 9 }, len = -1, wid = -1;
    CHECK(g3sh_axis(c, axis, &len, &wid) == 0);
    CHECK(NEAR(axis[0], 0) && NEAR(axis[1], 1) && axis[2] == 0);
    CHECK(NEAR(len, 0.5f) && NEAR(wid, 0.0625f));
    /* turned: the same image drawn eastward-south-east keeps a unit axis in xy */
    {
        const float d[4][3] = { { 0, 0, 1 }, { 0, 1, 1 }, { 3, 1, 1 }, { 3, 0, 1 } };
        CHECK(g3sh_axis(d, axis, &len, &wid) == 0);
        CHECK(NEAR(axis[0], 1) && NEAR(axis[1], 0) && axis[2] == 0 && NEAR(len, 3) && NEAR(wid, 1));
    }
}

static void test_axis_degenerate(void)
{
    const float c[4][3] = { { 1, 2, 3 }, { 1, 2, 3 }, { 1, 2, 3 }, { 1, 2, 3 } };
    float axis[3] = { 9, 9, 9 }, len = -1, wid = -1;
    CHECK(g3sh_axis(c, axis, &len, &wid) == -1);
    CHECK(axis[0] == 1 && axis[1] == 0 && axis[2] == 0 && len == 0);
    CHECK(wid == 0);
}

static void test_ribbon_flat(void)
{
    const float a[3] = { 0, 0, 0 }, b[3] = { 1, 0, 0 }, eye[3] = { 0.5f, 0, 5 }, right[3] = { 1, 0, 0 };
    float q[4][3];
    int i;
    g3sh_ribbon(a, b, 0.1f, eye, right, q);
    CHECK(finite4(q));
    for (i = 0; i < 4; i++) CHECK(NEAR(fabsf(q[i][1]), 0.05f) && NEAR(q[i][2], 0));
    /* a-s, a+s, b+s, b-s */
    CHECK(NEAR(q[0][0], 0) && NEAR(q[1][0], 0) && NEAR(q[2][0], 1) && NEAR(q[3][0], 1));
    CHECK(NEAR(q[0][1], -q[1][1]) && NEAR(q[1][1], q[2][1]) && NEAR(q[0][1], q[3][1]));
}

/* The eye on the line through a and b: the ribbon is seen end-on, so it falls back to a quad across right,
 * facing the camera, of side width. */
static void test_ribbon_axis_at_camera(void)
{
    const float a[3] = { 2, 3, 1 }, b[3] = { 2, 3, 1.5f }, eye[3] = { 2, 3, 10 }, right[3] = { 1, 0, 0 };
    float q[4][3], e[3];
    int k;
    g3sh_ribbon(a, b, 0.1f, eye, right, q);
    CHECK(finite4(q));
    for (k = 0; k < 3; k++) e[k] = q[1][k] - q[0][k];
    CHECK(NEAR(e[0], 0.1f) && NEAR(e[1], 0) && NEAR(e[2], 0));          /* across right, width */
    CHECK(NEAR(dist3(q[0], q[3]), 0.1f) && NEAR(dist3(q[1], q[2]), 0.1f));
    for (k = 0; k < 3; k++) e[k] = q[3][k] - q[0][k];
    CHECK(NEAR(e[2], 0));                                               /* square to the view (along z here) */
    /* as g3sh_axis makes them: a horizontal ribbon, the eye at its height on its line */
    {
        const float h0[3] = { 2, 3, 1 }, h1[3] = { 2.5f, 3, 1 }, heye[3] = { 10, 3, 1 }, hright[3] = { 0, 1, 0 };
        g3sh_ribbon(h0, h1, 0.1f, heye, hright, q);
        CHECK(finite4(q));
        for (k = 0; k < 3; k++) e[k] = q[1][k] - q[0][k];
        CHECK(NEAR(e[0], 0) && NEAR(e[1], 0.1f) && NEAR(e[2], 0));      /* across right, width */
        for (k = 0; k < 3; k++) e[k] = q[3][k] - q[0][k];
        CHECK(NEAR(e[0], 0) && NEAR(e[1], 0) && NEAR(fabsf(e[2]), 0.1f)); /* square to right and the view: upright */
        CHECK(NEAR(q[0][0], 2.25f) && NEAR(q[2][0], 2.25f));            /* at the middle */
    }
}

/* An electro piece's ribbon is lifted off the street (Ruling S19): from any eye, its lowest corner is at or above
 * the sprite's z, and its middle (the coronastar's place) is wid/2 + G3SH_LIFT up. */
static void test_electro_lift(void)
{
    const float pos[3] = { 10, 20, 2 }, axis[3] = { 1, 0, 0 }, right[3] = { 1, 0, 0 };
    const float eyes[4][3] = { { 10, 20, 9 }, { 10, 14, 6 }, { 13, 23, 2.5f }, { 10, 20.5f, 2.01f } };
    float a[3], b[3], q[4][3];
    int e, i;
    g3sh_electro_ends(pos, axis, 0.5f, 0.25f, a, b);
    CHECK(NEAR(a[0], 9.75f) && NEAR(b[0], 10.25f) && NEAR(a[1], 20) && NEAR(b[1], 20));
    CHECK(NEAR(a[2], 2 + 0.125f + G3SH_LIFT) && NEAR(b[2], a[2]));
    for (e = 0; e < 4; e++) {
        g3sh_ribbon(a, b, 0.25f, eyes[e], right, q);
        CHECK(finite4(q));
        for (i = 0; i < 4; i++) CHECK(q[i][2] >= pos[2]);
    }
    /* of no length (a degenerate axis): the square, still above */
    g3sh_electro_ends(pos, axis, 0, 0.25f, a, b);
    g3sh_ribbon(a, b, 0.25f, eyes[1], right, q);
    for (i = 0; i < 4; i++) CHECK(q[i][2] >= pos[2]);
}

static void test_ribbon_zero_length(void)
{
    const float a[3] = { 4, 5, 2 }, eye[3] = { 4, 0, 9 }, right[3] = { 0, 1, 0 };
    float q[4][3], e[3], f[3], mid[3];
    int k;
    g3sh_ribbon(a, a, 0.05f, eye, right, q);
    CHECK(finite4(q));
    for (k = 0; k < 3; k++) {
        e[k] = q[1][k] - q[0][k], f[k] = q[3][k] - q[0][k];
        mid[k] = (q[0][k] + q[1][k] + q[2][k] + q[3][k]) / 4;
    }
    CHECK(NEAR(e[0], 0) && NEAR(e[1], 0.05f) && NEAR(e[2], 0));         /* across right */
    CHECK(NEAR(sqrtf(f[0] * f[0] + f[1] * f[1] + f[2] * f[2]), 0.05f)); /* a square */
    CHECK(NEAR(e[0] * f[0] + e[1] * f[1] + e[2] * f[2], 0));
    CHECK(NEAR(dist3(mid, a), 0));
    /* the eye at the very point, too: still finite */
    g3sh_ribbon(a, a, 0.05f, a, right, q);
    CHECK(finite4(q));
}

static void test_mean_rgb(void)
{
    /* a 3x2 image in a stride of 4; the rect is 3x2 at (1,0) */
    uint32_t px[8] = {
        0xFFFFFFFFu, 0xFF000000u | 0x204060u, 0xFF000000u | 0x6080A0u, 0x7FFFFFFFu,
        0xFFFFFFFFu, 0x80000000u | 0x406080u, 0xFFFF0000u,             0x00FFFFFFu,
    };
    uint8_t keyed[8] = { 0, 0, 0, 0, 0, 0, 1, 0 };
    float rgb[3] = { -1, -1, -1 };
    /* in the rect: 0x204060, 0x6080A0, 0x7F.. (half alpha, out), 0x406080 (alpha 0x80: in), 0xFF0000 (keyed, out), alpha 0 (out) */
    int n = g3sh_mean_rgb(px, keyed, 4, 1, 0, 3, 2, rgb);
    CHECK(n == 3);
    CHECK(NEAR(rgb[0], (0x20 + 0x60 + 0x40) / 3.0f / 255.0f));
    CHECK(NEAR(rgb[1], (0x40 + 0x80 + 0x60) / 3.0f / 255.0f));
    CHECK(NEAR(rgb[2], (0x60 + 0xA0 + 0x80) / 3.0f / 255.0f));
    /* keyed may be NULL: the keyed red texel then counts */
    n = g3sh_mean_rgb(px, NULL, 4, 1, 0, 3, 2, rgb);
    CHECK(n == 4 && NEAR(rgb[0], (0x20 + 0x60 + 0x40 + 0xFF) / 4.0f / 255.0f));
    /* all keyed: 0, rgb untouched */
    {
        uint8_t all[8];
        memset(all, 1, sizeof all);
        rgb[0] = rgb[1] = rgb[2] = -1;
        CHECK(g3sh_mean_rgb(px, all, 4, 0, 0, 4, 2, rgb) == 0);
        CHECK(rgb[0] == -1 && rgb[1] == -1 && rgb[2] == -1);
    }
    /* an empty rect */
    CHECK(g3sh_mean_rgb(px, keyed, 4, 0, 0, 0, 2, rgb) == 0 && rgb[0] == -1);
}

static void test_have_kinds(void)
{
    int tex[G3SH_TEXS], k;
    for (k = 0; k < G3SH_TEXS; k++) tex[k] = -1;
    CHECK(g3sh_have(tex, G3FX_JET) == 1);                /* the flame role, always */
    CHECK(g3sh_have(tex, G3FX_BULLET) == 0 && g3sh_have(tex, G3FX_ELECTRO) == 0);
    tex[G3SH_STREEK] = 4;
    CHECK(g3sh_have(tex, G3FX_BULLET) == 1);
    CHECK(g3sh_have(tex, G3FX_SPARK) == 0);
    CHECK(g3sh_have(tex, G3FX_ELECTRO) == 0);
    CHECK(g3sh_have(tex, G3FX_JET) == 1);
    CHECK(g3sh_have(tex, G3FX_FLASH) == 0);
    tex[G3SH_WHITE] = 5;
    CHECK(g3sh_have(tex, G3FX_SPARK) == 1);
    tex[G3SH_CORONASTAR] = 6;
    CHECK(g3sh_have(tex, G3FX_ELECTRO) == 1);
    for (k = 0; k < G3SH_TEXS; k++) tex[k] = -1;
    tex[G3SH_GUNFLASH1] = 0, tex[G3SH_GUNFLASH2] = 1, tex[G3SH_GUNFLASH3] = 2;
    CHECK(g3sh_have(tex, G3FX_FLASH) == 0);
    tex[G3SH_GUNFLASH4] = 3;
    CHECK(g3sh_have(tex, G3FX_FLASH) == 1);
    /* the kinds that are not shots */
    for (k = 0; k < G3SH_TEXS; k++) tex[k] = k;
    CHECK(g3sh_have(tex, G3FX_NONE) == 0 && g3sh_have(tex, G3FX_SMOKE) == 0 && g3sh_have(tex, G3FX_FIRE) == 0);
    CHECK(g3sh_have(tex, G3FX_EXPLOSION) == 0 && g3sh_have(tex, G3FX_RING) == 0 && g3sh_have(tex, G3FX_PED_FLAME) == 0);
    CHECK(g3sh_have(tex, G3FX_KINDS) == 0 && g3sh_have(tex, -1) == 0);
    /* the converter's names */
    CHECK(!strcmp(g3sh_tex_name[G3SH_GUNFLASH1], "gunflash1") && !strcmp(g3sh_tex_name[G3SH_GUNFLASH4], "gunflash4"));
    CHECK(!strcmp(g3sh_tex_name[G3SH_STREEK], "streek") && !strcmp(g3sh_tex_name[G3SH_WHITE], "white"));
    CHECK(!strcmp(g3sh_tex_name[G3SH_CORONASTAR], "coronastar") && !strcmp(g3sh_tex_name[G3SH_SMOKE], "bullethitsmoke"));
}

int main(void)
{
    test_axis();
    test_axis_degenerate();
    test_ribbon_flat();
    test_ribbon_axis_at_camera();
    test_ribbon_zero_length();
    test_electro_lift();
    test_mean_rgb();
    test_have_kinds();
    if (failures) { printf("%d failure(s)\n", failures); return 1; }
    printf("gta2_shots3d: all tests passed\n");
    return 0;
}
