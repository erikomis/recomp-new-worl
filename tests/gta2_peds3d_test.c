/* GTA III peds cache loader, tables, pose and pool. argv[1] is a fixture
 * folder written by `python3 -I tools/gta3_xbox_peds.py fixture <dir>`; the
 * damaged copies are made beside it (<dir>.t1, <dir>.t2 ...). argv[2] is the
 * shipped peds table, argv[3] the shipped animation groups, argv[4] (optional)
 * a real cache folder: checked when it holds an index.txt, else skipped. Run
 * under ASan/UBSan by CMake. */
#include "gta2_peds3d.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>

static int failures;
#define CHECK(c) do { if (!(c)) { printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); failures++; } } while (0)
#define NEAR(a, b) (fabsf((a) - (b)) < 1e-5f)
#define NEAR4(a, b) (fabsf((a) - (b)) < 1e-4f)

static const char *fix;

static int eq(const char *a, const char *b) { return a && b && !strcmp(a, b); }
static const char *const files[] = { "index.txt", "textures.bin", "testped.g3p", "anims.bin" };

static long file_size(const char *dir, const char *name)
{
    char a[1024];
    struct stat st;
    snprintf(a, sizeof a, "%s/%s", dir, name);
    return stat(a, &st) ? -1 : (long)st.st_size;
}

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
    buf = malloc((size_t)n + 1);
    if (fread(buf, 1, (size_t)n, in) != (size_t)n) exit(1);
    if (patch_at >= 0) buf[patch_at] = (unsigned char)patch_val;
    fwrite(buf, 1, cut >= 0 && cut < n ? (size_t)cut : (size_t)n, out);
    free(buf); fclose(in); fclose(out);
}

/* a copy of the fixture in dir, with one file cut or one byte patched */
static void make_copy(const char *dir, const char *which, long cut, long patch_at, int patch_val)
{
    size_t i;
    mkdir(dir, 0777);
    for (i = 0; i < 4; i++) {
        int me = which && !strcmp(which, files[i]);
        copy_file(dir, files[i], me ? cut : -1, me ? patch_at : -1, patch_val);
    }
}

static void write_text(const char *path, const char *text)
{
    FILE *f = fopen(path, "w");
    if (!f) { printf("FAIL cannot write %s\n", path); exit(1); }
    fputs(text, f);
    fclose(f);
}

static int is_empty(const g3p_cache_t *c)
{
    static const g3p_cache_t zero;
    return !memcmp(c, &zero, sizeof zero);
}

/* ---- matrices, for the expected values ---------------------------------- */

static void mul(const float a[12], const float b[12], float o[12])
{
    int i, j;
    for (i = 0; i < 3; i++) {
        for (j = 0; j < 4; j++)
            o[i * 4 + j] = a[i * 4] * b[j] + a[i * 4 + 1] * b[4 + j] + a[i * 4 + 2] * b[8 + j];
        o[i * 4 + 3] += a[i * 4 + 3];
    }
}

static void apply(const float m[12], const float v[3], float o[3])
{
    int i;
    for (i = 0; i < 3; i++) o[i] = m[i * 4] * v[0] + m[i * 4 + 1] * v[1] + m[i * 4 + 2] * v[2] + m[i * 4 + 3];
}

static int is_identity(const float m[12], float tol)
{
    static const float id[12] = { 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0 };
    int i;
    for (i = 0; i < 12; i++)
        if (!(fabsf(m[i] - id[i]) <= tol)) return 0;
    return 1;
}

/* ---- the loader ---------------------------------------------------------- */

static void test_open_fixture(void)
{
    g3p_cache_t c;
    char why[256];
    const g3p_model_t *m;
    const g3p_anim_t *w, *idle;
    int rc = g3p_open(&c, fix, why, sizeof why);
    CHECK(rc == 0);
    if (rc) { printf("  why: %s\n", why); return; }
    CHECK(strlen(c.sha256) == 64);
    CHECK(c.nmodels == 1 && c.nanims == 2 && c.ntextures == 1);
    CHECK(c.textures[0].w == 2 && c.textures[0].mips == 2 && c.textures[0].bytes == 20);
    m = g3p_model(&c, "testped");
    CHECK(m != NULL);
    CHECK(g3p_model(&c, "testped.g3p") == NULL && g3p_model(&c, "nope") == NULL && g3p_model(&c, NULL) == NULL);
    if (m) {
        CHECK(!strcmp(m->group, "man"));
        CHECK(m->nbones == 3);
        CHECK(!strcmp(m->bones[0].name, "root") && m->bones[0].parent == -1);
        CHECK(!strcmp(m->bones[1].name, "child") && m->bones[1].parent == 0);
        CHECK(!strcmp(m->bones[2].name, "grandchild") && m->bones[2].parent == 1);
        CHECK(NEAR(m->bones[1].local[11], 0.5f) && NEAR(m->bones[2].inv[11], -2.0f));
        CHECK(m->nparts == 2);
        CHECK(!strcmp(m->parts[0].name, "body") && m->parts[0].bone == -1);
        CHECK(!strcmp(m->parts[1].name, "head") && m->parts[1].bone == 2);
        CHECK(m->parts[0].nverts == 4 && m->parts[0].nidx == 6 && m->parts[0].nsub == 1);
        CHECK(m->parts[1].nverts == 3 && m->parts[1].nidx == 3 && m->parts[1].nsub == 1);
        CHECK(m->parts[0].subs[0].tex == 0 && m->parts[1].subs[0].tex == G3C_NO_TEXTURE);
        CHECK(m->parts[1].subs[0].rgba[0] == 200 && m->parts[1].subs[0].rgba[1] == 150);
        CHECK(NEAR(m->parts[1].m[11], 0.25f));
        CHECK(m->parts[0].verts[1].w[0] == 127 && m->parts[0].verts[1].w[1] == 128);
        CHECK(m->parts[0].verts[3].bone[0] == 1 && m->parts[0].verts[3].bone[1] == 2);
        CHECK(NEAR(m->parts[0].verts[2].pos[2], 1.0f) && NEAR(m->parts[0].verts[2].uv[0], 1.0f));
        CHECK(m->parts[1].verts[0].prelight[3] == 255 && m->parts[1].idx[2] == 2);
        CHECK(NEAR(m->bbox_min[0], -0.25f) && NEAR(m->bbox_max[2], 2.0f));
    }
    w = g3p_anim(&c, "test_walk");
    idle = g3p_anim(&c, "test_idle");
    CHECK(w && idle && g3p_anim(&c, "nope") == NULL);
    if (w) {
        CHECK(NEAR(w->duration, 1.0f) && w->ntracks == 3);
        CHECK(!strcmp(w->tracks[0].bone, "root") && w->tracks[0].has_trans == 1 && w->tracks[0].nkeys == 2);
        CHECK(NEAR(w->tracks[0].keys[1].t[1], 1.0f) && NEAR(w->tracks[0].keys[1].time, 1.0f));
        CHECK(w->tracks[1].has_trans == 0 && NEAR(w->tracks[1].keys[1].q[2], 0.5f));
        CHECK(!strcmp(w->tracks[2].bone, "grandchild") && w->tracks[2].nkeys == 0);
    }
    if (idle) CHECK(NEAR(idle->duration, 2.0f) && idle->ntracks == 2);
    g3p_close(&c);
    CHECK(is_empty(&c));
    g3p_close(&c);
}

static void test_open_missing(void)
{
    g3p_cache_t c;
    char why[256], dir[1024];
    CHECK(g3p_open(&c, "/nonexistent/gta3-peds", why, sizeof why) == -1);
    CHECK(why[0] != 0 && is_empty(&c));
    CHECK(g3p_open(&c, "/nonexistent/gta3-peds", NULL, 0) == -1);
    /* each file missing in turn */
    for (size_t i = 0; i < 4; i++) {
        char path[1100];
        snprintf(dir, sizeof dir, "%s.m%zu", fix, i);
        make_copy(dir, NULL, -1, -1, 0);
        snprintf(path, sizeof path, "%s/%s", dir, files[i]);
        remove(path);
        why[0] = 0;
        CHECK(g3p_open(&c, dir, why, sizeof why) == -1);
        CHECK(strstr(why, files[i]) != NULL && is_empty(&c));
    }
}

static void test_open_truncated(void)
{
    g3p_cache_t c;
    char why[256], dir[1024];
    int k = 0;
    /* every file cut at every length short of whole: -1, a reason, nothing kept */
    for (size_t i = 0; i < 4; i++) {
        long n = file_size(fix, files[i]), cut;
        CHECK(n > 0);
        for (cut = 0; cut < n; cut++) {
            int rc;
            if (i == 0 && cut == n - 1) continue;           /* index.txt without its final newline is whole */
            snprintf(dir, sizeof dir, "%s.t%d", fix, k++ % 4);
            make_copy(dir, files[i], cut, -1, 0);
            why[0] = 0;
            rc = g3p_open(&c, dir, why, sizeof why);
            if (rc != -1 || !why[0] || !is_empty(&c)) {
                printf("FAIL %s cut at %ld: rc %d, why '%s'\n", files[i], cut, rc, why);
                failures++;
                if (!rc) g3p_close(&c);
            }
        }
    }
    /* a byte past the end of the model */
    snprintf(dir, sizeof dir, "%s.t9", fix);
    make_copy(dir, NULL, -1, -1, 0);
    {
        char path[1100];
        FILE *f;
        snprintf(path, sizeof path, "%s/testped.g3p", dir);
        f = fopen(path, "ab");
        fputc(0, f);
        fclose(f);
    }
    CHECK(g3p_open(&c, dir, why, sizeof why) == -1 && strstr(why, "past the end") && is_empty(&c));
}

static void test_open_bad_version(void)
{
    g3p_cache_t c;
    char why[256], dir[1024];
    static const struct { const char *file; long at; int val; const char *says; } bad[] = {
        { "index.txt", 7, '2', "index.txt" },          /* g3peds 2 */
        { "index.txt", 0, 'G', "index.txt" },          /* a cars cache's index? */
        { "testped.g3p", 4, 2, "testped.g3p" },
        { "testped.g3p", 0, 'X', "testped.g3p" },
        { "anims.bin", 4, 2, "anims.bin" },
        { "anims.bin", 3, 'X', "anims.bin" },
        { "textures.bin", 4, 2, "textures.bin" },
    };
    for (size_t i = 0; i < sizeof bad / sizeof bad[0]; i++) {
        snprintf(dir, sizeof dir, "%s.v%zu", fix, i);
        make_copy(dir, bad[i].file, -1, bad[i].at, bad[i].val);
        why[0] = 0;
        CHECK(g3p_open(&c, dir, why, sizeof why) == -1);
        if (!strstr(why, bad[i].says)) printf("FAIL bad %zu: why '%s'\n", i, why), failures++;
        CHECK(is_empty(&c));
    }
    /* structurally wrong content: a bone whose parent is not earlier; a bad weight sum;
     * an index's last line that is not "anims anims.bin"; a sub-mesh with paint */
    {
        char path[1100];
        snprintf(dir, sizeof dir, "%s.v20", fix);
        make_copy(dir, "testped.g3p", -1, 36 + 24, 1);          /* root's parent = 1 */
        CHECK(g3p_open(&c, dir, why, sizeof why) == -1 && strstr(why, "parent"));
        /* body part: head 36 + 3*124 + nparts 4 = 412; part head 88; vertex 0's w[0] at 40 */
        snprintf(dir, sizeof dir, "%s.v21", fix);
        make_copy(dir, "testped.g3p", -1, 412 + 88 + 36, 254);
        CHECK(g3p_open(&c, dir, why, sizeof why) == -1 && strstr(why, "weights"));
        snprintf(dir, sizeof dir, "%s.v22", fix);
        make_copy(dir, NULL, -1, -1, 0);
        snprintf(path, sizeof path, "%s/index.txt", dir);
        {
            char text[512];
            FILE *f = fopen(path, "rb");
            size_t n = fread(text, 1, sizeof text - 1, f);
            fclose(f);
            text[n] = 0;
            *strstr(text, "anims anims.bin") = 0;
            write_text(path, text);
        }
        CHECK(g3p_open(&c, dir, why, sizeof why) == -1 && strstr(why, "index.txt"));
        /* body sub-mesh: after 4 vertices (176) and 6 indices (12); paint at +12 */
        snprintf(dir, sizeof dir, "%s.v23", fix);
        make_copy(dir, "testped.g3p", -1, 412 + 88 + 176 + 12 + 12, 1);
        CHECK(g3p_open(&c, dir, why, sizeof why) == -1 && strstr(why, "paint"));
        CHECK(is_empty(&c));
    }
}

/* ---- the tables ---------------------------------------------------------- */

static void test_table_pick(void)
{
    g3p_table_t t;
    char why[256], path[1024];
    const char *a, *seen[3] = { 0 };
    int i, n = 0;
    snprintf(path, sizeof path, "%s.table.txt", fix);
    write_text(path, "# test table\n"
                     "player player\n"
                     "5 cop   # cops\n"
                     "\n"
                     "none nobody\n"
                     "default a b c\n");
    CHECK(g3p_table_load(&t, path, why, sizeof why) == 0);
    CHECK(eq(g3p_table_pick(&t, 5, 0, 1, 0x1234), "player"));
    CHECK(eq(g3p_table_pick(&t, 5, 0, 0, 0x1234), "cop"));
    CHECK(eq(g3p_table_pick(&t, 5, 0, 0, 0x9999), "cop"));
    CHECK(eq(g3p_table_pick(&t, 255, 0, 0, 0x10), "nobody"));
    a = g3p_table_pick(&t, 7, 0, 0, 0x5000);
    CHECK(a && (!strcmp(a, "a") || !strcmp(a, "b") || !strcmp(a, "c")));
    CHECK(a && g3p_table_pick(&t, 7, 0, 0, 0x5000) == a);           /* stable */
    CHECK(a && g3p_table_pick(&t, 300, 0, 0, 0x5000) == a);         /* outside 0..255: default */
    CHECK(a && g3p_table_pick(&t, -1, 0, 0, 0x5000) == a);
    /* the hash spreads ped pointers (4-aligned, close together) over the list */
    for (i = 0; i < 64; i++) {
        const char *p = g3p_table_pick(&t, 7, 0, 0, 0x01000000u + 0x300u * (uint32_t)i);
        int k;
        for (k = 0; k < n && seen[k] != p; k++) {}
        if (k == n && n < 3) seen[n++] = p;
    }
    CHECK(n == 3);

    /* no player line: default; no default: NULL */
    write_text(path, "5 cop\n");
    CHECK(g3p_table_load(&t, path, why, sizeof why) == 0);
    CHECK(g3p_table_pick(&t, 5, 0, 1, 1) == NULL && g3p_table_pick(&t, 6, 0, 0, 1) == NULL);
    CHECK(eq(g3p_table_pick(&t, 5, 0, 0, 1), "cop"));

    /* the set qualifier */
    write_text(path, "player pl\n0@2 cop\n0@1 gangx\n5 any\n5@2 swat\ndefault civ1 civ2\n");
    CHECK(g3p_table_load(&t, path, why, sizeof why) == 0);
    CHECK(eq(g3p_table_pick(&t, 0, 2, 0, 7), "cop"));
    CHECK(eq(g3p_table_pick(&t, 0, 1, 0, 7), "gangx"));
    CHECK(g3p_table_pick(&t, 0, 0, 0, 7) && strncmp(g3p_table_pick(&t, 0, 0, 0, 7), "civ", 3) == 0);
    CHECK(g3p_table_pick(&t, 0, 3, 0, 7) == NULL);               /* an unknown set: no default */
    CHECK(eq(g3p_table_pick(&t, 5, 2, 0, 7), "swat"));           /* (remap, set) before the plain remap */
    CHECK(eq(g3p_table_pick(&t, 5, 1, 0, 7), "any"));            /* the plain remap, any set */
    CHECK(g3p_table_pick(&t, 33, 2, 0, 7) == NULL);              /* unlisted, police: none */
    CHECK(g3p_table_pick(&t, 33, 1, 0, 7) == NULL);              /* unlisted, gang: none */
    CHECK(g3p_table_pick(&t, 33, 0, 0, 7) && strncmp(g3p_table_pick(&t, 33, 0, 0, 7), "civ", 3) == 0);
    CHECK(eq(g3p_table_pick(&t, 25, 1, 1, 7), "pl"));            /* the player, whatever the set */
    write_text(path, "default@1 g1\ndefault@0 c\n");
    CHECK(g3p_table_load(&t, path, why, sizeof why) == 0);
    CHECK(eq(g3p_table_pick(&t, 9, 1, 0, 7), "g1") && eq(g3p_table_pick(&t, 9, 0, 0, 7), "c"));
    CHECK(g3p_table_pick(&t, 9, 2, 0, 7) == NULL);

    /* bad tables */
    {
        static const char *const bad[] = {
            "5\n",                      /* no model */
            "255 cop\n",                /* 255 is spelled none */
            "-1 cop\n",
            "5x cop\n",
            "cops cop\n",
            "5 cop\n5 swat\n",          /* twice */
            "5@2 a\n5@2 b\n",
            "default a\ndefault@0 b\n",
            "5@ cop\n",                /* bad qualifiers */
            "5@9 cop\n",
            "5@x cop\n",
            "5@12 cop\n",
            "5@1@2 cop\n",
            "player@1 cop\n",
            "@1 cop\n",
            "player a\nplayer b\n",
            "5 aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa\n",   /* name too long */
        };
        for (size_t k = 0; k < sizeof bad / sizeof bad[0]; k++) {
            write_text(path, bad[k]);
            why[0] = 0;
            if (g3p_table_load(&t, path, why, sizeof why) != -1 || !strstr(why, "line"))
                printf("FAIL bad table %zu: why '%s'\n", k, why), failures++;
        }
    }
    CHECK(g3p_table_load(&t, "/nonexistent/table.txt", why, sizeof why) == -1 && why[0]);
}

static void test_shipped_table(const char *path, const char *namesfile)
{
    g3p_table_t t;
    char why[256];
    why[0] = 0;
    CHECK(g3p_table_load(&t, path, why, sizeof why) == 0);
    if (why[0]) printf("  why: %s\n", why);
    CHECK(eq(g3p_table_pick(&t, 0, 1, 1, 0x1000), "player"));
    CHECK(eq(g3p_table_pick(&t, 0, 2, 0, 0x1000), "cop"));      /* police */
    CHECK(g3p_table_pick(&t, 0, 1, 0, 0x1000) == NULL || !eq(g3p_table_pick(&t, 0, 1, 0, 0x1000), "cop"));
    CHECK(g3p_table_pick(&t, 40, 0, 0, 0x1000) != NULL);        /* a civilian: the default */
    CHECK(g3p_table_pick(&t, 100, 2, 0, 0x1000) == NULL);       /* unseen SWAT/FBI/army: a sprite */
    CHECK(g3p_table_pick(&t, 100, 1, 0, 0x1000) == NULL);       /* an unseen gang: a sprite */

    /* every model the table names is a GTA III ped (tools/gta3_xbox/pednames.txt) */
    {
        FILE *f = fopen(namesfile, "r");
        static char names[256][40];
        int nn = 0;
        uint32_t i;
        char line[256];
        CHECK(f != NULL);
        while (f && fgets(line, sizeof line, f) && nn < 256) {
            if (line[0] == '#' || line[0] == '\n') continue;
            line[strcspn(line, "\r\n")] = 0;
            snprintf(names[nn++], sizeof names[0], "%s", line);
        }
        if (f) fclose(f);
        CHECK(nn > 50);
        CHECK(t.nnames > 0);
        for (i = 0; i < t.nnames; i++) {
            int k, ok = 0;
            for (k = 0; k < nn; k++) if (!strcmp(names[k], t.names[i])) { ok = 1; break; }
            if (!ok) printf("FAIL table model '%s' is not in pednames.txt\n", t.names[i]), failures++;
        }
    }
}

static void test_groups(const char *shipped)
{
    g3p_groups_t g;
    char why[256], path[1024];
    why[0] = 0;
    CHECK(g3p_groups_load(&g, shipped, why, sizeof why) == 0);
    if (why[0]) printf("  why: %s\n", why);
    CHECK(g.n >= 2);
    CHECK(eq(g3p_group_clip(&g, "man", G3P_WALK), "walk_civi"));
    CHECK(eq(g3p_group_clip(&g, "man", G3P_IDLE), "idle_stance"));
    CHECK(eq(g3p_group_clip(&g, "player", G3P_RUN), "run_player"));
    CHECK(eq(g3p_group_clip(&g, "man", G3P_SPRINT), "sprint_civi"));
    CHECK(g3p_group_clip(&g, "nope", G3P_WALK) == NULL);
    CHECK(g3p_group_clip(&g, "man", 4) == NULL && g3p_group_clip(&g, "man", -1) == NULL);

    snprintf(path, sizeof path, "%s.groups.txt", fix);
    write_text(path, "# x\nman idle=i1 sprint=s1 run=r1 walk=w1   # any order\n");
    CHECK(g3p_groups_load(&g, path, why, sizeof why) == 0 && g.n == 1);
    CHECK(eq(g3p_group_clip(&g, "man", G3P_IDLE), "i1") && eq(g3p_group_clip(&g, "man", G3P_WALK), "w1"));
    {
        static const char *const bad[] = {
            "man walk=a run=b sprint=c\n",                      /* no idle */
            "man walk=a run=b sprint=c idle=d walk=e\n",        /* twice */
            "man walk=a run=b sprint=c idle=\n",
            "man walk=a run=b sprint=c jump=d\n",
            "man walk=a run=b sprint=c idle=d\nman walk=a run=b sprint=c idle=d\n",
        };
        for (size_t k = 0; k < sizeof bad / sizeof bad[0]; k++) {
            write_text(path, bad[k]);
            why[0] = 0;
            if (g3p_groups_load(&g, path, why, sizeof why) != -1 || !strstr(why, "line"))
                printf("FAIL bad groups %zu: why '%s'\n", k, why), failures++;
        }
    }
}

/* ---- the clip and its pace ---------------------------------------------- */

static void test_choose(void)
{
    CHECK(g3p_choose(0.0f, 0.1f, 1.0f) == G3P_IDLE);
    CHECK(g3p_choose(0.09f, 0.1f, 1.0f) == G3P_IDLE);
    CHECK(g3p_choose(0.1f, 0.1f, 1.0f) == G3P_WALK);
    CHECK(g3p_choose(0.5f, 0.1f, 1.0f) == G3P_WALK);
    CHECK(g3p_choose(1.0f, 0.1f, 1.0f) == G3P_RUN);
    CHECK(g3p_choose(7.0f, 0.1f, 1.0f) == G3P_RUN);
}

static void test_stride(const g3p_cache_t *c)
{
    CHECK(NEAR(g3p_anim_stride(g3p_anim(c, "test_walk")), 1.0f));
    CHECK(g3p_anim_stride(g3p_anim(c, "test_idle")) == 0.0f);
    CHECK(g3p_anim_stride(NULL) == 0.0f);
}

/* ---- the pose ------------------------------------------------------------ */

static void test_pose_bind(const g3p_cache_t *c)
{
    const g3p_model_t *m = g3p_model(c, "testped");
    float pal[G3P_MAX_BONES][12];
    int i;
    if (!m) { CHECK(0); return; }
    g3p_pose(m, g3p_anim(c, "test_idle"), 0.0f, NULL, 0.0f, 0.0f, 0, pal);
    for (i = 0; i < G3P_MAX_BONES; i++)
        if (!is_identity(pal[i], 1e-4f)) printf("FAIL bind: palette %d is not the identity\n", i), failures++;
    /* no clip at all: the bind pose */
    g3p_pose(m, NULL, 0.0f, NULL, 0.0f, 0.0f, 0, pal);
    for (i = 0; i < G3P_MAX_BONES; i++) CHECK(is_identity(pal[i], 1e-4f));
    /* the idle clip at 2.0 loops back to its start */
    g3p_pose(m, g3p_anim(c, "test_idle"), 2.0f, NULL, 0.0f, 0.0f, 0, pal);
    for (i = 0; i < 3; i++) CHECK(is_identity(pal[i], 1e-4f));
    /* at 1.0 the child has turned (q 0.5,0,0,0.5 halfway: 45 deg about x) */
    g3p_pose(m, g3p_anim(c, "test_idle"), 1.0f, NULL, 0.0f, 0.0f, 0, pal);
    CHECK(is_identity(pal[0], 1e-4f));
    CHECK(NEAR4(pal[1][5], cosf((float)M_PI / 4)) && NEAR4(pal[1][9], sinf((float)M_PI / 4)));
}

static void test_pose_drop_root(const g3p_cache_t *c)
{
    const g3p_model_t *m = g3p_model(c, "testped");
    const g3p_anim_t *w = g3p_anim(c, "test_walk");
    float pal[G3P_MAX_BONES][12];
    if (!m || !w) { CHECK(0); return; }
    /* the root's track translation (0, 0.5, 0) at 0.5 replaces its bind (0, 0, 1): palette = T * inv */
    g3p_pose(m, w, 0.5f, NULL, 0.0f, 0.0f, 0, pal);
    CHECK(NEAR(pal[0][3], 0.0f) && NEAR(pal[0][7], 0.5f) && NEAR(pal[0][11], -1.0f));
    g3p_pose(m, w, 0.5f, NULL, 0.0f, 0.0f, 1, pal);
    CHECK(NEAR(pal[0][3], 0.0f) && NEAR(pal[0][7], 0.0f) && NEAR(pal[0][11], -1.0f));
    /* looping: 1.25 is 0.25 */
    g3p_pose(m, w, 1.25f, NULL, 0.0f, 0.0f, 0, pal);
    CHECK(NEAR(pal[0][7], 0.25f));
    g3p_pose(m, w, -0.75f, NULL, 0.0f, 0.0f, 0, pal);
    CHECK(NEAR(pal[0][7], 0.25f));
}

/* the skinned body and a rigid part (the head, on the grandchild) at test_walk 0.5 */
static void test_pose_rigid(const g3p_cache_t *c)
{
    const g3p_model_t *m = g3p_model(c, "testped");
    const g3p_anim_t *w = g3p_anim(c, "test_walk");
    float pal[G3P_MAX_BONES][12], world[G3P_MAX_BONES][12], rm[12], o[3], e[3];
    float s = sinf((float)M_PI / 4), co = cosf((float)M_PI / 4);
    const float v[3] = { 0.125f, 0.0f, 0.0f };
    const float inbone[3] = { 0.125f, 0.0f, 0.75f };   /* in the child's frame: + m's 0.25 + the grandchild's 0.5 */
    if (!m || !w) { CHECK(0); return; }
    g3p_pose_full(m, w, 0.5f, NULL, 0.0f, 0.0f, 0, pal, world);
    /* root at (0, 0.5, 0); the child 0.5 above it, turned 45 deg about z */
    e[0] = co * inbone[0] - s * inbone[1];
    e[1] = s * inbone[0] + co * inbone[1] + 0.5f;
    e[2] = inbone[2] + 0.5f;
    g3p_rigid_matrix(world[m->parts[1].bone], m->parts[1].m, rm);
    apply(rm, v, o);
    CHECK(NEAR(o[0], e[0]) && NEAR(o[1], e[1]) && NEAR(o[2], e[2]));
    /* the palette is world * inv */
    {
        float x[12];
        int i, k, ok = 1;
        for (i = 0; i < 3; i++) {
            mul(world[i], m->bones[i].inv, x);
            for (k = 0; k < 12; k++) ok &= NEAR(x[k], pal[i][k]);
        }
        CHECK(ok);
    }
    /* a body vertex fully on the grandchild, (0, 0, 2) in skeleton space, follows it like the
     * grandchild's origin: palette[2] * (0, 0, 2) == world[2]'s translation */
    {
        const float bv[3] = { 0.0f, 0.0f, 2.0f };
        apply(pal[2], bv, o);
        CHECK(NEAR(o[0], world[2][3]) && NEAR(o[1], world[2][7]) && NEAR(o[2], world[2][11]));
    }
    /* g3p_pose gives the same palette */
    {
        float p2[G3P_MAX_BONES][12];
        g3p_pose(m, w, 0.5f, NULL, 0.0f, 0.0f, 0, p2);
        CHECK(!memcmp(p2, pal, sizeof p2));
    }
}

static void test_blend_half(const g3p_cache_t *c)
{
    const g3p_model_t *m = g3p_model(c, "testped");
    float pal[G3P_MAX_BONES][12], h = (float)M_SQRT1_2;
    g3p_key_t ka = { 0.0f, { 0, 0, 0, 1 }, { 0, 0, 0 } };
    g3p_key_t kb = { 0.0f, { h, 0, 0, h }, { 0, 0, 0 } };                 /* 90 deg about x */
    g3p_track_t ta = { "CHILD", 1, 0, &ka }, tb = { "child", 1, 0, &kb };  /* names: any case */
    g3p_anim_t a = { "a", 1.0f, 1, &ta }, b = { "b", 1.0f, 1, &tb };
    float s = sinf((float)M_PI / 4), co = cosf((float)M_PI / 4);
    if (!m) { CHECK(0); return; }
    g3p_pose(m, &a, 0.3f, &b, 0.7f, 0.5f, 0, pal);
    /* the child's rotation is 45 deg about x; the root's is the bind's */
    CHECK(NEAR4(pal[1][0], 1.0f) && NEAR4(pal[1][5], co) && NEAR4(pal[1][6], -s) && NEAR4(pal[1][9], s)
          && NEAR4(pal[1][10], co));
    CHECK(is_identity(pal[0], 1e-4f));
    g3p_pose(m, &a, 0.3f, &b, 0.7f, 0.0f, 0, pal);
    CHECK(is_identity(pal[1], 1e-4f));
    g3p_pose(m, &a, 0.3f, &b, 0.7f, 1.0f, 0, pal);
    CHECK(NEAR4(pal[1][5], 0.0f) && NEAR4(pal[1][9], 1.0f));
    /* the far way round (-q is the same rotation): still the short midpoint */
    kb.q[0] = -h; kb.q[3] = -h;
    g3p_pose(m, &a, 0.3f, &b, 0.7f, 0.5f, 0, pal);
    CHECK(NEAR4(pal[1][5], co) && NEAR4(pal[1][9], s));
}

/* ---- the pool ------------------------------------------------------------ */

static void test_pool_reuse(void)
{
    static g3p_pool_t p;
    float pos[3] = { 10.0f, 20.0f, 2.0f };
    g3p_slot_t *s;
    g3p_pool_init(&p, 30);
    s = g3p_pool_get(&p, 0x1000, "cop", pos, 0);
    CHECK(s && s->clip == -1 && s->t == 0.0f);
    if (!s) return;
    g3p_step(s, G3P_WALK, 1.0f, 1.0f, 1.0f, 0.05f, NULL);
    g3p_step(s, G3P_WALK, 1.0f, 1.0f, 1.0f, 0.05f, NULL);
    CHECK(s->clip == G3P_WALK && s->t > 0.0f);
    /* a small move keeps it */
    pos[0] += 0.5f;
    CHECK(g3p_pool_get(&p, 0x1000, "cop", pos, 1) == s && s->t > 0.0f);
    /* a new model on the same pointer resets it */
    s = g3p_pool_get(&p, 0x1000, "swat", pos, 2);
    CHECK(s && s->t == 0.0f && s->clip == -1 && !strcmp(s->model, "swat"));
    if (!s) return;
    g3p_step(s, G3P_RUN, 1.0f, 1.0f, 1.0f, 0.05f, NULL);
    CHECK(s->t > 0.0f);
    /* a 2-block jump resets it */
    pos[1] += 2.0f;
    s = g3p_pool_get(&p, 0x1000, "swat", pos, 3);
    CHECK(s && s->t == 0.0f && s->clip == -1 && s->prev_clip == -1 && s->blend == 0.0f);
    CHECK(g3p_pool_get(&p, 0, "swat", pos, 3) == NULL);
}

static void test_pool_gate_reentry(void)
{
    static g3p_pool_t p;
    float pos[3] = { 1.0f, 1.0f, 2.0f };
    g3p_slot_t *s;
    float t;
    g3p_pool_init(&p, 30);
    s = g3p_pool_get(&p, 0x2000, "cop", pos, 100);
    if (!s) { CHECK(0); return; }
    g3p_step(s, G3P_WALK, 1.0f, 1.0f, 1.0f, 0.05f, NULL);
    t = s->t;
    /* gated off (drawn as a sprite) for 0.5 s, then back */
    CHECK(g3p_pool_get(&p, 0x2000, "cop", pos, 115) == s);
    CHECK(s->t == t && s->clip == G3P_WALK);
    /* unseen for over 2 s: a new ped on that pointer */
    CHECK(g3p_pool_get(&p, 0x2000, "cop", pos, 115 + 61) == s && s->t == 0.0f && s->clip == -1);
}

static void test_pool_full(void)
{
    static g3p_pool_t p;
    float pos[3] = { 0, 0, 0 };
    uint32_t i;
    int all = 1;
    g3p_pool_init(&p, 30);
    for (i = 0; i < G3P_POOL; i++)
        all &= g3p_pool_get(&p, 0x10000 + 4 * i, "cop", pos, 0) != NULL;
    CHECK(all);
    CHECK(g3p_pool_get(&p, 0x10000, "cop", pos, 1) != NULL);          /* a known ped still has its slot */
    CHECK(g3p_pool_get(&p, 0x90000, "cop", pos, 1) == NULL && p.full == 1);
    /* 2 s later, with one ped seen recently: the stale ones are freed for the new */
    CHECK(g3p_pool_get(&p, 0x10004, "cop", pos, 50) != NULL);
    CHECK(g3p_pool_get(&p, 0x90000, "cop", pos, 62) != NULL);
    for (i = 0; i < G3P_POOL - 2; i++)
        all &= g3p_pool_get(&p, 0xA0000 + 4 * i, "cop", pos, 62) != NULL;
    CHECK(all);
    CHECK(g3p_pool_get(&p, 0xF0000, "cop", pos, 62) == NULL && p.full == 2);
}

static void test_dt_clamp(void)
{
    g3p_slot_t s;
    static g3p_pool_t p;
    float pos[3] = { 0, 0, 0 };
    g3p_slot_t *q;
    g3p_pool_init(&p, 30);
    q = g3p_pool_get(&p, 0x3000, "cop", pos, 0);
    if (!q) { CHECK(0); return; }
    s = *q;
    /* rate 1 (speed = stride * scale): at most 0.1 s */
    g3p_step(&s, G3P_WALK, 2.0f, 1.0f, 2.0f, 5.0f, NULL);
    CHECK(s.t > 0.0f && s.t <= 0.1f * 1.0f + 1e-6f);
    /* rate clamped to 2 */
    s = *q;
    g3p_step(&s, G3P_RUN, 100.0f, 1.0f, 1.0f, 5.0f, NULL);
    CHECK(NEAR(s.t, 0.2f));
    /* rate clamped to 0.5 */
    s = *q;
    g3p_step(&s, G3P_WALK, 0.01f, 1.0f, 1.0f, 0.1f, NULL);
    CHECK(NEAR(s.t, 0.05f));
    /* idle plays at 1; no stride plays at 1; paused (dt 0 or less) stands still */
    s = *q;
    g3p_step(&s, G3P_IDLE, 0.0f, 0.0f, 1.0f, 0.05f, NULL);
    CHECK(NEAR(s.t, 0.05f));
    s = *q;
    g3p_step(&s, G3P_WALK, 3.0f, 0.0f, 1.0f, 0.05f, NULL);
    CHECK(NEAR(s.t, 0.05f));
    g3p_step(&s, G3P_WALK, 3.0f, 0.0f, 1.0f, 0.0f, NULL);
    g3p_step(&s, G3P_WALK, 3.0f, 0.0f, 1.0f, -1.0f, NULL);
    CHECK(NEAR(s.t, 0.05f));
}

static void test_crossfade(void)
{
    static g3p_pool_t p;
    float pos[3] = { 0, 0, 0 };
    g3p_slot_t *s;
    g3p_pool_init(&p, 30);
    s = g3p_pool_get(&p, 0x4000, "cop", pos, 0);
    if (!s) { CHECK(0); return; }
    g3p_step(s, G3P_WALK, 1.0f, 1.0f, 1.0f, 0.05f, NULL);
    CHECK(s->clip == G3P_WALK && s->prev_clip == -1 && s->blend == 0.0f);   /* the first clip: no fade */
    g3p_step(s, G3P_WALK, 1.0f, 1.0f, 1.0f, 0.05f, NULL);
    g3p_step(s, G3P_RUN, 1.0f, 1.0f, 1.0f, 0.05f, NULL);
    CHECK(s->clip == G3P_RUN && s->prev_clip == G3P_WALK);
    CHECK(NEAR(s->t, 0.05f) && NEAR(s->prev_t, 0.15f));
    CHECK(NEAR(s->blend, 1.0f - 0.05f / 0.15f));
    g3p_step(s, G3P_RUN, 1.0f, 1.0f, 1.0f, 0.05f, NULL);
    g3p_step(s, G3P_RUN, 1.0f, 1.0f, 1.0f, 0.05f, NULL);
    CHECK(s->blend == 0.0f && s->prev_clip == -1);
}


/* ---- Task 6's additions: the shared file, hysteresis, phase, the old clip's rate, speed ---- */

/* two index lines naming the same .g3p: one load, both models usable, closed once (ASan sees a double free) */
static void test_shared_file(void)
{
    char dir[1100], path[1200], why[256];
    g3p_cache_t c;
    const g3p_model_t *a, *b;
    FILE *f;
    char line[512], sha[80];
    snprintf(dir, sizeof dir, "%s.shared", fix);
    make_copy(dir, NULL, -1, -1, 0);
    snprintf(path, sizeof path, "%s/index.txt", fix);
    f = fopen(path, "r");
    if (!f || !fgets(line, sizeof line, f)) { CHECK(0); if (f) fclose(f); return; }
    fclose(f);
    if (sscanf(line, "g3peds 1 %79s", sha) != 1) { CHECK(0); return; }
    snprintf(path, sizeof path, "%s/index.txt", dir);
    snprintf(line, sizeof line, "g3peds 1 %s\nped testped testped.g3p man\nped twin testped.g3p woman\nanims anims.bin\n", sha);
    write_text(path, line);
    if (g3p_open(&c, dir, why, sizeof why)) { printf("FAIL shared: %s\n", why); failures++; return; }
    a = g3p_model(&c, "testped");
    b = g3p_model(&c, "twin");
    CHECK(c.nmodels == 2 && a && b);
    if (a && b) {
        CHECK(!a->shared && b->shared && a->parts == b->parts && b->nparts == a->nparts && b->nbones == a->nbones);
        CHECK(!strcmp(b->group, "woman") && !strcmp(a->group, "man"));
    }
    g3p_close(&c);
    CHECK(is_empty(&c));
}

static void test_choose_hyst(void)
{
    /* thresholds 0.25 and 1.2, margin 0.15: up at the threshold, down only margin under it */
    CHECK(g3p_choose_hyst(-1, 0.2f, 0.25f, 1.2f, 0.15f) == G3P_IDLE);
    CHECK(g3p_choose_hyst(G3P_IDLE, 0.25f, 0.25f, 1.2f, 0.15f) == G3P_WALK);
    CHECK(g3p_choose_hyst(G3P_WALK, 0.2f, 0.25f, 1.2f, 0.15f) == G3P_WALK);
    CHECK(g3p_choose_hyst(G3P_WALK, 0.09f, 0.25f, 1.2f, 0.15f) == G3P_IDLE);
    CHECK(g3p_choose_hyst(G3P_WALK, 1.2f, 0.25f, 1.2f, 0.15f) == G3P_RUN);
    CHECK(g3p_choose_hyst(G3P_RUN, 1.1f, 0.25f, 1.2f, 0.15f) == G3P_RUN);
    CHECK(g3p_choose_hyst(G3P_RUN, 1.0f, 0.25f, 1.2f, 0.15f) == G3P_WALK);
    CHECK(g3p_choose_hyst(G3P_RUN, 0.2f, 0.25f, 1.2f, 0.15f) == G3P_WALK);   /* one step down at a time... */
    CHECK(g3p_choose_hyst(G3P_RUN, 0.05f, 0.25f, 1.2f, 0.15f) == G3P_IDLE);  /* ...unless under both */
    CHECK(g3p_choose_hyst(G3P_RUN, 0.2f, 0.25f, 1.2f, 0.0f) == G3P_IDLE);    /* no margin: g3p_choose */
}

static void slot_new(g3p_slot_t *s)
{
    memset(s, 0, sizeof *s);
    s->ped = 1, s->clip = s->prev_clip = s->prev2_clip = -1, s->rate = s->prev_rate = s->prev2_rate = 1.0f;
}

static void test_phase_and_rates(void)
{
    static const float dur[G3P_CLIPS] = { 2.0f, 1.0f, 0.5f, 0.4f };
    g3p_slot_t s;
    /* walk to run keeps the point of the cycle: walk 0.3 of 1 s -> run at 0.3 of 0.5 s */
    slot_new(&s);
    g3p_step(&s, G3P_WALK, 1.0f, 1.0f, 1.0f, 0.1f, dur);
    g3p_step(&s, G3P_WALK, 1.0f, 1.0f, 1.0f, 0.1f, dur);
    g3p_step(&s, G3P_WALK, 1.0f, 1.0f, 1.0f, 0.1f, dur);
    CHECK(NEAR4(s.t, 0.3f));
    g3p_step(&s, G3P_RUN, 2.0f, 1.0f, 1.0f, 0.0f, dur);
    CHECK(s.clip == G3P_RUN && s.prev_clip == G3P_WALK && NEAR4(s.t, 0.15f) && NEAR4(s.prev_t, 0.3f));
    /* the old clip goes on at its own rate (1), the new at its own (2) */
    g3p_step(&s, G3P_RUN, 2.0f, 1.0f, 1.0f, 0.05f, dur);
    CHECK(NEAR4(s.t, 0.25f) && NEAR4(s.prev_t, 0.35f));
    /* back to walk mid-fade: walk takes over where it is, the fade turned round (no jump) */
    {
        float b = s.blend, wt = s.prev_t, rt = s.t;
        g3p_step(&s, G3P_WALK, 1.0f, 1.0f, 1.0f, 0.0f, dur);
        CHECK(s.clip == G3P_WALK && s.prev_clip == G3P_RUN && NEAR4(s.t, wt) && NEAR4(s.prev_t, rt));
        CHECK(NEAR4(s.blend, 1.0f - b));
    }
    /* to idle: starts at 0 (not a cycle); the heavier of walk (now ~0.67) and run fades out */
    g3p_step(&s, G3P_IDLE, 0.0f, 1.0f, 1.0f, 0.0f, dur);
    CHECK(s.clip == G3P_IDLE && s.prev_clip == G3P_WALK && s.t == 0.0f && s.blend == 1.0f);
    /* no durations: the new clip at 0, as before */
    slot_new(&s);
    g3p_step(&s, G3P_WALK, 1.0f, 1.0f, 1.0f, 0.1f, NULL);
    g3p_step(&s, G3P_RUN, 1.0f, 1.0f, 1.0f, 0.0f, NULL);
    CHECK(s.t == 0.0f);
}

/* the picture does not jump when a third clip arrives mid-fade (a standing ped breaking into a run: idle -> walk
 * on the first tick, walk -> run two ticks later, 0.15 s fade): the child bone turns 0, 30 and 90 degrees about x in
 * the idle, the walk and the run, and slerp between those is linear in the angle, so the angle shown is the
 * weighted sum of the clips' */
static float shown_angle(const g3p_model_t *m, const g3p_slot_t *s, const g3p_anim_t *const anim[G3P_CLIPS])
{
    float pal[G3P_MAX_BONES][12];
    g3p_pose_slot(m, s, anim, 0, pal, NULL);
    return atan2f(pal[1][9], pal[1][5]);
}

static void test_third_clip_continuous(const g3p_cache_t *c)
{
    const g3p_model_t *m = g3p_model(c, "testped");
    const float deg = (float)M_PI / 180.0f;
    g3p_key_t k[4];
    g3p_track_t t[4];
    g3p_anim_t an[4];
    const g3p_anim_t *anim[G3P_CLIPS];
    const float ang[4] = { 0.0f, 30.0f, 90.0f, 60.0f };
    g3p_slot_t s;
    float before, w;
    int i;
    if (!m) { CHECK(0); return; }
    for (i = 0; i < 4; i++) {
        memset(&k[i], 0, sizeof k[i]);
        k[i].q[0] = sinf(ang[i] * deg / 2), k[i].q[3] = cosf(ang[i] * deg / 2);
        memset(&t[i], 0, sizeof t[i]), memset(&an[i], 0, sizeof an[i]);
        strcpy(t[i].bone, "child"), t[i].nkeys = 1, t[i].keys = &k[i];
        strcpy(an[i].name, "x"), an[i].duration = 1.0f, an[i].ntracks = 1, an[i].tracks = &t[i];
        anim[i] = &an[i];
    }
    slot_new(&s);
    g3p_step(&s, G3P_IDLE, 0.0f, 0.0f, 1.0f, 0.033f, NULL);
    g3p_step(&s, G3P_WALK, 0.0f, 1.0f, 1.0f, 0.0f, NULL);     /* the first tick: idle -> walk */
    g3p_step(&s, G3P_WALK, 1.0f, 1.0f, 1.0f, 0.067f, NULL);   /* two ticks on: idle still the heavier (0.55) */
    CHECK(s.clip == G3P_WALK && s.prev_clip == G3P_IDLE && s.blend > 0.5f);
    w = s.blend;
    before = shown_angle(m, &s, anim);
    CHECK(NEAR4(before, (1.0f - w) * 30.0f * deg));
    g3p_step(&s, G3P_RUN, 1.0f, 1.0f, 1.0f, 0.0f, NULL);      /* the third clip: the picture stays */
    CHECK(s.clip == G3P_RUN && s.blend == 1.0f && s.prev2_clip >= 0);
    CHECK(NEAR4(shown_angle(m, &s, anim), before));
    /* and goes on smoothly to the run over the fade (idle 0, walk 30, run 90: monotonic here) */
    {
        float last = before;
        for (i = 0; i < 20; i++) {
            float a;
            g3p_step(&s, G3P_RUN, 1.0f, 1.0f, 1.0f, 0.01f, NULL);
            a = shown_angle(m, &s, anim);
            CHECK(a >= last - 1e-4f && a - last < 0.2f);
            last = a;
        }
        CHECK(s.prev_clip == -1 && s.prev2_clip == -1 && NEAR4(last, 90.0f * deg));
    }
    /* walk heavier when the run arrives: also no jump; then a fourth clip mid-fade drops the lightest of the three */
    slot_new(&s);
    g3p_step(&s, G3P_IDLE, 0.0f, 0.0f, 1.0f, 0.033f, NULL);
    g3p_step(&s, G3P_WALK, 0.0f, 1.0f, 1.0f, 0.0f, NULL);
    g3p_step(&s, G3P_WALK, 1.0f, 1.0f, 1.0f, 0.1f, NULL);       /* (a step is at most 0.1 s) */
    before = shown_angle(m, &s, anim);
    g3p_step(&s, G3P_RUN, 1.0f, 1.0f, 1.0f, 0.0f, NULL);
    CHECK(NEAR4(shown_angle(m, &s, anim), before));
    g3p_step(&s, G3P_RUN, 1.0f, 1.0f, 1.0f, 0.03f, NULL);
    /* the walk 0.533, the idle 0.267 and the run 0.2 (the first fade's step is clamped to 0.1 s) are on screen:
     * the lightest (the run) is dropped and the other two renormalised: 2/3 walk (30) + 1/3 idle (0) = 20 degrees */
    g3p_step(&s, G3P_SPRINT, 1.0f, 1.0f, 1.0f, 0.0f, NULL);
    CHECK(s.prev2_clip == G3P_IDLE && s.prev_clip == G3P_WALK && NEAR4(s.prev2_mix, 1.0f / 3.0f));
    CHECK(NEAR4(shown_angle(m, &s, anim), 20.0f * deg));
}

/* the ped's model-to-world matrix: like the cars' test_heading, the same mirror (the map is y-down) */
static void world_point(const float w[12], float x, float y, float z, float o[3])
{
    for (int r = 0; r < 3; r++) o[r] = w[4 * r] * x + w[4 * r + 1] * y + w[4 * r + 2] * z + w[4 * r + 3];
}

static void test_heading(void)
{
    const float pos[3] = { 10.0f, 20.0f, 2.0f }, sc = 0.5f, foot = 0.8f;
    float w[12], o[3];
    /* heading 0: faces north (-y); the ped's right (+X) is east, its feet at pos z */
    g3p_world_matrix(0.0f, pos, foot, sc, w);
    world_point(w, 0, 1, 0, o);   CHECK(NEAR(o[0], 10.0f) && NEAR(o[1], 19.5f));      /* front: north */
    world_point(w, 1, 0, 0, o);   CHECK(NEAR(o[0], 10.5f) && NEAR(o[1], 20.0f));      /* right: east, not swapped */
    world_point(w, 0, -1, 0, o);  CHECK(NEAR(o[0], 10.0f) && NEAR(o[1], 20.5f));      /* back: south */
    world_point(w, 0, 0, 2, o);   CHECK(NEAR(o[2], 2.0f + foot * sc + 2 * sc));       /* up, the feet offset on z */
    world_point(w, 0, 0, -foot, o); CHECK(NEAR(o[2], 2.0f));                          /* the model's lowest point on the ground */
    /* heading pi/2: faces east; its right is south */
    g3p_world_matrix((float)M_PI / 2, pos, 0.0f, 1.0f, w);
    world_point(w, 0, 1, 0, o);   CHECK(NEAR(o[0], 11.0f) && NEAR(o[1], 20.0f));
    world_point(w, 1, 0, 0, o);   CHECK(NEAR(o[0], 10.0f) && NEAR(o[1], 21.0f));
    /* heading pi: faces south; its right is west */
    g3p_world_matrix((float)M_PI, pos, 0.0f, 1.0f, w);
    world_point(w, 0, 1, 0, o);   CHECK(NEAR4(o[0], 10.0f) && NEAR4(o[1], 21.0f));
    world_point(w, 1, 0, 0, o);   CHECK(NEAR4(o[0], 9.0f) && NEAR4(o[1], 20.0f));
    /* heading -pi/2: faces west; the same mirror as the cars (determinant of the ground part is -scale^2) */
    g3p_world_matrix(-(float)M_PI / 2, pos, 0.0f, 2.0f, w);
    world_point(w, 0, 1, 0, o);   CHECK(NEAR(o[0], 8.0f) && NEAR(o[1], 20.0f));
    CHECK(NEAR(w[0] * w[5] - w[1] * w[4], -4.0f));
}

static void test_pos_null_then_real(void)
{
    static g3p_pool_t p;
    float pos[3] = { 50.0f, 60.0f, 2.0f };
    g3p_slot_t *s;
    g3p_pool_init(&p, 30);
    s = g3p_pool_get(&p, 0x5000, "cop", NULL, 0);
    if (!s) { CHECK(0); return; }
    g3p_step(s, G3P_WALK, 1.0f, 1.0f, 1.0f, 0.05f, NULL);
    /* the first real place after none is no jump */
    CHECK(g3p_pool_get(&p, 0x5000, "cop", pos, 1) == s && s->clip == G3P_WALK && s->t > 0.0f && s->have_pos);
    /* a NULL place keeps the last one */
    CHECK(g3p_pool_get(&p, 0x5000, "cop", NULL, 2) == s && NEAR(s->pos[0], 50.0f) && s->t > 0.0f);
    pos[0] += 3.0f;
    CHECK(g3p_pool_get(&p, 0x5000, "cop", pos, 3) == s && s->clip == -1);   /* a real jump still resets */
}

static void test_speed_note(void)
{
    g3p_slot_t s;
    float pos[3] = { 10.0f, 10.0f, 2.0f };
    int i;
    slot_new(&s);
    CHECK(g3p_speed_note(&s, pos, 100, 30) == 0.0f && s.spd_n == 1);
    CHECK(g3p_speed_note(&s, pos, 100, 30) == 0.0f);                 /* the same tick: nothing new */
    pos[1] += 1.0f / 64.0f;                                         /* a walker's tick: 0.47 blocks/s */
    CHECK(NEAR4(g3p_speed_note(&s, pos, 101, 30), 30.0f / 64.0f));   /* the first measure sets it */
    pos[1] += 1.0f / 32.0f;
    CHECK(NEAR4(g3p_speed_note(&s, pos, 102, 30), 30.0f / 64.0f + (30.0f / 32.0f - 30.0f / 64.0f) / 3.0f));
    pos[2] += 5.0f;                                                 /* up or down is not over the ground */
    {
        float v = s.speed;
        CHECK(NEAR4(g3p_speed_note(&s, pos, 103, 30), v - v / 3.0f));
    }
    pos[0] += 1.0f / 16.0f, pos[1] += 1.0f / 16.0f;                 /* two ticks apart: over both */
    {
        float v = s.speed, w = sqrtf(2.0f) / 16.0f * 30.0f / 2.0f;
        CHECK(NEAR4(g3p_speed_note(&s, pos, 105, 30), v + (w - v) / 3.0f));
    }
    {
        float v = s.speed;
        pos[0] += 9.0f;                                             /* a gap of 3 ticks: starts again, speed kept */
        CHECK(g3p_speed_note(&s, pos, 108, 30) == v && s.spd_n == 1);
    }
    for (i = 0; i < 40; i++) g3p_speed_note(&s, pos, 109 + (uint64_t)i, 30);
    CHECK(s.speed < 1e-3f);                                         /* standing: down to 0 */
}

/* ---- the user's real cache (optional) ------------------------------------ */

/* the box of a ped posed at a's time t (root x/y dropped): the skinned body through the palette,
 * the rigid parts through bone world * m; head: the mean z of the rigid part on a bone named
 * "Shead" (0 if none) */
static void posed_box(const g3p_model_t *m, const g3p_anim_t *a, float t, float lo[3], float hi[3], float *head)
{
    float pal[G3P_MAX_BONES][12], world[G3P_MAX_BONES][12], o[3], sum = 0.0f;
    uint32_t i, k, j, n = 0;
    g3p_pose_full(m, a, t, NULL, 0.0f, 0.0f, 1, pal, world);
    for (j = 0; j < 3; j++) { lo[j] = 1e9f; hi[j] = -1e9f; }
    for (i = 0; i < m->nparts; i++) {
        const g3p_part_t *p = &m->parts[i];
        float rm[12];
        int is_head = p->bone >= 0 && !strcasecmp(m->bones[p->bone].name, "Shead");
        if (p->bone >= 0) g3p_rigid_matrix(world[p->bone], p->m, rm);
        for (k = 0; k < p->nverts; k++) {
            const g3p_vertex_t *v = &p->verts[k];
            if (p->bone >= 0) {
                apply(rm, v->pos, o);
            } else {
                o[0] = o[1] = o[2] = 0.0f;
                for (j = 0; j < 4; j++) {
                    float q[3];
                    if (!v->w[j]) continue;
                    apply(pal[v->bone[j]], v->pos, q);
                    o[0] += v->w[j] / 255.0f * q[0]; o[1] += v->w[j] / 255.0f * q[1]; o[2] += v->w[j] / 255.0f * q[2];
                }
            }
            for (j = 0; j < 3; j++) { if (o[j] < lo[j]) lo[j] = o[j]; if (o[j] > hi[j]) hi[j] = o[j]; }
            if (is_head) { sum += o[2]; n++; }
        }
    }
    *head = n ? sum / (float)n : 0.0f;
}

static void test_real(const char *dir, const char *groups_path)
{
    g3p_cache_t c;
    g3p_groups_t g;
    char why[256], probe[1100];
    struct stat st;
    uint32_t i, k;
    int bad = 0;
    snprintf(probe, sizeof probe, "%s/index.txt", dir);
    if (stat(probe, &st)) { printf("gta2_peds3d: no real cache at %s, skipped\n", dir); return; }
    CHECK(g3p_groups_load(&g, groups_path, why, sizeof why) == 0);
    if (g3p_open(&c, dir, why, sizeof why)) { printf("FAIL real cache: %s\n", why); failures++; return; }
    printf("gta2_peds3d: real cache: %u peds, %u anims, %u textures\n", c.nmodels, c.nanims, c.ntextures);
    CHECK(c.nmodels >= 78 && g3p_model(&c, "cop") && g3p_model(&c, "player"));
    for (i = 0; i < c.nmodels; i++) {
        const g3p_model_t *m = &c.models[i];
        float pal[G3P_MAX_BONES][12];
        /* the bind pose is the identity palette for every ped */
        g3p_pose(m, NULL, 0.0f, NULL, 0.0f, 0.0f, 0, pal);
        for (k = 0; k < m->nbones; k++)
            if (!is_identity(pal[k], 2e-3f)) { printf("FAIL %s: bind palette %u\n", m->name, k); bad++; break; }
        /* each of the group's clips is in the cache */
        for (k = 0; k < G3P_CLIPS; k++) {
            const char *clip = g3p_group_clip(&g, m->group, (int)k);
            if (!clip || !g3p_anim(&c, clip)) { printf("FAIL %s: group %s clip %u\n", m->name, m->group, k); bad++; }
        }
    }
    CHECK(bad == 0);
    /* GTA III's bind pose lies along +x (the box's longest side); a clip's root rotation (about -y)
     * stands the ped up. Every ped posed at its group's idle, first frame: it stands (its height on z,
     * GTA III's ~1.5..2.2), its head (the rigid part on the head bone) at the top. */
    {
        const g3p_model_t *cop = g3p_model(&c, "cop");
        const g3p_anim_t *walk = g3p_anim(&c, "walk_civi"), *idle = g3p_anim(&c, "idle_stance");
        float stride;
        if (cop) {
            printf("gta2_peds3d: cop's bind box %.2f x %.2f x %.2f\n", cop->bbox_max[0] - cop->bbox_min[0],
                   cop->bbox_max[1] - cop->bbox_min[1], cop->bbox_max[2] - cop->bbox_min[2]);
            CHECK(cop->bbox_max[0] - cop->bbox_min[0] > 1.5f && cop->bbox_max[2] - cop->bbox_min[2] < 1.2f);
        }
        bad = 0;
        for (i = 0; i < c.nmodels; i++) {
            const g3p_model_t *m = &c.models[i];
            float lo[3], hi[3], head = 0.0f;
            posed_box(m, g3p_anim(&c, g3p_group_clip(&g, m->group, G3P_IDLE)), 0.0f, lo, hi, &head);
            if (m == cop || i == 0 || i == c.nmodels - 1)
                printf("gta2_peds3d: %s at %s: %.2f x %.2f x %.2f (z %.2f..%.2f), head at z %.2f\n", m->name,
                       g3p_group_clip(&g, m->group, G3P_IDLE), hi[0] - lo[0], hi[1] - lo[1], hi[2] - lo[2], lo[2],
                       hi[2], head);
            if (!(hi[2] - lo[2] > 1.4f && hi[2] - lo[2] < 2.4f && hi[0] - lo[0] < 1.4f && hi[1] - lo[1] < 1.4f
                  && head > hi[2] - 0.4f)) {
                printf("FAIL %s does not stand at its idle: %.2f x %.2f x %.2f, head at z %.2f of %.2f\n", m->name,
                       hi[0] - lo[0], hi[1] - lo[1], hi[2] - lo[2], head, hi[2]);
                bad++;
            }
        }
        CHECK(bad == 0);
        stride = g3p_anim_stride(walk);
        printf("gta2_peds3d: walk_civi stride %.3f per s, idle_stance %.3f\n", stride, g3p_anim_stride(idle));
        CHECK(walk && stride > 0.5f && stride < 3.0f);
    }
    g3p_close(&c);
}

int main(int argc, char **argv)
{
    g3p_cache_t c;
    char why[256];
    if (argc < 4) { printf("usage: %s <fixture dir> <peds table> <anim groups> [real cache]\n", argv[0]); return 2; }
    fix = argv[1];
    test_open_fixture();
    test_open_missing();
    test_open_truncated();
    test_open_bad_version();
    test_table_pick();
    test_shipped_table(argv[2], argc > 5 ? argv[5] : "tools/gta3_xbox/pednames.txt");
    test_groups(argv[3]);
    test_choose();
    if (g3p_open(&c, fix, why, sizeof why) == 0) {
        test_stride(&c);
        test_pose_bind(&c);
        test_pose_drop_root(&c);
        test_pose_rigid(&c);
        test_blend_half(&c);
        test_third_clip_continuous(&c);
        g3p_close(&c);
    } else {
        printf("FAIL the fixture does not open: %s\n", why);
        failures++;
    }
    test_pool_reuse();
    test_pool_gate_reentry();
    test_pool_full();
    test_dt_clamp();
    test_crossfade();
    test_shared_file();
    test_choose_hyst();
    test_phase_and_rates();
    test_heading();
    test_pos_null_then_real();
    test_speed_note();
    if (argc > 4) test_real(argv[4], argv[3]);
    if (failures) { printf("%d failure(s)\n", failures); return 1; }
    printf("gta2_peds3d: all tests passed\n");
    return 0;
}
