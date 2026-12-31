// Internals shared between world.c, player.c and enemy.c.
#ifndef WORLD_PRIV_H
#define WORLD_PRIV_H

#include "world.h"

enum {
  HIT_STAGGER = 1 << 0,   // flinches light enemies that are not mid-attack
  HIT_FORCE   = 1 << 1,   // interrupts anything short of a brute or boss
  HIT_BURN    = 1 << 2,   // applies a burn
  HIT_CRIT    = 1 << 3,   // already rolled as a critical (for the event)
  HIT_DOT     = 1 << 4,   // damage over time: no flash, knockback or stagger
  HIT_HEAVY   = 1 << 5,   // interrupts a normal enemy's attack windup
};

void ev_push(World *w, EventType type, int a, int b, int value, V2 pos, V2 dir);

// Returns true if the player actually took the hit (not dodged/invulnerable).
bool damage_player(World *w, int dmg, V2 from, float knock);

// Returns the damage dealt (0 if the enemy could not be hit).
int damage_enemy(World *w, int slot, int dmg, V2 dir, float knock, int flags);

// Weapon damage roll at `pct` percent, with the critical-strike roll folded in.
int player_roll_damage(World *w, int pct, bool *crit);
void player_gain_xp(World *w, int xp);
void player_heal(World *w, int amount);
void player_recompute(World *w);
void player_buffer_input(World *w, const Input *in);
void player_step(World *w, const Input *in);

int enemy_spawn(World *w, EnemyType type, V2 pos, bool elite);
void enemies_step(World *w);

Projectile *proj_spawn(World *w, ProjKind kind, bool friendly, V2 pos, V2 vel,
                       int dmg, float radius, int life, int pierce);
Hazard *hazard_spawn(World *w, HazardKind kind, V2 pos, float radius, int fuse, int dmg);
void drop_spawn(World *w, DropKind kind, V2 pos, const Item *item);

#endif
