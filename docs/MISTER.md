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
