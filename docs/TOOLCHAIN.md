# Toolchain

## What was evaluated

The brief asked for libdragon with Tiny3D. Findings:

- `DragonMinded/libdragon` is archived. Development continues as the
  **Reality Dev Kit** at `n64brew/realitydevkit`. The API and the include
  (`<libdragon.h>`) are unchanged.
- Tiny3D needs the SDK's `preview` branch, so that is what is pinned.
- No proprietary SDK, headers or libraries are used.

## Pins

All in `toolchain/Dockerfile`; the image tag in `scripts/env.sh` encodes them.

| Component | Version |
| --- | --- |
| Base image | `ubuntu:22.04` by digest `f8094bc5...762f` |
| Compiler | GCC 16.2.0 for mips64-elf, release `toolchain-continuous-prerelease`, verified by SHA-256 |
| Reality Dev Kit | `preview` at commit `69b2092cd429fdd4184dd3c9a7caf8a12a99ec1b` |
| Tiny3D | `main` at commit `62e0695bab1b09d622b5a55bcee6e69446a77125` |
| Emulator | ares v148 (Homebrew cask), used only to run and test |

The compiler package is a rolling prerelease, so its URL can change. The
checksum makes a silent change fail the image build rather than alter the ROM.

## Reproducing the build

```bash
./build.sh
```

The first run builds the image (a few minutes). Every asset is generated from
the scripts in `tools/` during the build, so a clean checkout plus Docker is
all that is needed. To change a pin, edit the `ARG` in the Dockerfile and the
tag in `scripts/env.sh` together, rebuild, and run the tests and
`scripts/shots.sh`.

## Running in ares

```bash
scripts/run-ares.sh
```

The script keeps its own settings file under `emu/`, turns on Homebrew mode
(which carries the game's debug log) and leaves your normal ares settings
alone. A fresh settings file has no controller bindings: open
Settings, Input, Nintendo 64, Controller Port 1 once and map the stick,
A, B, Z, R, L, Start, C-Down, C-Left and the D-Pad to your gamepad or keyboard.
