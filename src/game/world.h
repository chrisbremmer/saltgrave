// The simulation: one dungeon run, advanced at a fixed 30 ticks per second.
//
// world_step() is the only thing that mutates a World. It takes the player's
// input for the tick and leaves behind a list of events (hits, deaths, pickups
// ...) that the presentation layer turns into effects and sound. Nothing in
// here touches hardware, so the whole game can be simulated on a desktop.
#ifndef WORLD_H
#define WORLD_H

#include "g_base.h"
#include "items.h"
#include "level.h"
#include "save.h"

#define MAX_ENEMIES 24
#define MAX_PROJECTILES 48
#define MAX_DROPS 20
#define MAX_HAZARDS 16
#define MAX_EVENTS 64

#define PLAYER_RADIUS 0.45f
#define EMBER_MAX 100
#define SWEEP_COST 35
#define LANCE_COST 25

// ---- Input ----------------------------------------------------------------

enum {
  BTN_ATTACK = 1 << 0,
  BTN_DODGE  = 1 << 1,
  BTN_SWEEP  = 1 << 2,   // Cinder Sweep
  BTN_LANCE  = 1 << 3,   // Brand Lance
  BTN_POTION = 1 << 4,
};

typedef struct {
  V2 move;        // desired movement in world space, length 0..1
  uint8_t held;   // BTN_* currently held
} Input;

// ---- Player ---------------------------------------------------------------

typedef enum {
  PS_FREE = 0,
  PS_ATTACK,
  PS_DODGE,
  PS_SWEEP,
  PS_LANCE,
  PS_STAGGER,
  PS_DEAD,
} PlayerState;

typedef struct {
  V2 pos, facing, knock, dodge_dir;
  int hp;
  int ember;
  uint8_t state;         // PlayerState
  uint8_t combo;         // 0..2, stage of the current or last basic attack
  uint8_t buffered;      // BTN_* remembered from a recent press
  uint8_t potions;
  uint8_t level;
  bool hit_done;
  bool moving;
  int16_t state_t;
  int16_t buffer_t;
  int16_t combo_window;
  int16_t dodge_cd, sweep_cd, lance_cd, potion_cd;
  int16_t iframes;
  int16_t hurt_flash;
  int16_t heal_ticks, heal_per_tick;
  uint32_t xp;
  float walk_phase;      // advances with distance walked, drives the walk cycle
  Stats stats;
  Item equip[EQUIP_SLOTS];
  Item bag[BAG_SLOTS];
} Player;

// ---- Enemies --------------------------------------------------------------

typedef enum {
  EN_HUSK = 0,     // melee shambler
  EN_SPITTER,      // ranged, keeps its distance
  EN_BRUTE,        // charges in a straight line
  EN_BOSS,         // the Drowned Prior
  EN_TYPE_COUNT
} EnemyType;

typedef enum {
  ES_NONE = 0,     // free slot
  ES_SPAWN,        // rising from the salt, cannot be hurt
  ES_CHASE,
  ES_WINDUP,       // telegraphing an attack
  ES_ATTACK,
  ES_RECOVER,
  ES_STAGGER,
  ES_CHARGE,       // brute only
  ES_STUNNED,      // brute after hitting a wall
  ES_DYING,
} EnemyState;

typedef enum {
  ATK_MELEE = 0,   // husk strike, brute swipe, boss cleave
  ATK_SHOT,        // spitter
  ATK_CHARGE,      // brute
  ATK_SLAM,        // boss: delayed ground circles
  ATK_VOLLEY,      // boss: ring of projectiles
  ATK_SUMMON,      // boss: raises husks
} AttackKind;

typedef struct {
  uint8_t type;          // EnemyType
  uint8_t state;         // EnemyState
  uint8_t attack;        // AttackKind of the current/last attack
  uint8_t elite;
  uint8_t phase;         // boss: 0 or 1
  uint8_t summons_done;  // boss
  uint8_t charge_hit;    // brute: already hit the player this charge
  uint8_t strafe_sign;
  int16_t state_t;
  int16_t attack_cd;
  int16_t hit_flash;
  int16_t burn_t, burn_dmg;
  int16_t poise;         // ticks of stagger immunity left
  int hp, hp_max;
  V2 pos, facing, knock;
  V2 aim;                // locked attack direction
  float walk_phase;
} Enemy;

typedef struct {
  const char *name;
  int hp, dmg, xp;
  float speed, radius;
} EnemyDef;

extern const EnemyDef ENEMY_DEF[EN_TYPE_COUNT];

static inline bool enemy_alive(const Enemy *e) {
  return e->state != ES_NONE && e->state != ES_DYING;
}
static inline bool enemy_targetable(const Enemy *e) {
  return enemy_alive(e) && e->state != ES_SPAWN;
}
float enemy_radius(const Enemy *e);
// Length in ticks of the telegraph for the attack `e` is winding up.
int enemy_windup_ticks(const Enemy *e);

// ---- Projectiles, hazards, drops --------------------------------------------

typedef enum {
  PK_SPIT = 0,   // spitter shot
  PK_BOSS,       // boss volley
  PK_LANCE,      // player's Brand Lance
  PK_WAVE,       // Pyre-Tongue fire wave
} ProjKind;

typedef struct {
  uint8_t active;
  uint8_t kind;        // ProjKind
  uint8_t friendly;
  int8_t pierce;       // further enemies it may pass through
  int16_t life;
  int16_t age;
  int dmg;
  float radius;
  V2 pos, vel;
  uint32_t hit_mask;   // enemy slots already struck
} Projectile;

typedef enum {
  HZ_SLAM = 0,   // enemy ground slam: lands when t reaches fuse
  HZ_FIRE,       // player's burning ground: ticks damage until t reaches fuse
} HazardKind;

typedef struct {
  uint8_t active;
  uint8_t kind;      // HazardKind
  int16_t t, fuse;
  int dmg;
  float radius;
  V2 pos;
} Hazard;

typedef enum { DROP_ITEM = 0, DROP_ORB, DROP_FLASK } DropKind;

typedef struct {
  uint8_t active;
  uint8_t kind;      // DropKind
  uint8_t nagged;    // "bag full" already reported for this drop
  int16_t age;
  V2 pos, vel;
  Item item;
} Drop;

typedef enum { CHEST_LOCKED = 0, CHEST_CLOSED, CHEST_OPEN } ChestState;

// ---- Events -----------------------------------------------------------------

typedef enum {
  EV_NONE = 0,
  EV_SWING,          // a = combo stage; pos, dir
  EV_HIT,            // enemy struck: value = damage, a = 1 if critical
  EV_BURN,           // burn tick on an enemy: value = damage
  EV_ENEMY_DIE,      // a = EnemyType, b = elite
  EV_ENEMY_SPAWN,    // a = EnemyType
  EV_TELEGRAPH,      // enemy begins a windup: a = AttackKind
  EV_ENEMY_ATTACK,   // enemy attack lands/fires: a = AttackKind
  EV_WALL_SLAM,      // brute hit a wall
  EV_PLAYER_HURT,    // value = damage
  EV_PLAYER_DIE,
  EV_DODGE,
  EV_SWEEP,          // Cinder Sweep detonates
  EV_LANCE,          // Brand Lance thrown
  EV_WAVE,           // Pyre-Tongue wave thrown
  EV_PARRY,          // player's swing destroyed a projectile
  EV_PROJ_END,       // projectile hit a wall: a = ProjKind
  EV_SLAM,           // boss slam lands: value = radius * 10
  EV_DENIED,         // ability pressed without enough Ember / on cooldown
  EV_POTION,
  EV_HEAL,           // value = amount
  EV_PICKUP,         // a = DropKind, b = rarity
  EV_BAG_FULL,
  EV_DROP,           // loot appears: a = DropKind, b = rarity
  EV_LEVEL_UP,       // value = new level
  EV_ROOM_ENTER,     // a = room index
  EV_ROOM_CLEAR,     // a = room index
  EV_WAVE_SPAWN,     // a = room index, b = wave number
  EV_CHEST_OPEN,
  EV_BOSS_PHASE,
  EV_BOSS_DIE,
  EV_EXIT_OPEN,      // the way down appears
  EV_VICTORY,
} EventType;

typedef struct {
  uint8_t type;      // EventType
  uint8_t a, b;
  int16_t value;
  V2 pos, dir;
} Event;

// ---- World ------------------------------------------------------------------

typedef enum { RUN_PLAYING = 0, RUN_DEAD, RUN_VICTORY } RunState;

typedef struct {
  Level level;
  Player player;
  Enemy enemies[MAX_ENEMIES];
  Projectile projs[MAX_PROJECTILES];
  Hazard hazards[MAX_HAZARDS];
  Drop drops[MAX_DROPS];
  Event events[MAX_EVENTS];
  int event_count;

  Rng rng;
  uint32_t tick;           // ticks simulated this run (excludes hit-stop)
  uint8_t run_state;       // RunState
  uint8_t depth;
  uint8_t hitstop;         // remaining freeze ticks
  uint8_t prev_held;
  uint8_t chest_state;     // ChestState
  uint8_t profile_flags;
  uint8_t start_flags;          // profile_flags as the run began
  bool exit_active;
  bool wave_pending;
  int16_t wave_delay;
  int16_t exit_charge;
  int active_room;         // room whose encounter is running, or -1
  int boss_slot;           // index into enemies while the boss lives, or -1
  V2 exit_pos;
  V2 last_kill_pos;

  uint8_t flow[MAP_H][MAP_W];   // path distances toward the player
  int flow_tx, flow_tz;

  // Run statistics.
  uint32_t kills;
  uint32_t damage_dealt, damage_taken;
  uint32_t base_kills;     // profile totals carried in, for export
  uint16_t base_deaths, base_victories;
  uint32_t best_ticks;
} World;

// Begin a run with the given character.
void world_init(World *w, const Profile *profile, uint32_t seed);

// Advance one tick.
void world_step(World *w, const Input *in);

// Copy the character back out (after a checkpoint, death or victory).
// On victory the profile's depth is advanced and the clear time recorded.
void world_export_profile(const World *w, Profile *out);

// Inventory actions (safe to call while the simulation is paused).
bool world_equip(World *w, int bag_index);   // swap bag item with its slot
bool world_discard(World *w, int bag_index);
int world_bag_free(const World *w);

// Read-only helpers shared with the presentation layer and the bot.
uint32_t xp_needed(int level);
void player_attack_timing(const Player *p, int *windup, int *active, int *recover);
int world_enemies_alive(const World *w);
float world_player_speed(const World *w);

#endif
