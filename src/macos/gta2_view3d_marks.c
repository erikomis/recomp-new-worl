/* gta2_view3d_marks.c: the GTA III markers and radar for GTA2 in 3D, pure C. See the header. */
#include "gta2_view3d_marks.h"

/* sub_004C7CF0's case labels (recomp_0021.c, L_004C7D0A .. L_004C7DF9). */
int v3d_tgt_class_of(uint32_t dest) {
    switch (dest) {
    case 0x004C7D0Au: return V3D_TGT_PERSON;         /* [t+0xC], sub_00461DB0, the ped's +0x2C4 */
    case 0x004C7D60u: return V3D_TGT_SPRITE;         /* [t+0], sub_00433B40, its own place: moves, never a place */
    case 0x004C7DA2u: return V3D_TGT_CAR;            /* [t+4], sub_004215B0, the car's sprite +0x50 */
    case 0x004C7DC1u: return V3D_TGT_OBJECT;         /* [t+8], sub_004828B0, the object's sprite */
    case 0x004C7DF9u: return V3D_TGT_PLACE;          /* the switch's end: the coordinates kept */
    default: return V3D_TGT_UNKNOWN;
    }
}

void v3d_tgt_classes(const uint32_t dest[V3D_TGT_KINDS], int ok, int out[V3D_TGT_KINDS]) {
    for (int k = 0; k < V3D_TGT_KINDS; k++) out[k] = ok ? v3d_tgt_class_of(dest[k]) : V3D_TGT_UNKNOWN;
}

int v3d_tgt_class(const int cls[V3D_TGT_KINDS], uint32_t kind) {
    return kind >= 1 && kind < V3D_TGT_KINDS ? cls[kind] : V3D_TGT_UNKNOWN;   /* 0: the target empty */
}

const char *v3d_tgt_class_name(int cls) {
    switch (cls) {
    case V3D_TGT_PERSON: return "person";
    case V3D_TGT_SPRITE: return "ped or sprite";
    case V3D_TGT_CAR: return "car";
    case V3D_TGT_OBJECT: return "object";
    case V3D_TGT_PLACE: return "place";
    default: return "unknown";
    }
}
