# Saltgrave - N64 build. Run through ./build.sh so the pinned toolchain is used.
#
#   ./build.sh               -> saltgrave.z64
#   ./build.sh AUTOPLAY=1    -> saltgrave-autoplay.z64 (plays itself, logs performance)
#   ./build.sh SHOTS=1       -> saltgrave-shots.z64 (plays a fixed run and dumps frames;
#                               use scripts/shots.sh, which also builds the sheets)
#   ./build.sh SHOTS=2       -> saltgrave-motion.z64 (the same run, dumping short bursts of
#                               consecutive frames of each move; scripts/shots.sh --motion)
#   ./build.sh BENCH=1       -> saltgrave-bench.z64 (measuring on a console: plays one fixed fight,
#                               no frame cap, no save, numbers on screen; takes the A/B switches)
#   VALIDATE=1 (with any of these) adds the SDK's RDP validator, reporting to the debug log
#
# A/B switches for measuring on a console (overlay: L button). Each defaults to
# the shipped behaviour; any other value builds a ROM with the switch in its name.
#   FLOOR_FAST=0|2  0 floors depth-tested like the walls, 2 also not anti-aliased (default 1: no depth test)
#   VI_DEDITHER=0   video filter resamples only (default 1: plus anti-alias and de-dither)
#   LEVEL_LIGHTS=2  level lit by the hero's light and the brightest other (default 4)
#   HUD=0           no play HUD; floating numbers stay (default 1)
#   DEPTH=n         with AUTOPLAY=1 or BENCH=1: start at depth n with the character the balance
#                   simulator assumes there, on fixed seeds (default 0: the save, or a fresh character).
#                   Waves stop growing at depth 3, so DEPTH=3 is the heaviest fight there is
AUTOPLAY ?= 0
SHOTS ?= 0
BENCH ?= 0
VALIDATE ?= 0
FLOOR_FAST ?= 1
VI_DEDITHER ?= 1
LEVEL_LIGHTS ?= 4
HUD ?= 1
DEPTH ?= 0

ifeq ($(SHOTS),2)
override AUTOPLAY := 1
BUILD_DIR = build/motion
ROM       = saltgrave-motion
else ifeq ($(SHOTS),1)
override AUTOPLAY := 1
BUILD_DIR = build/shots
ROM       = saltgrave-shots
else ifeq ($(BENCH),1)
override AUTOPLAY := 1
BUILD_DIR = build/bench
ROM       = saltgrave-bench
else ifeq ($(AUTOPLAY),1)
BUILD_DIR = build/autoplay
ROM       = saltgrave-autoplay
else
BUILD_DIR = build/game
ROM       = saltgrave
endif

# Switched builds get their own objects and ROM name, so they never mix.
AB :=
ifneq ($(FLOOR_FAST),1)
AB := $(AB)-floor$(FLOOR_FAST)
endif
ifneq ($(VI_DEDITHER),1)
AB := $(AB)-vi$(VI_DEDITHER)
endif
ifneq ($(LEVEL_LIGHTS),4)
AB := $(AB)-lights$(LEVEL_LIGHTS)
endif
ifneq ($(HUD),1)
AB := $(AB)-hud$(HUD)
endif
ifneq ($(VALIDATE),0)
AB := $(AB)-validate
endif
ifneq ($(DEPTH),0)
ifneq ($(SHOTS),0)
$(error DEPTH works with AUTOPLAY=1 or BENCH=1: the capture tour is one fixed run)
endif
ifneq ($(AUTOPLAY),1)
$(error DEPTH works with AUTOPLAY=1 or BENCH=1: it replaces the saved character)
endif
AB := $(AB)-depth$(DEPTH)
endif
BUILD_DIR := $(BUILD_DIR)$(AB)
ROM       := $(ROM)$(AB)

ASSETS = build/assets
FS     = build/filesystem
GEN    = build/gen
N64_MKDFS_ROOT = $(FS)

include $(N64_INST)/include/n64.mk
include $(N64_INST)/include/t3d.mk

N64_ROM_TITLE      = "SALTGRAVE"
N64_ROM_SAVETYPE   = eeprom4k
N64_ROM_REGIONFREE = 1

N64_CFLAGS += -std=gnu2x -Isrc -I$(GEN) -DAUTOPLAY=$(AUTOPLAY) -DSHOTS=$(SHOTS) \
              -DFLOOR_FAST=$(FLOOR_FAST) -DVI_DEDITHER=$(VI_DEDITHER) \
              -DLEVEL_LIGHTS=$(LEVEL_LIGHTS) -DHUD=$(HUD) \
              -DBENCH=$(BENCH) -DVALIDATE=$(VALIDATE) -DDEPTH=$(DEPTH)

src  = $(wildcard src/*.c) $(wildcard src/game/*.c) $(wildcard src/n64/*.c)
objs = $(src:%.c=$(BUILD_DIR)/%.o) $(BUILD_DIR)/$(GEN)/meshes.o

all: $(ROM).z64

# ---- Generated art and sound ------------------------------------------------
# Everything under build/ is produced from the scripts in tools/.

$(GEN)/meshes.c: tools/gen_meshes.py tools/meshlib.py $(wildcard tools/art_*.py)
	@mkdir -p $(GEN)
	python3 tools/gen_meshes.py $(GEN)

$(GEN)/meshes.h: $(GEN)/meshes.c

$(ASSETS)/.textures: tools/gen_textures.py tools/meshlib.py $(wildcard tools/art_*.py)
	@mkdir -p $(ASSETS)
	python3 tools/gen_textures.py $(ASSETS)
	@touch $@

$(ASSETS)/.audio: tools/gen_audio.py
	@mkdir -p $(ASSETS)
	python3 tools/gen_audio.py $(ASSETS)
	@touch $@

build/fs.stamp: $(ASSETS)/.textures $(ASSETS)/.audio
	@rm -rf $(FS) && mkdir -p $(FS)
	$(N64_MKSPRITE) -f CI4 -o $(FS) $(ASSETS)/floor_a.png $(ASSETS)/floor_b.png $(ASSETS)/wall_a.png $(ASSETS)/wall_b.png $(ASSETS)/wall_c.png $(ASSETS)/trim.png $(ASSETS)/seal.png
	$(N64_MKSPRITE) -f I4 -o $(FS) $(ASSETS)/water.png $(ASSETS)/tx_*.png
	$(N64_MKSPRITE) -f RGBA16 -o $(FS) $(ASSETS)/icon_*.png
	$(N64_MKSPRITE) -f CI4 -o $(FS) $(ASSETS)/hud_*.png
	$(N64_MKFONT) --format CI4 -o $(FS) $(ASSETS)/font_small.fnt
	$(N64_MKFONT) --format CI4 -o $(FS) $(ASSETS)/font_big.fnt
	$(N64_MKFONT) --format CI4 -o $(FS) $(ASSETS)/font_title.fnt
	$(N64_AUDIOCONV) --wav-compress 1 -o $(FS) $(ASSETS)/sfx_*.wav
	$(N64_AUDIOCONV) --wav-compress 1 --wav-loop true -o $(FS) $(ASSETS)/mus_*.wav
	@touch $@

$(BUILD_DIR)/$(ROM).dfs: build/fs.stamp

# ---- ROM ------------------------------------------------------------------------

$(objs): | $(GEN)/meshes.h

$(BUILD_DIR)/$(ROM).elf: $(objs)

$(ROM).z64: $(BUILD_DIR)/$(ROM).dfs

clean:
	rm -rf build saltgrave*.z64

-include $(objs:.o=.d)

.PHONY: all clean
