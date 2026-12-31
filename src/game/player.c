// The Ashwarden: a three-hit combo, a dodge roll with invulnerability, and
// two Ember-spending abilities (Cinder Sweep and Brand Lance).
#include "world_priv.h"

#define ACTION_MASK (BTN_ATTACK | BTN_DODGE | BTN_SWEEP | BTN_LANCE)
#define BASE_SPEED 5.4f

#define SWEEP_WINDUP 4
#define SWEEP_TOTAL 13
#define SWEEP_RADIUS 3.4f
#define LANCE_WINDUP 4
#define LANCE_TOTAL 10
#define DODGE_TICKS 9
#define DODGE_IFRAMES 8
#define DODGE_COOLDOWN 24

typedef struct {
  uint8_t windup, active, recover;
  uint16_t dmg_pct;
  float range;       // metres from the player's centre
  float cos_half;    // cosine of half the swing arc
  float knock;
  uint8_t hitstop;
} AttackStage;

static const AttackStage STAGE[3] = {
  {3, 2, 6, 100, 2.3f, 0.50f, 2.0f, 2},    // 120 degree cut
  {3, 2, 6, 110, 2.3f, 0.50f, 2.0f, 2},    // backhand
  {5, 2, 10, 170, 2.8f, 0.00f, 5.0f, 3},   // 180 degree cleave
};

void player_attack_timing(const Player *p, int *windup, int *active, int *recover)
{
  const AttackStage *s = &STAGE[p->combo % 3];
  int speed = 100 + p->stats.aspd_pct;
  *windup = maxi(1, (s->windup * 100 + speed / 2) / speed);
  *active = s->active;
  *recover = maxi(2, (s->recover * 100 + speed / 2) / speed);
}

float world_player_speed(const World *w)
{
  return BASE_SPEED * (100 + w->player.stats.move_pct) / 100.0f;
}

void player_recompute(World *w)
{
  Player *p = &w->player;
  stats_compute(&p->stats, p->equip, p->level);
  if (p->hp > p->stats.hp_max) p->hp = p->stats.hp_max;
}

void player_heal(World *w, int amount)
{
  Player *p = &w->player;
  if (amount <= 0 || p->state == PS_DEAD) return;
  int before = p->hp;
  p->hp = mini(p->stats.hp_max, p->hp + amount);
  if (p->hp > before) ev_push(w, EV_HEAL, 0, 0, p->hp - before, p->pos, v2(0, 0));
}

void player_gain_xp(World *w, int xp)
{
  Player *p = &w->player;
  if (p->level >= PLAYER_LEVEL_CAP) return;
  p->xp += (uint32_t)xp;
  while (p->level < PLAYER_LEVEL_CAP && p->xp >= xp_needed(p->level)) {
    p->xp -= xp_needed(p->level);
    p->level++;
    player_recompute(w);
    p->hp = mini(p->stats.hp_max, p->hp + p->stats.hp_max / 4);   // a quarter heal
    ev_push(w, EV_LEVEL_UP, 0, 0, p->level, p->pos, v2(0, 0));
  }
  if (p->level >= PLAYER_LEVEL_CAP) p->xp = 0;
}

int player_roll_damage(World *w, int pct, bool *crit)
{
  const Stats *s = &w->player.stats;
  int dmg = rng_range(&w->rng, s->dmg_min, s->dmg_max) * pct / 100;
  *crit = rng_chance(&w->rng, s->crit_pct);
  if (*crit) dmg = dmg * 175 / 100;
  return maxi(dmg, 1);
}

void player_buffer_input(World *w, const Input *in)
{
  Player *p = &w->player;
  uint8_t pressed = (uint8_t)(in->held & ~w->prev_held);
  if (pressed & BTN_POTION) p->buffered |= BTN_POTION;
  uint8_t act = pressed & ACTION_MASK;
  if (act) {
    p->buffered = (uint8_t)((p->buffered & BTN_POTION) | act);
    p->buffer_t = 8;
  } else if (p->buffer_t > 0 && --p->buffer_t == 0) {
    p->buffered &= BTN_POTION;
  }
}

// Closest enemy inside a cone, or -1. Used to nudge attacks onto targets so
// an analog stick does not have to be pixel-accurate.
static int find_target(const World *w, V2 from, V2 dir, float range, float cos_cone,
                       bool need_los)
{
  int best = -1;
  float best_score = 1e9f;
  for (int i = 0; i < MAX_ENEMIES; i++) {
    const Enemy *e = &w->enemies[i];
    if (!enemy_targetable(e)) continue;
    V2 d = v2_sub(e->pos, from);
    float len = v2_len(d);
    float dist = len - enemy_radius(e);
    if (dist > range) continue;
    float dot = len > 0.01f ? v2_dot(d, dir) / len : 1.0f;
    if (dist > 0.6f && dot < cos_cone) continue;
    if (need_los && !level_los(&w->level, from, e->pos)) continue;
    float score = dist * (2.0f - dot);
    if (score < best_score) { best_score = score; best = i; }
  }
  return best;
}

static bool in_arc(V2 from, V2 facing, float range, float cos_half, V2 target, float target_r)
{
  V2 d = v2_sub(target, from);
  float len = v2_len(d);
  if (len - target_r > range) return false;
  if (len < 0.7f) return true;   // on top of us: always in reach
  return v2_dot(d, facing) / len >= cos_half;
}

static void face_target(World *w, V2 want, float range, float cos_cone, bool los)
{
  Player *p = &w->player;
  p->facing = want;
  int t = find_target(w, p->pos, want, range, cos_cone, los);
  if (t >= 0) p->facing = v2_norm_or(v2_sub(w->enemies[t].pos, p->pos), want);
}

static void start_attack(World *w, bool chain, V2 want)
{
  Player *p = &w->player;
  p->combo = (chain || p->combo_window > 0) ? (uint8_t)((p->combo + 1) % 3) : 0;
  p->state = PS_ATTACK;
  p->state_t = 0;
  p->hit_done = false;
  p->buffered &= (uint8_t)~BTN_ATTACK;
  p->combo_window = 0;
  face_target(w, want, 3.4f, 0.34f, false);
  ev_push(w, EV_SWING, p->combo, 0, 0, p->pos, p->facing);
}

static void start_dodge(World *w, V2 want)
{
  Player *p = &w->player;
  p->state = PS_DODGE;
  p->state_t = 0;
  p->dodge_dir = want;
  p->facing = want;
  p->iframes = (int16_t)maxi(p->iframes, DODGE_IFRAMES);
  p->dodge_cd = (int16_t)(DODGE_COOLDOWN * (100 - p->stats.dodge_cd_pct) / 100);
  p->buffered &= (uint8_t)~BTN_DODGE;
  p->knock = v2(0, 0);
  ev_push(w, EV_DODGE, 0, 0, 0, p->pos, want);
}

static bool start_sweep(World *w)
{
  Player *p = &w->player;
  if (p->sweep_cd > 0) return false;   // stays buffered until ready
  p->buffered &= (uint8_t)~BTN_SWEEP;
  if (p->ember < SWEEP_COST) {
    ev_push(w, EV_DENIED, BTN_SWEEP, 0, 0, p->pos, v2(0, 0));
    return false;
  }
  p->ember -= SWEEP_COST;
  p->sweep_cd = 36;
  p->state = PS_SWEEP;
  p->state_t = 0;
  return true;
}

static bool start_lance(World *w, V2 want)
{
  Player *p = &w->player;
  if (p->lance_cd > 0) return false;
  p->buffered &= (uint8_t)~BTN_LANCE;
  if (p->ember < LANCE_COST) {
    ev_push(w, EV_DENIED, BTN_LANCE, 0, 0, p->pos, v2(0, 0));
    return false;
  }
  p->ember -= LANCE_COST;
  p->lance_cd = 18;
  p->state = PS_LANCE;
  p->state_t = 0;
  face_target(w, want, 13.0f, 0.86f, true);
  return true;
}

// Try to begin whatever the player has asked for. `held_attack` lets a held
// A button keep the combo going without mashing.
static bool try_action(World *w, V2 want, bool held_attack, bool chain)
{
  Player *p = &w->player;
  if ((p->buffered & BTN_DODGE) && p->dodge_cd == 0) { start_dodge(w, want); return true; }
  if ((p->buffered & BTN_SWEEP) && start_sweep(w)) return true;
  if ((p->buffered & BTN_LANCE) && start_lance(w, want)) return true;
  if ((p->buffered & BTN_ATTACK) || held_attack) { start_attack(w, chain, want); return true; }
  return false;
}

static void attack_hit(World *w)
{
  Player *p = &w->player;
  const AttackStage *s = &STAGE[p->combo % 3];
  int hits = 0;
  bool any_crit = false;
  for (int i = 0; i < MAX_ENEMIES; i++) {
    Enemy *e = &w->enemies[i];
    if (!enemy_targetable(e)) continue;
    if (!in_arc(p->pos, p->facing, s->range, s->cos_half, e->pos, enemy_radius(e))) continue;
    bool crit;
    int dmg = player_roll_damage(w, s->dmg_pct, &crit);
    V2 dir = v2_norm_or(v2_sub(e->pos, p->pos), p->facing);
    damage_enemy(w, i, dmg, dir, s->knock,
                 HIT_STAGGER | (p->combo == 2 ? HIT_HEAVY : 0) | (crit ? HIT_CRIT : 0));
    any_crit |= crit;
    hits++;
  }
  if (hits > 0) {
    // Ember comes mostly from landing a swing at all, a little from cleaving.
    int n = mini(hits, 3);
    p->ember = mini(EMBER_MAX, p->ember + 5 + p->stats.ember_on_hit + (n - 1));
    if (p->stats.life_on_hit > 0) player_heal(w, n * p->stats.life_on_hit);
    w->hitstop = (uint8_t)maxi(w->hitstop, s->hitstop + (any_crit ? 1 : 0));
  }
  // A well-timed swing knocks enemy shots out of the air.
  for (int i = 0; i < MAX_PROJECTILES; i++) {
    Projectile *pr = &w->projs[i];
    if (!pr->active || pr->friendly) continue;
    if (!in_arc(p->pos, p->facing, s->range, s->cos_half, pr->pos, pr->radius)) continue;
    pr->active = 0;
    p->ember = mini(EMBER_MAX, p->ember + 3);
    ev_push(w, EV_PARRY, 0, 0, 0, pr->pos, p->facing);
  }
  // Legendary: Pyre-Tongue turns the finisher into a ranged wave of fire.
  if (p->combo == 2 && p->stats.legend[LEG_PYRE_TONGUE]) {
    bool crit;
    int dmg = player_roll_damage(w, 90, &crit);
    proj_spawn(w, PK_WAVE, true, v2_add(p->pos, v2_scale(p->facing, 1.0f)),
               v2_scale(p->facing, 11.0f), dmg, 1.1f, 15, 10);
    ev_push(w, EV_WAVE, 0, 0, 0, p->pos, p->facing);
  }
}

static void sweep_hit(World *w)
{
  Player *p = &w->player;
  for (int i = 0; i < MAX_ENEMIES; i++) {
    Enemy *e = &w->enemies[i];
    if (!enemy_targetable(e)) continue;
    if (v2_dist(p->pos, e->pos) > SWEEP_RADIUS + enemy_radius(e)) continue;
    bool crit;
    int dmg = player_roll_damage(w, 200, &crit);
    V2 dir = v2_norm_or(v2_sub(e->pos, p->pos), p->facing);
    damage_enemy(w, i, dmg, dir, 7.0f,
                 HIT_STAGGER | HIT_FORCE | HIT_BURN | (crit ? HIT_CRIT : 0));
  }
  for (int i = 0; i < MAX_PROJECTILES; i++) {
    Projectile *pr = &w->projs[i];
    if (pr->active && !pr->friendly && v2_dist(p->pos, pr->pos) < SWEEP_RADIUS) {
      pr->active = 0;
      ev_push(w, EV_PARRY, 0, 0, 0, pr->pos, p->facing);
    }
  }
  w->hitstop = (uint8_t)maxi(w->hitstop, 4);
  ev_push(w, EV_SWEEP, 0, 0, 0, p->pos, p->facing);
}

static void lance_throw(World *w)
{
  Player *p = &w->player;
  bool split = p->stats.legend[LEG_TRIDENT_SIGIL];
  int count = split ? 3 : 1;
  for (int i = 0; i < count; i++) {
    float ang = split ? (i - 1) * 0.26f : 0.0f;   // +-15 degrees
    V2 dir = v2_rot(p->facing, cosf(ang), sinf(ang));
    bool crit;
    int dmg = player_roll_damage(w, split ? 72 : 160, &crit);
    proj_spawn(w, PK_LANCE, true, v2_add(p->pos, v2_scale(dir, 0.8f)),
               v2_scale(dir, 18.0f), dmg, 0.45f, 24, 3);
  }
  ev_push(w, EV_LANCE, count, 0, 0, p->pos, p->facing);
}

static void dec(int16_t *t) { if (*t > 0) (*t)--; }

void player_step(World *w, const Input *in)
{
  Player *p = &w->player;
  dec(&p->dodge_cd); dec(&p->sweep_cd); dec(&p->lance_cd); dec(&p->potion_cd);
  dec(&p->iframes); dec(&p->hurt_flash);
  if (p->state != PS_ATTACK) dec(&p->combo_window);

  if (p->heal_ticks > 0) {
    p->heal_ticks--;
    p->hp = mini(p->stats.hp_max, p->hp + p->heal_per_tick);
  }
  if (p->buffered & BTN_POTION) {
    p->buffered &= (uint8_t)~BTN_POTION;
    if (p->potions > 0 && p->potion_cd == 0 && p->hp < p->stats.hp_max) {
      p->potions--;
      p->heal_ticks = 20;
      p->heal_per_tick = (int16_t)maxi(1, p->stats.hp_max * 40 / 100 / 20);
      p->potion_cd = 45;
      ev_push(w, EV_POTION, 0, 0, 0, p->pos, v2(0, 0));
    } else if (p->potions == 0) {
      ev_push(w, EV_DENIED, BTN_POTION, 0, 0, p->pos, v2(0, 0));
    }
  }

  V2 move = in->move;
  float ml = v2_len(move);
  if (ml > 1.0f) { move = v2_scale(move, 1.0f / ml); ml = 1.0f; }
  bool has_move = ml > 0.15f;
  V2 want = has_move ? v2_scale(move, 1.0f / ml) : p->facing;
  bool held_attack = (in->held & BTN_ATTACK) != 0;
  V2 vel = v2(0, 0);

  switch (p->state) {
    case PS_FREE:
      if (has_move) {
        vel = v2_scale(move, world_player_speed(w));
        p->facing = want;
      }
      try_action(w, want, held_attack, false);
      break;

    case PS_ATTACK: {
      int windup, active, recover;
      player_attack_timing(p, &windup, &active, &recover);
      int t = p->state_t++;
      if (t < windup + active) vel = v2_scale(p->facing, 1.6f);   // step into the swing
      if (t >= windup && !p->hit_done) { p->hit_done = true; attack_hit(w); }
      if (t >= windup + active) {
        bool done = t >= windup + active + recover;
        // Holding the button chains exactly as fast as mashing it, so the
        // combo never rewards hammering the A button.
        bool can_chain = t >= windup + active + recover / 2;
        if ((p->buffered & BTN_DODGE) && p->dodge_cd == 0) {
          start_dodge(w, want);
        } else if (can_chain && try_action(w, want, held_attack, true)) {
          // chained into the next swing or an ability
        } else if (done || (has_move && t >= windup + active + (recover * 6) / 10)) {
          p->state = PS_FREE;
          p->combo_window = 14;
        }
      }
      break;
    }

    case PS_DODGE: {
      int t = p->state_t++;
      vel = v2_scale(p->dodge_dir, 15.0f - 0.8f * t);
      if (p->stats.legend[LEG_EMBERWAKE] && t % 3 == 0) {
        const Stats *s = &p->stats;
        int dmg = maxi(1, (s->dmg_min + s->dmg_max) * 30 / 200 * (100 + s->burn_pct) / 100);
        hazard_spawn(w, HZ_FIRE, p->pos, 1.3f, 75, dmg);
      }
      if (t >= 6 && (p->buffered & BTN_ATTACK)) {
        start_attack(w, false, want);
      } else if (t >= DODGE_TICKS - 1) {
        p->state = PS_FREE;
      }
      break;
    }

    case PS_SWEEP: {
      int t = p->state_t++;
      if (t == SWEEP_WINDUP) sweep_hit(w);
      if (t > SWEEP_WINDUP && (p->buffered & BTN_DODGE) && p->dodge_cd == 0) start_dodge(w, want);
      else if (t >= SWEEP_TOTAL - 1) p->state = PS_FREE;
      break;
    }

    case PS_LANCE: {
      int t = p->state_t++;
      if (t == LANCE_WINDUP) lance_throw(w);
      if (t > LANCE_WINDUP && (p->buffered & BTN_DODGE) && p->dodge_cd == 0) start_dodge(w, want);
      else if (t >= LANCE_TOTAL - 1) p->state = PS_FREE;
      break;
    }

    case PS_STAGGER:
      if (++p->state_t >= 6) p->state = PS_FREE;
      break;

    default:
      break;
  }
  if (p->state == PS_DEAD) return;

  p->pos = v2_add(p->pos, v2_scale(v2_add(vel, p->knock), TICK_DT));
  p->knock = v2_scale(p->knock, 0.8f);
  if (v2_len2(p->knock) < 0.01f) p->knock = v2(0, 0);

  // Enemies are solid, except to a dodge roll, which slips through them.
  if (p->state != PS_DODGE) {
    for (int i = 0; i < MAX_ENEMIES; i++) {
      Enemy *e = &w->enemies[i];
      if (!enemy_targetable(e)) continue;
      V2 d = v2_sub(p->pos, e->pos);
      float min = PLAYER_RADIUS + enemy_radius(e) - 0.05f;
      float d2 = v2_len2(d);
      if (d2 >= min * min || d2 < 1e-6f) continue;
      float dist = sqrtf(d2);
      bool heavy = e->type == EN_BRUTE || e->type == EN_BOSS;
      V2 push = v2_scale(d, (min - dist) / dist);
      if (heavy) {
        p->pos = v2_add(p->pos, push);
      } else {
        p->pos = v2_add(p->pos, v2_scale(push, 0.5f));
        e->pos = v2_sub(e->pos, v2_scale(push, 0.5f));
      }
    }
  }
  level_resolve_circle(&w->level, &p->pos, PLAYER_RADIUS);

  p->moving = has_move && p->state == PS_FREE;
  if (p->moving) p->walk_phase += v2_len(vel) * TICK_DT;
}
