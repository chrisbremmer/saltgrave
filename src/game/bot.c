#include "bot.h"

void bot_init(Bot *b, uint32_t seed, int skill)
{
  memset(b, 0, sizeof(*b));
  rng_seed(&b->rng, seed, 0xB07);
  b->skill = (uint8_t)clampi(skill, 0, 100);
  b->goal_tx = b->goal_tz = -1;
}

// Walk toward a point using the tile path field (recomputed when the goal
// tile changes), cutting straight to it once it is visible and close.
static V2 path_to(Bot *b, const World *w, V2 goal)
{
  const Player *p = &w->player;
  V2 direct = v2_norm_or(v2_sub(goal, p->pos), v2(0, 0));
  if (v2_dist(goal, p->pos) < 6.0f && level_los(&w->level, p->pos, goal)) return direct;
  int tx = level_tile_of(goal.x), tz = level_tile_of(goal.z);
  if (tx != b->goal_tx || tz != b->goal_tz || (b->tick % 20) == 0) {
    level_flow(&w->level, tx, tz, false, b->flow);
    b->goal_tx = tx;
    b->goal_tz = tz;
  }
  V2 d = level_flow_dir(&w->level, b->flow, p->pos);
  return v2_len2(d) > 0.0f ? d : direct;
}

// Pick whichever sideways direction has more room.
static V2 sidestep(const World *w, V2 along)
{
  const Player *p = &w->player;
  V2 a = v2_perp(along), bdir = v2_scale(a, -1.0f);
  bool a_blocked = level_solid_at(&w->level, v2_add(p->pos, v2_scale(a, 2.5f)));
  bool b_blocked = level_solid_at(&w->level, v2_add(p->pos, v2_scale(bdir, 2.5f)));
  if (a_blocked && !b_blocked) return bdir;
  return a;
}

// Is something about to hit the player? If so, which way is out?
static bool assess_threat(const World *w, V2 *escape)
{
  const Player *p = &w->player;

  for (int i = 0; i < MAX_HAZARDS; i++) {
    const Hazard *h = &w->hazards[i];
    if (!h->active || h->kind != HZ_SLAM || h->t >= h->fuse) continue;
    float d = v2_dist(p->pos, h->pos);
    if (d < h->radius + 0.7f && h->fuse - h->t <= 14) {
      *escape = v2_norm_or(v2_sub(p->pos, h->pos), p->facing);
      // Do not flee into a wall: slide along it instead.
      if (level_solid_at(&w->level, v2_add(p->pos, v2_scale(*escape, 2.5f))))
        *escape = sidestep(w, *escape);
      return true;
    }
  }

  for (int i = 0; i < MAX_ENEMIES; i++) {
    const Enemy *e = &w->enemies[i];
    if (!enemy_alive(e)) continue;
    V2 to = v2_sub(p->pos, e->pos);
    float dist = v2_len(to);
    V2 away = v2_norm_or(to, p->facing);

    if (e->state == ES_CHARGE || (e->state == ES_WINDUP && e->attack == ATK_CHARGE)) {
      int left = e->state == ES_CHARGE ? 0 : enemy_windup_ticks(e) - e->state_t;
      float ahead = v2_dot(to, e->aim);
      float off = fabsf(v2_cross(e->aim, to));
      if (left <= 7 && ahead > -1.0f && ahead < 12.0f && off < 1.9f) {
        V2 side = v2_cross(e->aim, to) >= 0.0f ? v2_perp(e->aim) : v2_scale(v2_perp(e->aim), -1.0f);
        if (level_solid_at(&w->level, v2_add(p->pos, v2_scale(side, 2.5f))))
          side = v2_scale(side, -1.0f);
        *escape = side;
        return true;
      }
      continue;
    }
    if (e->state != ES_WINDUP || e->attack != ATK_MELEE) continue;
    int left = enemy_windup_ticks(e) - e->state_t;
    float reach = e->type == EN_BOSS ? 5.8f : e->type == EN_BRUTE ? 3.6f : 2.9f;
    if (left <= 5 && dist < reach) {
      *escape = away;
      if (level_solid_at(&w->level, v2_add(p->pos, v2_scale(away, 2.5f))))
        *escape = sidestep(w, away);
      return true;
    }
  }

  for (int i = 0; i < MAX_PROJECTILES; i++) {
    const Projectile *pr = &w->projs[i];
    if (!pr->active || pr->friendly) continue;
    V2 to = v2_sub(p->pos, pr->pos);
    V2 dir = v2_norm_or(pr->vel, v2(0, 1));
    float ahead = v2_dot(to, dir);
    float off = fabsf(v2_cross(dir, to));
    if (ahead > 0.0f && ahead < 2.6f && off < 1.0f) {
      *escape = sidestep(w, dir);
      return true;
    }
  }
  return false;
}

static int nearest_enemy(const World *w)
{
  const Player *p = &w->player;
  int best = -1;
  float best_d = 1e9f;
  for (int i = 0; i < MAX_ENEMIES; i++) {
    const Enemy *e = &w->enemies[i];
    if (!enemy_alive(e)) continue;
    float d = v2_dist(e->pos, p->pos) - enemy_radius(e);
    // Spitters are worth going out of the way for.
    if (e->type == EN_SPITTER) d -= 1.5f;
    if (d < best_d) { best_d = d; best = i; }
  }
  return best;
}

static bool pick_objective(const World *w, V2 *goal)
{
  const Player *p = &w->player;
  // Loot first: nearest thing we can actually use.
  float best = 1e9f;
  bool found = false;
  bool bag_room = world_bag_free(w) > 0;
  for (int i = 0; i < MAX_DROPS; i++) {
    const Drop *d = &w->drops[i];
    if (!d->active) continue;
    bool want = (d->kind == DROP_ITEM && bag_room) ||
                (d->kind == DROP_ORB && p->hp < p->stats.hp_max) ||
                (d->kind == DROP_FLASK && p->potions < PLAYER_POTIONS_MAX);
    if (!want) continue;
    float dist = v2_dist(d->pos, p->pos);
    if (dist < best) { best = dist; *goal = d->pos; found = true; }
  }
  if (found) return true;
  if (w->chest_state == CHEST_CLOSED) { *goal = w->level.chest_pos; return true; }
  if (w->exit_active) { *goal = w->exit_pos; return true; }
  for (int i = 0; i < w->level.room_count; i++) {
    const Room *r = &w->level.rooms[i];
    if (r->state != ROOM_IDLE) continue;
    *goal = v2((r->x0 + r->x1 + 1) * 0.5f * TILE_SIZE, (r->z0 + r->z1 + 1) * 0.5f * TILE_SIZE);
    return true;
  }
  return false;
}

Input bot_think(Bot *b, const World *w)
{
  Input in = {.move = v2(0, 0), .held = 0};
  const Player *p = &w->player;
  if (w->run_state != RUN_PLAYING) { b->prev_held = 0; return in; }
  b->tick++;

  uint8_t press = 0;   // buttons that need a fresh press this tick

  if (p->hp * 100 < p->stats.hp_max * 40 && p->potions > 0 && p->potion_cd == 0 &&
      p->heal_ticks == 0)
    press |= BTN_POTION;

  V2 escape = v2(0, 0);
  bool threat = assess_threat(w, &escape);
  // One decision per threat, not one per tick: a weak player misses a wind-up
  // outright and a strong one answers it almost at once. A threat that
  // lingers (several enemies in turn) is judged again every 20 ticks.
  if (!threat) {
    b->threat_ticks = 0;
    b->reacting = 0;
  } else {
    if (b->threat_ticks % 20 == 0) b->reacting = rng_chance(&b->rng, b->skill) ? 1 : 0;
    if (b->threat_ticks < 250) b->threat_ticks++;
  }
  int delay = (100 - b->skill) / 12;                 // ticks before the hands move
  bool react = threat && b->reacting && b->threat_ticks % 20 > delay;

  int target = nearest_enemy(w);
  if (react) {
    in.move = escape;
    if (p->dodge_cd == 0) press |= BTN_DODGE;
  } else if (target >= 0) {
    const Enemy *e = &w->enemies[target];
    V2 to = v2_sub(e->pos, p->pos);
    float dist = v2_len(to) - enemy_radius(e);
    V2 to_n = v2_norm_or(to, p->facing);
    bool los = level_los(&w->level, p->pos, e->pos);

    int near = 0;
    bool big = false;
    for (int i = 0; i < MAX_ENEMIES; i++) {
      const Enemy *o = &w->enemies[i];
      if (!enemy_targetable(o)) continue;
      if (v2_dist(o->pos, p->pos) - enemy_radius(o) < 3.0f) {
        near++;
        big |= o->elite || o->type == EN_BRUTE || o->type == EN_BOSS;
      }
    }
    if (p->ember >= SWEEP_COST && p->sweep_cd == 0 && (near >= 2 || (near >= 1 && big)))
      press |= BTN_SWEEP;
    else if (p->ember >= LANCE_COST + 20 && p->lance_cd == 0 && los && dist > 3.5f &&
             dist < 12.0f && enemy_targetable(e))
      press |= BTN_LANCE;

    if (e->state == ES_SPAWN && dist < 3.0f) {
      // Do not stand on top of something that is still rising.
      in.move = v2_scale(to_n, -1.0f);
    } else if (dist < 1.6f && los) {
      in.move = to_n;
      in.held |= BTN_ATTACK;
    } else {
      in.move = los ? to_n : path_to(b, w, e->pos);
    }
  } else {
    V2 goal;
    if (w->active_room >= 0) {
      // Between waves: wait near the middle of the room.
      const Room *r = &w->level.rooms[w->active_room];
      goal = v2((r->x0 + r->x1 + 1) * 0.5f * TILE_SIZE, (r->z0 + r->z1 + 1) * 0.5f * TILE_SIZE);
      if (v2_dist(goal, p->pos) > 2.5f) in.move = path_to(b, w, goal);
    } else if (pick_objective(w, &goal)) {
      if (v2_dist(goal, p->pos) > 0.3f) in.move = path_to(b, w, goal);
    }
  }

  // Unstick: if we want to move but have not, wiggle in a random direction.
  if (b->jiggle_ticks > 0) {
    b->jiggle_ticks--;
    if (!react) in.move = b->jiggle_dir;
  } else if (v2_len2(in.move) > 0.01f && p->state == PS_FREE) {
    if (v2_dist(p->pos, b->last_pos) < 0.02f) {
      if (++b->stuck_ticks > 20) {
        float ang = rng_frange(&b->rng, 0.0f, 6.2831853f);
        b->jiggle_dir = v2(cosf(ang), sinf(ang));
        b->jiggle_ticks = 12;
        b->stuck_ticks = 0;
      }
    } else {
      b->stuck_ticks = 0;
    }
  }
  b->last_pos = p->pos;

  // A press only registers on a rising edge, so skip buttons held last tick.
  in.held |= (uint8_t)(press & ~b->prev_held);
  b->prev_held = in.held;
  return in;
}

bool bot_manage_inventory(World *w)
{
  Player *p = &w->player;
  bool changed = false;
  for (int i = 0; i < BAG_SLOTS; i++) {
    const Item *it = &p->bag[i];
    if (item_empty(it)) continue;
    if (item_score(it) > item_score(&p->equip[it->slot - 1])) {
      world_equip(w, i);
      changed = true;
    }
  }
  if (world_bag_free(w) == 0) {
    int worst = 0;
    for (int i = 1; i < BAG_SLOTS; i++)
      if (item_score(&p->bag[i]) < item_score(&p->bag[worst])) worst = i;
    world_discard(w, worst);
    changed = true;
  }
  return changed;
}
