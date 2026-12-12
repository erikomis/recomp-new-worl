/* GTA3 shots for GTA2's 3D view: the axis, the ribbon, the mean colour, the
 * bullets' kinds, the table of followed particles and the textures each kind
 * needs. See gta2_shots3d.h. */
#include "gta2_shots3d.h"

#include <math.h>
#include <stddef.h>
#include <string.h>

#include "gta2_fx3d.h"

const char *const g3sh_tex_name[G3SH_TEXS] = {
    "gunflash1", "gunflash2", "gunflash3", "gunflash4", "streek", "white", "coronastar", "bullethitsmoke",
};

int g3sh_axis(const float corner[4][3], float axis[3], float *len, float *wid)
{
    float dx = corner[3][0] - corner[0][0], dy = corner[3][1] - corner[0][1];
    float l = sqrtf(dx * dx + dy * dy);
    float wx = corner[1][0] - corner[0][0], wy = corner[1][1] - corner[0][1];
    *wid = sqrtf(wx * wx + wy * wy);
    if (!(l >= 1e-6f)) {                            /* degenerate (or NaN): no direction to take */
        axis[0] = 1, axis[1] = 0, axis[2] = 0;
        *len = 0;
        return -1;
    }
    axis[0] = dx / l, axis[1] = dy / l, axis[2] = 0;
    *len = l;
    return 0;
}

static void cross3(const float a[3], const float b[3], float o[3])
{
    o[0] = a[1] * b[2] - a[2] * b[1];
    o[1] = a[2] * b[0] - a[0] * b[2];
    o[2] = a[0] * b[1] - a[1] * b[0];
}
static float len3(const float v[3])
{
    return sqrtf(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
}

void g3sh_ribbon(const float a[3], const float b[3], float width, const float eye[3], const float right[3],
                 float out[4][3])
{
    float d[3], mid[3], to_eye[3], c[3], s[3], t[3], l;
    int k;
    for (k = 0; k < 3; k++) {
        d[k] = b[k] - a[k];
        mid[k] = 0.5f * (a[k] + b[k]);
        to_eye[k] = eye[k] - mid[k];
    }
    cross3(d, to_eye, c);
    l = len3(c);
    if (l >= 1e-6f && (d[0] != 0 || d[1] != 0 || d[2] != 0)) {
        for (k = 0; k < 3; k++) {
            s[k] = c[k] / l * 0.5f * width;
            out[0][k] = a[k] - s[k];
            out[1][k] = a[k] + s[k];
            out[2][k] = b[k] + s[k];
            out[3][k] = b[k] - s[k];
        }
        return;
    }
    /* end-on or of no length: a square facing the eye, across right */
    cross3(right, to_eye, c);
    l = len3(c);
    if (!(l >= 1e-6f)) {                            /* the eye at mid (or along right): the axis least along right */
        float ax[3] = { 0, 0, 0 };
        int m = 0;
        for (k = 1; k < 3; k++)
            if (fabsf(right[k]) < fabsf(right[m])) m = k;
        ax[m] = 1;
        cross3(right, ax, c);
        l = len3(c);
    }
    for (k = 0; k < 3; k++) {
        s[k] = right[k] * 0.5f * width;
        t[k] = l >= 1e-6f ? c[k] / l * 0.5f * width : 0;
        out[0][k] = mid[k] - s[k] - t[k];
        out[1][k] = mid[k] + s[k] - t[k];
        out[2][k] = mid[k] + s[k] + t[k];
        out[3][k] = mid[k] - s[k] + t[k];
    }
}

void g3sh_electro_ends(const float pos[3], const float axis[3], float len, float wid, float a[3], float b[3])
{
    float lift = 0.5f * wid + G3SH_LIFT;           /* the ribbon's half width faces the eye at most: above the street */
    int k;
    for (k = 0; k < 3; k++) {
        a[k] = pos[k] - axis[k] * 0.5f * len;
        b[k] = pos[k] + axis[k] * 0.5f * len;
    }
    a[2] += lift, b[2] += lift;
}

int g3sh_mean_rgb(const uint32_t *argb, const uint8_t *keyed, int stride, int x0, int y0, int w, int h, float rgb[3])
{
    uint64_t sum[3] = { 0, 0, 0 };
    int n = 0, x, y;
    if (!argb || w <= 0 || h <= 0) return 0;
    for (y = 0; y < h; y++)
        for (x = 0; x < w; x++) {
            size_t i = (size_t)(y0 + y) * (size_t)stride + (size_t)(x0 + x);
            uint32_t p = argb[i];
            if ((keyed && keyed[i]) || p >> 24 < 0x80) continue;
            sum[0] += p >> 16 & 0xFF, sum[1] += p >> 8 & 0xFF, sum[2] += p & 0xFF;
            n++;
        }
    if (!n) return 0;
    for (x = 0; x < 3; x++) rgb[x] = (float)((double)sum[x] / (double)n / 255.0);
    return n;
}

int g3sh_bullet_kind(int obj_kind)
{
    return obj_kind == G3SH_KIND_MG || obj_kind == G3SH_KIND_PISTOL;
}

void g3sh_track_init(g3sh_track_t *t)
{
    memset(t, 0, sizeof *t);
}

const g3sh_slot_t *g3sh_track_note(g3sh_track_t *t, uint32_t addr, int cls, int rel, const float pos[3], uint32_t tick, int *born)
{
    g3sh_slot_t *s = NULL, *free_s = NULL, *old = NULL;
    int i, k;
    for (i = 0; i < G3SH_TRACK; i++) {
        g3sh_slot_t *c = &t->s[i];
        if (!c->used) {
            if (!free_s) free_s = c;
            continue;
        }
        if (c->addr == addr) { s = c; break; }
        if (!old || tick - c->tick > tick - old->tick) old = c;   /* the least recently seen, the first on a tie */
    }
    if (s && s->cls == cls && rel >= s->rel && tick - s->tick <= G3SH_STALE) {   /* the same particle */
        *born = 0;
        if (tick != s->tick) {                      /* a later tick: its move since the last tick's first sighting */
            for (k = 0; k < 3; k++) s->motion[k] = pos[k] - s->pos[k], s->pos[k] = pos[k];
            s->has_motion = 1, s->rel = rel, s->tick = tick;
        }
        return s;
    }
    if (!s) {
        s = free_s;
        if (!s) s = old, t->replaced++;              /* full: the least recently seen gives way */
    }
    memset(s, 0, sizeof *s);
    s->addr = addr, s->tick0 = s->tick = tick, s->cls = cls, s->rel = rel, s->used = 1;
    for (k = 0; k < 3; k++) s->pos[k] = pos[k];
    *born = 1;
    return s;
}

void g3sh_track_age(g3sh_track_t *t, uint32_t tick)
{
    int i;
    for (i = 0; i < G3SH_TRACK; i++)
        if (t->s[i].used && tick - t->s[i].tick > G3SH_STALE) t->s[i].used = 0;
}

int g3sh_have(const int tex[G3SH_TEXS], int kind)
{
    switch (kind) {
    case G3FX_JET: return 1;
    case G3FX_ELECTRO: return tex[G3SH_STREEK] >= 0 && tex[G3SH_CORONASTAR] >= 0;
    case G3FX_BULLET: return tex[G3SH_STREEK] >= 0;
    case G3FX_SPARK: return tex[G3SH_STREEK] >= 0 && tex[G3SH_WHITE] >= 0;
    case G3FX_FLASH:
        return tex[G3SH_GUNFLASH1] >= 0 && tex[G3SH_GUNFLASH2] >= 0 && tex[G3SH_GUNFLASH3] >= 0 && tex[G3SH_GUNFLASH4] >= 0;
    default: return 0;
    }
}
