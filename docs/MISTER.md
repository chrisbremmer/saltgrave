# MiSTer deployment and acceptance checklist

**Nothing here has been run on a MiSTer yet.** The game has only been run in
the ares emulator. Facts about the core below come from the README of
`MiSTer-devel/N64_MiSTer` as read on 2026-12-31; check it again when you set up.

## What the core needs

- An SDRAM module ("SDRAM of any size is required"; 32 MB is enough for a
  cartridge of up to 16 MB, and this ROM is 1.3 MB).
- The N64 PIF ROM as `boot.rom` (NTSC) in `/media/fat/games/N64/`. The core's
  README lists six boot files including PAL and 64DD ones. They are not
  included with the core and are not part of this project.
- The core accepts `.z64`, `.n64` and `.v64`.

## Deploy

1. Build: `./build.sh`. Copy `saltgrave.z64` to the SD card. The README does
   not name the ROM folder; `/media/fat/games/N64/` is the MiSTer convention.
2. Start the N64 core and load the ROM.
3. The core picks save type, CIC and Expansion Pak from its database and the
   ROM header when Auto Detect is on. A homebrew ROM is not in the database.
   The README does not say what happens then, so check the OSD and set by hand
   if needed: **save type EEPROM 4K**, **CIC 6102 (NTSC)**, Expansion Pak on
   or off (the game supports both).
4. Video: use the **Original (VI)** path with bilinear, dedither and
   antialiasing on. The game relies on those for its look.

## Acceptance checklist

Boot and basics

- [ ] ROM boots to the title screen with music.
- [ ] Title, intro card, play, inventory, death and victory screens all appear.
- [ ] Controller: stick and D-Pad move; A, B, Z, R, C-Down, Start, L all respond.
- [ ] No core error bits are raised. The README lists "render mode not
      implemented (two-pass or copy)" among its error bits; characters are
      drawn in two-cycle mode, so watch for missing or wrong characters.

Picture

- [ ] Floors and walls are smooth, with no dither grain and no dotted seams
      between tiles (compare with `docs/screenshots/`).
- [ ] Polygon edges are anti-aliased; HUD text is sharp and readable from the sofa.
- [ ] Nothing important is cut off: the HUD sits inside the visible picture on your display.
- [ ] Torch flames, telegraph shapes and the hero's glow look as in ares.

Performance (hold L for the overlay)

- [ ] 30 fps while walking through each of the five rooms.
- [ ] Frame rate in the busiest fight of the Ossuary Hall and the Flooded Nave.
- [ ] Frame rate in the boss fight with summoned husks.
- [ ] Note the worst `fps`, `ms`, `cpu`, `tris` and which room.
- [ ] Hitch length and any audio break when a new run starts.
- [ ] Repeat with the Expansion Pak off (4 MB): boots, plays a full run, heap figure.

Finding the limiting processor (benchmark ROMs)

The normal ROM caps at 30 fps, so it cannot show how much room is left. The
benchmark ROM plays one fixed fight by itself, with no cap, ignores and never
writes the save, and stops on a summary until reset. It plays faster than the
real game whenever frames take under 33 ms; that is expected. While it plays it
draws only one short line at the top: the number of the last five-second window
and its `load` (or `load n/a`).

Build six ROMs (each about a minute):

| Run | Command | ROM | Isolates |
| --- | --- | --- | --- |
| 1 | `./build.sh BENCH=1` | `saltgrave-bench.z64` | Baseline |
| 2 | `./build.sh BENCH=1 LEVEL_LIGHTS=2` | `saltgrave-bench-lights2.z64` | RSP vertex lighting |
| 3 | `./build.sh BENCH=1 FLOOR_FAST=2` | `saltgrave-bench-floor2.z64` | RDP fill on floors (no anti-aliasing there) |
| 4 | `./build.sh BENCH=1 VI_DEDITHER=0` | `saltgrave-bench-vi0.z64` | Video output memory bandwidth |
| 5 | `./build.sh BENCH=1 HUD=0` | `saltgrave-bench-hud0.z64` | 2D overlay cost |
| 6 | `./build.sh BENCH=1 DEPTH=3` | `saltgrave-bench-depth3.z64` | The heaviest fight: waves of up to 11 bodies, about 7,500 triangles at the peak |

Runs 1 to 5 play depth 0, where the largest wave is 7 bodies. Waves stop
growing at depth 3, so run 6 is the worst the game can ask for; its pages end
in `d3` and its summary in `depth3`. It plays a different run from the other
five, so compare it with run 1 by place, not frame for frame. In ares its peak
is in the Ossuary Hall, about 36 seconds in.

- [ ] First boot of run 1: the line at the top changes every 5 seconds. Check
      that `load` is a percentage that differs between a quiet room and a
      fight. If it says `load n/a`, the core does not provide the RDP counters:
      then trust only the period and `rsp` times and the differences between runs.
- [ ] Every run: leave the controller alone and photograph the final summary.
      It is the main comparison, because each place covers the same game frames
      in all five runs. A red "L page drawn" line means a page was on while it
      measured: run it again.
- [ ] Run 1, a second time: press L for the five-second page (again for the
      single-frame page) and photograph it in the Sluice, in the largest fights,
      in the boss's second phase and in the inventory. Drawing a page costs time,
      so do not use this pass's summary.
- [ ] Runs 3 and 4: also photograph the picture itself (floor joints, HUD text).

What the fields mean (all times in milliseconds):

- `period`: how long the game loop took, frame to frame, as the CPU saw it.
  This is the figure that decides. It is not rounded to vertical blanks: with
  three framebuffers the CPU runs ahead of the display.
- `late`: frames whose period exceeded 34.5 ms.
- `over33`: frames whose `work` exceeded 33.3 ms. It is an upper bound: never a
  miss by itself.
- `work`: CPU time plus RDP busy time. It adds two processors that run side by
  side, so it overstates, and it contains no RSP time.
- `cpu`: the loop without the render call. It leaves out the CPU work inside
  that call.
- `rdr` (the L page only): the render call. It includes waiting for room in the
  RSP's command queue, so it is not CPU time.
- `rsp`: from the time the RSP could start on a frame to the time it finished
  that frame's last command. An upper bound: it includes the RSP waiting for
  the RDP or for the CPU to send more, and audio mixed in between. Well under
  33 means the RSP is not the limit.
- `load`: RDP buffer-busy time over the period. `span` includes idle time and
  the RDP clock's `period` is only the sample length: never conclude from those
  two alone.

Audio is mixed at a fixed rate in real time, so a run faster than 30 fps
carries a little less of it in each frame than the real game does.

Reading run 1 (rules of thumb from the hardware review, not measurements):

- Every place has a mean period of 33.4 ms or less and `late` is essentially
  zero: 30 fps holds; stop there. A few late frames in thousands can be jitter
  from the CPU running ahead. Check the `max` column for how bad the worst was.
- `load` above about 80% where the period is over 33 ms: the RDP is the limit.
- Period over 33 ms with `load` well under 100%: suspect the CPU or the RSP.
  `rsp` near the period with `cpu` well under it points to the RSP; `rsp` well
  under the period points to the CPU. Confirm with run 2. Do not use `rdr` to
  decide.

Reading runs 2 to 5 against run 1, comparing period (`avg`, `max` and `late`):

- Run 2: only differs while more than two dynamic lights are on (the boss fight
  and spells), so read it in the chancel's row. Periods or `rsp` fall by more
  than about 2 ms: RSP vertex work is a limit.
- Run 3: period or `load` fall: RDP fill is a limit; check the floor joints on
  the real picture before adopting it.
- Run 4: note both the period and the picture.
- Run 5: a large drop in period: the HUD should be batched. The summary has no
  HUD column; the `hud` time is on the five-second page.

A pass on the MiSTer is strong evidence, not proof, for an original console:
the core is a reimplementation.

The normal ROM has the five-second page on L too (press again for the
single-frame page), without the `rsp` figure and with `late` counted from
41.7 ms, because its periods are capped.

Saves

- [ ] Win or die, power off from the OSD, power on: Continue shows the same level and depth.
- [ ] Power off during the "Saving" notice several times: the save is never lost
      (the previous one should load).
- [ ] The save survives a cold boot of the MiSTer. Note when the core writes
      the save file to the SD card (the README does not say for cartridges).

Play

- [ ] A full run from title to victory without a crash, twice.
- [ ] Thirty minutes of repeated runs with no slowdown or sound fault.
- [ ] Input feels immediate; note any delay compared with other N64 games on the same display.

Report back the unchecked items and the overlay numbers; they decide what is
optimised first.
