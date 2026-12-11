/* GTA III cars cache loader, table and per-car maths. argv[1] is a fixture
 * folder written by `python3 -I tools/gta3_xbox_cars.py fixture <dir>`; the
 * damaged copies are made beside it (<dir>.t1, <dir>.t2 ...). argv[2] is the
 * shipped table, argv[3] the GTA III car names it is checked against, argv[4] a v2 fixture
 * (`fixture-v2 <dir>`). Run
 * under ASan and LeakSanitizer by CMake. */
#include "gta2_cars3d.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

static int failures;
#define CHECK(c) do { if (!(c)) { printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); failures++; } } while (0)
#define NEAR(a, b) (fabsf((a) - (b)) < 1e-5f)

static const char *fix;

/* copy file name from the fixture to dir; cut >= 0 keeps only that many bytes; patch edits a byte */
static void copy_file(const char *dir, const char *name, long cut, long patch_at, int patch_val)
{
    char a[1024], b[1024];
    FILE *in, *out;
    unsigned char *buf;
    long n;
    snprintf(a, sizeof a, "%s/%s", fix, name);
    snprintf(b, sizeof b, "%s/%s", dir, name);
    in = fopen(a, "rb");
    out = fopen(b, "wb");
    if (!in || !out) { printf("FAIL cannot copy %s\n", name); exit(1); }
    fseek(in, 0, SEEK_END); n = ftell(in); fseek(in, 0, SEEK_SET);
    buf = malloc((size_t)n);
    if (fread(buf, 1, (size_t)n, in) != (size_t)n) exit(1);
    if (patch_at >= 0) buf[patch_at] = (unsigned char)patch_val;
    fwrite(buf, 1, cut >= 0 && cut < n ? (size_t)cut : (size_t)n, out);
    free(buf); fclose(in); fclose(out);
}

static void make_copy(const char *dir, const char *cut_name, long cut)
{
    const char *files[] = { "index.txt", "textures.bin", "testcar.g3m", "testwheel.g3m" };
    size_t i;
    mkdir(dir, 0777);
    for (i = 0; i < 4; i++)
        copy_file(dir, files[i], cut_name && !strcmp(cut_name, files[i]) ? cut : -1, -1, 0);
}

static void test_open_fixture(void)
{
    g3c_cache_t c;
    char why[256];
    const g3c_model_t *m;
    int rc = g3c_open(&c, fix, why, sizeof why);
    CHECK(rc == 0);
    if (rc) { printf("  why: %s\n", why); return; }
    m = g3c_model(&c, "testcar");
    CHECK(m != NULL);
    CHECK(g3c_model(&c, "testwheel") != NULL);
    CHECK(g3c_model(&c, "nope") == NULL);
    CHECK(c.ntextures == 1 && c.textures[0].w == 2 && c.textures[0].mips == 2 && c.textures[0].bytes == 20);
    if (m) {
        CHECK(m->nparts == 2);
        CHECK(c.version == 1 && !m->has_engine && !m->has_exhaust && m->parts[1].dam == 0 && m->parts[1].pair == -1);
        CHECK(m->nwheels == 4);
        CHECK(!strcmp(m->wheels[0].name, "wheel_lf_dummy") && NEAR(m->wheels[0].pos[1], 1.5f));
        CHECK(!strcmp(m->parts[0].name, "chassis_hi") && !strcmp(m->parts[1].name, "bonnet_hi_ok"));
        CHECK(m->parts[0].nverts == 4 && m->parts[0].nidx == 6 && m->parts[0].nsub == 2);
        CHECK(m->parts[0].subs[0].paint == 1 && m->parts[0].subs[0].envmap == 1 && m->parts[0].subs[0].tex == 0);
        CHECK(m->parts[0].subs[1].tex == G3C_NO_TEXTURE && m->parts[0].subs[1].paint == 2);
        CHECK(NEAR(m->parts[0].m[11], 0.5f) && NEAR(m->parts[1].m[1], -1.0f));
        CHECK(m->parts[1].verts[0].prelight[0] == 10 && m->parts[1].verts[0].prelight[3] == 255);
        CHECK(NEAR(m->bbox_min[1], -2.0f) && NEAR(m->bbox_max[1], 2.0f));
        CHECK(m->ncolpairs == 2 && m->colpairs[1][1][0] == 255 && m->colpairs[0][0][1] == 255);
        CHECK(!strcmp(m->wheel_name, "testwheel") && NEAR(m->wheel_scale, 0.75f));
    }
    g3c_close(&c);
    g3c_close(&c);
}

static void test_open_fixture_v2(const char *dir)
{
    g3c_cache_t c;
    char why[256];
    const g3c_model_t *m;
    int rc = g3c_open(&c, dir, why, sizeof why);
    CHECK(rc == 0);
    if (rc) { printf("  why: %s\n", why); return; }
    CHECK(c.version == 2);
    CHECK(c.nfx_tex[1] == 1 && c.nfx_tex[0] == 0 && c.nfx_tex[2] == 0 && c.nfx_tex[3] == 0);
    CHECK(c.nfx_tex[1] == 1 && c.fx_tex[1][0] < c.ntextures && !strcmp(c.textures[c.fx_tex[1][0]].name, "testfire"));
    m = g3c_model(&c, "testcar");
    CHECK(m != NULL);
    if (m) {
        CHECK(m->nparts == 3);
        CHECK(!strcmp(m->parts[1].name, "bonnet_hi_ok") && m->parts[1].dam == 0 && m->parts[1].pair == 2);
        CHECK(!strcmp(m->parts[2].name, "bonnet_hi_dam") && m->parts[2].dam == 1 && m->parts[2].pair == 1);
        CHECK(m->parts[0].dam == 0 && m->parts[0].pair == -1);
        CHECK(m->has_engine && NEAR(m->engine[1], 1.5f) && NEAR(m->engine[2], 0.75f));
        CHECK(m->has_exhaust && NEAR(m->exhaust[0], -0.5f) && NEAR(m->exhaust[1], -2.0f) && NEAR(m->exhaust[2], 0.25f));
    }
    g3c_close(&c);
}

static void test_light_points(void)
{
    g3c_cache_t c;
    char why[256];
    const g3c_model_t *m;
    const g3c_model_t *w;
    if (g3c_open(&c, fix, why, sizeof why)) { CHECK(0); return; }
    m = g3c_model(&c, "testcar");
    w = g3c_model(&c, "testwheel");
    CHECK(m && m->has_headlights && m->has_taillights);
    if (m) {
        CHECK(NEAR(m->headlights[0], 0.75f) && NEAR(m->headlights[1], 2.0f) && NEAR(m->headlights[2], 0.5f));
        CHECK(NEAR(m->taillights[0], 0.75f) && NEAR(m->taillights[1], -2.0f) && NEAR(m->taillights[2], 0.5f));
    }
    CHECK(w && !w->has_headlights && !w->has_taillights && w->nwheels == 0);
    g3c_close(&c);
}

static void test_open_missing_dir(void)
{
    g3c_cache_t c;
    char why[256];
    CHECK(g3c_open(&c, "/nonexistent/g3c-nothing-here", why, sizeof why) == -1);
    CHECK(strstr(why, "no index.txt") != NULL);
    CHECK(c.models == NULL && c.textures == NULL && c.tex_blob == NULL);
}

static void test_open_truncated(void)
{
    char dir[1024], why[256];
    g3c_cache_t c;
    long cuts[] = { 10, 40, 100, 200, 300 };
    size_t i;
    snprintf(dir, sizeof dir, "%s.t1", fix);
    for (i = 0; i < sizeof cuts / sizeof *cuts; i++) {
        make_copy(dir, "testcar.g3m", cuts[i]);
        CHECK(g3c_open(&c, dir, why, sizeof why) == -1);
        CHECK(strstr(why, "testcar.g3m") != NULL);
    }
    /* half of it, as the plan says */
    {
        char p[1100];
        long n;
        FILE *f;
        snprintf(p, sizeof p, "%s/testcar.g3m", fix);
        f = fopen(p, "rb"); fseek(f, 0, SEEK_END); n = ftell(f); fclose(f);
        make_copy(dir, "testcar.g3m", n / 2);
        CHECK(g3c_open(&c, dir, why, sizeof why) == -1);
        CHECK(strstr(why, "testcar.g3m") != NULL);
    }
    make_copy(dir, "textures.bin", 60);
    CHECK(g3c_open(&c, dir, why, sizeof why) == -1);
    CHECK(strstr(why, "textures.bin") != NULL);
    make_copy(dir, "testwheel.g3m", 0);
    CHECK(g3c_open(&c, dir, why, sizeof why) == -1);
    CHECK(strstr(why, "testwheel.g3m") != NULL);
    /* an extra byte past the data is refused too */
    make_copy(dir, NULL, -1);
    {
        char p[1100];
        FILE *f;
        snprintf(p, sizeof p, "%s/testwheel.g3m", dir);
        f = fopen(p, "ab"); fputc(0, f); fclose(f);
    }
    CHECK(g3c_open(&c, dir, why, sizeof why) == -1);
    CHECK(strstr(why, "testwheel.g3m") != NULL);
    /* and the untouched copy opens */
    make_copy(dir, NULL, -1);
    CHECK(g3c_open(&c, dir, why, sizeof why) == 0);
    g3c_close(&c);
}

static void test_open_bad_version(void)
{
    char dir[1024], p[1100], why[256];
    g3c_cache_t c;
    FILE *f;
    snprintf(dir, sizeof dir, "%s.t2", fix);
    make_copy(dir, NULL, -1);
    snprintf(p, sizeof p, "%s/index.txt", dir);
    f = fopen(p, "w");
    fprintf(f, "g3cars 3 %064d\ncar testcar testcar.g3m\n", 0);
    fclose(f);
    CHECK(g3c_open(&c, dir, why, sizeof why) == -1);
    CHECK(strstr(why, "index.txt") != NULL);
    /* a model of version 2 under a v1 index */
    make_copy(dir, NULL, -1);
    copy_file(dir, "testcar.g3m", -1, 4, 2);
    CHECK(g3c_open(&c, dir, why, sizeof why) == -1);
    CHECK(strstr(why, "testcar.g3m") != NULL);
    /* a name that is not NUL-terminated: the wheel name field filled */
    make_copy(dir, NULL, -1);
    /* a file named in the index but missing */
    snprintf(p, sizeof p, "%s/index.txt", dir);
    f = fopen(p, "a");
    fprintf(f, "car ghost ghost.g3m\n");
    fclose(f);
    CHECK(g3c_open(&c, dir, why, sizeof why) == -1);
    CHECK(strstr(why, "ghost.g3m") != NULL);
}

static void test_table_parse(void)
{
    char p[1024], why[256];
    g3c_table_t t;
    const g3c_entry_t *e;
    FILE *f;
    snprintf(p, sizeof p, "%s.table.txt", fix);
    f = fopen(p, "w");
    fputs("12 taxi\n13 none\n14 police scale=1.1 flip\n# x\n\n   # indented comment\n", f);
    fclose(f);
    CHECK(g3c_table_load(&t, p, why, sizeof why) == 0);
    CHECK(t.n == 3);
    e = g3c_table_get(&t, 12);
    CHECK(e && !strcmp(e->name, "taxi") && !e->none && NEAR(e->scale, 1.0f) && !e->flip);
    e = g3c_table_get(&t, 13);
    CHECK(e && e->none && e->name[0] == 0);
    e = g3c_table_get(&t, 14);
    CHECK(e && !strcmp(e->name, "police") && NEAR(e->scale, 1.1f) && e->flip);
    CHECK(g3c_table_get(&t, 99) == NULL);
    g3c_table_free(&t);
    /* bad lines are refused with their line number */
    f = fopen(p, "w"); fputs("12 taxi\n12 bus\n", f); fclose(f);
    CHECK(g3c_table_load(&t, p, why, sizeof why) == -1 && strstr(why, "line 2"));
    f = fopen(p, "w"); fputs("x taxi\n", f); fclose(f);
    CHECK(g3c_table_load(&t, p, why, sizeof why) == -1 && strstr(why, "line 1"));
    f = fopen(p, "w"); fputs("1 taxi scale=0\n", f); fclose(f);
    CHECK(g3c_table_load(&t, p, why, sizeof why) == -1);
    f = fopen(p, "w"); fputs("1 taxi wobble\n", f); fclose(f);
    CHECK(g3c_table_load(&t, p, why, sizeof why) == -1);
    CHECK(g3c_table_load(&t, "/nonexistent/table.txt", why, sizeof why) == -1);
}

static void test_fit_length(void)
{
    g3c_model_t m;
    float o[12];
    memset(&m, 0, sizeof m);
    m.bbox_min[0] = -1; m.bbox_max[0] = 3;
    m.bbox_min[1] = -2; m.bbox_max[1] = 3;     /* length 5 */
    m.bbox_min[2] = 0.5f; m.bbox_max[2] = 2;
    g3c_fit(&m, 1.0f, 1.0f, o);
    CHECK(NEAR(o[5], 0.2f) && NEAR(o[0], 0.2f) && NEAR(o[10], 0.2f));
    CHECK(NEAR(o[5] * m.bbox_max[1] + o[7], 0.5f * o[5] * 5) && NEAR(o[5] * m.bbox_min[1] + o[7], -0.5f * o[5] * 5));
    CHECK(NEAR(o[0] * 1.0f + o[3], 0.0f));                  /* x centre 1 -> 0 */
    CHECK(NEAR(o[10] * m.bbox_min[2] + o[11], 0.0f));       /* bottom at 0 */
    g3c_fit(&m, 2.0f, -1.0f, o);                             /* half a turn: x, y negated */
    CHECK(NEAR(o[5], -0.4f) && NEAR(o[0], -0.4f) && NEAR(o[10], 0.4f));
    CHECK(NEAR(o[5] * 0.5f + o[7], 0.0f));                  /* y centre 0.5 -> 0 */
    m.bbox_max[1] = m.bbox_min[1];                           /* no length */
    g3c_fit(&m, 1.0f, 1.0f, o);
    CHECK(NEAR(o[5], 1.0f));
}

static void test_pick_colour(void)
{
    g3c_model_t m;
    uint8_t in[3] = { 200, 30, 30 }, p[3], s[3];
    memset(&m, 0, sizeof m);
    m.ncolpairs = 2;
    m.colpairs[0][0][0] = 255; m.colpairs[0][1][1] = 9;
    m.colpairs[1][0][2] = 255;
    CHECK(g3c_pick_colour(&m, in, p, s) == 0);
    CHECK(p[0] == 255 && p[1] == 0 && s[1] == 9);
    in[0] = 10; in[1] = 10; in[2] = 240;
    CHECK(g3c_pick_colour(&m, in, p, s) == 1 && p[2] == 255);
    m.ncolpairs = 0;
    in[0] = 100; in[1] = 40; in[2] = 255;
    CHECK(g3c_pick_colour(&m, in, p, s) == -1);
    CHECK(p[0] == 100 && p[1] == 40 && p[2] == 255 && s[0] == 75 && s[1] == 30 && s[2] == 191);
}

static void test_wheels(void)
{
    float spin = 1.0f, steer = 0.0f;
    g3c_wheels(&spin, &steer, 2.0f, 0.0f, 0.5f, 0.5f);
    CHECK(NEAR(spin, 3.0f) && NEAR(steer, 0.0f));
    g3c_wheels(&spin, &steer, 0.0f, 10.0f, 0.5f, 0.5f);
    CHECK(NEAR(steer, 0.6f) && NEAR(spin, 3.0f));
    g3c_wheels(&spin, &steer, 0.0f, -10.0f, 0.5f, 0.5f);
    CHECK(NEAR(steer, -0.6f));
    g3c_wheels(&spin, &steer, 0.0f, 1.0f, 0.5f, 0.5f);
    CHECK(NEAR(steer, 0.35f));
    g3c_wheels(&spin, &steer, 5.0f, 0.0f, 0.0f, 0.5f);       /* no radius: no spin, no NaN */
    CHECK(NEAR(spin, 3.0f));
}

/* The shipped table (config/gta2-gta3-cars.txt) against the GTA III car names
 * (tools/gta3_xbox/carnames.txt, names only): it parses with no error, it has
 * a line for each of GTA2's 83 car models (0..86 but 9, 15, 20 and 43, the
 * models of the CARI chunk of wil, ste and bil), each name is a GTA III car,
 * and the spec's fixed matches hold. */
static void test_real_table(const char *table, const char *names)
{
    static const struct { int key; const char *name; } spec[] = {
        { 56, "taxi" }, { 12, "police" }, { 34, "ambulan" }, { 17, "firetruk" },
        { 11, "bus" }, { 54, "rhino" }, { 27, "mrwhoop" }, { 41, "bobcat" },
    };
    char why[256], ln[128], known[64][32];
    int nknown = 0, key, models = 0, mapped = 0, nones = 0, distinct = 0, uses[64] = { 0 };
    g3c_table_t t;
    FILE *f = fopen(names, "r");
    CHECK(f != NULL);
    if (!f) return;
    while (fgets(ln, sizeof ln, f)) {
        ln[strcspn(ln, "\r\n")] = 0;
        if (!ln[0] || ln[0] == '#') continue;
        CHECK(nknown < 64 && strlen(ln) < sizeof known[0]);
        if (nknown < 64 && strlen(ln) < sizeof known[0]) strcpy(known[nknown++], ln);
    }
    fclose(f);
    CHECK(nknown == 52);
    why[0] = 0;
    CHECK(g3c_table_load(&t, table, why, sizeof why) == 0);
    if (why[0]) printf("%s\n", why);
    for (key = 0; key <= 86; key++) {
        const g3c_entry_t *e = g3c_table_get(&t, key);
        int i, found = 0;
        if (key == 9 || key == 15 || key == 20 || key == 43) { CHECK(e == NULL); continue; }
        models++;
        CHECK(e != NULL);
        if (!e) continue;
        /* Only the ten wreck sprites (72..81) are drawn as boxes; every drivable car has a model. */
        if (e->none) {
            nones++;
            if (key < 72 || key > 81) printf("FAIL car %d: none, but it is not a wreck\n", key), failures++;
            continue;
        }
        if (key >= 72 && key <= 81) printf("FAIL car %d: a wreck with a model\n", key), failures++;
        mapped++;
        for (i = 0; i < nknown; i++)
            if (!strcmp(known[i], e->name)) { found = 1; uses[i]++; }
        if (!found) printf("FAIL car %d: '%s' is not a GTA III car\n", key, e->name), failures++;
        /* Road cars only: the dodo is a plane, the rcbandit a toy. */
        if (!strcmp(e->name, "dodo") || !strcmp(e->name, "rcbandit"))
            printf("FAIL car %d: '%s' is not a road car\n", key, e->name), failures++;
    }
    CHECK(models == 83 && t.n == 83);
    CHECK(mapped == 73 && nones == 10);
    /* Variety: each GTA III car at most twice (the stretch, the only limousine, three times), and
     * all 50 road cars but the borgnine (a taxi livery, and both GTA2 taxis have theirs) in use. */
    for (int i = 0; i < nknown; i++) {
        int most = !strcmp(known[i], "stretch") ? 3 : 2;
        if (uses[i]) distinct++;
        if (uses[i] > most) printf("FAIL '%s' is used %d times (at most %d)\n", known[i], uses[i], most), failures++;
    }
    CHECK(distinct == 49);
    for (size_t i = 0; i < sizeof spec / sizeof spec[0]; i++) {
        const g3c_entry_t *e = g3c_table_get(&t, spec[i].key);
        CHECK(e && !e->none && !strcmp(e->name, spec[i].name));
    }
    g3c_table_free(&t);
}

int main(int argc, char **argv)
{
    if (argc < 4) { printf("usage: %s <fixture dir> <table> <GTA III car names>\n", argv[0]); return 2; }
    fix = argv[1];
    test_open_fixture();
    if (argc > 4) test_open_fixture_v2(argv[4]);
    test_light_points();
    test_open_missing_dir();
    test_open_truncated();
    test_open_bad_version();
    test_table_parse();
    test_fit_length();
    test_pick_colour();
    test_wheels();
    test_real_table(argv[2], argv[3]);
    if (failures) { printf("%d failure(s)\n", failures); return 1; }
    printf("gta2_cars3d: all tests passed\n");
    return 0;
}
