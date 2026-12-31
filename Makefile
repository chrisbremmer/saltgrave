# Saltgrave - N64 build. Run through ./build.sh so the pinned toolchain is used.
BUILD_DIR = build
ROM       = saltgrave

include $(N64_INST)/include/n64.mk
include $(N64_INST)/include/t3d.mk

N64_ROM_TITLE      = "SALTGRAVE"
N64_ROM_SAVETYPE   = eeprom4k
N64_ROM_REGIONFREE = 1

N64_CFLAGS += -std=gnu2x -Isrc

src  = $(wildcard src/*.c) $(wildcard src/game/*.c) $(wildcard src/n64/*.c)
objs = $(src:%.c=$(BUILD_DIR)/%.o)

all: $(ROM).z64

$(BUILD_DIR)/$(ROM).elf: $(objs)

clean:
	rm -rf $(BUILD_DIR) $(ROM).z64

-include $(objs:.o=.d)

.PHONY: all clean
