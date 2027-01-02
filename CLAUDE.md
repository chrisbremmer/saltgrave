# Saltgrave

An original action RPG for the Nintendo 64, built as a real `.z64` ROM. The
target is the MiSTer N64 FPGA core and original hardware; development happens
in the ares emulator.

## Hard constraints

- 320x240, 30 frames per second, 4 MB of RAM as the baseline (Expansion Pak optional).
- Open-source toolchain only. Everything shipped is original to the project.
- The visual bar is `docs/ART_BIBLE.md`. Read it before any art, effects or UI work.
- ares is not timing-accurate. Numbers measured in it are emulator numbers:
  never report them as hardware performance.

## Commands

| Command | What it does |
| --- | --- |
| `./build.sh` | Build `saltgrave.z64` in the pinned Docker toolchain |
| `./build.sh AUTOPLAY=1` | Build a ROM that plays itself and logs `PERF` lines |
| `./build.sh BENCH=1` | Build the uncapped, fixed-seed measuring ROM for hardware (combine with `FLOOR_FAST`, `VI_DEDITHER`, `LEVEL_LIGHTS`, `HUD`; see `docs/MISTER.md`) |
| `./build.sh AUTOPLAY=1 DEPTH=3` | Self-playing (or, with `BENCH=1`, measuring) ROM that starts at depth 3 on fixed seeds with the simulator's character. Waves stop growing at depth 3, so this is the heaviest fight; its log ends each run with `TRIS` and `TRISBY` (triangles by category) |
| `make -f tests/Makefile` | Host tests for the game rules (must stay at 0 failed) |
| `make -f tests/Makefile sim && build/host/sim 200 0 90` | Balance simulator: runs, depth, bot skill |
| `scripts/shots.sh LABEL` | Build, run and decode a fixed tour of about 50 frames into `shots/LABEL/` (3 minutes) |
| `scripts/shots.sh --compare A B` | Before and after sheets for two labels |
| `scripts/shots.sh --motion LABEL` | 23 strips of each move sampled every few ticks, plus 11 every-tick strips of the contact frames, into `shots/LABEL/`; `index.txt` flags strips that are not clean (about 6 minutes) |
| `scripts/shots.sh --validate LABEL` | The fixed tour with the RDP validator on; counts its messages, with those from stretches the validator read twice set apart |
| `scripts/run-ares.sh [--4mb] [--mute] [--log FILE] [rom]` | Run a ROM in ares with project-local settings |
| `scripts/sdk-headers.sh` | Copy the pinned SDK headers to `build/sdk/include` for reading |
| `python3 tools/preview.py OUT.png [RIG...]` | Software render of the character rigs (needs Pillow) |

## Layout and ownership

| Path | Contents | Rule |
| --- | --- | --- |
| `src/game/` | Rules: combat, enemies, loot, levels, saves | Pure C, no SDK includes, deterministic; every change needs a host test |
| `src/n64/` | Rendering, level geometry, animation, effects, HUD, menus, sound, input | Reads the rules, never changes them |
| `tools/` | Generators for meshes, textures, fonts and audio | Standard-library Python; run inside the build |
| `tests/` | Host tests and the balance simulator | |

Two writers must never work in the same one of these areas at once. When work
is fanned out, each writer gets a private copy of the tree and a named list of
functions, returns a patch, and one integrator merges, builds and captures.

## Working loop

1. Change one thing.
2. Rules change: run the host tests. Presentation change: run `scripts/shots.sh`
   and compare against the previous label. For poses, effects and anything
   that moves, also run `scripts/shots.sh --motion`. Look at the pictures before claiming
   an improvement.
3. Build all three ROMs with zero warnings (`-Werror` is on).
4. Commit and push to `origin main`. Small verified steps.

## Reviewers

Three read-only agents live in `.claude/agents/`. Record what they find in `docs/REVIEWS.md`. Use them at checkpoints, not
continuously, and never more than three agents at once without asking the user.

- `art-critic`: judges a `shots/` set against the art bible. Run after an art pass.
- `n64-hardware-reviewer`: checks rendering and memory choices against real
  hardware limits. Run before relying on a new rendering technique.
- `playtest-analyst`: reads simulator and autoplay output for pacing and
  balance. Run after changing combat numbers, enemies or loot.

## Things that have already cost time

- The SDK is the Reality Dev Kit (`n64brew/realitydevkit`, branch `preview`),
  the continuation of libdragon. The include is still `<libdragon.h>`.
- Tiny3D front faces are counter-clockwise seen from outside.
- `t3d_frame_start()` already turns on bilinear filtering, anti-aliasing and
  dithering. Blocky textures mean too many texels per pixel, not a missing
  filter: keep stone at `PX 16` or below in `levelmesh.c`.
- Tiny3D's lighting mode carries over between passes. In additive mode every
  channel gets full light added, alpha included, so blended meshes lose their
  per-vertex transparency: set `T3D_LIGHTING_MODE_MUL` before any blended pass.
- `rspq_block_begin_reuse` on the per-frame 2D overlay block crashes the RSP with
  the pinned SDK ("Invalid overlay"). The block is freed and recorded again instead.
- Floors drawn with `AA_NONE` or `AA_REDUCED` show ragged dark lines along their
  joints. The level keeps `AA_STANDARD`; floors save cost by skipping the Z compare.
- Fog together with anti-aliasing forces the slower two-cycle pipeline. The
  level is drawn without fog for that reason; only characters use it.
- Call `t3d_matrix_push_pos(1)` once, then `t3d_matrix_set(mat, true)` per object.
- One `t3d_vert_load` takes at most 70 vertices.
- Text needs `rdpq_set_mode_standard()` first; `gfx_text` does this itself.
- Meshes are authored at 64 units per metre and drawn at 16 (`WORLD_SCALE`).
- The camera's eye sits at (+x, +z) of its target and looks toward (-x, -z):
  screen-up on the floor is (-1, -1), screen-right is (1, -1). Walls on the
  +x and +z sides of a room are the ones between the camera and the hero.
- ares writes save files to disk about every 30 seconds; killing it sooner
  loses the latest save and looks like a save bug.
- A telegraph must cover exactly what the rules hit, by one convention: the
  hero is hit when his centre is inside the outline. A charge hits at
  `enemy_radius + PLAYER_RADIUS + 0.15` from its axis (2.8 m across for a
  normal brute) and runs about 8.8 m or to a wall; the lane is drawn the hit
  radius further, because the last step of the run still hits that far ahead.
- The rules' clock (`w->tick`, `state_t`) stops on the death and victory
  screens while drawing goes on. Anything posed or timed from it freezes there:
  count such ages in `scene_tick`, and pose a copy of the enemy if it must move.
- The SDK's RDP validator sometimes reads one buffer of commands twice and
  then reports faults the RDP never saw, text as "CI without TLUT" above all
  (a few times per tour at most, different each run). Read the count "about
  what was drawn" from `scripts/shots.sh --validate`, not the raw log; the
  evidence is in `docs/STATUS.md`.
- `levelmesh.c` `tile_mats` must list every material `build_tile` emits for a
  tile type, or that material silently does not draw.
- The fixed capture run is depth 0, where a wave is at most 7 bodies. From
  depth 3 a wave is up to 11, and the triangle peak is about 1,900 higher.
  Judge a triangle or frame-time change with `DEPTH=3`, not the fixed run alone.
- `shots/` frames are the raw framebuffer. The console's video filter
  (resampling, anti-aliasing, de-dithering) is not applied to them.
