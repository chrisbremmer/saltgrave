// Balance simulator: plays many runs with the bot and prints aggregate stats.
//   build/host/sim [runs] [depth] [skill]
#include <stdio.h>
#include <stdlib.h>

#include "../src/game/bot.h"
#include "../src/game/world.h"

static World w;
static Bot bot;

int main(int argc, char **argv)
{
  int runs = argc > 1 ? atoi(argv[1]) : 50;
  int depth = argc > 2 ? atoi(argv[2]) : 0;
  int skill = argc > 3 ? atoi(argv[3]) : 90;
  int wins = 0, deaths = 0, timeouts = 0;
  double ticks = 0, taken = 0, level = 0, potions = 0, boss_ticks = 0;
  int room_deaths[MAX_ROOMS + 1] = {0};
  uint32_t room_ticks[MAX_ROOMS] = {0};

  for (int s = 0; s < runs; s++) {
    Profile p;
    profile_new(&p);
    p.depth = (uint8_t)depth;
    // Deeper runs assume a character who has cleared the shallower ones.
    p.level = (uint8_t)(1 + depth * 5 > PLAYER_LEVEL_CAP ? PLAYER_LEVEL_CAP : 1 + depth * 5);
    Rng r; rng_seed(&r, 777 + s, 9);
    if (depth > 0) {
      p.equip[0] = item_roll(&r, 3 * depth + 2, SLOT_WEAPON, RARITY_RARE, 0);
      p.equip[1] = item_roll(&r, 3 * depth + 2, SLOT_ARMOR, RARITY_RARE, 0);
      p.equip[2] = item_roll(&r, 3 * depth + 2, SLOT_CHARM, RARITY_RARE, 0);
    }
    world_init(&w, &p, 9000 + s * 131);
    bot_init(&bot, 17 + s, skill);
    int potions_used = 0;
    uint32_t enter_tick[MAX_ROOMS] = {0};
    for (int i = 0; i < 30 * 60 * 30 && w.run_state == RUN_PLAYING; i++) {
      Input in = bot_think(&bot, &w);
      world_step(&w, &in);
      for (int e = 0; e < w.event_count; e++) {
        const Event *ev = &w.events[e];
        if (ev->type == EV_POTION) potions_used++;
        if (ev->type == EV_ROOM_ENTER) enter_tick[ev->a] = w.tick;
        if (ev->type == EV_ROOM_CLEAR) {
          room_ticks[ev->a] += w.tick - enter_tick[ev->a];
          if (ev->a == w.level.boss_room) boss_ticks += w.tick - enter_tick[ev->a];
        }
      }
      if ((i % 30) == 0 && world_enemies_alive(&w) == 0) bot_manage_inventory(&w);
    }
    if (w.run_state == RUN_VICTORY) wins++;
    else if (w.run_state == RUN_DEAD) { deaths++; room_deaths[w.active_room < 0 ? MAX_ROOMS : w.active_room]++; }
    else timeouts++;
    ticks += w.tick; taken += w.damage_taken; level += w.player.level; potions += potions_used;
  }
  printf("depth %d skill %d: %d runs  win %d  dead %d  timeout %d\n", depth, skill, runs, wins, deaths, timeouts);
  printf("  avg time %.1f s   dmg taken %.0f   end level %.1f   potions %.1f   boss fight %.1f s\n",
         ticks / runs / 30.0, taken / runs, level / runs, potions / runs,
         wins ? boss_ticks / wins / 30.0 : 0.0);
  printf("  room clear time (s, summed over runs / runs):");
  for (int i = 0; i < 5; i++) printf(" %d:%.0f", i, room_ticks[i] / (double)runs / 30.0);
  printf("\n  deaths by room:");
  for (int i = 0; i < 5; i++) printf(" %d:%d", i, room_deaths[i]);
  printf(" corridor:%d\n", room_deaths[MAX_ROOMS]);
  return 0;
}
