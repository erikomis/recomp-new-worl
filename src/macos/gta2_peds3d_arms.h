/* GTA III people for GTA2's 3D view, combat (peds2 Part C): the weapon in a ped's hand, the punches and the throws, as
 * pure rules over what the game says of the ped. Pure C: no game data, no drawing, no allocation.
 *
 * The weapon table maps a GTA2 weapon type (ped+0x... the weapon in use; the trace's numbers) to a GTA III weapon model
 * (an exact default.ide name, looked up with g3c_weapon in the cars cache), the upper-body clip of data/weapon.dat and
 * the armed locomotion set. g3pa_action turns (state, frame, ticks, flags, weapon) into what to draw: the base
 * clip or the set's locomotion, the upper clip, the phase of each, and the model in the hand. */
#ifndef GTA2_PEDS3D_ARMS_H
#define GTA2_PEDS3D_ARMS_H

#include "gta2_peds3d.h"

/* The armed locomotion sets. GROUP: the ped group's own clips. */
enum { G3PA_SET_GROUP, G3PA_SET_1ARMED, G3PA_SET_ARMED, G3PA_SET_ROCKET, G3PA_SETS };

/* The set's clip for G3P_IDLE, G3P_WALK, G3P_RUN or G3P_SPRINT; NULL means the group's own (and for any other
 * argument). */
const char *g3pa_set_clip(int set, int clip);

typedef struct {
    int type;                       /* the GTA2 weapon type, 0..10 */
    const char *model;              /* the GTA III weapon, its exact default.ide name */
    const char *upper;              /* the upper-body clip (data/weapon.dat) */
    int set;                        /* G3PA_SET_* */
    int thrown;                     /* 1: a molotov or a grenade, thrown in state 4 */
} g3pa_weapon_t;

/* The row of type; NULL when there is none (-1 no weapon, -2 in a car, -3 unreadable, 11 and up). */
const g3pa_weapon_t *g3pa_weapon(int type);

typedef struct {
    int st, f, tk, per;             /* the ped's state, the animation frame, ticks in the frame, ticks per frame */
    uint32_t flags;                 /* the ped's flags (0x800: armed and aiming) */
    int weapon;                     /* the weapon type, or -1 none, -2 in a car, -3 unreadable */
    int moving;                     /* stage 1's clip by speed (G3P_IDLE..G3P_SPRINT); G3P_IDLE means standing still */
} g3pa_in_t;

typedef struct {
    const char *base;               /* the base clip; NULL: the locomotion of set */
    float base_phase;               /* < 0: loops on the game's clock */
    int set;                        /* G3PA_SET_* of that locomotion */
    const char *upper;              /* the upper-body clip, NULL none */
    float up_phase;                 /* < 0: loops */
    const char *model;              /* the weapon model in the hand, NULL none */
    int reason;                     /* G3PA_OK or G3PA_UNKNOWN_TYPE */
} g3pa_out_t;

enum { G3PA_NOT_MINE = 0, G3PA_DRAW = 1 };
enum { G3PA_OK, G3PA_UNKNOWN_TYPE };

/* G3PA_DRAW when combat draws the ped (out filled), else G3PA_NOT_MINE (out is the empty result: no clips, no model,
 * set GROUP; reason says whether a weapon type had no row). */
int g3pa_action(const g3pa_in_t *in, g3pa_out_t *out);

/* The matrix, model space, that puts a weapon in the hand: the bone "SRhand" (case-insensitive), times the rigid part
 * on it when there is one. 0 ok, -1 when the model has no SRhand. world: the bone world matrices of the pose. */
int g3pa_hand_matrix(const g3p_model_t *m, const float world[G3P_MAX_BONES][12], float out[12]);

#endif
