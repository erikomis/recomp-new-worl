/*
 * gta2_controls3d_host.h - GTA III controls for GTA2's 3D view: the host's
 * side, on the game's thread.
 *
 * With F10's "3D controls" at "GTA III" (gta_menu.c) and the 3D view drawn
 * ("mode C active"), GTA III's camera is turned by the mouse (relative, the
 * cursor hidden) and the pad's right stick; Q and E look left and right in a
 * car, Caps Lock (while locked: SDL on macOS reports the lock's state), the
 * middle button and R3 look behind, R and L3 centre, C, Home and Back step
 * the distance (near, middle, far; middle at start, kept for the session).
 * A key is taken only when none of GTA2's 12 controls is bound to it. With
 * "GTA 2" every hook tests the flag and returns.
 *
 * Stage 0 (a recon): with GTA2_3D_CTRL_LOG set, the game's own 12 key
 * bindings are logged once per game. Guest memory is only read.
 */
#pragma once
#include <stddef.h>
#include <stdint.h>
#include "gta2_view3d_cam.h"

/* After gta_pad_start (in audit mode too): the key hook chained after F10's,
 * the pad's camera hook set, the relative mouse wrapped (C7). */
void gta2_controls3d_start(void);
/* Each pump (frame_pump, after gta_pad_pump): the option's changes logged, the
 * relative mouse asked for, the mouse's turn, the middle button. */
void gta2_controls3d_frame(void);
/* Every world tick, from the lift's top of sub_00445A20, after the tick
 * script's keys (gta2_replay.c); `tick` is the world tick counter. */
void gta2_controls3d_tick(uint32_t tick);
/* The 3D view's GTA III camera (gta2_view3d.m's live_camera): the turn and the
 * presses since the last call, drained; the looks and the distance held now. */
void gta2_controls3d_cam_input(int in_car, v3d_cam_in_t *out);
/* A script's item, on the game's thread (gta2_main.c's queue): "camyaw=DEG"
 * puts the on-foot camera at DEG (degrees: 0 north, clockwise) at the next
 * cam_input. */
void gta2_controls3d_host(const char *cmd);
/* 1 and the degrees when cmd is "camyaw=" and a finite number (any thread:
 * it reads no state). */
int gta2_controls3d_camyaw_of(const char *cmd, double *deg);
/* The 3D view's camera stands this frame (the game time stands): the mouse's
 * and the stick's turn so far is dropped; host-camyaw and a centre press wait
 * for the next cam_input. */
void gta2_controls3d_cam_still(void);
/* 1: the option is "GTA III". */
int gta2_controls3d_wanted(void);

/* gta2_replay.c's checked read of guest memory: 1 when all n bytes at
 * base + off were read into dst. */
int gta2_replay_read_at(uint32_t base, unsigned off, void *dst, size_t n);
