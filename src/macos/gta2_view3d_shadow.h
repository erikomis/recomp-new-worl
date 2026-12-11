/*
 * gta2_view3d_shadow.h - GTA2 in 3D: GTA III's blob shadows (shad_car, shad_ped of its
 * models/particle.txd, kept in the cars' cache by tools/gta3_xbox_cars.py) under the cars and
 * the people drawn with GTA III models, in place of the old dark rectangle.
 *
 * They follow F10's "3D effects" ([game] fx3d=gta3). A car drawn as a box, a ped that is a
 * sprite, fx3d=sprites or a cache without the two textures keep what they had. The cache
 * without them logs "[3d] cars: convert again for GTA III shadows" once.
 *
 * Placing (as GTA III's CShadows does for a car): the quad is the car's model box turned with
 * the car, straight under it (no sun offset), strength 150/255 times the texture's alpha (the
 * midday Shdw of GTA III's timecyc.dat; GTA2 has no clock). A person's is a square under the
 * feet, also straight down (the owner's decision). Each corner is put on the map's ground
 * at its own x, y (v3d_ground_z), so the quad follows a ramp and a kerb; with no ground within
 * two levels below the car there is no shadow (a car in the air has its shadow on the ground
 * under it, or none).
 *
 * Only what is drawn changes: the game's memory is read, never written.
 */
#ifndef GTA2_VIEW3D_SHADOW_H
#define GTA2_VIEW3D_SHADOW_H

#include "gta2_view3d_map.h"

/* GTA III's Shdw at midday, 150 of 255 (data/timecyc.dat, SUNNY), times the texture's alpha. */
#define V3D_SHADOW_STRENGTH (150.0f / 255.0f)
/* A shadow lies this far (blocks) above the ground so that the ground does not cut it. */
#define V3D_SHADOW_LIFT 0.01f
/* A car's half sizes are its model box's (the box times the fit scale) plus this, blocks. Measured
 * on shad_car (the disc's, 32x32): its alpha is at least half of its peak from texel 1 to 29 of 32
 * across and from 1 to 28 down, 0.89 of the quad. The quad is therefore the body's half size over
 * 0.89 (+0.03 block on a car half a block wide) plus 0.04 block of the soft rim that shows around
 * the body, as GTA III's does: 0.07. */
#define V3D_SHADOW_CAR_MARGIN 0.07f
/* A person's shadow is a square of this side, blocks, centred under the feet. Measured: the 79 ped
 * models of the user's cache are 0.33 to 0.53 (median 0.41) GTA III units deep and 0.59 to 0.99
 * (median 0.73) wide in the bind pose (arms out); 0.73 units at 0.1888 blocks a unit
 * (V3D_PED_BLOCKS_PER_UNIT) is 0.138 block. shad_ped's alpha is at least half of its peak from
 * texel 4 to 26 of 32, 0.7 of the quad, so the quad is 0.138 / 0.7 = 0.197: 0.20. */
#define V3D_SHADOW_PED 0.20f

/* The four corners of a shadow, counter-clockwise seen from above (x east, y south: the screen's
 * order is front-left, rear-left, rear-right, front-right), of the rectangle at (cx, cy) turned
 * to heading (radians, 0 north, clockwise: v3d_car_yaw) with half sizes half_len along the heading
 * and half_wid across. Each corner is at the ground of the map m at its own x, y near z
 * (v3d_ground_z) plus V3D_SHADOW_LIFT. 0, or -1 if a corner has no ground (out is then
 * unspecified). */
int v3d_shadow_quad(const v3d_dmap_t *m, float cx, float cy, float z, float heading, float half_len, float half_wid,
                    float out[4][3]);

#ifdef __OBJC__
#import <Metal/Metal.h>
/* Once a pass, after gta2_view3d_cars_frame: the option and the cache's two textures looked for
 * (said once if they are not there), the frame's uniforms (U), the map. 1: shadows are drawn this
 * frame, and the old rectangle of a car drawn as a model stays out; 0: nothing here. */
int gta2_view3d_shadow_frame(id<MTLRenderCommandEncoder> enc, const void *u, size_t ulen, const v3d_dmap_t *map);
/* A car's (its centre, z, heading and half sizes as v3d_shadow_quad takes them, minus the margin;
 * alpha its fade) or a person's (its feet, its heading), queued for gta2_view3d_shadow_flush. */
void gta2_view3d_shadow_car(float cx, float cy, float z, float heading, float half_len, float half_wid, float alpha);
void gta2_view3d_shadow_ped(const float feet[3], float heading, float alpha);
/* Draws what is queued, depth tested and not written (under the models' pixels the depth test
 * hides them). The encoder's pipeline, depth state and buffers are then these: the caller sets its own. */
void gta2_view3d_shadow_flush(id<MTLRenderCommandEncoder> enc);
void gta2_view3d_shadow_exit(void);   /* the drawing thread's: the GPU objects released */
#endif

#endif
