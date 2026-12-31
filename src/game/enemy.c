// Enemy behaviour. Every attack is preceded by a visible windup so the player
// can read it and respond: step out of a husk's strike, roll through a
// spitter's shot, sidestep a brute's charge.
#include "world_priv.h"

#define SPAWN_TICKS 20
#define DYING_TICKS 20
#define BOSS_INTRO_TICKS 60
#define BOSS_DYING_TICKS 60
#define STAGGER_TICKS 8
#define STUN_TICKS 45

#define HUSK_WINDUP 13
#define SPITTER_WINDUP 17
#define BRUTE_SWIPE_WINDUP 15
#define BRUTE_CHARGE_WINDUP 21
#define BRUTE_CHARGE_TICKS 22
#define BOSS_SLAM_FUSE 26
#define BOSS_SLAM_RADIUS 3.0f

int enemy_windup_ticks(const Enemy *e)
{
  switch (e->type) {
    case EN_HUSK:    return HUSK_WINDUP;
    case EN_SPITTER: return SPITTER_WINDUP;
    case EN_BRUTE:   return e->attack == ATK_CHARGE ? BRUTE_CHARGE_WINDUP : BRUTE_SWIPE_WINDUP;
    default:
      switch (e->attack) {
        case ATK_SLAM:   return 14;
        case ATK_VOLLEY: return 18;
        case ATK_SUMMON: return 30;
        default:         return e->phase ? 14 : 18;   // cleave
      }
  }
}

static int enemy_dmg(const World *w, const Enemy *e, int base)
{
  return base * (100 + 35 * w->depth) / 100 * (e->elite ? 130 : 100) / 100;
}

int enemy_spawn(World *w, EnemyType type, V2 pos, bool elite)
{
  for (int i = 0; i < MAX_ENEMIES; i++) {
    Enemy *e = &w->enemies[i];
    if (e->state != ES_NONE) continue;
    memset(e, 0, sizeof(*e));
    e->type = (uint8_t)type;
    e->elite = elite ? 1 : 0;
    e->state = ES_SPAWN;
    e->hp_max = ENEMY_DEF[type].hp * (100 + 45 * w->depth) / 100 * (elite ? 3 : 1);
    e->hp = e->hp_max;
    e->pos = pos;
    e->facing = v2_norm_or(v2_sub(w->player.pos, pos), v2(0, 1));
    e->aim = e->facing;
    e->attack_cd = (int16_t)rng_range(&w->rng, 10, 40);
    e->strafe_sign = (uint8_t)(rng_u32(&w->rng) & 1);
    level_resolve_circle(&w->level, &e->pos, enemy_radius(e));
    ev_push(w, EV_ENEMY_SPAWN, type, elite, 0, e->pos, e->facing);
    return i;
  }
  return -1;
}

static void set_state(Enemy *e, EnemyState s)
{
  e->state = (uint8_t)s;
  e->state_t = 0;
}

static void turn_toward(Enemy *e, V2 dir, float rate)
{
  e->facing = v2_norm_or(v2_lerp(e->facing, dir, rate), e->facing);
}

// Move with separation from other enemies, knockback and wall collision.
// Returns true if a wall stopped most of the intended movement.
static bool enemy_move(World *w, Enemy *e, V2 dir, float speed)
{
  float r = enemy_radius(e);
  V2 sep = v2(0, 0);
  for (int i = 0; i < MAX_ENEMIES; i++) {
    const Enemy *o = &w->enemies[i];
    if (o == e || !enemy_alive(o)) continue;
    V2 d = v2_sub(e->pos, o->pos);
    float min = r + enemy_radius(o) + 0.15f;
    float d2 = v2_len2(d);
    if (d2 >= min * min || d2 < 1e-6f) continue;
    float dist = sqrtf(d2);
    sep = v2_add(sep, v2_scale(d, (min - dist) * 4.0f / dist));
  }
  V2 step = v2_scale(v2_add(v2_add(v2_scale(dir, speed), sep), e->knock), TICK_DT);
  V2 want = v2_add(e->pos, step);
  e->pos = want;
  e->knock = v2_scale(e->knock, 0.8f);
  if (v2_len2(e->knock) < 0.01f) e->knock = v2(0, 0);
  bool hit = level_resolve_circle(&w->level, &e->pos, r);
  if (speed > 0.0f) e->walk_phase += speed * TICK_DT;
  if (!hit) return false;
  float intended = v2_len(step);
  return intended > 1e-4f && v2_dist(e->pos, want) > intended * 0.5f;
}

// Direction to walk to reach the player: straight if visible, else along the
// shared path field.
static V2 chase_dir(const World *w, const Enemy *e, bool *sees)
{
  V2 to = v2_norm_or(v2_sub(w->player.pos, e->pos), e->facing);
  *sees = level_los(&w->level, e->pos, w->player.pos);
  if (*sees) return to;
  V2 f = level_flow_dir(&w->level, w->flow, e->pos);
  return v2_len2(f) > 0.0f ? f : to;
}

static bool player_in_arc(const World *w, const Enemy *e, float range, float cos_half)
{
  V2 d = v2_sub(w->player.pos, e->pos);
  float len = v2_len(d);
  if (len - PLAYER_RADIUS > range) return false;
  if (len < 0.6f) return true;
  return v2_dot(d, e->facing) / len >= cos_half;
}

static void begin_windup(World *w, Enemy *e, AttackKind kind, V2 aim)
{
  e->attack = (uint8_t)kind;
  e->aim = aim;
  e->facing = aim;
  set_state(e, ES_WINDUP);
  ev_push(w, EV_TELEGRAPH, kind, e->type, 0, e->pos, aim);
}

// ---- Brine Husk: closes in and strikes ----------------------------------------

static void husk_step(World *w, Enemy *e)
{
  const EnemyDef *def = &ENEMY_DEF[EN_HUSK];
  float speed = def->speed * (e->elite ? 1.15f : 1.0f);
  float reach = 1.9f * (e->elite ? 1.2f : 1.0f);
  bool sees;
  V2 dir = chase_dir(w, e, &sees);
  V2 to = v2_sub(w->player.pos, e->pos);
  float dist = v2_len(to);

  switch (e->state) {
    case ES_CHASE:
      turn_toward(e, dir, 0.35f);
      if (dist < reach && sees && e->attack_cd == 0) {
        begin_windup(w, e, ATK_MELEE, v2_norm_or(to, e->facing));
        enemy_move(w, e, v2(0, 0), 0);
      } else {
        enemy_move(w, e, dir, dist > 1.2f ? speed : 0.0f);
      }
      break;
    case ES_WINDUP:
      // Tracks the player for the first half, then commits.
      if (e->state_t < HUSK_WINDUP / 2) turn_toward(e, v2_norm_or(to, e->facing), 0.3f);
      enemy_move(w, e, v2(0, 0), 0);
      if (++e->state_t >= HUSK_WINDUP) set_state(e, ES_ATTACK);
      break;
    case ES_ATTACK:
      enemy_move(w, e, e->facing, 5.0f);   // short lunge
      if (e->state_t == 1) {
        ev_push(w, EV_ENEMY_ATTACK, ATK_MELEE, e->type, 0, e->pos, e->facing);
        if (player_in_arc(w, e, reach + 0.3f, 0.57f))
          damage_player(w, enemy_dmg(w, e, def->dmg), e->pos, 0.0f);
      }
      if (++e->state_t >= 3) set_state(e, ES_RECOVER);
      break;
    case ES_RECOVER:
      enemy_move(w, e, v2(0, 0), 0);
      if (++e->state_t >= 14) {
        set_state(e, ES_CHASE);
        e->attack_cd = (int16_t)rng_range(&w->rng, 16, 30);
      }
      break;
    default:
      break;
  }
}

// ---- Salt Spitter: holds range and fires dodgeable shots ----------------------

static void spitter_step(World *w, Enemy *e)
{
  const EnemyDef *def = &ENEMY_DEF[EN_SPITTER];
  bool sees;
  V2 dir = chase_dir(w, e, &sees);
  V2 to = v2_sub(w->player.pos, e->pos);
  float dist = v2_len(to);
  V2 to_n = v2_norm_or(to, e->facing);

  switch (e->state) {
    case ES_CHASE: {
      turn_toward(e, to_n, 0.3f);
      V2 move = v2(0, 0);
      float speed = def->speed;
      // Hold between 3 and 5.5 m: always on screen with the hero.
      if (!sees || dist > 5.5f) {
        move = dir;
      } else if (dist < 3.0f) {
        move = v2_scale(to_n, -1.0f);
        // Backed against something: slide sideways instead.
        if (level_solid_at(&w->level, v2_add(e->pos, v2_scale(move, 1.2f))))
          move = v2_scale(v2_perp(to_n), e->strafe_sign ? 1.0f : -1.0f);
      } else {
        move = v2_scale(v2_perp(to_n), e->strafe_sign ? 1.0f : -1.0f);
        speed *= 0.45f;
        if ((w->tick + (uint32_t)(e - w->enemies) * 37u) % 90u == 0) e->strafe_sign ^= 1;
      }
      if (sees && dist < 6.0f && e->attack_cd == 0) {
        begin_windup(w, e, ATK_SHOT, to_n);
        enemy_move(w, e, v2(0, 0), 0);
      } else if (enemy_move(w, e, move, speed)) {
        e->strafe_sign ^= 1;
      }
      break;
    }
    case ES_WINDUP:
      if (e->state_t < 11) { e->aim = to_n; e->facing = to_n; }   // aim locks late
      enemy_move(w, e, v2(0, 0), 0);
      if (++e->state_t >= SPITTER_WINDUP) set_state(e, ES_ATTACK);
      break;
    case ES_ATTACK:
      if (e->state_t == 0) {
        float spd = 9.5f * (e->elite ? 1.2f : 1.0f);
        proj_spawn(w, PK_SPIT, false, v2_add(e->pos, v2_scale(e->aim, 0.7f)),
                   v2_scale(e->aim, spd), enemy_dmg(w, e, def->dmg), 0.3f, 60, 0);
        ev_push(w, EV_ENEMY_ATTACK, ATK_SHOT, e->type, 0, e->pos, e->aim);
      }
      enemy_move(w, e, v2(0, 0), 0);
      if (++e->state_t >= 2) set_state(e, ES_RECOVER);
      break;
    case ES_RECOVER:
      enemy_move(w, e, v2(0, 0), 0);
      if (++e->state_t >= 10) {
        set_state(e, ES_CHASE);
        e->attack_cd = (int16_t)rng_range(&w->rng, 55, 85);
      }
      break;
    default:
      break;
  }
}

// ---- Tidebound Brute: telegraphed charge, stunned if it hits a wall -----------

static void brute_step(World *w, Enemy *e)
{
  const EnemyDef *def = &ENEMY_DEF[EN_BRUTE];
  bool sees;
  V2 dir = chase_dir(w, e, &sees);
  V2 to = v2_sub(w->player.pos, e->pos);
  float dist = v2_len(to);
  V2 to_n = v2_norm_or(to, e->facing);

  switch (e->state) {
    case ES_CHASE:
      turn_toward(e, dir, 0.2f);
      if (e->attack_cd == 0 && sees && dist < 2.6f) {
        begin_windup(w, e, ATK_MELEE, to_n);
        enemy_move(w, e, v2(0, 0), 0);
      } else if (e->attack_cd == 0 && sees && dist < 6.0f) {
        begin_windup(w, e, ATK_CHARGE, to_n);
        enemy_move(w, e, v2(0, 0), 0);
      } else {
        enemy_move(w, e, dir, dist > 1.6f ? def->speed : 0.0f);
      }
      break;
    case ES_WINDUP: {
      int lock = e->attack == ATK_CHARGE ? 13 : 7;
      if (e->state_t < lock) { e->aim = to_n; e->facing = to_n; }
      enemy_move(w, e, v2(0, 0), 0);
      if (++e->state_t >= enemy_windup_ticks(e)) {
        e->charge_hit = 0;
        set_state(e, e->attack == ATK_CHARGE ? ES_CHARGE : ES_ATTACK);
        if (e->attack == ATK_CHARGE)
          ev_push(w, EV_ENEMY_ATTACK, ATK_CHARGE, e->type, 0, e->pos, e->aim);
      }
      break;
    }
    case ES_ATTACK:   // swipe
      enemy_move(w, e, v2(0, 0), 0);
      if (e->state_t == 1) {
        ev_push(w, EV_ENEMY_ATTACK, ATK_MELEE, e->type, 0, e->pos, e->facing);
        if (player_in_arc(w, e, 2.7f * (e->elite ? 1.2f : 1.0f), 0.42f))
          damage_player(w, enemy_dmg(w, e, def->dmg * 7 / 10), e->pos, 4.0f);
      }
      if (++e->state_t >= 4) set_state(e, ES_RECOVER);
      break;
    case ES_CHARGE: {
      bool wall = enemy_move(w, e, e->aim, 12.0f);
      if (!e->charge_hit &&
          v2_dist(e->pos, w->player.pos) < enemy_radius(e) + PLAYER_RADIUS + 0.15f) {
        e->charge_hit = damage_player(w, enemy_dmg(w, e, def->dmg), e->pos, 7.0f) ? 1 : 0;
      }
      e->state_t++;
      if (wall) {
        set_state(e, ES_STUNNED);
        e->knock = v2_scale(e->aim, -2.0f);
        ev_push(w, EV_WALL_SLAM, 0, 0, 0, e->pos, e->aim);
      } else if (e->state_t >= BRUTE_CHARGE_TICKS) {
        set_state(e, ES_RECOVER);
      }
      break;
    }
    case ES_STUNNED:
      enemy_move(w, e, v2(0, 0), 0);
      if (++e->state_t >= STUN_TICKS) {
        set_state(e, ES_CHASE);
        e->attack_cd = (int16_t)rng_range(&w->rng, 40, 60);
      }
      break;
    case ES_RECOVER:
      enemy_move(w, e, v2(0, 0), 0);
      if (++e->state_t >= 20) {
        set_state(e, ES_CHASE);
        e->attack_cd = (int16_t)(e->attack == ATK_CHARGE ? rng_range(&w->rng, 70, 100)
                                                         : rng_range(&w->rng, 30, 45));
      }
      break;
    default:
      break;
  }
}

// ---- The Drowned Prior ----------------------------------------------------------

static void boss_summon(World *w, Enemy *e)
{
  for (int i = 0; i < 3; i++) {
    float ang = 2.094f * i + 0.5f;
    V2 pos = v2_add(e->pos, v2(cosf(ang) * 3.5f, sinf(ang) * 3.5f));
    if (level_solid_at(&w->level, pos)) pos = v2_add(e->pos, v2(cosf(ang) * 1.8f, sinf(ang) * 1.8f));
    EnemyType type = (e->summons_done > 0 && i == 2) ? EN_SPITTER : EN_HUSK;
    enemy_spawn(w, type, pos, false);
  }
  e->summons_done++;
}

static void boss_volley(World *w, Enemy *e, float offset)
{
  int n = e->phase ? 14 : 10;
  for (int i = 0; i < n; i++) {
    float ang = offset + 6.2831853f * (float)i / (float)n;
    V2 dir = v2(cosf(ang), sinf(ang));
    proj_spawn(w, PK_BOSS, false, v2_add(e->pos, v2_scale(dir, 1.4f)), v2_scale(dir, 6.5f),
               enemy_dmg(w, e, 16), 0.35f, 90, 0);
  }
  ev_push(w, EV_ENEMY_ATTACK, ATK_VOLLEY, e->type, 0, e->pos, e->facing);
}

static void boss_slam_at(World *w, Enemy *e, V2 pos, int fuse)
{
  hazard_spawn(w, HZ_SLAM, pos, BOSS_SLAM_RADIUS, fuse, enemy_dmg(w, e, 38));
}

static void boss_step(World *w, Enemy *e)
{
  const EnemyDef *def = &ENEMY_DEF[EN_BOSS];
  V2 to = v2_sub(w->player.pos, e->pos);
  float dist = v2_len(to);
  V2 to_n = v2_norm_or(to, e->facing);

  if (e->phase == 0 && e->hp * 2 <= e->hp_max && e->state != ES_SPAWN) {
    // Second phase: a beat of rage, then faster and meaner patterns.
    e->phase = 1;
    set_state(e, ES_RECOVER);
    ev_push(w, EV_BOSS_PHASE, 1, 0, 0, e->pos, e->facing);
    w->hitstop = (uint8_t)maxi(w->hitstop, 6);
  }

  switch (e->state) {
    case ES_CHASE: {
      turn_toward(e, to_n, 0.2f);
      float speed = def->speed * (e->phase ? 1.35f : 1.0f);
      if (e->attack_cd == 0) {
        AttackKind next;
        // Thralls rise at 75%, 50% and 25% health.
        bool summon_due = e->summons_done < 3 &&
                          e->hp * 100 <= e->hp_max * (75 - 25 * e->summons_done);
        if (summon_due) next = ATK_SUMMON;
        else if (dist < 4.8f) next = rng_chance(&w->rng, 60) ? ATK_MELEE : ATK_SLAM;
        else next = (e->attack == ATK_VOLLEY || rng_chance(&w->rng, 50)) ? ATK_SLAM : ATK_VOLLEY;
        begin_windup(w, e, next, to_n);
        if (next == ATK_SLAM) boss_slam_at(w, e, w->player.pos, BOSS_SLAM_FUSE);
        enemy_move(w, e, v2(0, 0), 0);
      } else {
        enemy_move(w, e, to_n, dist > 3.2f ? speed : 0.0f);
      }
      break;
    }
    case ES_WINDUP:
      if (e->attack == ATK_MELEE && e->state_t < 8) { e->aim = to_n; e->facing = to_n; }
      enemy_move(w, e, v2(0, 0), 0);
      if (++e->state_t >= enemy_windup_ticks(e)) set_state(e, ES_ATTACK);
      break;
    case ES_ATTACK: {
      enemy_move(w, e, v2(0, 0), 0);
      int t = e->state_t++;
      int end = 4;
      switch (e->attack) {
        case ATK_MELEE:   // wide cleave
          if (t == 1) {
            ev_push(w, EV_ENEMY_ATTACK, ATK_MELEE, e->type, 0, e->pos, e->facing);
            if (player_in_arc(w, e, 4.8f, 0.17f))
              damage_player(w, enemy_dmg(w, e, def->dmg), e->pos, 8.0f);
          }
          break;
        case ATK_SLAM:    // phase two chases the player with two more circles
          if (e->phase && (t == 8 || t == 18)) boss_slam_at(w, e, w->player.pos, 20);
          end = e->phase ? 22 : 6;
          break;
        case ATK_VOLLEY:
          if (t == 0) boss_volley(w, e, rng_frange(&w->rng, 0.0f, 6.28f));
          if (e->phase && t == 10) boss_volley(w, e, rng_frange(&w->rng, 0.0f, 6.28f));
          end = 12;
          break;
        case ATK_SUMMON:
          if (t == 0) {
            ev_push(w, EV_ENEMY_ATTACK, ATK_SUMMON, e->type, 0, e->pos, e->facing);
            boss_summon(w, e);
          }
          end = 10;
          break;
        default:
          break;
      }
      if (e->state_t >= end) set_state(e, ES_RECOVER);
      break;
    }
    case ES_RECOVER:
      enemy_move(w, e, v2(0, 0), 0);
      if (++e->state_t >= (e->phase ? 22 : 34)) {
        set_state(e, ES_CHASE);
        e->attack_cd = (int16_t)(e->phase ? 12 : 24);
      }
      break;
    default:
      break;
  }
}

// ---- Shared ---------------------------------------------------------------------

void enemies_step(World *w)
{
  for (int i = 0; i < MAX_ENEMIES; i++) {
    Enemy *e = &w->enemies[i];
    if (e->state == ES_NONE) continue;

    if (e->state == ES_DYING) {
      int total = e->type == EN_BOSS ? BOSS_DYING_TICKS : DYING_TICKS;
      if (++e->state_t >= total) e->state = ES_NONE;
      continue;
    }
    if (e->attack_cd > 0) e->attack_cd--;
    if (e->hit_flash > 0) e->hit_flash--;
    if (e->poise > 0) e->poise--;

    if (e->state == ES_SPAWN) {
      int total = e->type == EN_BOSS ? BOSS_INTRO_TICKS : SPAWN_TICKS;
      if (++e->state_t >= total) set_state(e, ES_CHASE);
      continue;
    }
    if (e->burn_t > 0) {
      e->burn_t--;
      if (e->burn_t % 10 == 0) {
        damage_enemy(w, i, e->burn_dmg, v2(0, 0), 0.0f, HIT_DOT);
        if (!enemy_alive(e)) continue;
      }
      if (e->burn_t == 0) e->burn_dmg = 0;
    }
    if (e->state == ES_STAGGER) {
      enemy_move(w, e, v2(0, 0), 0);
      if (++e->state_t >= STAGGER_TICKS) set_state(e, ES_CHASE);
      continue;
    }

    switch (e->type) {
      case EN_HUSK:    husk_step(w, e); break;
      case EN_SPITTER: spitter_step(w, e); break;
      case EN_BRUTE:   brute_step(w, e); break;
      case EN_BOSS:    boss_step(w, e); break;
      default: break;
    }
  }
}
