# GTA2 in 3D, mode B: shots, sparks, blood, the flamethrower and the electro gun the GTA III way — Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** In GTA2's 3D view, redraw GTA2's weapon particles with GTA III's textures from the user's disc, plus a few extras each tied to something the game does:
- the flamethrower's jet becomes GTA III flames;
- the electro gun's pieces become ribbons of light;
- bullets become tracers;
- impact dots become stretched sparks;
- extras: a muzzle flash per shot, a smoke puff per impact, and blood as far as stage 0 allows.

**Architecture:**
- **Trace.** A read-only trace (`GTA2_3D_CHECK=shots`) closes the open questions first.
- **Converter.** The cars converter packs ten more `particle.txd` textures into `textures.bin` by name, as the shadows did, with no format change.
- **Pure C.** A module `src/macos/gta2_shots3d.{c,h}` holds what is new and testable:
  - the ribbon;
  - the address tracker;
  - the impact groups;
  - the puff pool;
  - the shooter and the flash rules;
  - the mean colour.
- **Classes.** `gta2_fx3d.c`'s classifier gains the new classes, with exact ranges.
- **Drawing.** `gta2_view3d_fx.m` draws them in its existing blended passes (add and see-through), behind F10's "3D effects".

**Tech Stack:** Python 3 standard library; C11, Objective-C, Metal; CTest.

**Spec:** `docs/superpowers/specs/2026-12-11-gta2-3d-shots-gta3-design.md` (approved by the owner on 11 Dec 2026, every recommendation: approach 2). Research: `.superpowers/sdd/fx2-research/fx2.md`. It builds on `2026-12-10-gta2-3d-fire-wrecks-gta3.md` (the effects module) and `2026-12-11-gta2-3d-shadows-gta3.md` (the textures-by-name pattern and the ground mesh).

**Starts:**
- Tasks 1 (the trace) and 2 (the converter) share no file and run at once, each in its own worktree (spec stage 0).
- Tasks 3 to 8 run in order.
- Task 6 reads people Part C's muzzle if it has landed.
- Task 7's case (b) waits for people Part B.

**Shared with work in flight (expect merge conflicts here):**
- `src/macos/gta2_view3d.m`:
  - props Tasks 9, 9b and 10 (the loose objects' sprite reads);
  - peds2 Parts A–C (the ped capture);
  - the HUD plan (`2026-12-11-gta2-3d-hud-gta3.md`: `draw_arrows`, the radar map, the `marks` trace).
- `tools/gta3_xbox_cars.py` and `tests/gta3_xbox_cache_test.py`: peds2 Part C, if it stores a barrel point in the weapons.
- `src/macos/gta2_view3d_peds.{h,m}`: peds2 Parts A–C. Part C owns `gta2_view3d_peds_muzzle`; this plan only calls it.
- `src/macos/gta2_view3d_shadow.{c,h}` (the shadows, on main): read only, for case (b)'s ground mesh; not edited.
- `CMakeLists.txt`, `docs/macos.md`, `docs/gta2-remaster-audit.md`, `docs/PROGRESS.md`, `README.md`: every plan.

## Global Constraints

- **Platform:** macOS ARM64 (Apple Silicon) only. Metal is the only graphics API. No Vulkan, MoltenVK, DXVK, Wine, CrossOver or Rosetta.
- **Dependencies:** none new. The Python is standard library only, run with `python3 -I`.
- **Game logic:**
  - Drawing only: guest memory is read, never written. Physics, collisions, scripts, missions and AI are untouched.
  - `tools/compare_gta2_replay.py` reports 0 differing ticks with "3D effects" on and off.
  - **Never the game's `rand`:** every draw-side choice (which of the four flashes, a turn) comes from a hash of the sprite's address and the tick, like `hash01` in `gta2_view3d_fx.m`.
  - **A type 8 sprite's `+8` is never read as an object.** The trace may print the sprite's own words; it never dereferences them.
- **Other games:** GTA 1, GTA London 1969 and GTA London 1961 are untouched; all of this runs only in GTA2's 3D view.
- **Isolation:** the new code lives in GTA2-only files.
- **No game files distributed:**
  - Nothing from the disc enters the repo or a release.
  - Real conversions go to `/private/tmp/claude-501/s/141904988071/scratchpad/shots-cache/` until Task 8's install.
  - The owner's `build-macos/bin` changes only there.
- **Honest:**
  - No stubs, hacks or artificial returns.
  - **No effect without a source:** each new effect is born of a sprite the game drew or a state the game keeps. No invented gravity, velocity, casings or blood.
  - **Exact ranges, no margin:** only what the trace saw. These stay GTA2's:
    - the ambient dot `0x10`;
    - the fire's sparks `0x03..0x11`;
    - the smoke `0x61..0x6E` (still the fire plan's `0x60..0x6E` class).
  - A cache without the new textures logs `[3d] fx: convert again for GTA III shots` once. The jet still works from the `flame` role; everything else stays the game's sprite.
- **Blend rule:** a BC1 texture is only ever added (`SRCALPHA, ONE`). What darkens (`bullethitsmoke`, `bloodsplat2`, `bloodpool_64`) is BC3, drawn see-through (`SRCALPHA, INVSRCALPHA`). `blood` (BC1) is not used.
- **Every effect optional:** all of it follows "3D effects" (`[game] fx3d=gta3|sprites`). There is no new option (spec decision 9). With `sprites`, nothing here runs.
- **Memory:**
  - The tracker, the puffs and the flashes are fixed arrays. No allocation per frame or per particle.
  - `leaks` is the same with "3D effects" on and off.
- **Values pinned by the spec:**
  - **Ranges seen:** jet `0x49..0x58` (`0x49` only on the spawn tick); electro `0xAF..0xBE`. Bullet and spark ranges come from Task 1, expected `0xC5..0xC8` and `0x7F..0x82`.
  - **Lives:** jet 12 ticks, 0.245 to 0.545 block; electro 4 ticks, about 0.27 block; bullet 3 ticks.
  - **Electro:** a `streek` ribbon along its own axis, the length of its corners, added, in the measured mean colour of GTA2's frame, plus a fainter `coronastar` point in the middle.
  - **Bullet:** a `streek` ribbon from one tick's travel behind to the current place; on its first tick, its image's length. Fixed width 0.03..0.06 block.
  - **Sparks:** stretched along their last tick's motion, added; a still one is a `white` point.
  - **Puff:** `bullethitsmoke`, see-through, about 0.5 s, growing and fading, on the game's time (it stands while paused). One per impact group: the new dots of one tick within 0.25 block of each other.
  - **Flash:** one of `gunflash1..4` by the hash (address, tick), camera-facing, added, for one game tick (1/30 s).
    - It sits at the barrel when people Part C draws the shooter with a GTA III weapon, else at the bullet's first place.
    - The shooter is the bullet's own field if Task 1 finds one, else the nearest person drawn with a weapon within 0.75 block behind the bullet's first place.
    - A shotgun's bullets of one tick and one shooter make one flash.
    - The flamethrower and the electro gun get none.
  - **Blood:** case (a), (b) or (c) of spec stage 5, set by Task 1. In case (c) none is drawn (the owner's decision).
- **Silent and slotted:**
  - Every test and game run uses `GTA_AUDIO_MUTE=1`.
  - Every build and game run goes through `zsh /Users/erik-martins/Desktop/recomp-new-worl/work/scripts/slot.sh "WHAT (recomp-new-worl): ~N min" CMD...`.
- **Build gate:** before each commit that touches C, Objective-C or CMake: `zsh /Users/erik-martins/Desktop/recomp-new-worl/work/scripts/slot.sh "build+ctest (recomp-new-worl): ~8 min" zsh -c 'cmake --build build-macos && GTA_AUDIO_MUTE=1 ctest --test-dir build-macos --output-on-failure'`. It builds every target, `gta1` included, and must pass.
- **Test batching (the owner's rule):**
  - Game runs (captures, replay, fps, leaks) happen once, in Task 8.
  - Tasks 2–7 do build, ctest and review only.
  - Task 1 is the trace and the exception.
- **Addresses:** every GTA2 address is cited where it is used, from the research, and checked in the lift.
- **Commits:** in English, starting "GTA3 shots for GTA2's 3D view: ...". No Co-Authored-By and no tool attribution. Each commit names its files (`git commit -- <paths>`); this checkout is shared.

## Review Focus

1. **A sprite address reused by a new particle, or one that comes back after a gap.** It is newborn: a new flash or puff where due, and never a ribbon stretched from the old particle's place. Pinned by Task 4's `test_track_reused` and `test_track_gap`.
2. **A ribbon whose axis points at the camera, or has zero length** (a bullet on its first tick, a still spark). It is still a visible camera-facing quad, with no NaN. Pinned by Task 3's `test_ribbon_axis_at_camera` and `test_ribbon_zero_length`.
3. **An old cars cache** (v2, or v3 without the shot textures), or a texture of the wrong format. The jet stays GTA III; the other kinds stay sprites; one log line. A BC1 texture never goes see-through. Pinned by Task 2's `test_shot_wrong_format` and Task 3's `test_have_kinds`.
4. **A pause or a level change mid-burst.** Puffs stand while paused. The tracker, puffs and flashes empty on a level or view restart (`reset`). Pinned by Task 5's `test_puff_pause` and Task 4's `test_track_reset`.
5. **A burst:** a shotgun's several bullets a tick, or the electro gun's 16 sprites a tick held for seconds. One flash per shooter per tick. Full tables replace their stalest entry and count it, with no allocation. Pinned by Task 6's `test_flash_shotgun_once`, Task 4's `test_track_full`, Task 5's `test_puff_pool_full`, and Task 8's fps run with the electro gun firing nonstop.

---

### Task 1: Stage 0a, the weapon particles traced (trace)

**Files:**
- Modify: `src/macos/gta2_view3d.m`:
  - add `shots_on()` (`GTA2_3D_CHECK=shots`, a word beside `fire`);
  - in `fx_read`'s check branch, for every type 8 sprite whose rel is outside the known ranges, a fixed table of 1024 entries by address. The known ranges are `g3fx_classify` ≠ NONE, plus `0x00`, `0x10` and `0x03..0x11`.
  - At each tick of a sprite's life, one line with:
    - the address, the rel and the image's pixel size;
    - the place, the angle (`MEM16(spr)`) and the four corners (`[[spr+4]+0x0C+8k]`);
    - the sprite's own words `+0x00..+0x34`, printed raw and never dereferenced;
    - the nearest K_PED of the frame: its ped pointer, `anim_state`, `ped_flags` and heading, and its distance.
  - The lines are capped at 400 a second, and the cap is said.
- Create, untracked:
  - `work/shots/shots.sh`, from `work/fire/fire.sh` with `CHECK=shots`;
  - `.superpowers/sdd/fx2-research/shots-findings.md`.
- Modify:
  - `docs/superpowers/specs/2026-12-11-gta2-3d-shots-gta3-design.md`: a dated section "Resultado da etapa 0" in Portuguese, with the ranges and the blood case (a, b or c). The spec asks for this.
  - `docs/gta2-remaster-audit.md`: a dated section in Portuguese.

**Interfaces:**
- Produces, for Tasks 3–7 (in the findings, then in the code as named constants with a citation):
  - `G3SH_BULLET_LO/HI` and `G3SH_SPARK_LO/HI`, the exact ranges seen; `G3SH_BLOOD_LO/HI` in case (a);
  - `G3SH_BULLET_BIRTH`, the rel at spawn (expected `0xC5`), and whether 0xC5 can also be blood;
  - `V3D_FX_AXIS`: which corner pair is the image's long axis (`0→3` or `0→1`), for the bullet, the jet and the electro gun;
  - whether an address keeps one particle for its whole life, and whether a reused address restarts at its birth rel;
  - whether the impact dots start where the bullet's last place was, and whether they move;
  - `G3SH_SHOOTER_WORD`: the sprite word holding the shooter, or none;
  - the share of the player's bullets that the proximity rule (0.75 block behind the first place) gives to the player;
  - `G3SH_SPRITE_FLASH`: 1 if GTA2's ped shooting frames (0x73..0x82, 0x8B) already draw a flash, from the ped sheet `work/peds2/sheet0.png` and an atlas dump;
  - BASE in wil, ste and bil.

- [ ] **Step 1: Read what exists first.**
  - The people trace's runs in `work/peds2/` (`wpn1`, `wpn2`, `wpn4`, `run1`.., `README.txt`, `ROTEIRO-DONO.txt`): any shot at a ped or run-over already there, and its captures.
  - The fire runs `work/fire/flame1..3`.
  - Write in the findings what they already answer; those parts are not run again (spec stage 0a).
- [ ] **Step 2: Implement the trace and run the build gate.** `GTA2_3D_CHECK=fire` and `peds` keep their output byte for byte.
- [ ] **Step 3: Runs** in wil with `GODOFGTA`, `x` to change weapon and `ctrl` to fire, 3D on, silent, through the slot, with captures at the shots:
  - pistol, machine gun and shotgun into a wall and into a ped;
  - running over a ped;
  - the flamethrower and the electro gun on a ped;
  - one short run each in ste and bil, for BASE.

  `GTA2_3D_ATLAS_DUMP` covers the ped's shooting frames.
- [ ] **Step 4: Write the findings and the spec's section.**
  - **Stop and ask the owner** if the proximity rule gives the player fewer than 90% of the player's own bullets (spec: "se a regra de proximidade ... errar muito ... parar e me chamar").
- [ ] **Step 5: Replay compare,** trace on against off. Expected: 0 differing ticks.
- [ ] **Step 6: Build gate.** Commit: "GTA3 shots for GTA2's 3D view: the weapon particles traced".

### Task 2: Stage 0b, the shot textures in the cars cache

**Files:**
- Modify:
  - `tools/gta3_xbox_cars.py`:
    - add `SHOT_TEXTURES`, ten (name, mode) pairs: `gunflash1..4`, `streek`, `white` and `coronastar` with `"add"`; `bullethitsmoke`, `bloodsplat2` and `bloodpool_64` with `"blend"`;
    - stored by name in `textures.bin` from `models/particle.txd`, no index line, in `env_map`'s particle pass;
    - a texture whose format does not fit its mode (add needs BC1, blend needs BC3) is left out and named.
  - `tests/gta3_xbox_cache_test.py`: `synthetic_disc` takes an optional `{name: format}` for its particle textures.

**Interfaces:**
- Produces:
  - **A summary line:** `shots: <names> from particle.txd; not in particle.txd: <names>; wrong format (left out): <name> (<fmt>, wants <fmt>)`, with each clause only when it applies.
  - The cache format and version are unchanged (spec decision 2).

- [ ] **Step 1: Write the failing tests:**
  - `test_synthetic_shots`: all ten are in `textures.bin` by name, and the summary line says so.
  - `test_shots_absent`: `particle.txd` without them gives the "not in particle.txd" clause and a cache that still converts.
  - `test_shot_wrong_format`: `streek` given as BC3 and `bloodpool_64` as BC1 are both left out and named.
  - `test_real_convert` (gated on `GTA3_XBOX_ISO`) also checks:
    - all ten present;
    - `gunflash1..4`, `streek`, `white` and `coronastar` are BC1;
    - `bullethitsmoke`, `bloodsplat2` and `bloodpool_64` are BC3.
- [ ] **Step 2: Run** `python3 -I -m unittest tests/gta3_xbox_cache_test.py -v`. Expected: FAIL.
- [ ] **Step 3: Implement.** Convert into the scratch `shots-cache/` and record the summary. Run the tests: PASS.
- [ ] **Step 4: Commit:** "GTA3 shots for GTA2's 3D view: the shot textures kept by name".

### Task 3: Stage 1, the flamethrower's jet and the electro gun

**Files:**
- Modify:
  - `src/macos/gta2_fx3d.{c,h}`: the classes and the jet and electro ranges;
  - `tests/gta2_fx3d_test.c`: `test_classify_base`'s line `g3fx_classify(0x50) == G3FX_NONE` becomes `G3FX_JET`.
- Create:
  - `src/macos/gta2_shots3d.h` and `src/macos/gta2_shots3d.c`, with this task's part;
  - `tests/gta2_shots3d_test.c` (CTest `gta2_shots3d`, ASan and UBSan).
- Modify:
  - `src/macos/gta2_view3d_fx.{h,m}`;
  - `src/macos/gta2_view3d.m`:
    - `v3d_sprite_t` gains `uint32_t va`, set from `g_pend_va`;
    - `fx_take` fills the new fields;
    - the electro colour is measured where the sprite's texels are copied (beside `fire_note_image`'s call), from the surface's `argb` the way `arrow_seen` reads it.
  - `CMakeLists.txt`.

**Interfaces:**
- Produces:
  - **In `gta2_fx3d.h`:**
    - `G3FX_PED_FLAME = 5` names the burning ped's flames, today's literal 5 in `gta2_view3d_fx.m`;
    - `G3FX_JET = 6`, `G3FX_ELECTRO = 7`, `G3FX_BULLET = 8`, `G3FX_SPARK = 9`, `G3FX_BLOOD = 10`, `G3FX_KINDS = 11`;
    - ranges in this task: `{0x49, 0x58, G3FX_JET}` and `{0xAF, 0xBE, G3FX_ELECTRO}`.
  - **In `gta2_view3d_fx.h`:** `v3d_fx_sprite_t` gains:
    - `uint32_t addr` (the sprite's address);
    - `float axis[3]`, `len`, `wid` (by `g3sh_axis`);
    - `uint32_t tick` (`g_game_n`).
  - **In `gta2_shots3d.h`:**
    - `int g3sh_axis(const float corner[4][3], int edge, float axis[3], float *len, float *wid)`. `edge` 0 takes 0→3 and 1 takes 0→1 (`V3D_FX_AXIS` from Task 1). The axis is unit in xy (z 0), `len` its side and `wid` the other. It returns 0, or −1 for a degenerate side (the axis is then (1, 0, 0) and len 0).
    - `void g3sh_ribbon(const float a[3], const float b[3], float width, const float eye[3], const float right[3], float out[4][3])`. The corners are a−s, a+s, b+s, b−s, with s = normalize((b − a) × (eye − mid)) · width/2. When that cross product is under 1e-6, or a = b, s = right · width/2.
    - `int g3sh_mean_rgb(const uint32_t *argb, const uint8_t *keyed, int stride, int x0, int y0, int w, int h, float rgb[3])`: the mean of the texels not keyed and with alpha ≥ 0.5. It returns how many (0: rgb untouched).
    - `enum { G3SH_GUNFLASH1, G3SH_GUNFLASH2, G3SH_GUNFLASH3, G3SH_GUNFLASH4, G3SH_STREEK, G3SH_WHITE, G3SH_CORONASTAR, G3SH_SMOKE, G3SH_SPLAT, G3SH_POOL, G3SH_TEXS };` and `extern const char *const g3sh_tex_name[G3SH_TEXS]` (the converter's names).
    - `int g3sh_have(const int tex[G3SH_TEXS], int kind)`: whether a `G3FX_*` kind can be drawn from these indices (−1 absent):
      - JET always (it uses the `flame` role);
      - ELECTRO needs STREEK and CORONASTAR;
      - BULLET needs STREEK;
      - SPARK needs STREEK and WHITE;
      - BLOOD needs SPLAT or POOL, by case.
  - **In `gta2_view3d_fx.h`:** `void gta2_view3d_fx_electro_colour(const float rgb[3], int texels)`, called once a level by `gta2_view3d.m` when it measured the electro frame.

- [ ] **Step 1: Write the failing tests:**
  - **`gta2_fx3d`:**
    - `test_classify_jet_electro`: 0x48 EXPLOSION, 0x49 and 0x58 JET, 0x59 NONE, 0xAE NONE, 0xAF and 0xBE ELECTRO, 0xBF NONE;
    - 0x10, 0x00 and 0x03..0x11 NONE, and 0x61..0x6E SMOKE, all unchanged;
    - the jet's phase and len over 16 frames.
  - **`gta2_shots3d`:**
    - `test_axis`: corners of a 4×32 image laid north–south give axis (0, ±1, 0), len 0.5 and wid 0.0625;
    - `test_axis_degenerate`;
    - `test_ribbon_flat`: a = (0,0,0), b = (1,0,0), eye (0.5, 0, 5) and width 0.1 give corners at y ±0.05;
    - `test_ribbon_axis_at_camera`: the eye on the line through a and b gives the `right` fallback, all corners finite;
    - `test_ribbon_zero_length`: a = b gives a square of side `width` across `right`, finite;
    - `test_mean_rgb`: keyed and half-alpha texels are left out; an all-keyed image returns 0;
    - `test_have_kinds`: with STREEK only, BULLET yes, SPARK no, ELECTRO no, JET yes.
- [ ] **Step 2: Run** `ctest -R "gta2_fx3d|gta2_shots3d"`. Expected: FAIL.
- [ ] **Step 3: Implement the drawing.**
  - **Texture lookup in `gta2_view3d_fx.m`:** looks the ten names up once a cache (keyed like `g_tex_said_key`) into `int g_shot[G3SH_TEXS]`. When a kind's textures are absent, it logs `[3d] fx: convert again for GTA III shots (the cars folder has no <names>)` once, and those sprites stay the game's.
  - **`fxq_t`** gains `float p[4][3]` and `uint8_t corners`: when set, `build()` uses the four corners instead of the camera-facing square. The uvs follow `p[0]` top-left round to `p[3]` bottom-left.
  - **Jet:**
    - a camera-facing quad as the fire's, its texture from the `flame` role by phase / 16;
    - the size is the corners' larger side × (1 + `FIRE_GROW` · t), added;
    - its alpha is `1 − (1 − FIRE_ALPHA_END) · t`, times the fade.
  - **Electro:**
    - a `g3sh_ribbon` of `streek`, from `pos − axis·len/2` to `pos + axis·len/2`, width `wid`, added;
    - its colour is the measured mean, its alpha `ELECTRO_ALPHA · (1 − t)`;
    - a `coronastar` quad at the middle, side `ELECTRO_STAR · wid`, alpha `ELECTRO_STAR_ALPHA · (1 − t)`;
    - until the colour is measured, the electro sprite stays the game's and is counted ("electro: colour not measured yet"). No colour is invented.
    - The by-eye constants are named in `gta2_view3d_fx.m`: `ELECTRO_ALPHA 0.9`, `ELECTRO_STAR 1.5`, `ELECTRO_STAR_ALPHA 0.45`.
  - **The open log** says once the shot textures found and the electro colour, as `#RRGGBB` with its texel count.
  - **The 5 s line** gains jets and electro pieces.
- [ ] **Step 4: Build gate.** Commit: "GTA3 shots for GTA2's 3D view: the flamethrower's jet and the electro gun".

### Task 4: Stage 2, bullets and sparks, followed by address

**Files:**
- Modify:
  - `src/macos/gta2_fx3d.{c,h}`: the BULLET and SPARK ranges, exactly as Task 1 found them;
  - `src/macos/gta2_shots3d.{c,h}`;
  - `src/macos/gta2_view3d_fx.m`;
  - the tests.

**Interfaces:**
- Produces:
  - **The table:**
    - `#define G3SH_TRACK 1024` and `#define G3SH_STALE 3` (ticks);
    - `typedef struct { uint32_t addr, tick0, tick; int rel; float pos[3], motion[3]; uint8_t used, has_motion; } g3sh_slot_t;`
    - `typedef struct { g3sh_slot_t s[G3SH_TRACK]; uint32_t replaced; } g3sh_track_t;`
  - `void g3sh_track_init(g3sh_track_t *t)`: empty, counters 0; also the `reset`.
  - `const g3sh_slot_t *g3sh_track_note(g3sh_track_t *t, uint32_t addr, int rel, const float pos[3], uint32_t tick, int *born)`:
    - **Born:** the address is not held, its rel went back (`rel < slot.rel`), or it was last seen more than `G3SH_STALE` ticks ago.
    - **A newborn** has `has_motion` 0.
    - **On a later tick:** `motion` = pos − the place noted at the previous tick's first sighting, and `has_motion` 1. Further sightings in the same tick change nothing.
    - **Full:** the slot least recently seen is replaced, counted in `replaced`. It never returns NULL.
  - `void g3sh_track_age(g3sh_track_t *t, uint32_t tick)` frees slots unseen for more than `G3SH_STALE` ticks.
  - **Constants**, by eye and named: `G3SH_BULLET_W 0.045f` (within the spec's 0.03..0.06) and `G3SH_SPARK_W 0.02f`.

- [ ] **Step 1: Write the failing tests:**
  - **`gta2_fx3d`:** `test_classify_bullet_spark`, with the exact edges and the neighbours of Task 1's ranges as NONE (or the class already there).
  - **`gta2_shots3d`:**
    - `test_track_same`: one address over ticks 10, 10 and 11 (moved by (0.2, 0, 0)) is born once, then has motion (0.2, 0, 0).
    - `test_track_reused`: the same address with rel 0xC8, then 0xC5, is born again with no motion.
    - `test_track_gap`: seen at tick 10, then at tick 15, is born again.
    - `test_track_reset`: init after notes empties every slot.
    - `test_track_full`: 1025 addresses give `replaced` 1, and the first address is the one gone.
- [ ] **Step 2: Run.** Expected: FAIL.
- [ ] **Step 3: Implement.**
  - **Tracking:** each BULLET and SPARK sprite is noted, and the table is emptied on the effects' `reset`.
  - **Bullet:** a `streek` ribbon, width `G3SH_BULLET_W`, added, from `pos − motion` to `pos`. A newborn's ribbon runs `len` along its axis, ending at `pos`.
  - **Spark:** moving, a `streek` ribbon from `pos − motion` to `pos`, width `G3SH_SPARK_W`; still or newborn, a `white` camera quad of the corners' larger side. Both added.
  - No gravity or velocity is added: the motion is the game's.
  - **The 5 s line** gains bullets, sparks and the table's `replaced`.
- [ ] **Step 4: Build gate.** Commit: "GTA3 shots for GTA2's 3D view: bullets and sparks".

### Task 5: Stage 3, the impact puff

**Files:**
- Modify: `src/macos/gta2_shots3d.{c,h}`, `src/macos/gta2_view3d_fx.m` and the tests.

**Interfaces:**
- Produces:
  - `int g3sh_groups(const float (*p)[3], int n, float within, int group[])`: single-link groups of the points closer than `within`. `group[i]` is the index of its group's first point; it returns the number of groups.
  - **The puff pool:**
    - `#define G3SH_PUFFS 64` and `#define G3SH_PUFF_LIFE 0.5f`;
    - `G3SH_PUFF_SIZE0 0.25f` and `G3SH_PUFF_SIZE1 0.6f`, `G3SH_PUFF_ALPHA0 0.7f`, by eye;
    - `typedef struct { float pos[3], born, t, size, alpha; uint32_t seq; uint8_t live; } g3sh_puff_t;`
    - `typedef struct { g3sh_puff_t p[G3SH_PUFFS]; uint32_t nlive, replaced, seq; } g3sh_puffs_t;`
  - `void g3sh_puffs_init(g3sh_puffs_t *q)`.
  - `void g3sh_puff_emit(g3sh_puffs_t *q, const float pos[3], float now)`: when full, it replaces the oldest and counts it.
  - `void g3sh_puffs_step(g3sh_puffs_t *q, float now)`: t = age / life; dead past 1, or when time went back. Size and alpha are linear in t, from SIZE0 to SIZE1 and from ALPHA0 to 0.

- [ ] **Step 1: Write the failing tests:**
  - `test_groups`: points (0,0), (0.2,0) and (3,0) with within 0.25 give 2 groups, and the first two share index 0.
  - `test_puff_step`: born at 1.0, at 1.25 t = 0.5, size 0.425 and alpha 0.35; at 1.6 it is dead.
  - `test_puff_pause`: stepping twice at the same time leaves it unchanged.
  - `test_puff_pool_full`: 65 emits give `replaced` 1 and the first gone.
- [ ] **Step 2: Run.** Expected: FAIL.
- [ ] **Step 3: Implement.**
  - **Emission:** each frame, the sparks born this frame are grouped with `within` 0.25, and one puff is emitted per group at its first point, at the effects' `level_t`.
  - **The pool** follows the effects' time and `reset`, as `g_pool` does.
  - **Drawing:** `bullethitsmoke`, see-through, camera-facing, colour `ENGINE_SMOKE_GREY × U.tint`, sorted with the other quads by distance.
  - **The 5 s line** gains puffs (live, most, replaced).
- [ ] **Step 4: Build gate.** Commit: "GTA3 shots for GTA2's 3D view: a smoke puff where a shot lands".

### Task 6: Stage 4, the muzzle flash

**Files:**
- Modify:
  - `src/macos/gta2_shots3d.{c,h}`;
  - `src/macos/gta2_view3d_fx.{h,m}`;
  - `src/macos/gta2_view3d.m`: the frame's armed people, handed to the effects;
  - the tests.
- Only if people Part C is closed without a barrel point:
  - `tools/gta3_xbox_cars.py`: the weapon model's named points gain `muzzle`. It comes from `data/weapon.dat`'s fire offset if the disc has one (check it), else from the front of the model's box along its long axis.
  - `tests/gta3_xbox_cache_test.py`.
  - No format change: the `.g3m` already carries named points.

**Interfaces:**
- Consumes: if `git grep -n gta2_view3d_peds_muzzle src/macos` finds it (people Part C), `int gta2_view3d_peds_muzzle(uint32_t ped, float pos[3], float dir[3])`. It returns 1 when that ped is drawn this frame with a GTA III weapon, with the barrel's tip and direction.
  - If it is not there, this task does not write it (Part C owns it). There are no candidates, every flash goes at the bullet's first place (spec decision 7), and the report hands Part C this exact signature.
- Produces:
  - `typedef struct { uint32_t ped; float pos[3], muzzle[3], dir[3]; } g3sh_gun_t;`
  - `int g3sh_pick_shooter(const g3sh_gun_t *g, int n, uint32_t owner_hint, const float first[3], const float dir[2])`:
    - the candidate whose `ped` equals `owner_hint` (nonzero, from `G3SH_SHOOTER_WORD`);
    - else the nearest candidate within 0.75 block of `first` in xy, with `dot(first − pos, dir) ≥ 0` (behind the bullet);
    - else −1.
  - `int g3sh_flash_pick(uint32_t addr, uint32_t tick)` returns 0..3 from a hash of both, the `hash01` mix.
  - `typedef struct { uint32_t tick; int n; int shooter[32]; float pos[32][3]; } g3sh_flashes_t;`
  - `int g3sh_flash_new(g3sh_flashes_t *f, uint32_t tick, int shooter, const float pos[3])`:
    - The list empties when the tick changes.
    - It returns 0 for a shooter ≥ 0 already flashed this tick, or for a shooter of −1 within 0.75 block of an earlier ownerless flash this tick.
    - Otherwise it records and returns 1. A 33rd flash in one tick returns 0, counted.
  - `G3SH_FLASH_SIZE 0.25f` (block, by eye) and `G3SH_SPRITE_FLASH` (Task 1).

- [ ] **Step 1: Write the failing tests:**
  - `test_pick_hint`: the owner hint wins over a nearer candidate.
  - `test_pick_behind`: a candidate 0.5 block behind is picked; one 0.5 in front is not; one 0.9 behind is not.
  - `test_flash_pick_stable`: (addr, tick) gives the same value twice; over 1000 addresses all four values occur.
  - `test_flash_shotgun_once`: five bullets of one tick and shooter 3 give one 1 and four 0s. Two ownerless bullets 0.3 apart give one; 2.0 apart give two.
  - `test_flash_next_tick`: the same shooter on the next tick gives 1.
- [ ] **Step 2: Run.** Expected: FAIL.
- [ ] **Step 3: Implement.**
  - **Shots:** a BULLET newborn (Task 4) is a shot.
  - **The shooter:** found by `g3sh_pick_shooter` over the frame's candidates. A shooter drawn as a sprite with `G3SH_SPRITE_FLASH` 1 gets no flash (spec anti-goal "clarão duplicado").
  - **The flash:** `g3sh_flash_new` gates it, at the candidate's `muzzle` or at the bullet's first place. The texture is `gunflash1..4` by `g3sh_flash_pick`, camera-facing, side `G3SH_FLASH_SIZE`, added.
  - **Its life:** it is drawn while the world tick equals its birth tick, from a fixed list of 32.
  - **The 5 s line** gains flashes at a barrel and flashes at the first place, and the shots with no shooter found.
- [ ] **Step 4: Build gate** (and the Python tests if the converter changed). Commit: "GTA3 shots for GTA2's 3D view: the muzzle flash".

### Task 7: Stage 5, blood as stage 0 found it

Only the case Task 1 wrote in the spec is built.

**Files, by case:**
- **(a) GTA2 has blood particles:**
  - `gta2_fx3d.{c,h}` gets the BLOOD range, exactly, without `G3SH_BULLET_BIRTH`;
  - `gta2_view3d_fx.m` draws each as a camera-facing `bloodsplat2`, see-through, its colour the texture × the game's shade, its size the corners', its alpha by age;
  - tests: `test_classify_blood` and `test_blood_not_bullet_birth`.
- **(b) The pool is in GTA2's dead-ped frame:** this waits for people Part B (the dead drawn as models) on main.
  - `gta2_view3d_fx.m` gets a fixed list of 64 decals: under each dead ped Part B draws as a model, a `bloodpool_64` laid on the ground by `v3d_shadow_mesh` (`gta2_view3d_shadow.h`, read only).
  - It is see-through, at `V3D_SHADOW_LIFT`, centred under the body.
  - It grows linearly over `G3SH_POOL_GROW_S` (2.0 s, by eye) to the pool's size measured on the sprite in Task 1.
  - It lasts while the game shows the body (the dead state, `+0x278 == 9`, from the people trace's findings) and goes with it.
  - The decals are drawn first in the effects' far-to-near order.
  - `gta2_shots3d` gains `float g3sh_pool_size(float age, float full)`; test `test_pool_grows` (0 at age 0, full at `G3SH_POOL_GROW_S` and after).
  - The test target links `gta2_view3d_shadow.c` and `gta2_view3d_map.c` for a `test_pool_mesh_on_ground` on a synthetic flat map.
- **(c) GTA2 draws no blood:** no code. The docs say so (the owner's decision: no blood without a source).

- [ ] **Step 1: Write the case's failing tests** (none for c). **Step 2: Run.** Expected: FAIL.
- [ ] **Step 3: Implement the case.** The 5 s line gains blood (particles or pools).
- [ ] **Step 4: Build gate.** Commit: "GTA3 shots for GTA2's 3D view: blood, as GTA2 draws it". In case (c), there is no commit here; Task 8's docs carry it.

### Task 8: Checked in the game, measured, written up and installed (the one game-run batch)

**Files:**
- Modify:
  - `docs/macos.md`: in the "3D effects" text, the shots, the convert-again note and the limits;
  - `docs/gta2-remaster-audit.md`: a dated section in Portuguese;
  - `docs/PROGRESS.md` and `README.md`.
- May modify, by capture only, each with a comment naming its capture:
  - `G3SH_BULLET_W`, `G3SH_SPARK_W` and `G3SH_FLASH_SIZE`;
  - `ELECTRO_*`;
  - the puff's size and alpha.

- [ ] **Step 1: Captures** into `work/shots8/`, before and after, `--3d`, with the scratch cache, Task 1's route:
  - the flamethrower's jet;
  - the electro gun;
  - a machine-gun burst into a wall (tracers, sparks, puffs);
  - a pistol shot up close (the flash, at the barrel if Part C has landed);
  - blood, if Task 7 drew any.

  Look at each against GTA III's look; adjust the by-eye constants.
- [ ] **Step 2: Honesty runs:**
  - a cars cache converted before Task 2: jet GTA III, the rest sprites, one line;
  - F10 "3D effects" toggled twice mid-burst, with captures: no doubled particle.
- [ ] **Step 3: Replay compare:** "3D effects" on and off, on Task 1's route. Expected: 0 differing ticks.
- [ ] **Step 4: Leaks:** the same count with "3D effects" on and off, after a 10-minute run with a city change and every weapon fired.
- [ ] **Step 5: Fps:** wil, 1080p and 4K, `--fps 120`, "GTA III" against "sprites", three alternating runs each, with the electro gun firing nonstop, the first window dropped. Expected: within the noise of the fire plan's figures.
- [ ] **Step 6: Docs.**
  - The ranges.
  - The blood case.
  - The electro gun as a design choice (spec decision 4).
  - What stays out: casings, the rocket's trail, the water jet, debris.
- [ ] **Step 7: Install.**
  - Convert the owner's disc into `build-macos/bin/gta3-cars/` again. This is the only write there.
  - Run the build gate. Commit: "GTA3 shots for GTA2's 3D view: checked, measured and written up".
