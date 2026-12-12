/*
 * gta2_view3d_carlight.h - GTA2's car lights on the GTA III models in GTA2's 3D view: which of the car's delta bits
 * (car+8, the mask GTA2's 2D draws over the car, gta2_hd.c) are lit lamps, and where a lamp sits on the model.
 *
 * The bits are the traced ones (.superpowers/sdd/cardetail-research/trace-findings.md, cardetail Task 1, and the
 * spec's corrected table, ruling CD1):
 *  - 6 / 23 the headlight left / right, on every model, the pop-up one too (sub_00425590 sets them, sub_00425650
 *    clears them; a pop-up model, CARI +0x0D & 2, tester 0x0041FF10, steps 11..14 -> 6 and 28..31 -> 23 in
 *    sub_00423C30: those are the lamp rising, not lit, and on any other model the doors 2 and 3 frames);
 *  - 5 / 22 the brake light left / right (sub_004213D0 sets, sub_00421430 clears);
 *  - 15 / 16 the roof: 16 the siren's phase B; 15 the siren's phase A, the roof lights with the headlights (CARI
 *    +0x0C & 4, tester 0x0041FEC0), the for-hire light (+0x0C & 0x20, sub_00423B50) or a roof decal (+0x0C & 0x40,
 *    set once at the car's creation, 0x00426C1C..0x00426C32: model 67's dish, no light);
 *  - 17 / 18 the rear emergency light right / left (0x004229E0, 0x00422920).
 * A lamp broken by a dent is a bit the game cleared: the mask is the truth, nothing is kept between frames.
 *
 * Unmirrored deltas (bits under 22) are the car's left, GTA III's -x; GTA III gives each lamp dummy for one side and
 * mirrors it across x. Pure C, tested (tests/gta2_view3d_carlight_test.c). Only what is drawn changes.
 */
#ifndef GTA2_VIEW3D_CARLIGHT_H
#define GTA2_VIEW3D_CARLIGHT_H

#include <stdint.h>
#include "gta2_cars3d.h"

enum { V3D_CL_HEAD_L, V3D_CL_HEAD_R, V3D_CL_BRAKE_L, V3D_CL_BRAKE_R, V3D_CL_ROOF_A, V3D_CL_ROOF_B, V3D_CL_REAR_R,
       V3D_CL_REAR_L, V3D_CL_N };

/* How the headlight and brake-light coronas are drawn (gta2_view3d_cars.m), GTA III's "corona" texture at the lamp's
 * point, intensity gta2_view3d_corona_bright() (weak by day, strong in the dark: the owner's decision 1) times the
 * car's fade. Starting values, to be set by eye against GTA III captures in the plan's Task 7:
 *  - HEAD_RGB: white, the spec's colour for a headlight (GTA III's head coronas are a near-white glow);
 *  - BRAKE_RGB: red, the spec's colour for a brake light;
 *  - HEAD_SIZE: the corona's half side in blocks: about half a GTA III unit at the cars' fit (some 0.2 blocks a unit),
 *    a glow a little wider than the lamp, as GTA III's reads beside the car body;
 *  - BRAKE_SIZE: a little smaller, the tail lamps being smaller than the headlights on GTA III's models;
 *  - BRAKE_GAIN: the brake's intensity over the head's: a red corona adds one channel of three, so at the head's
 *    intensity it reads fainter than GTA III's brake, which is the stronger of its rear coronas. */
#define V3D_CL_HEAD_RGB { 1.0f, 1.0f, 1.0f }
#define V3D_CL_BRAKE_RGB { 1.0f, 0.0f, 0.0f }
#define V3D_CL_HEAD_SIZE 0.10f
#define V3D_CL_BRAKE_SIZE 0.08f
#define V3D_CL_BRAKE_GAIN 1.5f

/* The car's lit lamps, a mask of 1u << V3D_CL_*, from its delta mask: HEAD_L/R bits 6/23, BRAKE_L/R 5/22, ROOF_A/B
 * 15/16, REAR_R/L 17/18. A pop-up model's lit lamp is 6/23 as every model's (the trace, CD1), so no pop-up flag is
 * taken: 11..14/28..31 are never a light, rising lamp or door frame. model: the car's key when it is under 256 (its
 * GTA2 model), else -1; a model of V3D_CARLIGHT_NOT_LIGHT[] never has those of its ROOF and REAR bits lit that are no
 * light (v3d_carlight_not_light), which the caller counts as "not a light". */
uint32_t v3d_carlight_lit(uint32_t deltas, int model);

/* The V3D_CARLIGHT_NOT_LIGHT[] entry of model, a mask of 1u << V3D_CL_* (0 for any other model or -1): model 19's
 * 11..20 are a display (its creation leaves it out of the decal rule, 0x004217D0; the script command 0x0047D1E0
 * writes them), so all its ROOF and REAR; model 67's 15 is its roof decal (the TV van's dish, 340 pixels of delta 15;
 * the trace's one decal model in wil), so its ROOF_A; its 16, the siren's phase B, stays a light. */
uint32_t v3d_carlight_not_light(int model);

/* 1 and out, the model-space point of a HEAD_* or BRAKE_* lamp; 0 (out untouched) for any other light or when the
 * model lacks the dummy. HEAD uses the model's "headlights", BRAKE its "taillights"; the left is x = -|x|, the right
 * +|x|. flip: the table entry turns the model half a turn, so the car's front lamps are the model's taillights, its
 * brake lights the model's headlights, and its left the model's +x. */
int v3d_carlight_point(const g3c_model_t *m, int light, int flip, float out[3]);

/* A HEAD_* or BRAKE_* lamp's corona intensity: bright (the frame's corona brightness, gta2_view3d_corona_bright())
 * times alpha (the car's fade), times V3D_CL_BRAKE_GAIN for a brake. 0 when that is not above 0 (a car faded out at the
 * view's edge, alpha 0; a dark frame; NaN) or for any other light: the caller then queues and counts no corona. */
float v3d_carlight_intensity(int light, float bright, float alpha);

#endif
