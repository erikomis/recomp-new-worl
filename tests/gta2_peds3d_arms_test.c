/* The combat rules (gta2_peds3d_arms): the weapon table, the armed sets, the punch, throw and fire choices, and the hand
 * matrix. argv[1] (optional) is a real peds cache folder and argv[2] a real cars cache folder: each is checked when it
 * holds an index.txt, else skipped. Run under ASan/UBSan by CMake. */
#include "gta2_peds3d_arms.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

static int failures;
#define CHECK(c) do { if (!(c)) { printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); failures++; } } while (0)
#define NEAR(a, b) (fabsf((a) - (b)) < 1e-5f)

static int eq(const char *a, const char *b) { return a && b && !strcmp(a, b); }

static const struct { int type; const char *model, *upper; int set, thrown; } table[] = {
    { 0, "colt45", "WEAPON_hgun_body", G3PA_SET_1ARMED, 0 }, { 1, "uzi", "WEAPON_hgun_body", G3PA_SET_1ARMED, 0 },
    { 2, "rocket", "WEAPON_sniper", G3PA_SET_ROCKET, 0 },    { 3, "colt45", "WEAPON_hgun_body", G3PA_SET_1ARMED, 0 },
    { 4, "molotov", "WEAPON_throw", G3PA_SET_GROUP, 1 },     { 5, "grenade", "WEAPON_throw", G3PA_SET_GROUP, 1 },
    { 6, "shotgun", "WEAPON_pump", G3PA_SET_ARMED, 0 },      { 7, "bat", "WEAPON_bat_h", G3PA_SET_GROUP, 0 },
    { 8, "flame", "WEAPON_pump", G3PA_SET_ARMED, 0 },       { 9, "uzi", "WEAPON_hgun_body", G3PA_SET_1ARMED, 0 },
    { 10, "colt45", "WEAPON_hgun_body", G3PA_SET_1ARMED, 0 },
};

static void test_weapon_table(void)
{
    int i;
    for (i = 0; i < 11; i++) {
        const g3pa_weapon_t *w = g3pa_weapon(i);
        CHECK(w != NULL);
        if (!w) continue;
        CHECK(w->type == table[i].type && eq(w->model, table[i].model) && eq(w->upper, table[i].upper));
        CHECK(w->set == table[i].set && w->thrown == table[i].thrown);
    }
    CHECK(g3pa_weapon(-1) == NULL && g3pa_weapon(-2) == NULL && g3pa_weapon(-3) == NULL);
    CHECK(g3pa_weapon(11) == NULL && g3pa_weapon(15) == NULL);
}

static void test_set_clip(void)
{
    int s;
    CHECK(eq(g3pa_set_clip(G3PA_SET_1ARMED, G3P_IDLE), "idle_armed") && !g3pa_set_clip(G3PA_SET_1ARMED, G3P_WALK));
    CHECK(eq(g3pa_set_clip(G3PA_SET_1ARMED, G3P_RUN), "run_1armed"));
    CHECK(eq(g3pa_set_clip(G3PA_SET_ARMED, G3P_IDLE), "idle_armed") && !g3pa_set_clip(G3PA_SET_ARMED, G3P_WALK));
    CHECK(eq(g3pa_set_clip(G3PA_SET_ARMED, G3P_RUN), "run_armed"));
    CHECK(eq(g3pa_set_clip(G3PA_SET_ROCKET, G3P_IDLE), "idle_rocket") && eq(g3pa_set_clip(G3PA_SET_ROCKET, G3P_WALK), "walk_rocket"));
    CHECK(eq(g3pa_set_clip(G3PA_SET_ROCKET, G3P_RUN), "run_rocket"));
    for (s = 0; s < G3PA_SETS; s++) CHECK(g3pa_set_clip(s, G3P_SPRINT) == NULL);
    for (s = 0; s < G3P_CLIPS; s++) CHECK(g3pa_set_clip(G3PA_SET_GROUP, s) == NULL);
    CHECK(g3pa_set_clip(-1, G3P_IDLE) == NULL && g3pa_set_clip(G3PA_SETS, G3P_IDLE) == NULL && g3pa_set_clip(1, 9) == NULL);
}

static g3pa_in_t in(int st, int f, int tk, int per, uint32_t flags, int weapon, int moving)
{
    g3pa_in_t i = { st, f, tk, per, flags, weapon, moving };
    return i;
}

static void test_punch(void)
{
    g3pa_out_t o;
    g3pa_in_t i = in(4, 3, 1, 3, 0x800, -1, G3P_IDLE);
    CHECK(g3pa_action(&i, &o) == G3PA_DRAW);
    CHECK(eq(o.base, "FIGHTpunch"));
    CHECK(fabsf(o.base_phase - 0.41667f) < 1e-4f && o.upper == NULL && o.model == NULL && o.reason == G3PA_OK);
    i.moving = G3P_RUN;
    CHECK(g3pa_action(&i, &o) == G3PA_DRAW);
    CHECK(o.base == NULL && o.set == G3PA_SET_GROUP && eq(o.upper, "FIGHTppunch") && fabsf(o.up_phase - 0.41667f) < 1e-4f && o.model == NULL);
    i = in(4, 3, 1, 0, 0x800, -1, G3P_IDLE);               /* per 0 counts as 3 */
    CHECK(g3pa_action(&i, &o) == G3PA_DRAW && fabsf(o.base_phase - 0.41667f) < 1e-4f);
    i = in(4, 7, 9, 3, 0x800, -1, G3P_IDLE);               /* ticks past the frame clamp at 1 */
    CHECK(g3pa_action(&i, &o) == G3PA_DRAW && NEAR(o.base_phase, 1.0f));
    i = in(4, 0, 0, 3, 0x800, 0, G3P_IDLE);                /* a cop beating with a pistol in its belt */
    CHECK(g3pa_action(&i, &o) == G3PA_DRAW && eq(o.base, "FIGHTpunch") && o.model == NULL);
}

static void test_throw(void)
{
    g3pa_out_t o;
    g3pa_in_t i = in(4, 4, 0, 3, 0, 4, G3P_IDLE);
    CHECK(g3pa_action(&i, &o) == G3PA_DRAW);
    CHECK(o.base == NULL && o.set == G3PA_SET_GROUP && eq(o.upper, "WEAPON_throw") && NEAR(o.up_phase, 0.5f) && eq(o.model, "molotov"));
    i.weapon = 5;
    CHECK(g3pa_action(&i, &o) == G3PA_DRAW && eq(o.model, "grenade") && eq(o.upper, "WEAPON_throw"));
    i.moving = G3P_WALK;
    CHECK(g3pa_action(&i, &o) == G3PA_DRAW && o.base == NULL && eq(o.upper, "WEAPON_throw"));
}

static void test_fire(void)
{
    g3pa_out_t o;
    g3pa_in_t i = in(2, 0, 0, 0, 0x800, 0, G3P_IDLE);
    CHECK(g3pa_action(&i, &o) == G3PA_DRAW);
    CHECK(o.base == NULL && o.set == G3PA_SET_1ARMED && eq(o.upper, "WEAPON_hgun_body") && o.up_phase < 0 && eq(o.model, "colt45"));
    i = in(1, 0, 0, 0, 0x800, 6, G3P_RUN);
    CHECK(g3pa_action(&i, &o) == G3PA_DRAW && o.set == G3PA_SET_ARMED && eq(o.upper, "WEAPON_pump") && eq(o.model, "shotgun"));
    i = in(0, 0, 0, 0, 0x800, 2, G3P_IDLE);
    CHECK(g3pa_action(&i, &o) == G3PA_DRAW && o.set == G3PA_SET_ROCKET && eq(o.upper, "WEAPON_sniper") && eq(o.model, "rocket"));
    i.weapon = 9;
    CHECK(g3pa_action(&i, &o) == G3PA_DRAW && eq(o.model, "uzi"));
    i.weapon = 3;
    CHECK(g3pa_action(&i, &o) == G3PA_DRAW && eq(o.model, "colt45"));
    i.weapon = 10;
    CHECK(g3pa_action(&i, &o) == G3PA_DRAW && eq(o.model, "colt45"));
    i.weapon = 4;                                           /* a thrown weapon in hand: group locomotion, no upper */
    CHECK(g3pa_action(&i, &o) == G3PA_DRAW && o.set == G3PA_SET_GROUP && o.upper == NULL && eq(o.model, "molotov"));
    i = in(2, 0, 0, 0, 0, 0, G3P_IDLE);
    CHECK(g3pa_action(&i, &o) == G3PA_NOT_MINE && o.reason == G3PA_OK && o.model == NULL && o.base == NULL && o.upper == NULL);
    i = in(3, 0, 0, 0, 0, 0, G3P_IDLE);
    CHECK(g3pa_action(&i, &o) == G3PA_DRAW && o.set == G3PA_SET_1ARMED && eq(o.model, "colt45"));
    i = in(5, 0, 0, 0, 0x800, 0, G3P_IDLE);                 /* another state: not mine */
    CHECK(g3pa_action(&i, &o) == G3PA_NOT_MINE);
}

static void test_weapon_unknown(void)
{
    static const int types[] = { -2, -3, 11, 15 };
    unsigned k;
    g3pa_out_t o;
    g3pa_in_t i;
    for (k = 0; k < sizeof types / sizeof types[0]; k++) {
        i = in(2, 0, 0, 0, 0x800, types[k], G3P_IDLE);
        CHECK(g3pa_action(&i, &o) == G3PA_NOT_MINE && o.reason == G3PA_UNKNOWN_TYPE && o.model == NULL);
    }
    i = in(2, 0, 0, 0, 0x800, -1, G3P_IDLE);
    CHECK(g3pa_action(&i, &o) == G3PA_NOT_MINE && o.reason == G3PA_OK);
}

static void set_mat(float m[12], float x, float y, float z)
{
    static const float id[12] = { 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0 };
    memcpy(m, id, sizeof id);
    m[3] = x; m[7] = y; m[11] = z;
}

static g3p_model_t model;                                   /* static: big, zeroed */

static void test_hand_matrix(void)
{
    float world[G3P_MAX_BONES][12], out[12], want[12];
    g3p_part_t part;
    int i;
    memset(&model, 0, sizeof model);
    memset(&part, 0, sizeof part);
    model.nbones = 8;
    strcpy(model.bones[0].name, "Swaist");
    strcpy(model.bones[5].name, "SRHAND");                  /* case-insensitive */
    for (i = 0; i < G3P_MAX_BONES; i++) set_mat(world[i], (float)i, 2.0f * (float)i, 3.0f);
    world[5][0] = 0.0f; world[5][1] = -1.0f; world[5][4] = 1.0f; world[5][5] = 0.0f;      /* a quarter turn */
    CHECK(g3pa_hand_matrix(&model, world, out) == 0);
    for (i = 0; i < 12; i++) CHECK(NEAR(out[i], world[5][i]));          /* no rigid part: the bone itself */
    part.bone = 5;
    set_mat(part.m, 0.1f, 0.0f, 0.0f);
    model.nparts = 1;
    model.parts = &part;
    g3p_rigid_matrix(world[5], part.m, want);
    CHECK(g3pa_hand_matrix(&model, world, out) == 0);
    for (i = 0; i < 12; i++) CHECK(fabsf(out[i] - want[i]) < 1e-6f);
    CHECK(fabsf(out[7] - (world[5][7] + 0.1f * world[5][4])) < 1e-6f);   /* rotated: really world * part */
    part.bone = 2;                                          /* a rigid part on another bone does not count */
    CHECK(g3pa_hand_matrix(&model, world, out) == 0 && NEAR(out[3], world[5][3]) && NEAR(out[7], world[5][7]));
    strcpy(model.bones[5].name, "Shand");
    CHECK(g3pa_hand_matrix(&model, world, out) == -1);
    model.nparts = 0;
    model.parts = NULL;
}

static int has_index(const char *dir)
{
    char p[1024];
    struct stat st;
    snprintf(p, sizeof p, "%s/index.txt", dir);
    return !stat(p, &st);
}

static void test_real_clips(const g3p_cache_t *c)
{
    static const char *const extra[] = { "FIGHTppunch", "FIGHTpunch" };
    unsigned k;
    int s, cl, t;
    for (t = 0; t < 11; t++) {
        const g3pa_weapon_t *w = g3pa_weapon(t);
        if (!g3p_anim(c, w->upper)) { printf("FAIL missing upper clip %s\n", w->upper); failures++; }
    }
    for (s = 0; s < G3PA_SETS; s++)
        for (cl = 0; cl < G3P_CLIPS; cl++) {
            const char *n = g3pa_set_clip(s, cl);
            if (n && !g3p_anim(c, n)) { printf("FAIL missing set clip %s\n", n); failures++; }
        }
    for (k = 0; k < 2; k++)
        if (!g3p_anim(c, extra[k])) { printf("FAIL missing clip %s\n", extra[k]); failures++; }
}

static void test_real_weapons(const g3c_cache_t *c)
{
    int t;
    for (t = 0; t < 11; t++) {
        const g3c_model_t *m = g3c_weapon(c, g3pa_weapon(t)->model);
        CHECK(m != NULL);
        if (m) CHECK(m->nparts == 1);
    }
}

static void test_real_hands(const g3p_cache_t *c)
{
    float world[G3P_MAX_BONES][12], out[12];
    uint32_t i;
    int bad = 0;
    memset(world, 0, sizeof world);
    for (i = 0; i < c->nmodels; i++)
        if (g3pa_hand_matrix(&c->models[i], world, out)) { printf("no SRhand: %s\n", c->models[i].name); bad++; }
    CHECK(bad == 0);
}

int main(int argc, char **argv)
{
    test_weapon_table();
    test_set_clip();
    test_punch();
    test_throw();
    test_fire();
    test_weapon_unknown();
    test_hand_matrix();
    if (argc > 1 && has_index(argv[1])) {
        static g3p_cache_t pc;
        char why[256];
        if (g3p_open(&pc, argv[1], why, sizeof why)) { printf("FAIL peds cache: %s\n", why); failures++; }
        else { test_real_clips(&pc); test_real_hands(&pc); g3p_close(&pc); }
    } else printf("skip: no real peds cache\n");
    if (argc > 2 && has_index(argv[2])) {
        static g3c_cache_t cc;
        char why[256];
        if (g3c_open(&cc, argv[2], why, sizeof why)) { printf("FAIL cars cache: %s\n", why); failures++; }
        else { test_real_weapons(&cc); g3c_close(&cc); }
    } else printf("skip: no real cars cache\n");
    if (failures) { printf("%d failures\n", failures); return 1; }
    printf("gta2_peds3d_arms: ok\n");
    return 0;
}
