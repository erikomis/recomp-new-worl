/*
 * gta2_controls3d_host.c - GTA III controls for GTA2's 3D view: the host's
 * side, on the game's thread (see gta2_controls3d_host.h).
 *
 * GTA2's 12 controls (sub_0044BF30, the bindings' loader): binding i keeps
 * the scan code's low byte at [0x5E8F5C + 4i] and the extended bit at
 * [0x5E8F1C + 4i]; the registry's default for it is the dword
 * [0x591E9C + 4i]. Read through gta2_replay_read_at, never written.
 *
 * Every state here is touched only on the game's thread (C14): the key hook
 * (screen.c's, inside the pump), the pad's hook (gta_pad_pump), the pump
 * (frame_pump), the tick (the lift's sub_00445A20), the 3D pass and the
 * script's queued items (gta2_main.c's window_pump).
 */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <SDL2/SDL.h>
#include "win32hle.h"
#include "gta2_controls3d.h"
#include "gta2_controls3d_host.h"
#include "gta2_view3d.h"

#define KEYS_SCAN_VA    0x005E8F5Cu
#define KEYS_EXT_VA     0x005E8F1Cu
#define KEYS_DEFAULT_VA 0x00591E9Cu
/* do_debug_keys: the registry's, read once at start (0x00451D48); GTA2 acts
 * on C and Home only while it is nonzero (stage0.md, C16). */
#define DEBUG_KEYS_VA   0x005EAD87u
/* The game's state word, [[0x5EB4FC]+0]: F6's pause writes 2 (0x0045A6E6) and
 * 1 back (0x0045BA69); Esc's quit prompt leaves it 1 (stage0.md, C17). */
#define GAME_VA         0x005EB4FCu
#define GAME_PAUSED     2u
#define PI_F            3.14159265358979f
#define STICK_DEAD      8000                 /* the right stick's dead zone */
#define CAM_KEYS        (1u << C3K_Q | 1u << C3K_E | 1u << C3K_R | 1u << C3K_C | 1u << C3K_HOME | 1u << C3K_CAPS)

int  gta_menu_gta2_controls3d(void);                                          /* gta_menu.c */
void gta_menu_gta2_cam3d(float *mouse_deg, float *stick_deg_s, int *invert_y);
extern void (*gta_pad_cam_hook)(int16_t rx, int16_t ry, unsigned buttons);   /* gta_pad.c */

static int g_log = -1;                   /* GTA2_3D_CTRL_LOG, read at the first tick */
static uint32_t g_last = ~0u;            /* the last tick seen */
static int g_audit;                      /* GTA2_SCRIPTED_INPUT_ONLY: the script's input alone, focus or not */
static int g_want_seen = -1;             /* the option as last logged */

/* GTA2's bindings, read at the first tick of each game the option is on in. */
static int g_bind_read, g_bind_ok;
static unsigned g_free;                  /* c3_key_scan bits no control is bound to */

/* The camera's input, drained by gta2_controls3d_cam_input. */
static float g_turn_yaw, g_turn_pitch;   /* radians since the last drain */
static int g_centre, g_dist = 1;         /* a centre press; the distance, 0 near .. 2 far, middle at start */
static int g_set_yaw;                    /* host-camyaw's, for the next drain */
static float g_set_yaw_to;
static unsigned g_keys_down;             /* C3K_* bits: the camera keys the host took down */
static int g_mid, g_pad_r3;              /* the middle button and R3, held: look behind */
static unsigned g_pad_btn;               /* the pad's camera buttons last pump */
static uint32_t g_pad_t;                 /* the pad hook's last call, ms */
static int g_live;                       /* the camera takes the mouse and the stick: active, the menu closed, not paused */
static float g_mouse_deg = 0.15f, g_stick_deg = 180.0f;
static int g_invert;

/* The relative mouse (C7): dinput.c asks once per change for an exclusive
 * mouse (`was`), so the host's wish and the game's are joined here. */
static void (*g_rel_saved)(int on);
static int g_rel_game, g_rel_host;
static int g_raw_x, g_raw_y, g_raw_ok;
/* What the key hook cannot see (I1): F10's menu eats every key-up while open,
 * and focus can go and come back; the host's keyboard state is read again then. */
static int g_menu_was, g_focus_was;
static int g_caps_game;                  /* the game has a Caps Lock down the hook passed */

/* The key hook F10's was (gta_menu.c's menu_key). */
static int (*g_prev_key)(int sdl_scancode, int down);

int gta2_controls3d_wanted(void) { return gta_menu_gta2_controls3d(); }
static int active(void) { return gta2_controls3d_wanted() && gta2_view3d_drawn(); }   /* mode C */

static void rel_send(void) { if (g_rel_saved) g_rel_saved(g_rel_game || g_rel_host); }
static void rel_wrap(int on) { g_rel_game = on != 0; rel_send(); }   /* the game's wish; with "GTA 2" it passes unchanged */

static int paused(void) {
    uint32_t game = 0, word = 0;
    return gta2_replay_read_at(GAME_VA, 0, &game, 4) && gta2_replay_read_at(game, 0, &word, 4) && word == GAME_PAUSED;
}
static int focused(void) {
    SDL_Window *w = hle_screen_sdl_window();
    return w && (SDL_GetWindowFlags(w) & SDL_WINDOW_INPUT_FOCUS);
}

static void log_option(void) { fprintf(stderr, "[3d] controls: %s\n", g_want_seen ? "GTA III" : "GTA 2"); }

static void log_bindings(void) {
    for (unsigned i = 0; i < 12; i++) {
        uint32_t scan = 0, ext = 0, def = 0;
        int ok = gta2_replay_read_at(KEYS_SCAN_VA, 4 * i, &scan, 4) && gta2_replay_read_at(KEYS_EXT_VA, 4 * i, &ext, 4)
                 && gta2_replay_read_at(KEYS_DEFAULT_VA, 4 * i, &def, 4);
        if (ok) fprintf(stderr, "[3d] controls: GTA2's keys: %u scan 0x%02X ext %u (default 0x%02X)\n", i, scan, ext, def);
        else fprintf(stderr, "[3d] controls: GTA2's keys: %u unreadable\n", i);
    }
}

/* The camera keys GTA2 leaves free, from its 12 bindings and the debug flag. */
static void read_bindings(void) {
    static const char *const name[C3K_COUNT] = { "W", "A", "S", "D", "Q", "E", "R", "C", "Home", "CapsLock" };
    c3_bind_t b[12];
    uint8_t debug = 0;
    int ok = gta2_replay_read_at(DEBUG_KEYS_VA, 0, &debug, 1);
    for (unsigned i = 0; i < 12 && ok; i++) {
        uint32_t scan = 0, ext = 0;
        ok = gta2_replay_read_at(KEYS_SCAN_VA, 4 * i, &scan, 4) && gta2_replay_read_at(KEYS_EXT_VA, 4 * i, &ext, 4);
        b[i].scan = (uint8_t)scan, b[i].ext = ext != 0;
    }
    g_bind_read = 1, g_bind_ok = ok;
    if (!ok) {
        g_free = 0;
        fprintf(stderr, "[3d] controls: GTA III: GTA2's key bindings are unreadable; no camera key taken\n");
        return;
    }
    g_free = c3_free_keys(b, debug != 0);
    g_menu_was = 1;                               /* the keys read again at the next pump, now that the free ones are known */
    unsigned unbound = c3_free_keys(b, 0);
    char taken[96] = "", left[160] = "";
    for (int k = C3K_Q; k <= C3K_CAPS; k++) {
        char *to = (g_free >> k & 1) ? taken : left;
        size_t n = strlen(to), room = to == taken ? sizeof taken : sizeof left;
        snprintf(to + n, room - n, "%s%s%s", n ? " " : "", name[k],
                 !(g_free >> k & 1) && (unbound >> k & 1) ? " (GTA2's debug keys are on)" : "");
    }
    fprintf(stderr, "[3d] controls: GTA III: camera keys taken: %s; left to the game (bound in its controls): %s\n",
            taken[0] ? taken : "none", left[0] ? left : "none");
    if (!c3_moves_default(b))
        fprintf(stderr, "[3d] controls: GTA2's movement keys are not the arrows; the translator stays off\n");
}

void gta2_controls3d_tick(uint32_t tick) {
    if (g_log < 0) g_log = getenv("GTA2_3D_CTRL_LOG") != NULL;
    if (!g_log && !gta2_controls3d_wanted()) return;
    if (tick == g_last) return;
    int new_game = g_last == ~0u || tick < g_last;   /* the counter restarted */
    g_last = tick;
    if (new_game) g_bind_read = 0;
    if (g_log && new_game) log_bindings();
    if (gta2_controls3d_wanted() && !g_bind_read) read_bindings();
}

static int key_index(int sc) {
    switch (sc) {
    case SDL_SCANCODE_Q: return C3K_Q;
    case SDL_SCANCODE_E: return C3K_E;
    case SDL_SCANCODE_R: return C3K_R;
    case SDL_SCANCODE_C: return C3K_C;
    case SDL_SCANCODE_HOME: return C3K_HOME;
    case SDL_SCANCODE_CAPSLOCK: return C3K_CAPS;   /* on macOS: down as it locks, up as it unlocks */
    default: return -1;
    }
}
/* F10's hook first; then, in mode C, the camera keys GTA2 leaves free. A key
 * taken down has its up taken too, whatever happened in between. */
static int key_hook(int sdl_scancode, int down) {
    if (g_prev_key && g_prev_key(sdl_scancode, down)) return 1;
    int k = key_index(sdl_scancode);
    if (k < 0) return 0;
    unsigned bit = 1u << k;
    if (!down) {
        if (!(g_keys_down & bit)) {
            if (k == C3K_CAPS) g_caps_game = 0;
            return 0;
        }
        g_keys_down &= ~bit;
        return 1;
    }
    if (g_keys_down & bit) return 1;              /* a repeat */
    if (!active() || !g_bind_ok || !(g_free & bit & CAM_KEYS)) {
        if (k == C3K_CAPS) g_caps_game = 1;
        return 0;
    }
    g_keys_down |= bit;
    if (k == C3K_R) g_centre = 1;
    else if (k == C3K_C || k == C3K_HOME) g_dist = (g_dist + 1) % 3;
    return 1;
}

/* The right stick past the dead zone, -1..1. */
static float stick(int16_t v) {
    int a = v < 0 ? -(int)v : v;
    if (a <= STICK_DEAD) return 0;
    float f = (float)(a - STICK_DEAD) / (float)(32767 - STICK_DEAD);
    f = f > 1 ? 1 : f;
    return v < 0 ? -f : f;
}
/* gta_pad.c's camera hook: the right stick turns, R3 looks behind, L3
 * centres, Back steps the distance. */
static void pad_cam(int16_t rx, int16_t ry, unsigned buttons) {
    uint32_t now = hle_ticks_ms();
    float dt = g_pad_t ? (float)(now - g_pad_t) / 1000.0f : 0;
    g_pad_t = now;
    unsigned pressed = buttons & ~g_pad_btn;
    g_pad_btn = buttons;
    if (!gta2_controls3d_wanted()) { g_pad_r3 = 0; return; }
    g_pad_r3 = g_live && (buttons & 1);
    if (!g_live) return;
    if (pressed & 2) g_centre = 1;
    if (pressed & 4) g_dist = (g_dist + 1) % 3;
    if (dt > 0.1f) dt = 0.1f;                     /* a stall turns on, not in one step */
    float k = g_stick_deg * PI_F / 180.0f * dt;
    g_turn_yaw += stick(rx) * k;
    g_turn_pitch += stick(ry) * k * (g_invert ? -1.0f : 1.0f);
}

void gta2_controls3d_start(void) {
    g_audit = getenv("GTA2_SCRIPTED_INPUT_ONLY") != NULL;
    gta_menu_gta2_cam3d(&g_mouse_deg, &g_stick_deg, &g_invert);
    g_prev_key = hle_screen_key_hook;
    hle_screen_key_hook = key_hook;
    g_rel_saved = hle_input_relative_hook;
    hle_input_relative_hook = rel_wrap;
    gta_pad_cam_hook = pad_cam;
    g_want_seen = gta2_controls3d_wanted();
    log_option();
}

/* The camera keys as the keyboard holds them now, after the menu closed or
 * focus came back (outside audit mode: the script's ups reach the hook). */
static void keys_resync(void) {
    static const SDL_Scancode sc[C3K_COUNT] = { [C3K_Q] = SDL_SCANCODE_Q, [C3K_E] = SDL_SCANCODE_E, [C3K_R] = SDL_SCANCODE_R,
                                                [C3K_C] = SDL_SCANCODE_C, [C3K_HOME] = SDL_SCANCODE_HOME };
    const Uint8 *kb = SDL_GetKeyboardState(NULL);
    unsigned phys = 0;
    for (int k = C3K_Q; k <= C3K_HOME; k++) if (kb[sc[k]]) phys |= 1u << k;
    unsigned was = g_keys_down;
    g_keys_down = c3_cam_resync(g_keys_down, phys, (SDL_GetModState() & KMOD_CAPS) != 0, g_caps_game,
                                g_bind_ok ? g_free & CAM_KEYS : 0);
    if (g_keys_down != was) fprintf(stderr, "[3d] controls: camera keys resynced (%#x to %#x)\n", was, g_keys_down);
}

void gta2_controls3d_frame(void) {
    int want = gta2_controls3d_wanted();
    if (want != g_want_seen) {
        g_want_seen = want;
        log_option();
        if (want) g_bind_read = 0;               /* read again at the next tick: the controls may have changed while off */
        g_menu_was = 1, g_focus_was = 0;          /* turned on: the keys read at the first pump the menu is closed */
    }
    if (want && !g_audit) {
        int menu = hle_screen_menu_open(), focus = focused();
        if (!menu && (g_menu_was || (focus && !g_focus_was))) keys_resync();
        g_menu_was = menu, g_focus_was = focus;
    }
    int live = want && gta2_view3d_drawn() && !hle_screen_menu_open() && !paused();
    if (live != g_rel_host) g_rel_host = live, rel_send();
    g_live = live;
    if (!live) {                                  /* the mouse let go: its movement is not the camera's */
        g_raw_ok = 0, g_mid = 0, g_turn_yaw = g_turn_pitch = 0;
        return;
    }
    int x, y;
    hle_input_raw(&x, &y);
    if (g_raw_ok && (g_audit || focused())) {
        float k = g_mouse_deg * PI_F / 180.0f;
        g_turn_yaw += (float)(x - g_raw_x) * k;
        g_turn_pitch += (float)(y - g_raw_y) * k * (g_invert ? -1.0f : 1.0f);
    }
    g_raw_x = x, g_raw_y = y, g_raw_ok = 1;
    g_mid = (hle_input_vk(0x04) & 0x80) != 0;     /* VK_MBUTTON */
}

void gta2_controls3d_cam_input(int in_car, v3d_cam_in_t *out) {
    memset(out, 0, sizeof *out);
    out->d_yaw = g_turn_yaw, out->d_pitch = g_turn_pitch;
    g_turn_yaw = g_turn_pitch = 0;
    int left = (g_keys_down >> C3K_Q) & 1, right = (g_keys_down >> C3K_E) & 1;
    if ((g_keys_down >> C3K_CAPS & 1) || g_mid || g_pad_r3) out->look = V3D_LOOK_BEHIND;
    else if (in_car && left != right) out->look = left ? V3D_LOOK_LEFT : V3D_LOOK_RIGHT;   /* the sides: in a car */
    out->centre = g_centre, g_centre = 0;
    out->dist = g_dist;
    out->set_yaw = g_set_yaw, out->yaw = g_set_yaw_to, g_set_yaw = 0;
}

void gta2_controls3d_cam_still(void) { g_turn_yaw = g_turn_pitch = 0; }

int gta2_controls3d_camyaw_of(const char *cmd, double *deg) {
    char *end;
    if (strncasecmp(cmd, "camyaw=", 7)) return 0;
    *deg = strtod(cmd + 7, &end);
    return end != cmd + 7 && !*end && isfinite(*deg);
}

void gta2_controls3d_host(const char *cmd) {
    double deg;
    if (gta2_controls3d_camyaw_of(cmd, &deg)) {
        g_set_yaw = 1, g_set_yaw_to = (float)(remainder(deg, 360.0) * (double)PI_F / 180.0);
        fprintf(stderr, "[3d] controls: host-camyaw: the camera to %.1f degrees\n", deg);
        return;
    }
    fprintf(stderr, "[3d] controls: no command '%s'\n", cmd);
}
