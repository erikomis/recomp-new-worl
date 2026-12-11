/*
 * gta2_view3d_peds.h - GTA2 in 3D: the people drawn with the user's own GTA
 * III ped models and animations (the cache tools/gta3_xbox_peds.py writes
 * from their GTA III Xbox disc, read by gta2_peds3d.c), in place of the
 * upright sprites of mode A.
 *
 * The option is F10's "3D people" and gta2-macos.ini's [game]
 * peds3d=gta3|sprites (default gta3) with [game] peds3d_dir=PATH (default
 * gta3-peds/ beside the ini; a relative path is taken from the ini's folder);
 * gta_menu.c owns them. The table GTA2 ped -> GTA III model
 * (gta2-gta3-peds.txt) and the animation groups (gta3-ped-animgroups.txt) are
 * read from that folder if it has them, else beside the ini (CMake copies
 * both from config/ there).
 *
 * Stage 1 of the spec (2026-12-10-gta2-3d-peds-gta3-design.md): a ped is a
 * model only while it walks, runs or stands (V3D_PED_GATE), is not hidden and
 * not in a car, and the table gives it a model; the clip (idle, walk, run)
 * comes from its speed over the ground, measured between the game's ticks.
 * Any other ped keeps its sprite, counted by state in the 5 s line. With the
 * option off, no folder or a broken one, every ped is the sprite and
 * "[3d] peds: ..." says why once.
 *
 * Only what is drawn changes: the game's memory is read, never written.
 */
#ifndef GTA2_VIEW3D_PEDS_H
#define GTA2_VIEW3D_PEDS_H

#include <stdint.h>

/* The animation states ([owner+0x6C], 0..21: the jump table at 0x004992BC of
 * the picker sub_00497DF0) a ped may be drawn as a GTA III model in: walk,
 * run and stand, each confirmed with GTA2_3D_CHECK=peds (Task 3: wil, ste,
 * bil, walking, driving, shooting with the police after the player) against
 * its speed and the frames sub_00497DF0 picks for it:
 *  - 0 walk: frames 0..7 (0x25.. with a weapon); 0.47 blocks/s (1/64 block a
 *    tick), some 0.94; upright, legs apart, in the ped sheet.
 *  - 1 run: frames 8..15 (0x2D.. with a weapon); 1.875 blocks/s (1/16 block a
 *    tick), cops after the player 1.4..1.9; also 0 against a wall.
 *  - 2 stand: frames 0x35..0x38, 0x8B with a weapon (ped+0x21C & 0x800); still.
 * Out: 3 (never seen), 4 (frames 0x73..0x82: aiming and shooting, upright but
 * an attack: GTA III's idle would be the wrong pose; the player is a sprite
 * while firing, a stage-1 limit), 5 and 6 (punching, getting into a car), 7,
 * 8 and 9 (thrown, getting out), 10..16 (falling, lying 0x48, getting up), 17
 * and 18, 19..21 (dead, 0x9B..0x9D). A state outside 0..21 is out too. */
#define V3D_PED_STATES 22
static inline int v3d_ped_gate(int state) {
    static const uint8_t gate[V3D_PED_STATES] = { 1, 1, 1 };
    return state >= 0 && state < V3D_PED_STATES && gate[state];
}

/* A person's size: GTA III units to blocks, one scale for everyone, so that
 * people and cars keep GTA III's proportion. The median of the GTA III car
 * models' fit (g3c_fit's uniform scale, blocks a GTA III unit, the table's
 * scale applied) over the 31 models drawn in wil, ste and bil with
 * GTA2_3D_CHECK=peds (Task 3): 0.139 (yankee) to 0.268 (mule), mean 0.190,
 * median 0.1888 (mafia). A GTA III person (1.8 units) is 0.34 blocks. */
#define V3D_PED_BLOCKS_PER_UNIT 0.1888f

/* The clip from the speed over the ground (blocks/s, eased between ticks):
 * idle under V3D_PED_WALK_MIN, walk under V3D_PED_RUN_MIN, else run. Task 3
 * measured walkers at 0.47 blocks/s (1/64 block a tick; 0.94 in 15% of
 * ticks) and runners at 1.875 (1/16 block a tick; cops 1.4..1.9), standing
 * peds at 0 (98% of their ticks): the thresholds sit between. Going down a
 * clip waits until the speed is V3D_PED_HYST under its threshold. */
#define V3D_PED_WALK_MIN 0.25f
#define V3D_PED_RUN_MIN 1.2f
#define V3D_PED_HYST 0.15f

/* A ped as mode A captured it this frame. */
typedef struct {
    uint32_t ped;            /* the ped (guest pointer, [[sprite+8]+0x7C]); its animation is keyed by it */
    int remap, set;          /* its clothes' remap (byte ped+0x244, 255 none) and sprite set (ped+0x26C: 0 civilian,
                                1 player and gangs, 2 police): the table's key */
    int is_player;           /* the ped at player+0x2C4 */
    int state;               /* its animation state [owner+0x6C] */
    uint32_t flags;          /* ped+0x21C: 0x2000000 hidden, 0x1000000 burning, 0x800 armed */
    int in_car;              /* ped+0x16C is not 0 */
    float pos[3];            /* where it is drawn (blocks): the sprite's place, which --fps blends between ticks */
    float tick_pos[3];       /* ped+0x1AC..0x1B4, the place of the last tick: its speed is measured on it */
    float heading;           /* radians, 0 north, clockwise (the sprite's own angle, blended by --fps; v3d_heading_of_ang16) */
    float shade[3];          /* the game's light of its sprite (the vertex colour) */
    float alpha;             /* 1, or less while it fades out at the view's edge */
    /* Stage 2 (ped_read and ped_stage2 in gta2_view3d.m; peds2.md 1.1, 1.3, 4). All checked reads, nothing written;
     * with ped 0 none of these is read (-1s, car 0). */
    int frame, ticks, per;   /* the Char's bytes +0x68 (the frame in the cycle), +0x70 (the ticks into it) and +0x71 (the
                                ticks a frame lasts), as sub_00497DF0 reads them (compared at 0x00499061); -1 unread */
    int event, sub;          /* the Char's +0x0C and +0x10; -1 unread */
    uint32_t car;            /* the car whose door it works: ped+0x154; when that is 0 and the state is 6, 7 or 9, the
                                frame's car sprite whose door user car+0x14+16i is this ped (a cop's jack); 0 none */
    int door;                /* that door's GTA2 index: the byte ped+0x24C, or the i above; -1 none */
    int pst, psub;           /* ped+0x278 and ped+0x27C; -1 unread */
    int hp;                  /* the word ped+0x216 (signed); -1 unread */
    int w238, w240;          /* ped+0x238, ped+0x240; -1 unread */
    int weapon;              /* the type [w+0x1C] of the weapon sub_00434D70 would give, read without calling it (it writes):
                                -1 none, -2 in a car (the car's own), -3 not readable */
    float car_pos[3];        /* car's place (blocks), from its sprite [car+0x50]+0x14 (Q14), as place_of_sprite reads it,
                                at the ped's own z (ped+0x1B4) */
    float car_heading;       /* ...and heading, the word [car+0x50]+0x00 through v3d_heading_of_ang16 */
    int car_ok;              /* 1: car_pos and car_heading were read */
    int8_t door_rx, door_ry; /* the door's point in the car's CARI list (sub_004BF210; px: +rx the car's left, +ry its nose) */
    int door_pt_ok;          /* 1: the list has that door */
} v3d_ped_t;

/* A ped seated in a car (ped+0x16C, its Char freed), for the seated draw: the driver (car+0x54) or a passenger (a
 * pool ped with +0x16C the car that is not its driver; seated_of_car in gta2_view3d.m). */
typedef struct {
    uint32_t ped, car, key;  /* key: its animation slot's, g3pc_seated_key (a shared driver keyed by the car) */
    int remap, set, is_player;   /* as v3d_ped_t's */
    int seat, pref_door;     /* the seat it takes (G3PC_SEAT_*), and its door byte ped+0x24C as the preference */
    float shade[3], alpha;   /* the car's light and fade */
} v3d_seated_t;

void gta2_view3d_peds_start(void);      /* gta2_main.c, before the game runs: the cache read if "3D people" says gta3 */
void gta2_view3d_peds_exit(void);       /* gta2_main.c's exit (any thread), as gta2_view3d_cars_exit */

#ifdef __OBJC__
#import <Metal/Metal.h>
/* Once a pass, before its people: the option followed (the cache read or
 * freed here, on the drawing thread), the frame's uniforms (U), the game's
 * time (s, standing while paused), its world tick (unwrapped, never going
 * back) and reset 1 when the level or the view began anew (the animation
 * pool emptied). 1: models may be drawn. */
int gta2_view3d_peds_frame(id<MTLRenderCommandEncoder> enc, const void *u, size_t ulen, double game_t, uint64_t tick, int reset);
/* 1: drawn with its model; 0: the caller draws the sprite (the reason counted). */
int gta2_view3d_peds_draw(id<MTLRenderCommandEncoder> enc, const v3d_ped_t *p);
void gta2_view3d_peds_end(void);        /* the 5 s line */
#endif

#endif
