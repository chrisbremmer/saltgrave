# Saltgrave - N64 build. Run through ./build.sh so the pinned toolchain is used.
#
#   ./build.sh               -> saltgrave.z64
#   ./build.sh AUTOPLAY=1    -> saltgrave-autoplay.z64 (plays itself, logs performance)
#   ./build.sh SHOTS=1       -> saltgrave-shots.z64 (plays a fixed run and dumps frames;
#                               use scripts/shots.sh, which also builds the sheets)
#   ./build.sh SHOTS=2       -> saltgrave-motion.z64 (the same run, dumping short bursts of
#                               consecutive frames of each move; scripts/shots.sh --motion)
AUTOPLAY ?= 0
SHOTS ?= 0

ifeq ($(SHOTS),2)
override AUTOPLAY := 1
BUILD_DIR = build/motion
ROM       = saltgrave-motion
else ifeq ($(SHOTS),1)
override AUTOPLAY := 1
BUILD_DIR = build/shots
ROM       = saltgrave-shots
else ifeq ($(AUTOPLAY),1)
BUILD_DIR = build/autoplay
ROM       = saltgrave-autoplay
else
BUILD_DIR = build/game
ROM       = saltgrave
endif

ASSETS = build/assets
FS     = build/filesystem
GEN    = build/gen
N64_MKDFS_ROOT = $(FS)

include $(N64_INST)/include/n64.mk
include $(N64_INST)/include/t3d.mk

N64_ROM_TITLE      = "SALTGRAVE"
N64_ROM_SAVETYPE   = eeprom4k
N64_ROM_REGIONFREE = 1

N64_CFLAGS += -std=gnu2x -Isrc -I$(GEN) -DAUTOPLAY=$(AUTOPLAY) -DSHOTS=$(SHOTS)

src  = $(wildcard src/*.c) $(wildcard src/game/*.c) $(wildcard src/n64/*.c)
objs = $(src:%.c=$(BUILD_DIR)/%.o) $(BUILD_DIR)/$(GEN)/meshes.o

all: $(ROM).z64

# ---- Generated art and sound ------------------------------------------------
# Everything under build/ is produced from the scripts in tools/.

$(GEN)/meshes.c: tools/gen_meshes.py tools/meshlib.py
	@mkdir -p $(GEN)
	python3 tools/gen_meshes.py $(GEN)

$(GEN)/meshes.h: $(GEN)/meshes.c

$(ASSETS)/.textures: tools/gen_textures.py
	@mkdir -p $(ASSETS)
	python3 tools/gen_textures.py $(ASSETS)
	@touch $@

$(ASSETS)/.audio: tools/gen_audio.py
	@mkdir -p $(ASSETS)
	python3 tools/gen_audio.py $(ASSETS)
	@touch $@

build/fs.stamp: $(ASSETS)/.textures $(ASSETS)/.audio
	@rm -rf $(FS) && mkdir -p $(FS)
	$(N64_MKSPRITE) -f CI4 -o $(FS) $(ASSETS)/floor_a.png $(ASSETS)/floor_b.png $(ASSETS)/wall_a.png $(ASSETS)/wall_b.png $(ASSETS)/trim.png
	$(N64_MKSPRITE) -f I4 -o $(FS) $(ASSETS)/water.png $(ASSETS)/tx_*.png
	$(N64_MKSPRITE) -f RGBA16 -o $(FS) $(ASSETS)/icon_*.png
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
	rm -rf build saltgrave.z64 saltgrave-autoplay.z64 saltgrave-shots.z64

-include $(objs:.o=.d)

.PHONY: all clean
