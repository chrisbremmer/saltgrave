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
writes the save, and stops on a summary until reset. Do not touch the
controller while it runs. It plays faster than the real game whenever frames
take under 33 ms; that is expected.

Build five ROMs (each about a minute):

| Run | Command | ROM | Isolates |
| --- | --- | --- | --- |
| 1 | `./build.sh BENCH=1` | `saltgrave-bench.z64` | Baseline |
| 2 | `./build.sh BENCH=1 LEVEL_LIGHTS=2` | `saltgrave-bench-lights2.z64` | RSP vertex lighting |
| 3 | `./build.sh BENCH=1 FLOOR_FAST=2` | `saltgrave-bench-floor2.z64` | RDP fill on floors (no anti-aliasing there) |
| 4 | `./build.sh BENCH=1 VI_DEDITHER=0` | `saltgrave-bench-vi0.z64` | Video output memory bandwidth |
| 5 | `./build.sh BENCH=1 HUD=0` | `saltgrave-bench-hud0.z64` | 2D overlay cost |

- [ ] First boot of run 1: the page at the top changes every 5 seconds. Check
      that its `load` figure is a percentage that differs between a quiet room
      and a fight. If it says `load n/a`, the core does not provide the RDP
      counters: then trust only the period times and the differences between runs.
- [ ] Every run: photograph the final summary. It is the main comparison,
      because each place covers the same game frames in all five runs.
- [ ] Run 1 also: photograph the page in the Sluice, in the largest fights, in
      the boss's second phase and in the inventory.
- [ ] Runs 3 and 4: also photograph the picture itself (floor joints, HUD text).

What the fields mean:

- `work`: CPU time plus RDP busy time, an estimate of what the frame would
  take. It contains no RSP time and overstates when the two overlap.
- `period`: real time between frames. The display only swaps on a vertical
  blank, so single frames land on 16.7, 33.4 or 50 ms.
- `over33`: frames whose work exceeds 33.3 ms. `late`: periods over 41.7 ms, a
  missed 30 fps beat.
- `load`: RDP buffer-busy time over the period. `span` includes idle time and
  `period` of the RDP clock is only the sample length: never conclude from
  those two alone.

Reading run 1 (rules of thumb from the hardware review, not measurements):

- No place has `over33` or `late` frames: 30 fps holds; stop there.
- `load` above about 80%: the RDP is the limit.
- Period over 33 ms with `cpu` plus `rdr` near or above 30 ms: the CPU.
- Period over 33 ms with `load` under about 60% and `cpu` under about 25 ms:
  the RSP, by elimination.

Reading runs 2 to 5 against run 1:

- Run 2: worst times fall by more than about 2 ms: RSP vertex work is a limit.
- Run 3: times or load fall: RDP fill is a limit; check the floor joints on
  the real picture before adopting it.
- Run 4: note both the time and the picture.
- Run 5: a large drop in `cpu` or `hud`: the HUD should be batched.

The same 5-second page is in the normal ROM on L (press again for the
single-frame page).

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
