#include "world_priv.h"

const EnemyDef ENEMY_DEF[EN_TYPE_COUNT] = {
  [EN_HUSK]    = {"Brine Husk",          42, 17,   6, 2.9f, 0.50f},
  [EN_SPITTER] = {"Salt Spitter",        28, 15,   8, 2.5f, 0.45f},
  [EN_BRUTE]   = {"Tidebound Brute",    150, 30,  16, 2.0f, 0.80f},
  [EN_BOSS]    = {"The Drowned Prior", 4200, 34, 120, 1.7f, 1.30f},
};

// Encounter tables, indexed by room (in level_build order) and wave.
#define NO_ELITE 0xFF
#define MAX_WAVES 5
typedef struct { uint8_t husk, spitter, brute, elite; } WaveDef;
static const WaveDef WAVES[5][MAX_WAVES] = {
  // The Sluice: teaches the husk, then the spitter.
  {{3, 0, 0, NO_ELITE}, {2, 1, 0, NO_ELITE}, {3, 1, 0, NO_ELITE}},
  // Ossuary Hall: mixed packs, then the first brutes.
  {{4, 2, 0, NO_ELITE}, {3, 2, 1, NO_ELITE}, {3, 0, 2, NO_ELITE}, {4, 1, 1, NO_ELITE}},
  // The Reliquary: an elite guards the chest.
  {{3, 2, 0, NO_ELITE}, {2, 2, 1, NO_ELITE}, {2, 1, 0, EN_HUSK}},
  // The Flooded Nave: the big fight before the boss.
  {{5, 2, 0, NO_ELITE}, {0, 3, 2, NO_ELITE}, {4, 2, 1, NO_ELITE}, {3, 3, 1, NO_ELITE}, {4, 2, 0, EN_BRUTE}},
  // Prior's Chancel (boss; no table entry needed).
  {{0, 0, 0, NO_ELITE}},
};

void ev_push(World *w, EventType type, int a, int b, int value, V2 pos, V2 dir)
{
  if (w->event_count >= MAX_EVENTS) return;
  w->events[w->event_count++] = (Event){
    .type = (uint8_t)type, .a = (uint8_t)a, .b = (uint8_t)b,
    .value = (int16_t)clampi(value, -32000, 32000), .pos = pos, .dir = dir};
}

uint32_t xp_needed(int level)
{
  return (uint32_t)(20 + 10 * level + 5 * level * (level - 1));
}

float enemy_radius(const Enemy *e)
{
  return ENEMY_DEF[e->type].radius * (e->elite ? 1.25f : 1.0f);
}

int world_enemies_alive(const World *w)
{
  int n = 0;
  for (int i = 0; i < MAX_ENEMIES; i++) n += enemy_alive(&w->enemies[i]) ? 1 : 0;
  return n;
}

int world_bag_free(const World *w)
{
  int n = 0;
  for (int i = 0; i < BAG_SLOTS; i++) n += item_empty(&w->player.bag[i]) ? 1 : 0;
  return n;
}

// ---- Loot ---------------------------------------------------------------------

static int rooms_cleared(const World *w)
{
  int n = 0;
  for (int i = 0; i < w->level.room_count; i++)
    n += (w->level.rooms[i].state == ROOM_CLEARED) ? 1 : 0;
  return n;
}

static int loot_ilvl(const World *w) { return 1 + 2 * w->depth + rooms_cleared(w) / 2; }
static int loot_luck(const World *w) { return mini(100, w->depth * 8); }

void drop_spawn(World *w, DropKind kind, V2 pos, const Item *item)
{
  Drop *d = NULL;
  for (int i = 0; i < MAX_DROPS; i++)
    if (!w->drops[i].active) { d = &w->drops[i]; break; }
  if (!d) {
    // Full: recycle the oldest drop that is not a legendary item.
    int oldest = -1;
    for (int i = 0; i < MAX_DROPS; i++) {
      const Drop *c = &w->drops[i];
      if (c->kind == DROP_ITEM && c->item.rarity == RARITY_LEGENDARY) continue;
      if (oldest < 0 || c->age > w->drops[oldest].age) oldest = i;
    }
    if (oldest < 0) return;
    d = &w->drops[oldest];
  }
  memset(d, 0, sizeof(*d));
  d->active = 1;
  d->kind = (uint8_t)kind;
  d->pos = pos;
  float ang = rng_frange(&w->rng, 0.0f, 6.2831853f);
  float spd = rng_frange(&w->rng, 1.5f, 3.5f);
  d->vel = v2(cosf(ang) * spd, sinf(ang) * spd);
  if (item) d->item = *item;
  ev_push(w, EV_DROP, kind, item ? item->rarity : 0, 0, pos, v2(0, 0));
}

static void enemy_drops(World *w, const Enemy *e)
{
  if (e->type == EN_BOSS) {
    Item it;
    if (!(w->profile_flags & PROFILE_FLAG_BOSS_LEGEND)) {
      it = item_legendary(&w->rng, LEG_TRIDENT_SIGIL, loot_ilvl(w) + 1);
      w->profile_flags |= PROFILE_FLAG_BOSS_LEGEND;
    } else {
      it = item_roll(&w->rng, loot_ilvl(w) + 1, SLOT_NONE, RARITY_LEGENDARY, loot_luck(w));
    }
    drop_spawn(w, DROP_ITEM, e->pos, &it);
    for (int i = 0; i < 2; i++) {
      it = item_roll(&w->rng, loot_ilvl(w) + 1, SLOT_NONE, RARITY_RARE, loot_luck(w));
      drop_spawn(w, DROP_ITEM, e->pos, &it);
    }
    drop_spawn(w, DROP_ORB, e->pos, NULL);
    drop_spawn(w, DROP_ORB, e->pos, NULL);
    return;
  }
  static const int chance[EN_TYPE_COUNT] = {14, 16, 30, 100};
  if (e->elite || rng_chance(&w->rng, chance[e->type])) {
    Item it = item_roll(&w->rng, loot_ilvl(w), SLOT_NONE,
                        e->elite ? RARITY_RARE : RARITY_COMMON,
                        loot_luck(w) + (e->elite ? 20 : 0));
    drop_spawn(w, DROP_ITEM, e->pos, &it);
  }
  if (rng_chance(&w->rng, 8)) drop_spawn(w, DROP_ORB, e->pos, NULL);
  if (w->player.potions < PLAYER_POTIONS_MAX && rng_chance(&w->rng, 4))
    drop_spawn(w, DROP_FLASK, e->pos, NULL);
}

static void drops_step(World *w)
{
  Player *p = &w->player;
  for (int i = 0; i < MAX_DROPS; i++) {
    Drop *d = &w->drops[i];
    if (!d->active) continue;
    d->age++;
    d->pos = v2_add(d->pos, v2_scale(d->vel, TICK_DT));
    d->vel = v2_scale(d->vel, 0.85f);
    level_resolve_circle(&w->level, &d->pos, 0.3f);
    if (d->age <= 12) continue;

    float dist = v2_dist(d->pos, p->pos);
    bool wanted = d->kind == DROP_ITEM ||
                  (d->kind == DROP_ORB && p->hp < p->stats.hp_max) ||
                  (d->kind == DROP_FLASK && p->potions < PLAYER_POTIONS_MAX);
    // Orbs and flasks drift toward a player who can use them.
    if (d->kind != DROP_ITEM && wanted && dist < 3.0f && dist > 0.01f)
      d->pos = v2_add(d->pos, v2_scale(v2_sub(p->pos, d->pos), 8.0f * TICK_DT / dist));
    if (dist > 2.5f) d->nagged = 0;
    if (dist > 1.1f || !wanted) continue;

    if (d->kind == DROP_ITEM) {
      int slot = -1;
      for (int b = 0; b < BAG_SLOTS; b++)
        if (item_empty(&p->bag[b])) { slot = b; break; }
      if (slot < 0) {
        if (!d->nagged) { d->nagged = 1; ev_push(w, EV_BAG_FULL, 0, 0, 0, d->pos, v2(0, 0)); }
        continue;
      }
      p->bag[slot] = d->item;
      ev_push(w, EV_PICKUP, DROP_ITEM, d->item.rarity, slot, d->pos, v2(0, 0));
    } else if (d->kind == DROP_ORB) {
      player_heal(w, p->stats.hp_max * 13 / 100);
      ev_push(w, EV_PICKUP, DROP_ORB, 0, 0, d->pos, v2(0, 0));
    } else {
      p->potions++;
      ev_push(w, EV_PICKUP, DROP_FLASK, 0, 0, d->pos, v2(0, 0));
    }
    d->active = 0;
  }
}

// ---- Damage ---------------------------------------------------------------------

bool damage_player(World *w, int dmg, V2 from, float knock)
{
  Player *p = &w->player;
  if (p->state == PS_DEAD || p->iframes > 0 || w->run_state != RUN_PLAYING) return false;
  int taken = dmg * 60 / (60 + p->stats.armor);
  if (taken < 1) taken = 1;
  p->hp -= taken;
  w->damage_taken += (uint32_t)taken;
  p->iframes = 14;
  p->hurt_flash = 8;
  w->hitstop = (uint8_t)maxi(w->hitstop, 3);
  V2 dir = v2_norm_or(v2_sub(p->pos, from), v2(0, 0));
  ev_push(w, EV_PLAYER_HURT, 0, 0, taken, p->pos, dir);
  if (p->hp <= 0) {
    p->hp = 0;
    p->state = PS_DEAD;
    p->state_t = 0;
    p->heal_ticks = 0;
    w->run_state = RUN_DEAD;
    ev_push(w, EV_PLAYER_DIE, 0, 0, 0, p->pos, dir);
    return true;
  }
  if (knock > 0.0f) {
    p->knock = v2_scale(dir, knock);
    p->state = PS_STAGGER;
    p->state_t = 0;
    p->buffered &= BTN_POTION;
  }
  return true;
}

static void enemy_kill(World *w, int slot)
{
  Enemy *e = &w->enemies[slot];
  e->state = ES_DYING;
  e->state_t = 0;
  e->hp = 0;
  e->burn_t = 0;
  w->kills++;
  w->last_kill_pos = e->pos;
  ev_push(w, EV_ENEMY_DIE, e->type, e->elite, 0, e->pos, e->facing);
  enemy_drops(w, e);
  player_gain_xp(w, ENEMY_DEF[e->type].xp * (e->elite ? 3 : 1) * (100 + 50 * w->depth) / 100);

  if (e->type == EN_BOSS) {
    w->boss_slot = -1;
    w->hitstop = 10;
    ev_push(w, EV_BOSS_DIE, 0, 0, 0, e->pos, v2(0, 0));
    // The Prior's thralls fall with him.
    for (int i = 0; i < MAX_ENEMIES; i++) {
      Enemy *o = &w->enemies[i];
      if (i == slot || !enemy_alive(o)) continue;
      o->state = ES_DYING;
      o->state_t = 0;
      o->hp = 0;
      ev_push(w, EV_ENEMY_DIE, o->type, o->elite, 0, o->pos, o->facing);
    }
    for (int i = 0; i < MAX_PROJECTILES; i++)
      if (!w->projs[i].friendly) w->projs[i].active = 0;
    for (int i = 0; i < MAX_HAZARDS; i++)
      if (w->hazards[i].kind == HZ_SLAM) w->hazards[i].active = 0;
  }
}

int damage_enemy(World *w, int slot, int dmg, V2 dir, float knock, int flags)
{
  Enemy *e = &w->enemies[slot];
  if (!enemy_targetable(e)) return 0;
  if (e->state == ES_STUNNED) dmg = dmg * 3 / 2;
  if (dmg < 1) dmg = 1;
  e->hp -= dmg;
  w->damage_dealt += (uint32_t)dmg;
  bool dot = (flags & HIT_DOT) != 0;
  if (!dot) e->hit_flash = 5;
  ev_push(w, dot ? EV_BURN : EV_HIT, (flags & HIT_CRIT) ? 1 : 0, e->type, dmg, e->pos, dir);

  if (flags & HIT_BURN) {
    const Stats *s = &w->player.stats;
    int burn = (s->dmg_min + s->dmg_max) * 10 / 200 * (100 + s->burn_pct) / 100;
    e->burn_t = 90;
    e->burn_dmg = (int16_t)maxi(maxi(e->burn_dmg, burn), 1);
  }
  if (e->hp <= 0) {
    enemy_kill(w, slot);
    return dmg;
  }
  if (!dot) {
    // Light hits flinch an idle enemy but never cancel an attack it has
    // already started: telegraphs have to be respected. Heavy hits (combo
    // finisher, Brand Lance) do interrupt; only Cinder Sweep stops an elite.
    // After a stagger the enemy has a moment of poise so it cannot be
    // chain-stunned by fast swings.
    bool big = e->type == EN_BRUTE || e->type == EN_BOSS;
    bool busy = e->state == ES_WINDUP || e->state == ES_ATTACK;
    bool interrupts = (flags & HIT_FORCE) || ((flags & HIT_HEAVY) && !e->elite);
    bool can_stagger = !big && (!e->elite || (flags & HIT_FORCE));
    bool stagger = (flags & HIT_STAGGER) && can_stagger &&
                   (interrupts || (!busy && e->poise == 0));
    float k = knock * (e->type == EN_BOSS ? 0.0f : big ? 0.3f : e->elite ? 0.5f : 1.0f);
    if (stagger || !busy) e->knock = v2_scale(dir, k);
    if (stagger) {
      e->state = ES_STAGGER;
      e->state_t = 0;
      e->poise = 30;
    }
  }
  return dmg;
}

// ---- Projectiles and hazards -----------------------------------------------------

Projectile *proj_spawn(World *w, ProjKind kind, bool friendly, V2 pos, V2 vel,
                       int dmg, float radius, int life, int pierce)
{
  for (int i = 0; i < MAX_PROJECTILES; i++) {
    Projectile *p = &w->projs[i];
    if (p->active) continue;
    *p = (Projectile){.active = 1, .kind = (uint8_t)kind, .friendly = friendly ? 1 : 0,
                      .pierce = (int8_t)pierce, .life = (int16_t)life, .age = 0, .dmg = dmg,
                      .radius = radius, .pos = pos, .vel = vel, .hit_mask = 0};
    return p;
  }
  return NULL;
}

Hazard *hazard_spawn(World *w, HazardKind kind, V2 pos, float radius, int fuse, int dmg)
{
  for (int i = 0; i < MAX_HAZARDS; i++) {
    Hazard *h = &w->hazards[i];
    if (h->active) continue;
    *h = (Hazard){.active = 1, .kind = (uint8_t)kind, .t = 0, .fuse = (int16_t)fuse,
                  .dmg = dmg, .radius = radius, .pos = pos};
    return h;
  }
  return NULL;
}

static void projectiles_step(World *w)
{
  for (int i = 0; i < MAX_PROJECTILES; i++) {
    Projectile *p = &w->projs[i];
    if (!p->active) continue;
    p->age++;
    p->pos = v2_add(p->pos, v2_scale(p->vel, TICK_DT));
    V2 dir = v2_norm_or(p->vel, v2(0, 1));
    if (--p->life <= 0) { p->active = 0; continue; }
    if (level_solid_at(&w->level, p->pos)) {
      p->active = 0;
      ev_push(w, EV_PROJ_END, p->kind, 0, 0, p->pos, dir);
      continue;
    }
    if (p->friendly) {
      for (int e = 0; e < MAX_ENEMIES && p->active; e++) {
        Enemy *en = &w->enemies[e];
        if (!enemy_targetable(en) || (p->hit_mask & (1u << e))) continue;
        float reach = p->radius + enemy_radius(en);
        if (v2_dist2(p->pos, en->pos) > reach * reach) continue;
        p->hit_mask |= 1u << e;
        int flags = HIT_STAGGER | (p->kind == PK_WAVE ? HIT_BURN : HIT_HEAVY);
        damage_enemy(w, e, p->dmg, dir, p->kind == PK_LANCE ? 3.0f : 2.0f, flags);
        if (--p->pierce < 0) p->active = 0;
      }
    } else {
      float reach = p->radius + PLAYER_RADIUS;
      if (v2_dist2(p->pos, w->player.pos) <= reach * reach) {
        // A dodge roll passes clean through: the shot keeps flying.
        if (damage_player(w, p->dmg, v2_sub(p->pos, dir), 0.0f)) p->active = 0;
      }
    }
  }
}

static void hazards_step(World *w)
{
  for (int i = 0; i < MAX_HAZARDS; i++) {
    Hazard *h = &w->hazards[i];
    if (!h->active) continue;
    h->t++;
    if (h->kind == HZ_SLAM) {
      if (h->t == h->fuse) {
        ev_push(w, EV_SLAM, 0, 0, (int)(h->radius * 10.0f), h->pos, v2(0, 0));
        if (v2_dist(h->pos, w->player.pos) < h->radius + 0.2f)
          damage_player(w, h->dmg, h->pos, 5.0f);
      }
      if (h->t > h->fuse + 8) h->active = 0;
    } else {
      if (h->t % 8 == 0) {
        for (int e = 0; e < MAX_ENEMIES; e++) {
          Enemy *en = &w->enemies[e];
          if (!enemy_targetable(en)) continue;
          if (v2_dist(h->pos, en->pos) < h->radius + enemy_radius(en))
            damage_enemy(w, e, h->dmg, v2(0, 0), 0.0f, HIT_DOT);
        }
      }
      if (h->t >= h->fuse) h->active = 0;
    }
  }
}

// ---- Rooms and encounters -------------------------------------------------------

static V2 pick_spawn(World *w, const Room *r, const V2 *used, int used_n)
{
  V2 best = level_tile_center((r->x0 + r->x1) / 2, (r->z0 + r->z1) / 2);
  float best_d = -1.0f;
  for (int tries = 0; tries < 60; tries++) {
    int tx = rng_range(&w->rng, r->x0, r->x1);
    int tz = rng_range(&w->rng, r->z0, r->z1);
    if (level_solid(&w->level, tx, tz)) continue;
    V2 p = level_tile_center(tx, tz);
    float d = v2_dist(p, w->player.pos);
    bool crowded = false;
    for (int i = 0; i < used_n; i++) crowded |= v2_dist(p, used[i]) < 1.9f;
    if (d >= 5.5f && !crowded) return p;
    if (!crowded && d > best_d) { best_d = d; best = p; }
  }
  return best;   // small room: farthest uncrowded tile we saw
}

static void spawn_wave(World *w, int room_index, int wave)
{
  Room *r = &w->level.rooms[room_index];
  ev_push(w, EV_WAVE_SPAWN, room_index, wave, 0, w->player.pos, v2(0, 0));

  if (r->kind == ROOM_BOSS) {
    // Close enough to the door that he rises on screen as the hero walks in.
    float row = fminf(r->z0 + 7.5f, (r->z0 + r->z1 + 1) * 0.5f);
    V2 pos = v2((r->x0 + r->x1 + 1) * 0.5f * TILE_SIZE, row * TILE_SIZE);
    w->boss_slot = enemy_spawn(w, EN_BOSS, pos, false);
    return;
  }

  WaveDef def = WAVES[room_index % 5][wave % MAX_WAVES];
  // Deeper runs add bodies to every wave.
  def.husk = (uint8_t)(def.husk + mini(w->depth, 3));
  if (w->depth >= 2) def.spitter++;

  V2 used[MAX_ENEMIES];
  int n = 0;
  uint8_t counts[3] = {def.husk, def.spitter, def.brute};
  for (int type = 0; type < 3; type++) {
    for (int i = 0; i < counts[type] && n < MAX_ENEMIES; i++) {
      used[n] = pick_spawn(w, r, used, n);
      enemy_spawn(w, (EnemyType)type, used[n], false);
      n++;
    }
  }
  if (def.elite != NO_ELITE && n < MAX_ENEMIES) {
    used[n] = pick_spawn(w, r, used, n);
    enemy_spawn(w, (EnemyType)def.elite, used[n], true);
  }
}

static void rooms_step(World *w)
{
  Level *L = &w->level;
  Player *p = &w->player;

  if (w->active_room < 0) {
    int at = level_room_at(L, p->pos, 0.9f);
    if (at >= 0 && L->rooms[at].state == ROOM_IDLE) {
      Room *r = &L->rooms[at];
      r->state = ROOM_ACTIVE;
      r->wave = 0;
      level_set_room_doors(L, at, true);
      w->active_room = at;
      w->wave_pending = true;
      w->wave_delay = 14;
      ev_push(w, EV_ROOM_ENTER, at, r->kind, 0, p->pos, v2(0, 0));
    }
    return;
  }

  Room *r = &L->rooms[w->active_room];
  if (w->wave_pending) {
    if (--w->wave_delay <= 0) {
      w->wave_pending = false;
      spawn_wave(w, w->active_room, r->wave);
      r->wave++;
    }
    return;
  }
  if (world_enemies_alive(w) > 0) return;

  if (r->wave < r->waves) {
    w->wave_pending = true;
    w->wave_delay = 40;
    return;
  }

  // Encounter over.
  r->state = ROOM_CLEARED;
  level_set_room_doors(L, w->active_room, false);
  ev_push(w, EV_ROOM_CLEAR, w->active_room, r->kind, 0, p->pos, v2(0, 0));
  if (r->kind != ROOM_BOSS) {
    Item it = item_roll(&w->rng, loot_ilvl(w), SLOT_NONE, RARITY_MAGIC, loot_luck(w));
    drop_spawn(w, DROP_ITEM, w->last_kill_pos, &it);
    if (p->potions < PLAYER_POTIONS_MAX) drop_spawn(w, DROP_FLASK, w->last_kill_pos, NULL);
  }
  if (r->kind == ROOM_TREASURE) w->chest_state = CHEST_CLOSED;
  if (r->kind == ROOM_BOSS) {
    w->exit_active = true;
    w->exit_pos = v2((r->x0 + r->x1 + 1) * 0.5f * TILE_SIZE, (r->z0 + 1.5f) * TILE_SIZE);
    ev_push(w, EV_EXIT_OPEN, 0, 0, 0, w->exit_pos, v2(0, 0));
  }
  w->active_room = -1;
}

static void objects_step(World *w)
{
  Player *p = &w->player;
  if (w->chest_state == CHEST_CLOSED && v2_dist(p->pos, w->level.chest_pos) < 1.7f) {
    w->chest_state = CHEST_OPEN;
    ev_push(w, EV_CHEST_OPEN, 0, 0, 0, w->level.chest_pos, v2(0, 0));
    Item it;
    if (!(w->profile_flags & PROFILE_FLAG_CHEST_LEGEND)) {
      it = item_legendary(&w->rng, LEG_PYRE_TONGUE, loot_ilvl(w) + 1);
      w->profile_flags |= PROFILE_FLAG_CHEST_LEGEND;
    } else {
      it = item_roll(&w->rng, loot_ilvl(w) + 1, SLOT_NONE, RARITY_RARE, loot_luck(w) + 30);
    }
    drop_spawn(w, DROP_ITEM, w->level.chest_pos, &it);
    it = item_roll(&w->rng, loot_ilvl(w), SLOT_NONE, RARITY_MAGIC, loot_luck(w));
    drop_spawn(w, DROP_ITEM, w->level.chest_pos, &it);
  }

  if (w->exit_active) {
    if (v2_dist(p->pos, w->exit_pos) < 1.5f) {
      if (++w->exit_charge >= SEC(1.5f)) {
        w->run_state = RUN_VICTORY;
        ev_push(w, EV_VICTORY, 0, 0, 0, p->pos, v2(0, 0));
      }
    } else if (w->exit_charge > 0) {
      w->exit_charge = (int16_t)maxi(0, w->exit_charge - 2);
    }
  }
}

// ---- Lifecycle ------------------------------------------------------------------

void world_init(World *w, const Profile *profile, uint32_t seed)
{
  memset(w, 0, sizeof(*w));
  level_build(&w->level);
  rng_seed(&w->rng, seed, 0x5A17);
  w->depth = profile->depth;
  w->profile_flags = profile->flags;
  w->start_flags = profile->flags;
  w->base_kills = profile->kills;
  w->base_deaths = profile->deaths;
  w->base_victories = profile->victories;
  w->best_ticks = profile->best_ticks;
  w->active_room = -1;
  w->boss_slot = -1;
  w->flow_tx = w->flow_tz = -1;
  w->chest_state = CHEST_LOCKED;

  Player *p = &w->player;
  p->level = profile->level;
  p->xp = profile->xp;
  memcpy(p->equip, profile->equip, sizeof(p->equip));
  memcpy(p->bag, profile->bag, sizeof(p->bag));
  p->potions = 3;
  p->pos = w->level.player_start;
  p->facing = v2(0, -1);
  p->dodge_dir = p->facing;
  p->ember = 30;
  player_recompute(w);
  p->hp = p->stats.hp_max;
}

void world_export_profile(const World *w, Profile *out)
{
  const Player *p = &w->player;
  memset(out, 0, sizeof(*out));
  out->level = p->level;
  out->xp = p->xp;
  out->flags = w->profile_flags;
  // A one-time legendary only counts as claimed once it is in the bag: while
  // it still lies on the floor, a save must leave it owed to the player.
  for (int i = 0; i < MAX_DROPS; i++) {
    const Drop *d = &w->drops[i];
    if (!d->active || d->kind != DROP_ITEM) continue;
    uint8_t owed = 0;
    if (d->item.legend == LEG_PYRE_TONGUE) owed = PROFILE_FLAG_CHEST_LEGEND;
    if (d->item.legend == LEG_TRIDENT_SIGIL) owed = PROFILE_FLAG_BOSS_LEGEND;
    out->flags &= (uint8_t)~(owed & (uint8_t)~w->start_flags);
  }
  out->potions = 3;
  out->depth = w->depth;
  out->kills = w->base_kills + w->kills;
  out->deaths = (uint16_t)(w->base_deaths + (w->run_state == RUN_DEAD ? 1 : 0));
  out->victories = w->base_victories;
  out->best_ticks = w->best_ticks;
  if (w->run_state == RUN_VICTORY) {
    out->victories++;
    out->depth = (uint8_t)mini(w->depth + 1, DEPTH_CAP);
    if (out->best_ticks == 0 || w->tick < out->best_ticks) out->best_ticks = w->tick;
  }
  memcpy(out->equip, p->equip, sizeof(out->equip));
  memcpy(out->bag, p->bag, sizeof(out->bag));
}

bool world_equip(World *w, int bag_index)
{
  if (bag_index < 0 || bag_index >= BAG_SLOTS) return false;
  Player *p = &w->player;
  Item it = p->bag[bag_index];
  if (item_empty(&it)) return false;
  int slot = it.slot - 1;
  p->bag[bag_index] = p->equip[slot];
  p->equip[slot] = it;
  player_recompute(w);
  return true;
}

bool world_discard(World *w, int bag_index)
{
  if (bag_index < 0 || bag_index >= BAG_SLOTS) return false;
  Item *it = &w->player.bag[bag_index];
  if (item_empty(it)) return false;
  memset(it, 0, sizeof(*it));
  return true;
}

void world_step(World *w, const Input *in)
{
  w->event_count = 0;
  if (w->run_state != RUN_PLAYING) {
    w->player.state_t++;
    w->prev_held = in->held;
    return;
  }
  if (w->hitstop > 0) {
    // Frozen for impact; presses made during the freeze are still remembered.
    w->hitstop--;
    player_buffer_input(w, in);
    w->prev_held = in->held;
    return;
  }
  w->tick++;

  int tx = level_tile_of(w->player.pos.x), tz = level_tile_of(w->player.pos.z);
  if (tx != w->flow_tx || tz != w->flow_tz || (w->tick & 15) == 0) {
    level_flow(&w->level, tx, tz, false, w->flow);
    w->flow_tx = tx;
    w->flow_tz = tz;
  }

  player_buffer_input(w, in);
  player_step(w, in);
  enemies_step(w);
  projectiles_step(w);
  hazards_step(w);
  drops_step(w);
  rooms_step(w);
  objects_step(w);
  w->prev_held = in->held;
}
