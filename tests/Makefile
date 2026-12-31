# Host-side tests and tools for the game logic.
# Run from the repository root:  make -f tests/Makefile
CC      ?= cc
CFLAGS  = -std=gnu2x -O2 -g -Wall -Wextra -Werror -ffp-contract=off
SAN     ?= -fsanitize=address,undefined -fno-sanitize-recover=undefined
OUT     = build/host
SRC     = $(wildcard src/game/*.c)
HDR     = $(wildcard src/game/*.h)

test: $(OUT)/test_game
	./$(OUT)/test_game

$(OUT)/test_game: tests/test_game.c $(SRC) $(HDR)
	@mkdir -p $(OUT)
	$(CC) $(CFLAGS) $(SAN) -o $@ tests/test_game.c $(SRC) -lm

$(OUT)/sim: tests/sim.c $(SRC) $(HDR)
	@mkdir -p $(OUT)
	$(CC) $(CFLAGS) -o $@ tests/sim.c $(SRC) -lm

sim: $(OUT)/sim

.PHONY: test sim
