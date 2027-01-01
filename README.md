# Saltgrave

An original dark-fantasy action RPG for the Nintendo 64: a hooded ember-knight,
a drowned abbey, loot that changes how you fight. It is real N64 homebrew, built
as a `.z64` ROM with an open-source toolchain, and aimed at the MiSTer N64 FPGA
core and original hardware.

**Status: early work in progress.** The first playable slice runs start to
finish in the ares emulator. It has not been run on a MiSTer or a console yet,
so hardware compatibility and performance there are unverified.

![Fighting in the Ossuary Hall](docs/screenshots/ossuary-fight.png)

![The Sluice](docs/screenshots/sluice.png)

![The Drowned Prior](docs/screenshots/drowned-prior.png)

![The seal in the Prior's Chancel](docs/screenshots/chancel-seal.png)

![Title screen](docs/screenshots/title.png)

## What is in the slice

- One class, the Ashwarden: a three-hit sword combo, a dodge roll, and two
  abilities that spend Ember (Cinder Sweep and Brand Lance).
- A five-room crypt: three enemy types with telegraphed attacks, elite
  variants, a treasure room and a boss, The Drowned Prior.
- Health, Ember, XP and levels, randomised weapons, armour and charms in four
  rarities with affixes, and legendary items that change an ability.
- Inventory and equipment screen, death and victory screens, deeper and harder
  runs after each victory, and saves to the cartridge EEPROM.

## Build

You need Docker. Everything else (compiler, Reality Dev Kit, Tiny3D) is pinned
inside the toolchain image, which is built the first time you run:

```bash
./build.sh
```

This produces `saltgrave.z64`. `./build.sh AUTOPLAY=1` builds
`saltgrave-autoplay.z64`, which plays itself and logs performance figures; it
is used for testing.

All art, fonts, sound effects and music are generated at build time by the
Python scripts in `tools/` (standard library only), so there are no binary
assets in the repository.

## Run

With [ares](https://ares-emu.net) installed (bind a controller once in its settings; see `docs/TOOLCHAIN.md`):

```bash
scripts/run-ares.sh
```

The script uses a project-local settings file and leaves your own ares
configuration alone. Add `--4mb` to run without the Expansion Pak.

## Controls

| Input | Action |
| --- | --- |
| Control Stick / D-Pad | Move |
| A | Attack (three-hit combo) |
| B | Dodge roll |
| Z | Cinder Sweep (35 Ember) |
| R | Brand Lance (25 Ember) |
| C-Down | Drink a flask |
| Start | Inventory |
| L | Performance overlay |

In the inventory: A equips, C-Left twice discards, B or Start closes.

## Tests

The game rules live in `src/game/` with no dependency on the console, so they
are tested on the host:

```bash
make -f tests/Makefile
```

## Screenshots of the whole game

```bash
scripts/shots.sh mylabel
```

builds a ROM that plays one fixed run and writes about fifty frames (every
room, the menus, the fights, the boss) to `shots/mylabel/`. Because the run is
the same every time, `scripts/shots.sh --compare before after` pairs two sets
picture by picture. It is how visual changes are checked.

`scripts/shots.sh --motion mylabel` plays the same run and writes one strip
per move (attacks, dodges, deaths, the boss's rise): 22 strips sampled every
few ticks, and 11 more showing the 12 consecutive frames around the moment an
attack lands. It is how animation and effect timing are checked.

`./build.sh BENCH=1` builds the measuring ROM for real hardware; see
[docs/MISTER.md](docs/MISTER.md).

## Documents

| File | Contents |
| --- | --- |
| `docs/STATUS.md` | What works, test results, measurements, known issues |
| `docs/ART_BIBLE.md` | The visual standard the game is held to |
| `docs/REVIEWS.md` | Findings from the art, hardware and playtest reviewers |
| `docs/TOOLCHAIN.md` | Pinned versions and how the build is reproduced |
| `docs/MISTER.md` | Deployment and acceptance checklist for the MiSTer |
| `docs/ROADMAP.md` | From this slice to a complete game |

## Layout

| Path | Contents |
| --- | --- |
| `src/game/` | Game rules: combat, enemies, boss, loot, levels, saves |
| `src/n64/` | Rendering, level geometry, animation, effects, HUD, menus, sound, input |
| `tools/` | Generators for models, textures, fonts and audio |
| `tests/` | Host-side tests and a balance simulator |
| `toolchain/` | Dockerfile with the pinned compiler and libraries |

## Toolchain

GCC for mips64-elf, the [Reality Dev Kit](https://github.com/n64brew/realitydevkit)
(the continuation of libdragon) and [Tiny3D](https://github.com/HailToDodongo/tiny3d),
each pinned to an exact revision in `toolchain/Dockerfile`. No proprietary SDK
is used.

## Licence

No licence has been chosen yet; until one is added, all rights are reserved.
Everything in this repository is original to the project.
