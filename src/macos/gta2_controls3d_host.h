/*
 * gta2_controls3d_host.h - GTA III controls for GTA2's 3D view: the host's
 * side, on the game's thread.
 *
 * Stage 0 (a recon): with GTA2_3D_CTRL_LOG set, the game's own 12 key
 * bindings are logged once per game. Guest memory is only read.
 */
#pragma once
#include <stddef.h>
#include <stdint.h>

/* Every world tick, from the lift's top of sub_00445A20, after the tick
 * script's keys (gta2_replay.c); `tick` is the world tick counter. */
void gta2_controls3d_tick(uint32_t tick);

/* gta2_replay.c's checked read of guest memory: 1 when all n bytes at
 * base + off were read into dst. */
int gta2_replay_read_at(uint32_t base, unsigned off, void *dst, size_t n);
