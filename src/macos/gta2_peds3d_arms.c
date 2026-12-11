/* GTA III people for GTA2's 3D view, combat: see gta2_peds3d_arms.h. */
#include "gta2_peds3d_arms.h"

#include <string.h>
#include <strings.h>

static const char *const set_clips[G3PA_SETS][G3P_CLIPS] = {
    /* GROUP */   { NULL, NULL, NULL, NULL },
    /* 1ARMED */  { "idle_armed", NULL, "run_1armed", NULL },
    /* ARMED */   { "idle_armed", NULL, "run_armed", NULL },
    /* ROCKET */  { "idle_rocket", "walk_rocket", "run_rocket", NULL },
};

const char *g3pa_set_clip(int set, int clip)
{
    if (set < 0 || set >= G3PA_SETS || clip < 0 || clip >= G3P_CLIPS) return NULL;
    return set_clips[set][clip];
}

static const g3pa_weapon_t weapons[] = {
    {  0, "colt45",  "WEAPON_hgun_body", G3PA_SET_1ARMED, 0 },
    {  1, "uzi",     "WEAPON_hgun_body", G3PA_SET_1ARMED, 0 },
    {  2, "rocket",  "WEAPON_sniper",    G3PA_SET_ROCKET, 0 },
    {  3, "colt45",  "WEAPON_hgun_body", G3PA_SET_1ARMED, 0 },
    {  4, "molotov", "WEAPON_throw",     G3PA_SET_GROUP,  1 },
    {  5, "grenade", "WEAPON_throw",     G3PA_SET_GROUP,  1 },
    {  6, "shotgun", "WEAPON_pump",      G3PA_SET_ARMED,  0 },
    {  7, "bat",     "WEAPON_bat_h",     G3PA_SET_GROUP,  0 },
    {  8, "flame",   "WEAPON_pump",      G3PA_SET_ARMED,  0 },
    {  9, "uzi",     "WEAPON_hgun_body", G3PA_SET_1ARMED, 0 },
    { 10, "colt45",  "WEAPON_hgun_body", G3PA_SET_1ARMED, 0 },
};

const g3pa_weapon_t *g3pa_weapon(int type)
{
    return type >= 0 && type < (int)(sizeof weapons / sizeof weapons[0]) ? &weapons[type] : NULL;
}

static void empty(g3pa_out_t *o)
{
    memset(o, 0, sizeof *o);
    o->base_phase = o->up_phase = -1.0f;
    o->set = G3PA_SET_GROUP;
    o->reason = G3PA_OK;
}

int g3pa_action(const g3pa_in_t *in, g3pa_out_t *out)
{
    const g3pa_weapon_t *w = g3pa_weapon(in->weapon);
    empty(out);
    if (in->st == 4) {
        int per = in->per > 0 ? in->per : 3;
        float k = (float)in->tk / (float)per, p;
        if (!(k > 0.0f)) k = 0.0f;
        if (k > 1.0f) k = 1.0f;
        p = ((float)in->f + k) / 8.0f;
        if (w && w->thrown) {
            out->upper = w->upper;
            out->up_phase = p;
            out->model = w->model;
        } else if (in->moving != G3P_IDLE) {
            out->upper = "FIGHTppunch";
            out->up_phase = p;
        } else {
            out->base = "FIGHTpunch";
            out->base_phase = p;
        }
        return G3PA_DRAW;
    }
    if (in->st == 3 || ((in->st == 0 || in->st == 1 || in->st == 2) && (in->flags & 0x800u))) {
        if (in->weapon == -1) return G3PA_NOT_MINE;
        if (!w) {
            out->reason = G3PA_UNKNOWN_TYPE;
            return G3PA_NOT_MINE;
        }
        out->model = w->model;
        if (!w->thrown) {
            out->set = w->set;
            out->upper = w->upper;      /* looped: up_phase stays -1 */
        }
        return G3PA_DRAW;
    }
    return G3PA_NOT_MINE;
}

int g3pa_hand_matrix(const g3p_model_t *m, const float world[G3P_MAX_BONES][12], float out[12])
{
    uint32_t b, i;
    for (b = 0; b < m->nbones && b < G3P_MAX_BONES; b++)
        if (!strcasecmp(m->bones[b].name, "SRhand")) break;
    if (b >= m->nbones || b >= G3P_MAX_BONES) return -1;
    for (i = 0; i < m->nparts; i++)
        if (m->parts[i].bone == (int32_t)b) {
            g3p_rigid_matrix(world[b], m->parts[i].m, out);
            return 0;
        }
    memcpy(out, world[b], 12 * sizeof(float));
    return 0;
}
