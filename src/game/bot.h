// An automated player. It reads the world the same way a person reads the
// screen (positions, telegraphs, cooldowns) and produces controller input.
//
// It exists for three reasons: end-to-end tests that play the whole dungeon on
// a desktop, balance measurements, and an unattended "autoplay" ROM used to
// profile and screenshot the game in an emulator.
#ifndef BOT_H
#define BOT_H

#include "world.h"

typedef struct {
  uint8_t flow[MAP_H][MAP_W];
  int goal_tx, goal_tz;
  uint32_t tick;
  uint8_t prev_held;
  uint8_t skill;        // 0-100: chance to react to each threat, and how quickly
  uint8_t threat_ticks; // how long the current threat has been present
  uint8_t reacting;     // this threat was noticed
  int16_t stuck_ticks;
  int16_t jiggle_ticks;
  V2 jiggle_dir;
  V2 last_pos;
  Rng rng;
} Bot;

void bot_init(Bot *b, uint32_t seed, int skill);
Input bot_think(Bot *b, const World *w);

// Equip upgrades and throw away the weakest item when the bag is full.
// Returns true if anything changed.
bool bot_manage_inventory(World *w);

#endif
