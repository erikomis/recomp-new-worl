/*
 * gta2_view3d_fx.h - GTA2 in 3D: smoke, fire and explosions drawn with GTA
 * III's particle textures (the ones tools/gta3_xbox_cars.py keeps from the
 * user's own disc, in the cars' cache v2), in place of the game's sprites.
 *
 * The option is F10's "3D effects" and gta2-macos.ini's [game]
 * fx3d=gta3|sprites (default gta3); gta_menu.c owns it. With it off, the
 * cache closed or a v1 one (no particle textures), every sprite is drawn as
 * before, and "[3d] fx: ..." says why once.
 *
 * What is taken (gta2_fx3d.h classifies): a type-8 sprite whose frame less
 * BASE is smoke, fire, an explosion's fireball or its ring, and the flames
 * code object 0xC5 puts on a burning ped. Each is one camera-facing quad at
 * the sprite's place, its size the game's (the corners it puts the image on),
 * its texture and fade by its phase. Plus the engine particles of a smoking,
 * burning or (once its wreck's fire is lit) wrecked GTA III car, from the
 * fixed pool of gta2_fx3d.h. Fire and explosions add light (SRCALPHA, ONE),
 * smoke is see-through (SRCALPHA, INVSRCALPHA); all are drawn far to near
 * among the game's blended sprites, depth tested, not written.
 *
 * Only what is drawn changes: the game's memory is read, never written.
 */
#ifndef GTA2_VIEW3D_FX_H
#define GTA2_VIEW3D_FX_H

#include <stdint.h>

/* A sprite the effects may take, as gta2_view3d.m captured it. */
typedef struct {
    int rel;                 /* a type-8 sprite's frame less BASE, -1 none */
    int flame;               /* 0, else 1 + its frame within code object 0xC5's (a burning ped's flames) */
    float pos[3];            /* its place (blocks): the quad's bottom middle */
    float w, h;              /* its size as the game draws it: the corners' sides (blocks), 0 unknown */
    float px_w, px_h;        /* its image's size (pixels), when the corners give none */
    float shade[3];          /* the game's light of it, before the fade */
    float fade;              /* the view's edge fade, 0..1 */
    float d;                 /* its distance from the eye: its place among the blended sprites */
} v3d_fx_sprite_t;

void gta2_view3d_fx_exit(void);          /* gta2_main.c's exit, as gta2_view3d_cars_exit */

#ifdef __OBJC__
#import <Metal/Metal.h>
/* Once a pass, after gta2_view3d_cars_frame (which keeps the cache open) and
 * before the cars are drawn: the option followed, the frame's uniforms (U),
 * its view matrix (the camera's right and up), the level's time (s, the
 * game's: it stands while the game is paused) and reset 1 when the level or
 * the view began anew (the pool emptied). 1: the effects are drawn this frame. */
int gta2_view3d_fx_frame(id<MTLRenderCommandEncoder> enc, const void *u, size_t ulen, const float view[16], float level_t, int reset);
/* 1: the sprite is the effects' (queued; the caller does not draw it); 0: drawn as before. */
int gta2_view3d_fx_sprite(const v3d_fx_sprite_t *s);
/* Called by the cars' draw for a GTA III car (state G3C_*, its engine point in the world): its
 * engine particles for this frame, at g3fx_emit_rate. The caller leaves out what GTA2 has no fire
 * for (a wreck before its fire is lit). */
void gta2_view3d_fx_engine(uint32_t car, int state, const float pos[3]);
/* The queued quads farther than d, far first, not drawn before: before each of the caller's
 * blended sprites (as gta2_view3d_cars_glass). Returns how many it drew: the encoder's pipeline,
 * depth state, buffers 0-1, texture 0 and sampler 0 are then the effects', for the caller to set again. */
int gta2_view3d_fx_draw(id<MTLRenderCommandEncoder> enc, float d);
void gta2_view3d_fx_end(id<MTLRenderCommandEncoder> enc);   /* the rest (nearest), the 5 s line */
#endif

#endif
