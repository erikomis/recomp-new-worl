/*
 * gta1_fps.c - GTA1's city at 60 or 120 frames a second, its logic at its own
 * 23.3 (--fps, F10's Frame rate).
 *
 * The city runs one logic step and one draw per frame, three ticks of a 70 Hz
 * timer apart (sub_0047DC80, which gta_frame_wait sleeps through). Its logic
 * has no time step of its own, so it is left alone: every logic step and every
 * draw of the game happens as before. While the frame limiter waits for the
 * next step, this module draws frames of its own with the game's draw
 * (sub_00430D40), showing the world between the last two steps:
 *
 *   - the camera (the player's view record, 0x74F160 + 0x1BC per player: its
 *     height +0x18 and position +0x1C, +0x20, 64 units a block);
 *   - each object as it is drawn (sub_0047C050's argument, and the object
 *     attached to it at +0x50: x, y, z in 16.16 at +0, +4, +8 and the angle
 *     at +0x18, 1024 a turn, as sub_0047C130 reads them).
 *
 * The positions are those the game's own draw drew (recorded there, around
 * the draw at 0x0041499E), blended between the step before and the last one,
 * so the picture moves evenly a step behind the logic, as GTA2's does.
 *
 * Such a frame is drawn inside a transaction. The game's .data (its globals
 * and object pools, 0x4AB000-0x791000) is copied before it and put back after
 * it, all but the 70 Hz timer's count (0x775580), which another thread keeps.
 * Whatever the draw changed (the HUD's and pager's counters, each object's
 * projected corners, the render's scratch) is as the game left it, and the
 * blended positions are put back too. A test drew such a frame inside the
 * game's own frame and then that frame again: 59 times out of 59, the frame
 * and every word of .data came out as they had without it.
 * GTA1_FPS_CHECK=1 compares .data after each frame with it as it was before.
 *
 * The frames go to the screen through gta1_present.m, from the drawing page
 * (the game's own frame, a step ahead, is never shown). At 30, the default,
 * nothing here runs. A jump of four blocks or more (a respawn, a new camera)
 * is not blended.
 */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "win32hle.h"
#include "gta1_present.h"

#define FRAME_NS   (3000000000ull / 70ull)           /* the limiter's three ticks of 70 Hz */
#define DATA_LO    0x004AB000u                       /* .data, its uninitialised part included */
#define DATA_HI    0x00791000u
#define TIMER_VA   0x00775580u                       /* the 70 Hz timer's count: never rolled back */
#define CAM_VA     0x0074F160u                       /* the player's view records (sub_004644E0) */
#define CAM_STRIDE 0x1BCu
#define PLAYER_VA  0x0074F83Cu                       /* the player whose view is drawn */
#define DRAW_VA    0x00430D40u
#define CAM_JUMP   (4 * 64)                          /* four blocks */
#define OBJ_JUMP   (4 * 64 << 16)
#define MAXOBJ     4096
#define HASH       8192

int g_gta1_fps = 30;
extern uint32_t g_rows_va;

typedef struct { uint32_t pos; int32_t x, y, z; uint16_t rot; } rec_t;
static rec_t g_prev[MAXOBJ], g_cur[MAXOBJ], g_applied[MAXOBJ];
static int g_nprev, g_ncur, g_napplied;
static int16_t g_hash[HASH];                         /* g_prev's entries by their record's address */
static int32_t g_cam_prev[3], g_cam_cur[3];
static int g_have_prev, g_have_cur, g_capture, g_in_extra, g_check;
static float g_alpha;
static uint64_t g_tick_ns;
static uint8_t *g_snap;
static uint64_t g_extras, g_frames, g_check_bad, g_blended, g_report_ns, g_draw_sum, g_show_sum;

static uint64_t now_ns(void) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (uint64_t)t.tv_sec * 1000000000ull + (uint64_t)t.tv_nsec;
}
static uint32_t slot_of(uint32_t pos) { return (pos >> 2) * 2654435761u >> 19; }   /* 13 bits */

void gta1_fps_set(int fps) {
    fps = fps == 60 || fps == 120 ? fps : 30;
    if (fps == g_gta1_fps) return;
    g_gta1_fps = fps;
    g_have_prev = g_have_cur = 0;
    gta1_present_need(fps > 30);
    fprintf(stderr, "[fps] the city at %s frames a second\n", fps > 30 ? (fps == 60 ? "60" : "120") : "its own 23.3");
}
int gta1_fps_now(void) { return g_gta1_fps; }

static uint32_t cam_va(void) {
    uint32_t p = MEM32(PLAYER_VA);
    return p < 4 ? CAM_VA + CAM_STRIDE * p : 0;
}
static void cam_read(int32_t c[3]) {
    uint32_t v = cam_va();
    for (int i = 0; i < 3; i++) c[i] = v ? (int32_t)MEM32(v + 0x18 + 4u * (uint32_t)i) : 0;
}

/* Around the game's own draw (patch_gen.py's LINE at 0x0041499E): the
 * positions of the step just run, as it draws them. */
void gta1_fps_draw(int end) {
    if (g_gta1_fps <= 30 || !gta1_present_on()) { g_capture = 0; return; }
    if (end) { g_capture = 0; return; }
    uint64_t now = now_ns();
    if (g_have_cur && now - g_tick_ns > 500000000ull) g_have_cur = 0, g_ncur = 0;   /* a new city, or back from the menu: nothing to blend from */
    memcpy(g_prev, g_cur, sizeof g_cur[0] * (size_t)g_ncur);
    g_nprev = g_ncur, g_ncur = 0;
    for (int i = 0; i < HASH; i++) g_hash[i] = -1;
    for (int i = 0; i < g_nprev; i++) {
        uint32_t s = slot_of(g_prev[i].pos);
        while (g_hash[s] >= 0) s = (s + 1) & (HASH - 1);
        g_hash[s] = (int16_t)i;
    }
    memcpy(g_cam_prev, g_cam_cur, sizeof g_cam_cur);
    cam_read(g_cam_cur);
    g_have_prev = g_have_cur, g_have_cur = 1;
    g_tick_ns = now;
    g_capture = 1;
}

static int find_prev(uint32_t pos) {
    for (uint32_t s = slot_of(pos); g_hash[s] >= 0; s = (s + 1) & (HASH - 1))
        if (g_prev[g_hash[s]].pos == pos) return g_hash[s];
    return -1;
}
static int32_t lerp(int32_t a, int32_t b, float t) { return a + (int32_t)((float)(b - a) * t); }
static uint16_t lerp_angle(uint16_t a, uint16_t b, float t) {   /* 1024 a turn, the short way round */
    int d = ((int)(b & 1023) - (int)(a & 1023) + 1536) % 1024 - 512;
    return (uint16_t)(((int)(a & 1023) + (int)((float)d * t) + 1024) % 1024);
}

/* At the top of sub_0047C050 (the object being drawn) and at 0x0047C05F (the
 * object attached to it, +0x50), from patch_gen.py: a record with x, y, z in
 * 16.16 at +0, +4, +8 and the angle at +0x18, before the draw reads it. */
void gta1_fps_object(uint32_t pos) {
    if (!pos || (!g_capture && !g_in_extra)) return;
    rec_t now = { pos, (int32_t)MEM32(pos), (int32_t)MEM32(pos + 4), (int32_t)MEM32(pos + 8), MEM16(pos + 0x18) };
    if (g_capture) {
        if (g_ncur < MAXOBJ) g_cur[g_ncur++] = now;
        return;
    }
    int i = find_prev(pos);
    if (i < 0 || g_napplied >= MAXOBJ) return;           /* new since the step before: where it is */
    for (int k = 0; k < g_napplied; k++) if (g_applied[k].pos == pos) return;   /* drawn twice: blended once */
    const rec_t *a = &g_prev[i];
    if (abs(now.x - a->x) > OBJ_JUMP || abs(now.y - a->y) > OBJ_JUMP || abs(now.z - a->z) > OBJ_JUMP) return;
    g_applied[g_napplied++] = now;
    MEM32(pos) = (uint32_t)lerp(a->x, now.x, g_alpha);
    MEM32(pos + 4) = (uint32_t)lerp(a->y, now.y, g_alpha);
    MEM32(pos + 8) = (uint32_t)lerp(a->z, now.z, g_alpha);
    MEM16(pos + 0x18) = lerp_angle(a->rot, now.rot, g_alpha);
    g_blended++;
}

/* A frame between the last two steps, alpha of the way, drawn, shown and rolled back. */
static void extra(float alpha) {
    if (!g_snap && !(g_snap = malloc(DATA_HI - DATA_LO))) return;
    memcpy(g_snap, &MEM8(DATA_LO), DATA_HI - DATA_LO);
    uint32_t cam = cam_va();
    if (cam && g_have_prev && abs(g_cam_cur[1] - g_cam_prev[1]) < CAM_JUMP && abs(g_cam_cur[2] - g_cam_prev[2]) < CAM_JUMP)
        for (int i = 0; i < 3; i++) MEM32(cam + 0x18 + 4u * (uint32_t)i) = (uint32_t)lerp(g_cam_prev[i], g_cam_cur[i], alpha);
    g_alpha = alpha, g_napplied = 0, g_in_extra = g_have_prev;
    uint64_t t0 = now_ns();
    hle_call_guest(DRAW_VA, 0, NULL);
    g_in_extra = 0;
    for (int k = 0; k < g_napplied; k++) {               /* the positions, wherever they live */
        const rec_t *r = &g_applied[k];
        MEM32(r->pos) = (uint32_t)r->x, MEM32(r->pos + 4) = (uint32_t)r->y, MEM32(r->pos + 8) = (uint32_t)r->z;
        MEM16(r->pos + 0x18) = r->rot;
    }
    uint32_t row0 = MEM32(g_rows_va), row1 = MEM32(g_rows_va + 4);
    gta1_present_override(&MEM8(row0), (int)(row1 - row0));
    hle_screen_hold(250);                                /* flips and the pump leave the screen to us */
    uint64_t t1 = now_ns();
    hle_screen_present();
    g_draw_sum += t1 - t0, g_show_sum += now_ns() - t1;
    /* Rolled back, the timer's count aside (another thread counts it). */
    memcpy(&MEM8(DATA_LO), g_snap, TIMER_VA - DATA_LO);
    memcpy(&MEM8(TIMER_VA + 4), g_snap + (TIMER_VA + 4 - DATA_LO), DATA_HI - TIMER_VA - 4);
    if (g_check) {
        uint32_t timer_off = (TIMER_VA - DATA_LO) / 4;
        const uint32_t *a = (const uint32_t *)g_snap, *b = (const uint32_t *)&MEM8(DATA_LO);
        size_t bad = 0;
        for (uint32_t i = 0; i < (DATA_HI - DATA_LO) / 4; i++) if (i != timer_off && a[i] != b[i]) bad++;
        if (bad) g_check_bad++, fprintf(stderr, "[fps] check: %zu words of .data differ after a frame of ours\n", bad);
    }
    g_extras++;
}

/* The frame limiter (gta_frame_wait): until the timer has ticked `ticks`
 * times, frames of ours at the chosen rate. 1 when it waited, 0 to leave it. */
int gta1_fps_wait(uint32_t ticks) {
    if (g_gta1_fps <= 30 || !gta1_present_on() || !g_have_cur) return 0;
    uint64_t period = FRAME_NS * ticks / 3u, step = 1000000000ull / (uint64_t)g_gta1_fps;
    uint64_t t0 = g_tick_ns;
    int shown = 0;
    g_frames++;
    for (uint64_t k = 0;;) {
        uint64_t now = now_ns(), due = t0 + k * step;
        if (shown && MEM32(TIMER_VA) >= ticks) break;
        if (now + 200000 >= due) {
            if (shown && now > due + step) { k = (now - t0) / step; continue; }   /* late: the frames missed are dropped */
            float a = (float)(now > t0 ? now - t0 : 0) / (float)period;
            extra(a > 1 ? 1 : a);
            shown = 1, k++;
            continue;
        }
        hle_block_begin();                               /* the timer's thread runs guest code: let it */
        uint64_t wait = due - now - 200000;
        struct timespec ts = { 0, (long)(wait < 250000 ? wait : 250000) };
        nanosleep(&ts, NULL);
        hle_block_end();
    }
    uint64_t now = now_ns();
    if (now - g_report_ns >= 5000000000ull) {
        if (g_report_ns)
            fprintf(stderr, "[fps] %.1f frames a second shown over %.1f steps (a frame: %.1f ms drawn, %.1f ms presenting); %llu objects blended%s\n",
                    (double)g_extras * 1e9 / (double)(now - g_report_ns), (double)g_frames * 1e9 / (double)(now - g_report_ns),
                    g_extras ? (double)g_draw_sum / 1e6 / (double)g_extras : 0, g_extras ? (double)g_show_sum / 1e6 / (double)g_extras : 0,
                    (unsigned long long)g_blended, g_check ? (g_check_bad ? ", check: DIFFERENCES" : ", check: .data as before") : "");
        g_report_ns = now, g_extras = g_frames = g_blended = g_draw_sum = g_show_sum = 0;
    }
    return 1;
}

void gta1_fps_start(void) {
    extern int (*gta_frame_extra)(uint32_t);
    g_check = getenv("GTA1_FPS_CHECK") != NULL;
    gta_frame_extra = gta1_fps_wait;
}
