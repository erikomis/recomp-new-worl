/*
 * gta2_view3d_radar.h - GTA2 in 3D: GTA III's radar, pure C. No Metal and no
 * guest memory: gta2_view3d.m draws and the unit test checks the numbers.
 *
 * The radar's map (spec stage 4) is GTA2's own city seen from above: the
 * chunks' meshes the 3D view already has, drawn straight down into a
 * V3D_RADAR_TEX square texture, V3D_RADAR_PX_PER_BLOCK pixels a block, so
 * each 16x16-block chunk is one V3D_RADAR_SQUARE square (chunk ci at column
 * ci % 16, row ci / 16). Depth tested with Less, the highest lid of each
 * column wins; the walls stand edge-on and do not show. A chunk made again
 * (its hash changed, a garage door, say) has only its square drawn again; a
 * new map has every square drawn before the map is shown (v3d_radar_dirty_t).
 *
 * Units are blocks, x east, y south (north is lower y), z up 0..8, as the
 * map's. Clip space is Metal's (x right, y up, z 0..1); the matrices are
 * column-major, m[col * 4 + row].
 */
#ifndef GTA2_VIEW3D_RADAR_H
#define GTA2_VIEW3D_RADAR_H

#include <stdint.h>

#include "gta2_view3d_map.h"                         /* V3D_NCHUNK */

#define V3D_RADAR_TEX 2048                           /* the map texture's side, pixels (with its mip levels) */
#define V3D_RADAR_PX_PER_BLOCK 8
#define V3D_RADAR_SQUARE 128                         /* a chunk's square: 16 blocks of 8 pixels */

/* Chunk ci's top-down orthographic matrix: its blocks x 16*cx..16*cx+16 and y 16*cy..16*cy+16 fill clip x and y
 * -1..1, the map's north (lower y) at clip y +1; depth 0 at z 8 to 1 at z 0, so the higher lid wins with Less. */
void v3d_radar_chunk_matrix(int ci, float vp[16]);
/* Chunk ci's square in the map texture: x0, y0, w, h = cx * 128, cy * 128, 128, 128. */
void v3d_radar_square(int ci, int px[4]);

/* The squares still to draw. ready: the map is whole (every square drawn since the last v3d_radar_dirty_all); until
 * then the map is not shown. Begin with v3d_radar_dirty_all. */
typedef struct { uint8_t dirty[V3D_NCHUNK]; int ndirty, ready; } v3d_radar_dirty_t;
/* A new map (another level, or the map texture made anew): every square dirty, ready 0. */
void v3d_radar_dirty_all(v3d_radar_dirty_t *d);
/* Chunk ci made again: its square dirty (ready unchanged). A ci out of 0..V3D_NCHUNK-1 is ignored. */
void v3d_radar_dirty_mark(v3d_radar_dirty_t *d, int ci);
/* Takes up to max dirty squares into out[] in index order, clean once taken; returns how many. ready becomes 1 when
 * none is left. */
int v3d_radar_dirty_take(v3d_radar_dirty_t *d, int max, int out[]);

#endif
