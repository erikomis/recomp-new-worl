/*
 * gta2_view3d_marks.h - GTA2 in 3D: the GTA III markers and radar, pure C.
 * No Metal and no guest memory: gta2_view3d.m reads the game and hands the
 * numbers to these functions; the unit test hands them its own.
 *
 * This part: the class of each arrow target type, read from the game.
 * sub_004C7CF0 refreshes a target's place each tick: it checks the type
 * ([t+0x10]) is at most 6 and jumps through a table of 7 code addresses at
 * 0x4C7E24 (src/recomp/gen_gta2/recomp_0021.c, 0x004C7D03:
 * MEM32(eax * 4 + 0x4C7E24)). The lift knows five destinations; which one a
 * destination is says what the target is:
 *   0x4C7D0A  [t+0xC] through sub_00461DB0, then the ped's +0x2C4: a person;
 *   0x4C7D60  [t+0] through sub_00433B40, its own place: a ped or a sprite
 *             (never a place: it moves);
 *   0x4C7DA2  [t+4] through sub_004215B0, then the car's sprite +0x50: a car;
 *   0x4C7DC1  [t+8] through sub_004828B0, then the object's sprite: an object;
 *   0x4C7DF9  nothing (the switch's end): the coordinates kept, a place.
 * Any other address is unknown. No type number is written in the code: the
 * table is read once a level and classed here.
 */
#ifndef GTA2_VIEW3D_MARKS_H
#define GTA2_VIEW3D_MARKS_H

#include <stdint.h>

enum { V3D_TGT_UNKNOWN, V3D_TGT_PERSON, V3D_TGT_SPRITE, V3D_TGT_CAR, V3D_TGT_OBJECT, V3D_TGT_PLACE };
#define V3D_TGT_KINDS 7                              /* the table's entries: types 0..6 */
#define V3D_TGT_TABLE_VA 0x004C7E24u                 /* sub_004C7CF0's jump table */

/* The class of one destination of the table. */
int v3d_tgt_class_of(uint32_t dest);
/* The class of each type from the table's 7 destinations; ok 0 (the table
 * could not be read): every type unknown. */
void v3d_tgt_classes(const uint32_t dest[V3D_TGT_KINDS], int ok, int out[V3D_TGT_KINDS]);
/* The class of a target of this type: 0 (empty) and anything over 6 unknown. */
int v3d_tgt_class(const int cls[V3D_TGT_KINDS], uint32_t kind);
/* "person", "ped or sprite", "car", "object", "place" or "unknown". */
const char *v3d_tgt_class_name(int cls);

#endif
