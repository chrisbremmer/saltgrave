// Host-side tests for the game logic. Build and run with `make -f tests/Makefile`.
//
// These exercise the exact code that goes into the ROM (src/game), compiled
// for the host instead of the N64.
#include <stdio.h>
#include <stdlib.h>

#include "../src/game/bot.h"
#include "../src/game/world.h"
#include "../src/game/world_priv.h"

static int g_checks, g_failed;
static const char *g_test = "";

#define CHECK(cond)                                                              \
  do {                                                                           \
    g_checks++;                                                                  \
    if (!(cond)) {                                                               \
      g_failed++;                                                                \
      printf("  FAIL %s:%d [%s] %s\n", __FILE__, __LINE__, g_test, #cond);       \
    }                                                                            \
  } while (0)

#define CHECK_MSG(cond, ...)                                                     \
  do {                                                                           \
    g_checks++;                                                                  \
    if (!(cond)) {                                                               \
      g_failed++;                                                                \
      printf("  FAIL %s:%d [%s] %s : ", __FILE__, __LINE__, g_test, #cond);      \
      printf(__VA_ARGS__);                                                       \
      printf("\n");                                                              \
    }                                                                            \
  } while (0)

#define TEST(name) static void name(void)
#define RUN(name) do { g_test = #name; name(); } while (0)

// World is large; keep test instances off the stack.
static World g_world, g_world2;

static void start(World *w, uint32_t seed)
{
  Profile p;
  profile_new(&p);
  world_init(w, &p, seed);
}

static void step_n(World *w, Input in, int n)
{
  for (int i = 0; i < n; i++) world_step(w, &in);
}

static bool saw_event(const World *w, EventType t)
{
  for (int i = 0; i < w->event_count; i++)
    if (w->events[i].type == t) return true;
  return false;
}

// Step until an event appears or `max` ticks pass.
static bool step_until(World *w, Input in, EventType t, int max)
{
  for (int i = 0; i < max; i++) {
    world_step(w, &in);
    if (saw_event(w, t)) return true;
  }
  return false;
}

static uint32_t world_hash(const World *w)
{
  // Hash the gameplay-relevant state, field by field (no padding bytes).
  uint32_t h = 2166136261u;
#define MIX(v) do { uint32_t x_ = (uint32_t)(v); h = (h ^ x_) * 16777619u; } while (0)
#define MIXF(v) do { float f_ = (v); uint32_t u_; memcpy(&u_, &f_, 4); MIX(u_); } while (0)
  const Player *p = &w->player;
  MIX(w->tick); MIX(w->kills); MIX(w->damage_dealt); MIX(w->damage_taken);
  MIX(p->hp); MIX(p->ember); MIX(p->level); MIX(p->xp); MIX(p->state);
  MIXF(p->pos.x); MIXF(p->pos.z);
  for (int i = 0; i < MAX_ENEMIES; i++) {
    const Enemy *e = &w->enemies[i];
    MIX(e->state); MIX(e->hp); MIXF(e->pos.x); MIXF(e->pos.z);
  }
  for (int i = 0; i < BAG_SLOTS; i++) MIX(save_crc32((const uint8_t *)&p->bag[i], sizeof(Item)));
  return h;
}

// Test-only shortcuts into the simulation's internals.
static int enemy_spawn_for_test(World *w, EnemyType type, V2 pos)
{
  int slot = enemy_spawn(w, type, pos, false);
  w->enemies[slot].state = ES_CHASE;   // skip the rise-from-the-ground delay
  w->enemies[slot].state_t = 0;
  w->enemies[slot].attack_cd = 30;
  return slot;
}
static void proj_spawn_for_test(World *w, V2 pos, V2 vel, int dmg)
{
  proj_spawn(w, PK_SPIT, false, pos, vel, dmg, 0.3f, 60, 0);
}
static void kill_enemy_for_test(World *w, int slot)
{
  damage_enemy(w, slot, 100000, v2(0, 0), 0.0f, 0);
}
static void drop_item_for_test(World *w, V2 pos, const Item *item)
{
  drop_spawn(w, DROP_ITEM, pos, item);
  for (int i = 0; i < MAX_DROPS; i++) w->drops[i].vel = v2(0, 0);
}

// Put one enemy in front of the player in an otherwise empty world.
static int arena(World *w, EnemyType type, float distance)
{
  start(w, 7);
  // Mark the first room cleared so no encounter interferes.
  w->level.rooms[0].state = ROOM_CLEARED;
  w->player.pos = v2(60.0f, 68.0f);
  w->player.facing = v2(0, -1);
  int slot = enemy_spawn_for_test(w, type, v2(60.0f, 68.0f - distance));
  return slot;
}

// ---------------------------------------------------------------------------

TEST(test_rng)
{
  Rng a, b;
  rng_seed(&a, 42, 1);
  rng_seed(&b, 42, 1);
  for (int i = 0; i < 100; i++) CHECK(rng_u32(&a) == rng_u32(&b));
  rng_seed(&b, 43, 1);
  int same = 0;
  for (int i = 0; i < 100; i++) same += rng_u32(&a) == rng_u32(&b);
  CHECK(same < 3);
  for (int i = 0; i < 1000; i++) {
    int v = rng_range(&a, 3, 9);
    CHECK(v >= 3 && v <= 9);
    float f = rng_f01(&a);
    CHECK(f >= 0.0f && f < 1.0f);
  }
  CHECK(rng_range(&a, 5, 5) == 5);
  CHECK(rng_range(&a, 5, 2) == 5);
}

TEST(test_level)
{
  static Level L;
  level_build(&L);
  CHECK(L.room_count == 5);
  CHECK(L.door_count == 8);
  CHECK(!level_solid_at(&L, L.player_start));
  CHECK(!level_solid_at(&L, L.chest_pos));
  CHECK(level_room_at(&L, L.player_start, 0.0f) == 0);
  CHECK(level_room_at(&L, L.chest_pos, 0.0f) == L.chest_room);
  CHECK(L.rooms[L.boss_room].kind == ROOM_BOSS);

  // Every walkable tile is reachable from the start, and none borders the void.
  static uint8_t dist[MAP_H][MAP_W];
  level_flow(&L, level_tile_of(L.player_start.x), level_tile_of(L.player_start.z), false, dist);
  int walkable = 0;
  for (int z = 0; z < MAP_H; z++) {
    for (int x = 0; x < MAP_W; x++) {
      uint8_t t = L.tile[z][x];
      if (t != T_FLOOR && t != T_WATER && t != T_DOOR) continue;
      walkable++;
      CHECK_MSG(dist[z][x] != FLOW_UNREACHABLE, "tile %d,%d unreachable", x, z);
      for (int dz = -1; dz <= 1; dz++)
        for (int dx = -1; dx <= 1; dx++)
          CHECK(level_tile(&L, x + dx, z + dz) != T_VOID);
    }
  }
  CHECK(walkable > 300);

  // Closing a room's doors seals it.
  level_set_room_doors(&L, 0, true);
  level_flow(&L, level_tile_of(L.player_start.x), level_tile_of(L.player_start.z), false, dist);
  Room *b = &L.rooms[1];
  CHECK(dist[b->z0][b->x0] == FLOW_UNREACHABLE);
  level_set_room_doors(&L, 0, false);

  // Collision keeps a circle out of walls.
  V2 p = v2(L.rooms[0].x0 * TILE_SIZE - 0.2f, L.player_start.z);   // inside the west wall
  CHECK(level_resolve_circle(&L, &p, 0.45f));
  CHECK(p.x >= L.rooms[0].x0 * TILE_SIZE + 0.44f);
  CHECK(!level_solid_at(&L, p));

  // Line of sight is blocked by pillars and walls.
  V2 a = level_tile_center(27, 20), c = level_tile_center(29, 20);   // pillar at 28,20
  CHECK(!level_los(&L, a, c));
  CHECK(level_los(&L, level_tile_center(27, 21), level_tile_center(29, 21)));
}

TEST(test_items)
{
  Rng r;
  rng_seed(&r, 99, 3);
  int by_rarity[RARITY_COUNT] = {0};
  char name[64], line[64];
  for (int i = 0; i < 4000; i++) {
    int ilvl = 1 + i % 20;
    Item it = item_roll(&r, ilvl, SLOT_NONE, RARITY_COMMON, 0);
    CHECK(item_valid(&it));
    CHECK(it.slot >= SLOT_WEAPON && it.slot <= SLOT_CHARM);
    by_rarity[it.rarity]++;
    item_name(&it, name, sizeof(name));
    CHECK_MSG(strlen(name) > 0 && strlen(name) <= 28, "name '%s'", name);
    int affixes = 0;
    for (int k = 0; k < ITEM_MAX_AFFIX; k++) {
      if (!it.aff_type[k]) continue;
      affixes++;
      CHECK(it.aff_val[k] > 0);
      item_affix_text(&it, k, line, sizeof(line));
      CHECK(strlen(line) > 0 && strlen(line) <= 26);
      for (int j = 0; j < k; j++) CHECK(it.aff_type[j] != it.aff_type[k]);
    }
    if (it.rarity == RARITY_COMMON) CHECK(affixes == 0);
    if (it.rarity == RARITY_MAGIC) CHECK(affixes == 1);
    if (it.rarity == RARITY_RARE) CHECK(affixes >= 2);
    if (it.rarity == RARITY_LEGENDARY) CHECK(it.legend != LEG_NONE && strlen(item_legend_text(&it)) > 0);
    else CHECK(it.legend == LEG_NONE);
    CHECK(item_score(&it) > 0 || it.slot == SLOT_CHARM);
  }
  // All tiers occur, in sensible proportions.
  CHECK(by_rarity[RARITY_COMMON] > by_rarity[RARITY_MAGIC]);
  CHECK(by_rarity[RARITY_MAGIC] > by_rarity[RARITY_RARE]);
  CHECK(by_rarity[RARITY_RARE] > by_rarity[RARITY_LEGENDARY]);
  CHECK(by_rarity[RARITY_LEGENDARY] > 0);

  // Rarity floor is honoured.
  for (int i = 0; i < 200; i++) {
    Item it = item_roll(&r, 5, SLOT_WEAPON, RARITY_RARE, 0);
    CHECK(it.rarity >= RARITY_RARE && it.slot == SLOT_WEAPON);
  }

  // Stats: gear and level both matter.
  Item equip[EQUIP_SLOTS] = {item_starter(SLOT_WEAPON), item_starter(SLOT_ARMOR), {0}};
  Stats base, better;
  stats_compute(&base, equip, 1);
  CHECK(base.hp_max == 100 && base.dmg_min == 10 && base.dmg_max == 15);
  CHECK(base.armor == 6 && base.crit_pct == 5);   // 5 + ilvl 1
  stats_compute(&better, equip, 5);
  CHECK(better.hp_max > base.hp_max && better.dmg_max > base.dmg_max);

  Item leg = item_legendary(&r, LEG_PYRE_TONGUE, 3);
  CHECK(item_valid(&leg) && leg.slot == SLOT_WEAPON);
  equip[0] = leg;
  stats_compute(&better, equip, 1);
  CHECK(better.legend[LEG_PYRE_TONGUE] && !better.legend[LEG_TRIDENT_SIGIL]);
  CHECK(better.dmg_min > base.dmg_min);
  CHECK(item_score(&leg) > item_score(&equip[1]));
  item_name(&leg, name, sizeof(name));
  CHECK(strcmp(name, "Pyre-Tongue") == 0);
}

TEST(test_profile_for_depth)
{
  Profile fresh, p, q;
  profile_new(&fresh);
  profile_for_depth(&p, 0, 1);
  CHECK(memcmp(&p, &fresh, sizeof p) == 0);
  for (int depth = 1; depth <= DEPTH_CAP + 2; depth++) {
    profile_for_depth(&p, depth, 777);
    CHECK(profile_valid(&p));
    CHECK(p.depth == (depth > DEPTH_CAP ? DEPTH_CAP : depth));
    CHECK(p.level == (1 + p.depth * 5 > PLAYER_LEVEL_CAP ? PLAYER_LEVEL_CAP : 1 + p.depth * 5));
    CHECK(p.potions == fresh.potions);
    for (int s = 0; s < EQUIP_SLOTS; s++) CHECK(p.equip[s].slot == s + 1 && p.equip[s].rarity >= RARITY_RARE);
    profile_for_depth(&q, depth, 777);
    CHECK(memcmp(&p, &q, sizeof p) == 0);           // the same seed gives the same character
    uint8_t slot[SAVE_SLOT_SIZE];
    uint32_t seq = 0;
    save_encode(&p, 1, slot);
    CHECK(save_decode(slot, &q, &seq) && memcmp(&p, &q, sizeof p) == 0);   // and it survives a save
  }
}

TEST(test_save)
{
  Profile p, q;
  profile_new(&p);
  CHECK(profile_valid(&p));
  Rng r;
  rng_seed(&r, 5, 5);
  p.level = 7; p.xp = 123; p.depth = 3; p.kills = 4567; p.deaths = 8; p.victories = 3;
  p.best_ticks = 15000; p.flags = PROFILE_FLAG_CHEST_LEGEND;
  p.equip[0] = item_legendary(&r, LEG_PYRE_TONGUE, 9);
  for (int i = 0; i < BAG_SLOTS; i += 2) p.bag[i] = item_roll(&r, 6, SLOT_NONE, RARITY_MAGIC, 10);
  CHECK(profile_valid(&p));

  uint8_t slot[SAVE_SLOT_SIZE];
  uint32_t seq = 0;
  save_encode(&p, 41, slot);
  memset(&q, 0xAA, sizeof(q));
  CHECK(save_decode(slot, &q, &seq));
  CHECK(seq == 41);
  CHECK(q.level == 7 && q.xp == 123 && q.depth == 3 && q.kills == 4567 && q.deaths == 8);
  CHECK(q.victories == 3 && q.best_ticks == 15000 && q.flags == PROFILE_FLAG_CHEST_LEGEND);
  CHECK(memcmp(q.equip, p.equip, sizeof(p.equip)) == 0);
  CHECK(memcmp(q.bag, p.bag, sizeof(p.bag)) == 0);

  // Any single corrupted byte is rejected.
  for (int i = 0; i < SAVE_SLOT_SIZE; i++) {
    uint8_t copy[SAVE_SLOT_SIZE];
    memcpy(copy, slot, sizeof(copy));
    copy[i] ^= 0x5A;
    CHECK_MSG(!save_decode(copy, &q, NULL), "corrupt byte %d accepted", i);
  }

  // A blank or erased EEPROM has no save.
  static uint8_t image[SAVE_IMAGE_SIZE];
  memset(image, 0x00, sizeof(image));
  CHECK(save_pick(image, &q, &seq) == -1);
  memset(image, 0xFF, sizeof(image));
  CHECK(save_pick(image, &q, &seq) == -1);

  // Newest slot wins; a torn write to one slot falls back to the other.
  save_encode(&p, 10, image);
  CHECK(save_pick(image, &q, &seq) == 0 && seq == 10);
  p.level = 8;
  save_encode(&p, 11, image + SAVE_SLOT_STRIDE);
  CHECK(save_pick(image, &q, &seq) == 1 && seq == 11 && q.level == 8);
  CHECK(save_next_slot(1) == 0 && save_next_slot(0) == 1 && save_next_slot(-1) == 0);
  image[SAVE_SLOT_STRIDE + 40] ^= 0xFF;   // tear slot B
  CHECK(save_pick(image, &q, &seq) == 0 && seq == 10 && q.level == 7);

  // Sequence comparison survives wraparound.
  save_encode(&p, 0xFFFFFFFFu, image);
  save_encode(&p, 0, image + SAVE_SLOT_STRIDE);
  CHECK(save_pick(image, &q, &seq) == 1 && seq == 0);

  // Structurally invalid contents are rejected even with a good checksum.
  Profile bad = p;
  bad.level = 0;
  save_encode(&bad, 1, slot);
  CHECK(!save_decode(slot, &q, NULL));
  bad = p;
  bad.equip[0].slot = SLOT_ARMOR;   // armor in the weapon slot
  save_encode(&bad, 1, slot);
  CHECK(!save_decode(slot, &q, NULL));
}

TEST(test_basic_attack)
{
  World *w = &g_world;
  int e = arena(w, EN_HUSK, 1.6f);
  int hp0 = w->enemies[e].hp;
  int ember0 = w->player.ember;
  Input press = {.move = v2(0, 0), .held = BTN_ATTACK};
  Input none = {.move = v2(0, 0), .held = 0};
  world_step(w, &press);
  CHECK(w->player.state == PS_ATTACK);
  CHECK(saw_event(w, EV_SWING));
  CHECK(step_until(w, none, EV_HIT, 10));
  CHECK(w->enemies[e].hp < hp0);
  CHECK(w->player.ember > ember0);
  CHECK(w->enemies[e].state == ES_STAGGER);
  CHECK(w->hitstop > 0);

  // Holding the button runs the full three-hit combo and kills the husk.
  int max_combo = 0;
  for (int i = 0; i < 90 && enemy_alive(&w->enemies[e]); i++) {
    world_step(w, &press);
    if (w->player.state == PS_ATTACK) max_combo = maxi(max_combo, w->player.combo);
  }
  CHECK(!enemy_alive(&w->enemies[e]));
  CHECK(max_combo == 2);
  CHECK(w->kills == 1);
  CHECK(w->player.xp > 0 || w->player.level > 1);

  // Swinging at nothing does not generate Ember.
  arena(w, EN_HUSK, 30.0f);
  ember0 = w->player.ember;
  world_step(w, &press);
  step_n(w, none, 20);
  CHECK(w->player.ember == ember0);
}

TEST(test_enemy_attacks_and_dodge)
{
  World *w = &g_world;
  Input none = {.move = v2(0, 0), .held = 0};

  // Standing still next to a husk gets you hit, after a telegraph.
  int e = arena(w, EN_HUSK, 1.4f);
  w->enemies[e].state = ES_CHASE;
  w->enemies[e].attack_cd = 0;
  int hp0 = w->player.hp;
  CHECK(step_until(w, none, EV_TELEGRAPH, 20));
  uint32_t t0 = w->tick;
  CHECK(step_until(w, none, EV_PLAYER_HURT, 40));
  CHECK(w->tick - t0 >= 12);   // at least 0.4 s of warning
  CHECK(w->player.hp < hp0);

  // Rolling away during the windup avoids it entirely.
  e = arena(w, EN_HUSK, 1.4f);
  w->enemies[e].state = ES_CHASE;
  w->enemies[e].attack_cd = 0;
  hp0 = w->player.hp;
  CHECK(step_until(w, none, EV_TELEGRAPH, 20));
  step_n(w, none, 8);
  Input roll = {.move = v2(0, 1), .held = BTN_DODGE};
  world_step(w, &roll);
  CHECK(w->player.state == PS_DODGE);
  CHECK(saw_event(w, EV_DODGE));
  step_n(w, (Input){.move = v2(0, 1), .held = 0}, 12);
  CHECK(w->player.hp == hp0);
  CHECK(w->player.dodge_cd > 0);

  // A projectile passes through a rolling player but hits a standing one.
  arena(w, EN_HUSK, 30.0f);
  hp0 = w->player.hp;
  proj_spawn_for_test(w, v2(60.0f, 66.0f), v2(0, 9.5f), 8);
  step_n(w, none, 20);
  CHECK(w->player.hp < hp0);

  arena(w, EN_HUSK, 30.0f);
  hp0 = w->player.hp;
  proj_spawn_for_test(w, v2(60.0f, 66.5f), v2(0, 9.5f), 8);
  step_n(w, none, 2);
  Input roll_in = {.move = v2(0, -1), .held = BTN_DODGE};
  world_step(w, &roll_in);
  step_n(w, (Input){.move = v2(0, -1), .held = 0}, 12);
  CHECK(w->player.hp == hp0);

  // A swing knocks a shot out of the air.
  arena(w, EN_HUSK, 30.0f);
  hp0 = w->player.hp;
  proj_spawn_for_test(w, v2(60.0f, 65.2f), v2(0, 9.5f), 8);
  Input press = {.move = v2(0, 0), .held = BTN_ATTACK};
  world_step(w, &press);
  bool parried = false;
  for (int i = 0; i < 12; i++) { world_step(w, &none); parried |= saw_event(w, EV_PARRY); }
  CHECK(parried);
  CHECK(w->player.hp == hp0);
}

TEST(test_abilities)
{
  World *w = &g_world;
  Input none = {.move = v2(0, 0), .held = 0};

  // Cinder Sweep: needs Ember, hits everything around, burns.
  int e = arena(w, EN_HUSK, 2.0f);
  int e2 = enemy_spawn_for_test(w, EN_HUSK, v2(60.0f, 70.0f));   // behind the player
  w->player.ember = 10;
  world_step(w, &(Input){.move = v2(0, 0), .held = BTN_SWEEP});
  CHECK(saw_event(w, EV_DENIED));
  CHECK(w->player.state == PS_FREE);
  world_step(w, &none);
  w->player.ember = 50;
  world_step(w, &(Input){.move = v2(0, 0), .held = BTN_SWEEP});
  CHECK(w->player.state == PS_SWEEP);
  CHECK(w->player.ember == 50 - SWEEP_COST);
  int hp1 = w->enemies[e].hp, hp2 = w->enemies[e2].hp;
  CHECK(step_until(w, none, EV_SWEEP, 10));
  CHECK(w->enemies[e].hp < hp1 && w->enemies[e2].hp < hp2);
  CHECK(w->enemies[e].burn_t > 0 || !enemy_alive(&w->enemies[e]));

  // Burn keeps ticking afterwards.
  e = arena(w, EN_BRUTE, 2.0f);
  w->player.ember = 100;
  world_step(w, &(Input){.move = v2(0, 0), .held = BTN_SWEEP});
  CHECK(step_until(w, none, EV_SWEEP, 10));
  hp1 = w->enemies[e].hp;
  w->enemies[e].attack_cd = 1000;   // keep it passive
  w->player.pos = v2(60.0f, 50.0f);
  bool burned = false;
  for (int i = 0; i < 40; i++) { world_step(w, &none); burned |= saw_event(w, EV_BURN); }
  CHECK(burned && w->enemies[e].hp < hp1);

  // Brand Lance: one piercing bolt by default.
  e = arena(w, EN_HUSK, 6.0f);
  e2 = enemy_spawn_for_test(w, EN_HUSK, v2(60.0f, 68.0f - 8.0f));
  w->player.ember = 100;
  hp1 = w->enemies[e].hp; hp2 = w->enemies[e2].hp;
  world_step(w, &(Input){.move = v2(0, 0), .held = BTN_LANCE});
  CHECK(w->player.state == PS_LANCE);
  CHECK(step_until(w, none, EV_LANCE, 10));
  int bolts = 0;
  for (int i = 0; i < MAX_PROJECTILES; i++) bolts += w->projs[i].active && w->projs[i].friendly;
  CHECK(bolts == 1);
  step_n(w, none, 20);
  CHECK(w->enemies[e].hp < hp1 && w->enemies[e2].hp < hp2);   // pierced both

  // Legendary: Trident Sigil splits it into three.
  arena(w, EN_HUSK, 30.0f);
  Rng r; rng_seed(&r, 1, 1);
  w->player.bag[0] = item_legendary(&r, LEG_TRIDENT_SIGIL, 2);
  CHECK(world_equip(w, 0));
  CHECK(w->player.stats.legend[LEG_TRIDENT_SIGIL]);
  w->player.ember = 100;
  world_step(w, &(Input){.move = v2(0, 0), .held = BTN_LANCE});
  CHECK(step_until(w, none, EV_LANCE, 10));
  bolts = 0;
  for (int i = 0; i < MAX_PROJECTILES; i++) bolts += w->projs[i].active && w->projs[i].friendly;
  CHECK(bolts == 3);

  // Legendary: Pyre-Tongue adds a fire wave to the third strike only.
  e = arena(w, EN_BRUTE, 1.8f);
  w->enemies[e].attack_cd = 1000;
  Input hold = {.move = v2(0, 0), .held = BTN_ATTACK};
  int waves = 0;
  for (int i = 0; i < 60; i++) { world_step(w, &hold); waves += saw_event(w, EV_WAVE); }
  CHECK(waves == 0);
  e = arena(w, EN_BRUTE, 1.8f);
  w->enemies[e].attack_cd = 1000;
  w->player.bag[0] = item_legendary(&r, LEG_PYRE_TONGUE, 2);
  CHECK(world_equip(w, 0));
  waves = 0;
  int swings = 0;
  for (int i = 0; i < 60; i++) {
    world_step(w, &hold);
    waves += saw_event(w, EV_WAVE);
    swings += saw_event(w, EV_SWING);
  }
  CHECK(waves >= 1);
  CHECK(waves <= swings / 3 + 1);

  // Legendary: Emberwake leaves burning ground behind a dodge.
  arena(w, EN_HUSK, 30.0f);
  w->player.bag[0] = item_legendary(&r, LEG_EMBERWAKE, 2);
  CHECK(world_equip(w, 0));
  world_step(w, &(Input){.move = v2(1, 0), .held = BTN_DODGE});
  step_n(w, none, 8);
  int fires = 0;
  for (int i = 0; i < MAX_HAZARDS; i++) fires += w->hazards[i].active && w->hazards[i].kind == HZ_FIRE;
  CHECK(fires >= 2);
}

TEST(test_potion_and_inventory)
{
  World *w = &g_world;
  Input none = {.move = v2(0, 0), .held = 0};
  arena(w, EN_HUSK, 30.0f);
  w->player.hp = 30;
  int potions = w->player.potions;
  world_step(w, &(Input){.move = v2(0, 0), .held = BTN_POTION});
  CHECK(saw_event(w, EV_POTION));
  CHECK(w->player.potions == potions - 1);
  step_n(w, none, 30);
  CHECK(w->player.hp >= 30 + w->player.stats.hp_max * 35 / 100);

  // Full health: the flask is not wasted.
  w->player.hp = w->player.stats.hp_max;
  w->player.potion_cd = 0;
  potions = w->player.potions;
  world_step(w, &none);
  world_step(w, &(Input){.move = v2(0, 0), .held = BTN_POTION});
  CHECK(w->player.potions == potions);

  // Equip swaps with the bag; discard empties the cell.
  Rng r; rng_seed(&r, 3, 3);
  Item armor = item_roll(&r, 4, SLOT_ARMOR, RARITY_RARE, 0);
  Item old = w->player.equip[SLOT_ARMOR - 1];
  w->player.bag[5] = armor;
  int free0 = world_bag_free(w);
  CHECK(world_equip(w, 5));
  CHECK(memcmp(&w->player.equip[SLOT_ARMOR - 1], &armor, sizeof(Item)) == 0);
  CHECK(memcmp(&w->player.bag[5], &old, sizeof(Item)) == 0);
  CHECK(world_bag_free(w) == free0);
  CHECK(world_discard(w, 5));
  CHECK(item_empty(&w->player.bag[5]));
  CHECK(!world_discard(w, 5));
  CHECK(!world_equip(w, 5));
  CHECK(!world_equip(w, -1) && !world_equip(w, BAG_SLOTS));

  // Walking over a dropped item picks it up; a full bag refuses it.
  arena(w, EN_HUSK, 30.0f);
  drop_item_for_test(w, v2(60.0f, 68.0f), &armor);
  bool got = false;
  for (int i = 0; i < 30; i++) { world_step(w, &none); got |= saw_event(w, EV_PICKUP); }
  CHECK(got);
  CHECK(memcmp(&w->player.bag[0], &armor, sizeof(Item)) == 0);
  for (int i = 0; i < BAG_SLOTS; i++) w->player.bag[i] = armor;
  drop_item_for_test(w, v2(60.0f, 68.0f), &armor);
  bool full = false;
  for (int i = 0; i < 30; i++) { world_step(w, &none); full |= saw_event(w, EV_BAG_FULL); }
  CHECK(full);
}

TEST(test_room_flow)
{
  World *w = &g_world;
  start(w, 11);
  Input none = {.move = v2(0, 0), .held = 0};
  // Entering the first room locks it and raises the first wave.
  bool entered = false, spawned = false;
  for (int i = 0; i < 60; i++) {
    world_step(w, &none);
    entered |= saw_event(w, EV_ROOM_ENTER);
    spawned |= saw_event(w, EV_WAVE_SPAWN);
  }
  CHECK(entered && spawned);
  CHECK(w->active_room == 0);
  CHECK(w->level.rooms[0].state == ROOM_ACTIVE);
  CHECK(w->level.doors[0].closed);
  CHECK(world_enemies_alive(w) == 3);
  for (int i = 0; i < MAX_ENEMIES; i++) {
    const Enemy *e = &w->enemies[i];
    if (!enemy_alive(e)) continue;
    CHECK(!level_solid_at(&w->level, e->pos));
    CHECK(level_room_at(&w->level, e->pos, 0.0f) == 0);
  }
  // Killing the wave brings the next one; the doors stay shut meanwhile.
  for (int i = 0; i < MAX_ENEMIES; i++)
    if (enemy_alive(&w->enemies[i])) kill_enemy_for_test(w, i);
  bool second = false;
  for (int i = 0; i < 80; i++) {
    world_step(w, &none);
    for (int e = 0; e < w->event_count; e++)
      second |= w->events[e].type == EV_WAVE_SPAWN && w->events[e].b == 1;
    CHECK(!saw_event(w, EV_ROOM_CLEAR));
  }
  CHECK(second);
  CHECK(w->level.doors[0].closed);
  CHECK(world_enemies_alive(w) == 3);
  // Any further waves arrive the same way.
  while (w->level.rooms[0].wave < w->level.rooms[0].waves) {
    step_n(w, none, 25);
    for (int i = 0; i < MAX_ENEMIES; i++)
      if (enemy_alive(&w->enemies[i])) kill_enemy_for_test(w, i);
    for (int i = 0; i < 80 && world_enemies_alive(w) == 0; i++) {
      world_step(w, &none);
      CHECK(!saw_event(w, EV_ROOM_CLEAR));
    }
    CHECK(world_enemies_alive(w) > 0);
    CHECK(w->level.doors[0].closed);
  }
  // Killing the last wave opens the doors and pays out.
  step_n(w, none, 25);
  for (int i = 0; i < MAX_ENEMIES; i++)
    if (enemy_alive(&w->enemies[i])) kill_enemy_for_test(w, i);
  bool cleared = false, dropped = false;
  for (int i = 0; i < 30; i++) {
    world_step(w, &none);
    cleared |= saw_event(w, EV_ROOM_CLEAR);
    dropped |= saw_event(w, EV_DROP);
  }
  CHECK(cleared && dropped);
  CHECK(w->level.rooms[0].state == ROOM_CLEARED);
  CHECK(!w->level.doors[0].closed);
  CHECK(w->active_room == -1);
}

static uint32_t run_bot(World *w, uint32_t seed, int skill, int max_ticks, const Profile *profile)
{
  static Bot bot;
  Profile fresh;
  if (!profile) { profile_new(&fresh); profile = &fresh; }
  world_init(w, profile, seed);
  bot_init(&bot, seed ^ 0xABCDu, skill);
  for (int i = 0; i < max_ticks && w->run_state == RUN_PLAYING; i++) {
    Input in = bot_think(&bot, w);
    world_step(w, &in);
    if ((i % 30) == 0 && world_enemies_alive(w) == 0) bot_manage_inventory(w);
  }
  return world_hash(w);
}

TEST(test_determinism)
{
  uint32_t a = run_bot(&g_world, 1234, 90, 2000, NULL);
  uint32_t b = run_bot(&g_world2, 1234, 90, 2000, NULL);
  CHECK(a == b);
  CHECK(g_world.tick == g_world2.tick);
  uint32_t c = run_bot(&g_world2, 1235, 90, 2000, NULL);
  CHECK(a != c);
}

TEST(test_full_run)
{
  World *w = &g_world;
  int wins = 0;
  const int runs = 8;
  for (int s = 0; s < runs; s++) {
    run_bot(w, 1000 + s * 77, 92, 30 * 60 * 15, NULL);
    printf("    seed %4d: %-7s ticks=%5u (%4.1f min) lvl=%d hp=%d/%d kills=%u taken=%u bag=%d\n",
           1000 + s * 77,
           w->run_state == RUN_VICTORY ? "VICTORY" : w->run_state == RUN_DEAD ? "DEAD" : "TIMEOUT",
           w->tick, w->tick / 1800.0f, w->player.level, w->player.hp, w->player.stats.hp_max,
           w->kills, w->damage_taken, BAG_SLOTS - world_bag_free(w));
    CHECK(w->run_state != RUN_PLAYING);   // never stalls
    if (w->run_state != RUN_VICTORY) continue;
    wins++;
    for (int i = 0; i < w->level.room_count; i++) CHECK(w->level.rooms[i].state == ROOM_CLEARED);
    CHECK(w->chest_state == CHEST_OPEN);
    CHECK(w->profile_flags & PROFILE_FLAG_CHEST_LEGEND);
    CHECK(w->profile_flags & PROFILE_FLAG_BOSS_LEGEND);
    CHECK(w->player.level >= 3);

    Profile out;
    world_export_profile(w, &out);
    CHECK(profile_valid(&out));
    CHECK(out.depth == 1 && out.victories == 1 && out.deaths == 0);
    CHECK(out.best_ticks == w->tick);
    CHECK(out.kills == w->kills);
  }
  // A competent player should clear the first depth most of the time.
  CHECK_MSG(wins >= runs * 3 / 4, "bot won %d of %d", wins, runs);
}

TEST(test_death_and_progression)
{
  World *w = &g_world;
  // A player who never dodges or attacks dies, and the death is recorded.
  Profile p;
  profile_new(&p);
  world_init(w, &p, 5);
  Input none = {.move = v2(0, 0), .held = 0};
  bool died = false;
  for (int i = 0; i < 30 * 120 && !died; i++) {
    world_step(w, &none);
    died |= saw_event(w, EV_PLAYER_DIE);
  }
  CHECK(died);
  CHECK(w->run_state == RUN_DEAD && w->player.state == PS_DEAD && w->player.hp == 0);
  uint32_t tick = w->tick;
  step_n(w, none, 30);
  CHECK(w->tick == tick);   // simulation is frozen once the run is over
  Profile out;
  world_export_profile(w, &out);
  CHECK(out.deaths == 1 && out.depth == 0 && out.victories == 0);
  CHECK(profile_valid(&out));

  // Character progress carries into the next run; deeper runs are harder.
  run_bot(w, 4242, 95, 30 * 60 * 15, NULL);
  if (w->run_state == RUN_VICTORY) {
    world_export_profile(w, &out);
    int level = out.level;
    world_init(w, &out, 99);
    CHECK(w->depth == 1 && w->player.level == level);
    CHECK(w->chest_state == CHEST_LOCKED && w->level.rooms[0].state == ROOM_IDLE);
    CHECK(w->player.hp == w->player.stats.hp_max);
    step_n(w, none, 60);
    int husk_hp = 0;
    for (int i = 0; i < MAX_ENEMIES; i++)
      if (enemy_alive(&w->enemies[i]) && w->enemies[i].type == EN_HUSK) husk_hp = w->enemies[i].hp_max;
    CHECK(husk_hp > ENEMY_DEF[EN_HUSK].hp);
    CHECK(world_enemies_alive(w) == 4);   // one extra husk at depth 1
  } else {
    CHECK_MSG(false, "progression test needs a winning seed");
  }
}

// A one-time legendary left on the floor must stay owed to the player in a save.
TEST(test_unclaimed_legendary_stays_owed)
{
  World *w = &g_world;
  Profile p, out;
  profile_new(&p);
  world_init(w, &p, 7);
  Item sigil = item_legendary(&w->rng, LEG_TRIDENT_SIGIL, 3);
  drop_spawn(w, DROP_ITEM, v2(w->player.pos.x + 6.0f, w->player.pos.z), &sigil);
  w->profile_flags |= PROFILE_FLAG_BOSS_LEGEND;          // as the boss kill sets it
  world_export_profile(w, &out);
  CHECK(!(out.flags & PROFILE_FLAG_BOSS_LEGEND));        // still on the floor: owed
  for (int i = 0; i < MAX_DROPS; i++) w->drops[i].active = false;
  world_export_profile(w, &out);
  CHECK(out.flags & PROFILE_FLAG_BOSS_LEGEND);           // picked up: claimed

  // A claim made in an earlier run is never undone by a later random drop.
  p.flags = PROFILE_FLAG_BOSS_LEGEND;
  world_init(w, &p, 8);
  drop_spawn(w, DROP_ITEM, v2(w->player.pos.x + 6.0f, w->player.pos.z), &sigil);
  world_export_profile(w, &out);
  CHECK(out.flags & PROFILE_FLAG_BOSS_LEGEND);
}

// A careless bot must take clearly more damage than a careful one: if the
// skill setting stops mattering, the balance simulator stops meaning anything.
TEST(test_bot_skill_matters)
{
  uint32_t taken[2] = {0, 0};
  const int skills[2] = {90, 10};
  for (int k = 0; k < 2; k++) {
    for (int s = 0; s < 6; s++) {
      run_bot(&g_world, 4000 + s * 53, skills[k], 30 * 60 * 15, NULL);
      taken[k] += g_world.damage_taken;
    }
  }
  CHECK_MSG(taken[1] > taken[0] * 3 / 2, "careful %lu, careless %lu", (unsigned long)taken[0], (unsigned long)taken[1]);
}

int main(void)
{
  RUN(test_rng);
  RUN(test_level);
  RUN(test_items);
  RUN(test_profile_for_depth);
  RUN(test_save);
  RUN(test_basic_attack);
  RUN(test_enemy_attacks_and_dodge);
  RUN(test_abilities);
  RUN(test_potion_and_inventory);
  RUN(test_room_flow);
  RUN(test_determinism);
  RUN(test_full_run);
  RUN(test_death_and_progression);
  RUN(test_unclaimed_legendary_stays_owed);
  RUN(test_bot_skill_matters);
  printf("%d checks, %d failed\n", g_checks, g_failed);
  return g_failed ? 1 : 0;
}
