/* gta2_view3d_marks_test.c: the GTA III markers and radar for GTA2 in 3D, pure C. */
#include <stdio.h>
#include <string.h>
#include "gta2_view3d_marks.h"

static int fails;
#define CHECK(c, ...) do { if (!(c)) { fprintf(stderr, "FAIL %s:%d ", __func__, __LINE__); fprintf(stderr, __VA_ARGS__); fputc('\n', stderr); fails++; } } while (0)

static void test_class_known(void) {
    CHECK(v3d_tgt_class_of(0x4C7D0Au) == V3D_TGT_PERSON, "0x4C7D0A: %d", v3d_tgt_class_of(0x4C7D0Au));
    CHECK(v3d_tgt_class_of(0x4C7D60u) == V3D_TGT_SPRITE, "0x4C7D60: %d", v3d_tgt_class_of(0x4C7D60u));
    CHECK(v3d_tgt_class_of(0x4C7DA2u) == V3D_TGT_CAR, "0x4C7DA2: %d", v3d_tgt_class_of(0x4C7DA2u));
    CHECK(v3d_tgt_class_of(0x4C7DC1u) == V3D_TGT_OBJECT, "0x4C7DC1: %d", v3d_tgt_class_of(0x4C7DC1u));
    CHECK(v3d_tgt_class_of(0x4C7DF9u) == V3D_TGT_PLACE, "0x4C7DF9: %d", v3d_tgt_class_of(0x4C7DF9u));
    /* a table as the game could hold it: each type its own class */
    const uint32_t dest[V3D_TGT_KINDS] = { 0x4C7DF9u, 0x4C7D0Au, 0x4C7D60u, 0x4C7DA2u, 0x4C7DC1u, 0x4C7DF9u, 0x4C7E00u };
    int cls[V3D_TGT_KINDS];
    v3d_tgt_classes(dest, 1, cls);
    const int want[V3D_TGT_KINDS] = { V3D_TGT_PLACE, V3D_TGT_PERSON, V3D_TGT_SPRITE, V3D_TGT_CAR, V3D_TGT_OBJECT, V3D_TGT_PLACE,
                                      V3D_TGT_UNKNOWN };
    for (int k = 0; k < V3D_TGT_KINDS; k++) CHECK(cls[k] == want[k], "entry %d: %d, want %d", k, cls[k], want[k]);
    for (uint32_t k = 1; k <= 6; k++) CHECK(v3d_tgt_class(cls, k) == want[k], "type %u: %d, want %d", k, v3d_tgt_class(cls, k), want[k]);
}

static void test_class_unknown(void) {
    CHECK(v3d_tgt_class_of(0x4C7E00u) == V3D_TGT_UNKNOWN, "0x4C7E00: %d", v3d_tgt_class_of(0x4C7E00u));
    CHECK(v3d_tgt_class_of(0) == V3D_TGT_UNKNOWN, "0: %d", v3d_tgt_class_of(0));
    int cls[V3D_TGT_KINDS];
    for (int k = 0; k < V3D_TGT_KINDS; k++) cls[k] = V3D_TGT_PLACE;   /* even where the table says a place */
    CHECK(v3d_tgt_class(cls, 0) == V3D_TGT_UNKNOWN, "type 0 (empty): %d", v3d_tgt_class(cls, 0));
    CHECK(v3d_tgt_class(cls, 7) == V3D_TGT_UNKNOWN, "type 7 (past the table): %d", v3d_tgt_class(cls, 7));
    CHECK(v3d_tgt_class(cls, 0xFFFFFFFFu) == V3D_TGT_UNKNOWN, "type ~0: %d", v3d_tgt_class(cls, 0xFFFFFFFFu));
    CHECK(v3d_tgt_class(cls, 6) == V3D_TGT_PLACE, "type 6, the table's last: %d", v3d_tgt_class(cls, 6));
}

static void test_classes_unreadable(void) {
    const uint32_t dest[V3D_TGT_KINDS] = { 0x4C7DF9u, 0x4C7D0Au, 0x4C7D60u, 0x4C7DA2u, 0x4C7DC1u, 0x4C7DF9u, 0x4C7D0Au };
    int cls[V3D_TGT_KINDS];
    for (int k = 0; k < V3D_TGT_KINDS; k++) cls[k] = -1;
    v3d_tgt_classes(dest, 0, cls);
    for (int k = 0; k < V3D_TGT_KINDS; k++) CHECK(cls[k] == V3D_TGT_UNKNOWN, "entry %d unread: %d", k, cls[k]);
}

static void test_class_names(void) {
    const char *want[] = { "unknown", "person", "ped or sprite", "car", "object", "place" };
    for (int c = V3D_TGT_UNKNOWN; c <= V3D_TGT_PLACE; c++) {
        const char *n = v3d_tgt_class_name(c);
        CHECK(n && *n, "class %d has no name", c);
        CHECK(n && !strcmp(n, want[c]), "class %d: \"%s\", want \"%s\"", c, n ? n : "(null)", want[c]);
    }
    CHECK(!strcmp(v3d_tgt_class_name(99), "unknown"), "class 99: %s", v3d_tgt_class_name(99));
    CHECK(!strcmp(v3d_tgt_class_name(-1), "unknown"), "class -1: %s", v3d_tgt_class_name(-1));
}

int main(void) {
    test_class_known();
    test_class_unknown();
    test_classes_unreadable();
    test_class_names();
    if (fails) { fprintf(stderr, "gta2_view3d_marks: %d failed\n", fails); return 1; }
    printf("gta2_view3d_marks: ok\n");
    return 0;
}
