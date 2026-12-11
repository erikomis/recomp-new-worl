/*
 * gta2_controls3d_host.c - GTA III controls for GTA2's 3D view: the host's
 * side, on the game's thread (see gta2_controls3d_host.h).
 *
 * GTA2's 12 controls (sub_0044BF30, the bindings' loader): binding i keeps
 * the scan code's low byte at [0x5E8F5C + 4i] and the extended bit at
 * [0x5E8F1C + 4i]; the registry's default for it is the dword
 * [0x591E9C + 4i]. Read through gta2_replay_read_at, never written.
 */
#include <stdio.h>
#include <stdlib.h>
#include "gta2_controls3d_host.h"

#define KEYS_SCAN_VA    0x005E8F5Cu
#define KEYS_EXT_VA     0x005E8F1Cu
#define KEYS_DEFAULT_VA 0x00591E9Cu

static int g_log = -1;                   /* GTA2_3D_CTRL_LOG, read at the first tick */
static uint32_t g_last = ~0u;            /* the last tick seen */

static void log_bindings(void) {
    for (unsigned i = 0; i < 12; i++) {
        uint32_t scan = 0, ext = 0, def = 0;
        int ok = gta2_replay_read_at(KEYS_SCAN_VA, 4 * i, &scan, 4) && gta2_replay_read_at(KEYS_EXT_VA, 4 * i, &ext, 4)
                 && gta2_replay_read_at(KEYS_DEFAULT_VA, 4 * i, &def, 4);
        if (ok) fprintf(stderr, "[3d] controls: GTA2's keys: %u scan 0x%02X ext %u (default 0x%02X)\n", i, scan, ext, def);
        else fprintf(stderr, "[3d] controls: GTA2's keys: %u unreadable\n", i);
    }
}

void gta2_controls3d_tick(uint32_t tick) {
    if (g_log < 0) g_log = getenv("GTA2_3D_CTRL_LOG") != NULL;
    if (!g_log || tick == g_last) return;
    int new_game = g_last == ~0u || tick < g_last;   /* the counter restarted */
    g_last = tick;
    if (new_game) log_bindings();
}
