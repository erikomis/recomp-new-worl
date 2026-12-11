/*
 * gta2_view3d_props.h - GTA2 in 3D (mode B): the street props drawn with the
 * user's own GTA III models (the cache tools/gta3_xbox_props.py writes from
 * their GTA III Xbox disc, read by gta2_props3d.c) in place of the map's lamp
 * tiles.
 *
 * The option is F10's "3D objects" and gta2-macos.ini's [game]
 * props3d=gta3|tiles (default gta3) with [game] props3d_dir=PATH (default
 * gta3-props/ beside the ini; a relative path is taken from the ini's folder);
 * gta_menu.c owns them. The table GTA2 tile -> GTA III model is
 * gta2-gta3-props.txt in that folder if it has one, else beside the ini (CMake
 * copies config/gta2-gta3-props.txt there). With the option off, no folder, a
 * broken folder, a style the table does not know or a GPU failure, the map's
 * tiles are drawn as before, and "[3d] props: ..." says why once.
 *
 * Only what is drawn changes: the game's memory is read, never written, and
 * the props have no collision.
 */
#ifndef GTA2_VIEW3D_PROPS_H
#define GTA2_VIEW3D_PROPS_H

#include <stddef.h>
#include <stdint.h>
#include "gta2_view3d_map.h"

void gta2_view3d_props_start(void);     /* gta2_main.c, before the game runs: the cache read if 3D is on and "3D objects" says gta3 */
void gta2_view3d_props_stop(void);      /* gta2_main.c's exit (any thread): everything freed on the drawing thread, else left to _exit */

/* gta2_view3d.m's map_update, at each draw, before the map's chunks are made:
 * the option followed (the cache read or freed here), and the props placed on
 * m anew when anew says so (2 a new map or level, 1 a chunk of it changed) or
 * the option or the cache changed. dirty[ci] is set for every chunk whose
 * hidden faces that changed, so that the caller makes it again; returns how
 * many it set. m NULL: nothing placed (the map is gone). */
int gta2_view3d_props_map(const v3d_dmap_t *m, int anew, uint8_t dirty[V3D_NCHUNK]);
/* chunk_build's face skip for v3d_chunk_faces_skip: the callback (NULL when nothing is hidden) and its context. */
typedef int (*v3d_face_skip_fn)(void *ctx, int x, int y, int z, int kind);
v3d_face_skip_fn gta2_view3d_props_skip(void **ctx);

/* A loose object as its sprite shows it this frame (stage 3: Task 9 fills and draws it). */
typedef struct {
    uint32_t obj;            /* the object (guest pointer, [sprite+8]) */
    int model;               /* its GTA2 model, [obj+0x18] */
    float pos[3];            /* the sprite's place (blocks): the foot */
    float heading;           /* the sprite's heading */
    float fall;              /* 0..1 of a fall, for a falling pose */
    float shade[3];          /* the game's light of the sprite */
    float alpha;             /* 1, or less while it fades out at the view's edge */
} v3d_obj_t;

#ifdef __OBJC__
#import <Metal/Metal.h>
/* After the city's faces, in the same encoder: the placed props within far
 * blocks of the eye (the view's fog end), one instanced draw per model,
 * atomic and material, the see-through materials blended after the solid
 * ones. u is the city's U (ulen bytes; its eye, fog, lid light levels and
 * tint are the props' too). The encoder's pipeline, depth state, cull mode,
 * buffers 0-3, fragment buffers 0-1, texture 0 and sampler 0 are then the
 * props', for the caller to set again. */
void gta2_view3d_props_draw(id<MTLRenderCommandEncoder> e, const float eye[3], const void *u, size_t ulen, float far);
/* A loose object drawn with its GTA III model: 1 drawn (the caller leaves its
 * card out), 0 the card stays. Until stage 3 (Task 9) it always returns 0. */
int gta2_view3d_props_object(id<MTLRenderCommandEncoder> e, const v3d_obj_t *o);
#endif

#endif
