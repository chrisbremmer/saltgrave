// Combat effects.
//
// Three small fixed pools - meshes (slashes, rings, flashes on the floor),
// particles and floating numbers - all advanced once per simulation tick so
// effects run at the same speed whatever the display is doing. Particles live
// in world space and are drawn as small blended squares over the finished 3D
// frame, which is far cheaper on the RDP than a quad of geometry each.
#include <libdragon.h>
#include "fx.h"
#include "scene.h"

#define MAX_MESHFX 28
#define MAX_PARTICLES 128
#define MAX_NUMBERS 20
#define MAX_FXLIGHTS 2
#define TAU 6.2831853f

typedef struct {
  bool active;
  bool swing;            // sword arc: waits for the windup, then snaps to the hero
  bool facing;           // turned to the camera (a flash in the air, not on the floor)
  bool flame;            // an upright tongue of fire: `tilt` leans it, it flickers
  float phase;           // flicker offset, radians
  uint8_t mesh, pass;
  int16_t delay, age, life;
  V3 pos;
  float yaw, spin;       // radians, radians per tick
  float tilt;
  float s0, s1;          // ground-plane scale at birth and at death
  float height;          // Y scale
  float mirror;          // 1 or -1: flips the mesh left-to-right
  color_t color;
} MeshFx;

typedef struct {
  V3 pos, vel;
  float gravity;
  int16_t life, life_max;
  uint8_t r, g, b, size;
} Particle;

typedef struct {
  V3 pos;
  int16_t value, age;
  uint8_t font, style;
  char sign;             // '+', '-' or 0
  int8_t dx;             // sideways drift in pixels over its life
  uint8_t owner;         // enemy slot + 1 while further hits may add to it, else 0
  uint8_t quiet;         // ticks since the last hit was added
} Number;

typedef struct {
  V3 pos;
  color_t color;
  float radius;
  int16_t age, life;
} FxLight;

static MeshFx meshes[MAX_MESHFX];
static Particle parts[MAX_PARTICLES];
static Number numbers[MAX_NUMBERS];
static FxLight lights[MAX_FXLIGHTS];
static int next_part, next_number, next_light;
static float trauma;               // 0..1, decays; shake grows with its square
static V3 shake;
static color_t flash_color;
static float flash_alpha;
static int heal_sum, heal_wait;    // small heals are pooled into one number
static V2 heal_pos;
#define BURN_POOLS 6
static struct { V3 at; int16_t sum; uint8_t wait; } burn_pool[BURN_POOLS];   // burn ticks, per target
static bool boss_up;               // the boss bar is on screen: numbers stay under it
static Rng rng;

#define NUMBER_LIFE 26
#define MERGE_TICKS 14             // a little over the gap between two cuts of a combo

static inline float yaw_of(V2 d) { return atan2f(d.x, d.z); }
static inline float frand(float lo, float hi) { return rng_frange(&rng, lo, hi); }
static inline color_t with_alpha(color_t c, int a) { c.a = (uint8_t)clampi(a, 0, 255); return c; }

void fx_reset(void)
{
  memset(meshes, 0, sizeof(meshes));
  memset(parts, 0, sizeof(parts));
  memset(numbers, 0, sizeof(numbers));
  memset(lights, 0, sizeof(lights));
  for (int i = 0; i < MAX_NUMBERS; i++) numbers[i].age = NUMBER_LIFE;
  next_part = next_number = next_light = 0;
  trauma = 0;
  shake = v3(0, 0, 0);
  flash_alpha = 0;
  heal_sum = heal_wait = 0;
  boss_up = false;
  memset(burn_pool, 0, sizeof(burn_pool));
  rng_seed(&rng, 0xF00D, 7);
}

// ---- Spawning -----------------------------------------------------------------

static MeshFx *mesh_fx(int mesh, DrawPass pass, V3 pos, float s0, float s1, int life, color_t c)
{
  MeshFx *slot = &meshes[0];
  for (int i = 0; i < MAX_MESHFX; i++) {
    if (!meshes[i].active) { slot = &meshes[i]; break; }
    if (meshes[i].age > slot->age) slot = &meshes[i];     // all busy: recycle the oldest
  }
  *slot = (MeshFx){.active = true, .mesh = (uint8_t)mesh, .pass = (uint8_t)pass, .life = (int16_t)life,
                   .pos = pos, .s0 = s0, .s1 = s1, .height = 1.0f, .mirror = 1.0f, .color = c};
  return slot;
}

// An expanding circle on the floor.
static MeshFx *ring(V2 at, float r0, float r1, int life, color_t c)
{
  return mesh_fx(r1 <= 1.6f ? MESH_RING_S : MESH_RING, PASS_DECAL, v3(at.x, 0.05f, at.z), r0, r1, life, c);
}

// A soft glow on the floor that fades where it lies.
static MeshFx *glow(V2 at, float radius, int life, color_t c)
{
  return mesh_fx(radius < 2.0f ? MESH_SPOT : MESH_DISC_SOFT, PASS_DECAL, v3(at.x, 0.045f, at.z), radius * 0.7f, radius, life, c);
}

// A short bloom in the air, turned to the camera and pulled `lift` metres toward
// it so that the body it bursts from does not cut it in half.
static void flare(V3 at, float r0, float r1, int life, color_t c, float lift)
{
  V3 pos = v3(at.x + lift * 0.47f, at.y + lift * 0.74f, at.z + lift * 0.47f);
  mesh_fx(MESH_SPOT, PASS_ALPHA, pos, r0, r1, life, c)->facing = true;
}

static void light(V2 at, color_t c, float radius, int life)
{
  lights[next_light] = (FxLight){v3(at.x, 1.2f, at.z), c, radius, 0, (int16_t)life};
  next_light = (next_light + 1) % MAX_FXLIGHTS;
}

static void particle(V3 pos, V3 vel, float gravity, int life, int size, color_t c)
{
  parts[next_part] = (Particle){pos, vel, gravity, (int16_t)life, (int16_t)life, c.r, c.g, c.b, (uint8_t)size};
  next_part = (next_part + 1) % MAX_PARTICLES;
}

// A spray of particles from a point. `push` adds a shared sideways velocity,
// for sparks that fly the way the blow was travelling.
static void burst(V3 at, int n, color_t c, float speed, float up, float gravity, int life, int size, V2 push)
{
  for (int i = 0; i < n; i++) {
    float a = frand(0, TAU), s = frand(0.25f, 1.0f) * speed;
    V3 vel = v3(fm_sinf(a) * s + push.x, frand(0.3f, 1.0f) * up, fm_cosf(a) * s + push.z);
    color_t tone = RGBA32(mini(255, c.r + rng_range(&rng, 0, 40)), c.g, c.b, 255);
    particle(at, vel, gravity, life - rng_range(&rng, 0, life / 3), size, tone);
  }
}

// Motes that drift upward around a point (pickups, healing, level-ups).
static void rise(V2 at, int n, color_t c, float radius, int life)
{
  for (int i = 0; i < n; i++) {
    float a = frand(0, TAU), r = frand(0.2f, 1.0f) * radius;
    V3 pos = v3(at.x + fm_sinf(a) * r, frand(0.1f, 1.0f), at.z + fm_cosf(a) * r);
    particle(pos, v3(0, frand(1.2f, 2.6f), 0), 0.0f, life - rng_range(&rng, 0, life / 3), 2, c);
  }
}

static Number *number(V3 at, int value, int font, int style, char sign)
{
  static const int8_t fan[6] = {0, -13, 12, -6, 17, -18};
  numbers[next_number] = (Number){at, (int16_t)value, 0, (uint8_t)font, (uint8_t)style, sign,
                                  fan[next_number % 6], 0, 0};
  Number *n = &numbers[next_number];
  next_number = (next_number + 1) % MAX_NUMBERS;
  return n;
}

// Blows that land on one enemy close together add into one number, which hops
// back to the blow; a critical among them turns the whole sum gold.
static void hit_number(const World *w, const Event *e, V3 at)
{
  int owner = 0;
  float best = 4.0f;
  for (int i = 0; i < MAX_ENEMIES; i++) {
    const Enemy *o = &w->enemies[i];
    if (o->state == ES_NONE || o->type != e->b) continue;
    float dx = o->pos.x - e->pos.x, dz = o->pos.z - e->pos.z;
    if (dx * dx + dz * dz < best) { best = dx * dx + dz * dz; owner = i + 1; }
  }
  for (int i = 0; owner && i < MAX_NUMBERS; i++) {
    Number *n = &numbers[i];
    if (n->owner != owner || n->age >= NUMBER_LIFE || n->quiet > MERGE_TICKS) continue;
    n->pos = at;
    n->value += (int16_t)e->value;
    n->age = (int16_t)mini(n->age, 4);
    n->quiet = 0;
    if (e->a) { n->font = FONT_BIG; n->style = ST_GOLD; }
    return;
  }
  number(at, e->value, e->a ? FONT_BIG : FONT_SMALL, e->a ? ST_GOLD : ST_WHITE, 0)->owner = (uint8_t)owner;
}

// Burning ticks every few frames for a point or two. Shown one by one they pile
// up over the target, so each target's ticks are summed and shown once a second.
static void burn_number(V3 at, int value)
{
  int spare = -1;
  for (int i = 0; i < BURN_POOLS; i++) {
    if (burn_pool[i].sum == 0) { if (spare < 0) spare = i; continue; }
    float dx = burn_pool[i].at.x - at.x, dz = burn_pool[i].at.z - at.z;
    if (dx * dx + dz * dz > 2.0f) continue;
    burn_pool[i].at = at;
    burn_pool[i].sum += (int16_t)value;
    return;
  }
  if (spare < 0) { number(at, value, FONT_SMALL, ST_EMBER, 0)->dx = 22; return; }
  burn_pool[spare].at = at;
  burn_pool[spare].sum = (int16_t)value;
  burn_pool[spare].wait = 0;
}

static void add_trauma(float amount) { trauma = fminf(1.0f, trauma + amount); }

static void flash(color_t c, float alpha)
{
  if (alpha < flash_alpha) return;
  flash_color = c;
  flash_alpha = alpha;
}

// ---- Events -------------------------------------------------------------------

static const color_t EMBER = {255, 150, 50, 255};
static const color_t SPARK = {255, 225, 150, 255};
static const color_t GOLD = {245, 205, 90, 255};
static const color_t TEAL = {90, 230, 205, 255};
static const color_t BLOOD = {215, 45, 40, 255};
static const color_t DUST = {150, 142, 128, 255};
static const color_t HEAL = {110, 230, 120, 255};
static const color_t VIOLET = {190, 90, 255, 255};

static color_t enemy_color(int type)
{
  switch (type) {
    case EN_SPITTER: return RGBA32(125, 205, 110, 255);
    case EN_BRUTE: return RGBA32(180, 95, 70, 255);
    case EN_BOSS: return TEAL;
    default: return RGBA32(205, 195, 175, 255);
  }
}

static float enemy_chest(int type)
{
  return type == EN_BOSS ? 2.4f : type == EN_BRUTE ? 1.7f : 1.1f;
}

static void swing(const World *w, const Event *e)
{
  int windup, active, recover;
  player_attack_timing(&w->player, &windup, &active, &recover);
  bool heavy = e->a == 2;
  bool fiery = heavy && w->player.stats.legend[LEG_PYRE_TONGUE];
  float reach = heavy ? 2.9f : 2.4f;
  color_t c = fiery ? RGBA32(255, 160, 70, 255) : heavy ? RGBA32(255, 220, 130, 255) : RGBA32(255, 205, 135, 245);
  MeshFx *m = mesh_fx(MESH_SLASH, PASS_ALPHA, v3(e->pos.x, 1.0f, e->pos.z), reach * 0.8f, reach,
                      heavy ? 7 : 5, c);
  m->swing = true;
  m->delay = (int16_t)windup;
  m->yaw = yaw_of(e->dir);
  m->mirror = e->a == 1 ? -1.0f : 1.0f;                 // the backhand comes from the other side
  m->spin = (heavy ? 0.10f : 0.16f) * m->mirror;
  m->tilt = heavy ? 0.0f : 0.22f * m->mirror;
  m->yaw -= m->spin * 2.0f;
}

void fx_event(const World *w, const Event *e)
{
  const Player *p = &w->player;
  V3 at = v3(e->pos.x, 1.0f, e->pos.z);
  switch (e->type) {
    case EV_SWING:
      swing(w, e);
      break;

    case EV_HIT: {
      at.y = enemy_chest(e->b);
      V2 push = v2_scale(e->dir, e->a ? 5.0f : 3.5f);
      burst(at, e->a ? 12 : 6, e->a ? GOLD : SPARK, 3.0f, 3.5f, 14.0f, 10, e->a ? 3 : 2, push);
      flare(at, e->a ? 0.6f : 0.35f, e->a ? 1.3f : 0.8f, e->a ? 5 : 4, RGBA32(255, 205, 120, e->b == EN_BOSS ? 110 : e->a ? 230 : 180),   // light on the Prior: he must stay teal
            e->b == EN_BOSS ? 1.8f : 1.1f);
      // The Prior's numbers start on his chest: from above his head they would
      // all be squashed against the underside of his health bar.
      at.y += e->b == EN_BOSS ? -0.3f : 0.8f;
      hit_number(w, e, at);
      add_trauma(e->a ? 0.22f : 0.06f);
      break;
    }

    case EV_BURN:
      at.y = enemy_chest(e->b);
      particle(at, v3(frand(-0.5f, 0.5f), 2.5f, frand(-0.5f, 0.5f)), 0.0f, 12, 2, EMBER);
      at.y += 0.5f;
      burn_number(at, e->value);
      break;

    case EV_ENEMY_DIE: {
      bool boss = e->a == EN_BOSS;
      at.y = enemy_chest(e->a) * 0.8f;
      burst(at, boss ? 36 : e->b ? 22 : 14, enemy_color(e->a), boss ? 6.0f : 4.0f, 5.5f, 13.0f, 18, 3,
            v2_scale(e->dir, -1.0f));
      glow(e->pos, boss ? 3.0f : 1.4f, 14, with_alpha(enemy_color(e->a), 190));
      if (e->b) ring(e->pos, 0.4f, 2.4f, 12, with_alpha(GOLD, 220));
      break;
    }

    case EV_ENEMY_SPAWN:
      at.y = 0.2f;
      burst(at, 8, DUST, 2.0f, 3.0f, 9.0f, 14, 2, v2(0, 0));
      ring(e->pos, 0.3f, 1.3f, 10, with_alpha(DUST, 170));
      break;

    case EV_ENEMY_ATTACK:
      if (e->a == ATK_SHOT || e->a == ATK_VOLLEY) {
        at.y = 1.2f;
        burst(at, e->a == ATK_VOLLEY ? 14 : 5, enemy_color(e->b), 2.5f, 2.0f, 6.0f, 9, 2, v2_scale(e->dir, 2.5f));
      } else if (e->a == ATK_SUMMON) {
        ring(e->pos, 0.6f, 3.6f, 14, with_alpha(VIOLET, 230));
        glow(e->pos, 2.4f, 12, with_alpha(VIOLET, 160));
        add_trauma(0.3f);
      }
      break;

    case EV_WALL_SLAM:
      at.y = 1.2f;
      burst(at, 18, DUST, 4.5f, 5.0f, 14.0f, 18, 3, v2_scale(e->dir, -3.0f));
      add_trauma(0.55f);
      break;

    case EV_PLAYER_HURT: {
      float part = clampf((float)e->value / (float)maxi(1, p->stats.hp_max), 0.0f, 1.0f);
      burst(at, 8, BLOOD, 3.0f, 3.5f, 13.0f, 12, 2, v2_scale(e->dir, 3.0f));
      number(v3(at.x, 2.2f, at.z), e->value, FONT_BIG, ST_RED, '-');
      add_trauma(0.3f + part * 1.2f);
      flash(BLOOD, 60.0f + part * 260.0f);
      break;
    }

    case EV_PLAYER_DIE:
      burst(at, 30, EMBER, 5.0f, 6.0f, 9.0f, 30, 3, v2(0, 0));
      ring(e->pos, 0.5f, 2.8f, 20, with_alpha(EMBER, 200));
      add_trauma(1.0f);
      flash(BLOOD, 190.0f);
      break;

    case EV_DODGE:
      at.y = 0.15f;
      burst(at, 7, DUST, 1.6f, 1.6f, 4.0f, 12, 2, v2_scale(e->dir, -2.0f));
      glow(e->pos, 0.9f, 8, with_alpha(DUST, 110));
      break;

    case EV_SWEEP: {
      const float radius = 3.4f;
      // A white-gold front racing out and a band of fire with a hot inner rim,
      // on which the flames stand.
      ring(e->pos, 0.6f, radius * 1.08f, 9, RGBA32(255, 225, 140, 255));
      mesh_fx(MESH_FIRE_RING, PASS_DECAL, v3(e->pos.x, 0.048f, e->pos.z), radius * 0.6f, radius, 14,
              RGBA32(255, 255, 255, 250))->delay = 1;
      glow(e->pos, radius * 0.8f, 8, RGBA32(255, 190, 90, 200));
      flare(v3(e->pos.x, 1.0f, e->pos.z), 0.8f, 2.2f, 4, RGBA32(255, 190, 90, 190), 1.1f);
      for (int i = 0; i < 7; i++) {                       // uneven flames that gutter out
        int h = (i * 157 + 71) % 101, g = (i * 59 + 13) % 97;
        float size = 0.6f + 0.7f * h / 100.0f;
        float a = TAU * i / 7.0f + 0.3f + 0.35f * (g / 96.0f - 0.5f);
        V3 fp = v3(e->pos.x + fm_sinf(a) * radius * 0.8f, 0.0f, e->pos.z + fm_cosf(a) * radius * 0.8f);
        MeshFx *f = mesh_fx(MESH_LICK, PASS_ALPHA, fp, 1.5f * size, 0.9f * size, 10 + g % 7,
                            RGBA32(255, 255, 255, 245));
        f->flame = true;
        f->height = 2.1f * size;
        f->phase = 2.4f * i;
        f->tilt = -0.35f * (g / 96.0f) * (fm_sinf(a) - fm_cosf(a)) * 0.707f;   // outward on screen
        f->mirror = i & 1 ? -1.0f : 1.0f;
        f->delay = (int16_t)(1 + (i & 1));
      }
      burst(at, 22, EMBER, 7.5f, 4.0f, 7.0f, 16, 3, v2(0, 0));
      light(e->pos, RGBA32(255, 150, 60, 255), 10.0f, 10);
      add_trauma(0.4f);
      break;
    }

    case EV_LANCE:
      at.y = 1.2f;
      burst(at, 8, EMBER, 1.5f, 1.5f, 3.0f, 9, 2, v2_scale(e->dir, 6.0f));
      flare(at, 0.5f, 1.2f, 5, RGBA32(255, 180, 80, 220), 0.9f);
      light(e->pos, RGBA32(200, 110, 40, 255), 6.0f, 5);
      break;

    case EV_WAVE: {
      burst(at, 14, EMBER, 2.5f, 2.5f, 3.0f, 12, 3, v2_scale(e->dir, 7.0f));
      MeshFx *m = mesh_fx(MESH_SLASH, PASS_ALPHA, v3(e->pos.x, 0.8f, e->pos.z), 2.0f, 4.2f, 8,
                          RGBA32(255, 130, 40, 230));
      m->yaw = yaw_of(e->dir);
      light(e->pos, RGBA32(255, 130, 50, 255), 8.0f, 7);
      add_trauma(0.25f);
      break;
    }

    case EV_PARRY:
      at.y = 1.2f;
      burst(at, 10, RGBA32(235, 245, 255, 255), 4.5f, 3.0f, 8.0f, 9, 2, v2(0, 0));
      ring(e->pos, 0.2f, 1.1f, 6, RGBA32(235, 245, 255, 220));
      add_trauma(0.12f);
      break;

    case EV_PROJ_END: {
      color_t c = e->a == PK_SPIT ? enemy_color(EN_SPITTER) : e->a == PK_BOSS ? TEAL : EMBER;
      at.y = 1.0f;
      burst(at, 6, c, 2.5f, 2.5f, 9.0f, 9, 2, v2_scale(e->dir, -2.0f));
      break;
    }

    case EV_SLAM: {
      float radius = e->value / 10.0f;
      ring(e->pos, radius * 0.5f, radius * 1.3f, 10, with_alpha(TEAL, 255));
      glow(e->pos, radius * 1.1f, 9, RGBA32(80, 225, 200, 210));
      at.y = 0.2f;
      burst(at, 16, DUST, radius * 2.2f, 7.0f, 16.0f, 20, 3, v2(0, 0));
      light(e->pos, RGBA32(60, 190, 170, 255), 8.0f, 7);
      add_trauma(clampf(0.75f - v2_dist(e->pos, p->pos) * 0.05f, 0.2f, 0.75f));
      break;
    }

    case EV_POTION:
      rise(e->pos, 12, HEAL, 0.8f, 22);
      ring(e->pos, 0.3f, 1.4f, 10, with_alpha(HEAL, 200));
      break;

    case EV_HEAL:
      heal_sum += e->value;
      heal_pos = e->pos;
      break;

    case EV_PICKUP: {
      color_t c = e->a == DROP_ORB ? EMBER : e->a == DROP_FLASK ? HEAL : scene_rarity_color(e->b);
      rise(e->pos, e->a == DROP_ITEM ? 8 + 3 * e->b : 5, c, 0.6f, 18);
      if (e->a == DROP_ITEM && e->b >= RARITY_RARE) ring(e->pos, 0.3f, 1.6f, 10, with_alpha(c, 220));
      break;
    }

    case EV_DROP:
      if (e->a != DROP_ITEM) break;
      at.y = 0.6f;
      burst(at, 4 + 4 * e->b, scene_rarity_color(e->b), 2.0f, 4.0f, 10.0f, 16, 2, v2(0, 0));
      if (e->b == RARITY_LEGENDARY) {
        ring(e->pos, 0.3f, 3.0f, 16, with_alpha(scene_rarity_color(e->b), 240));
        light(e->pos, RGBA32(255, 130, 40, 255), 8.0f, 14);
      }
      break;

    case EV_LEVEL_UP: {
      ring(e->pos, 0.4f, 2.8f, 16, with_alpha(GOLD, 220));
      ring(e->pos, 0.2f, 1.9f, 18, with_alpha(GOLD, 180))->delay = 4;
      MeshFx *b = mesh_fx(MESH_BEAM, PASS_ALPHA, v3(e->pos.x, 0.05f, e->pos.z), 1.3f, 0.4f, 20, with_alpha(GOLD, 165));
      b->height = 5.0f;
      rise(e->pos, 20, GOLD, 1.2f, 28);
      light(e->pos, RGBA32(235, 190, 90, 255), 9.0f, 16);
      break;
    }

    case EV_CHEST_OPEN:
      at.y = 0.8f;
      burst(at, 20, GOLD, 3.0f, 6.0f, 10.0f, 22, 3, v2(0, 0));
      ring(e->pos, 0.4f, 2.6f, 14, with_alpha(GOLD, 230));
      light(e->pos, RGBA32(230, 180, 80, 255), 8.0f, 14);
      break;

    case EV_BOSS_PHASE:
      ring(e->pos, 1.0f, 5.5f, 15, with_alpha(TEAL, 240));
      ring(e->pos, 0.5f, 3.6f, 16, with_alpha(TEAL, 180))->delay = 5;
      at.y = 2.0f;
      burst(at, 30, TEAL, 7.0f, 6.0f, 8.0f, 22, 3, v2(0, 0));
      light(e->pos, RGBA32(80, 220, 200, 255), 12.0f, 18);
      add_trauma(0.9f);
      flash(TEAL, 110.0f);
      break;

    case EV_BOSS_DIE:
      for (int i = 0; i < 3; i++)
        ring(e->pos, 0.8f, 4.2f + 1.1f * i, 20, with_alpha(i == 1 ? GOLD : TEAL, 210))->delay = (int16_t)(i * 6);
      at.y = 2.2f;
      burst(at, 40, TEAL, 8.0f, 8.0f, 9.0f, 34, 3, v2(0, 0));
      burst(at, 20, GOLD, 5.0f, 9.0f, 9.0f, 34, 3, v2(0, 0));
      light(e->pos, RGBA32(200, 240, 230, 255), 14.0f, 24);
      add_trauma(1.0f);
      flash(RGBA32(230, 255, 250, 255), 200.0f);
      break;

    case EV_EXIT_OPEN:
      ring(e->pos, 0.4f, 3.2f, 20, with_alpha(TEAL, 240));
      rise(e->pos, 16, TEAL, 1.3f, 30);
      break;

    case EV_VICTORY:
      rise(e->pos, 24, TEAL, 1.5f, 34);
      flash(RGBA32(220, 255, 245, 255), 170.0f);
      break;

    default:
      break;
  }
}

// ---- Simulation ---------------------------------------------------------------

void fx_tick(const World *w)
{
  for (int i = 0; i < MAX_MESHFX; i++) {
    MeshFx *m = &meshes[i];
    if (!m->active) continue;
    if (m->delay > 0) {
      if (--m->delay > 0) continue;
      if (m->swing) {
        // The blade is about to land: if the swing was interrupted there is
        // no arc; otherwise draw it from where the hero now stands.
        if (w->player.state != PS_ATTACK) { m->active = false; continue; }
        m->pos.x = w->player.pos.x;
        m->pos.z = w->player.pos.z;
        if (w->player.combo == 2) add_trauma(0.12f);
      }
      continue;
    }
    if (++m->age >= m->life) m->active = false;
  }

  for (int i = 0; i < MAX_PARTICLES; i++) {
    Particle *q = &parts[i];
    if (q->life <= 0) continue;
    q->life--;
    q->vel.y -= q->gravity * TICK_DT;
    q->pos.x += q->vel.x * TICK_DT;
    q->pos.y += q->vel.y * TICK_DT;
    q->pos.z += q->vel.z * TICK_DT;
    if (q->pos.y < 0.03f && q->gravity > 0.0f) {          // settle on the floor
      q->pos.y = 0.03f;
      q->vel = v3(q->vel.x * 0.5f, -q->vel.y * 0.3f, q->vel.z * 0.5f);
    }
  }

  for (int i = 0; i < MAX_NUMBERS; i++) {
    if (numbers[i].age < NUMBER_LIFE) numbers[i].age++;
    if (numbers[i].quiet < 255) numbers[i].quiet++;
  }

  boss_up = false;
  for (int i = 0; i < MAX_ENEMIES; i++)
    if (enemy_alive(&w->enemies[i]) && w->enemies[i].type == EN_BOSS) boss_up = true;

  for (int i = 0; i < MAX_FXLIGHTS; i++)
    if (lights[i].age < lights[i].life) lights[i].age++;

  for (int i = 0; i < BURN_POOLS; i++)
    if (burn_pool[i].sum > 0 && ++burn_pool[i].wait >= 30) {
      number(burn_pool[i].at, burn_pool[i].sum, FONT_SMALL, ST_EMBER, 0)->dx = 22;
      burn_pool[i].sum = 0;
    }

  // Leech and regeneration heal a point or two per hit; show them as one sum.
  if (heal_sum > 0 && ++heal_wait >= 12) {
    number(v3(heal_pos.x, 2.0f, heal_pos.z), heal_sum, FONT_SMALL, ST_GREEN, '+')->dx = -16;
    heal_sum = heal_wait = 0;
  }

  // Shake: a fresh random offset each tick, along the screen's own axes.
  float k = trauma * trauma * 0.32f;
  float sx = frand(-1.0f, 1.0f) * k, sy = frand(-1.0f, 1.0f) * k;
  shake = v3(sx * 0.70711f, sy, -sx * 0.70711f);
  trauma = fmaxf(0.0f, trauma * 0.86f - 0.012f);
  flash_alpha *= 0.62f;                  // brief: a full-screen blend is costly on the console
}

V3 fx_shake(void) { return shake; }

// ---- Drawing ------------------------------------------------------------------

void fx_draw_world(void)
{
  for (int i = 0; i < MAX_MESHFX; i++) {
    const MeshFx *m = &meshes[i];
    if (!m->active || m->delay > 0) continue;
    float t = (float)m->age / (float)m->life;
    float ease = 1.0f - (1.0f - t) * (1.0f - t);          // fast at first, then settling
    float s = m->s0 + (m->s1 - m->s0) * ease;
    color_t c = m->color;
    if (m->pass != PASS_GLOW) c.a = (uint8_t)(c.a * (1.0f - t * t));
    Xf turn = m->facing ? xf_mul(xf_rot_y(TAU / 8), xf_rot_x(0.733f))
            : m->flame  ? xf_mul(xf_rot_y(TAU / 8), xf_rot_z(m->tilt))
                        : xf_mul(xf_rot_y(m->yaw + m->spin * m->age), xf_rot_z(m->tilt));
    float high = m->flame ? m->height * (1.0f + 0.25f * fm_sinf(m->age * 2.1f + m->phase)) : m->height;
    Xf xf = xf_mul(xf_translate(m->pos.x, m->pos.y, m->pos.z),
                   xf_mul(turn, xf_scale(s * m->mirror, high, s)));
    gfx_draw((DrawPass)m->pass, m->mesh, &xf, c);
  }

  for (int i = 0; i < MAX_FXLIGHTS; i++) {
    const FxLight *l = &lights[i];
    if (l->age >= l->life) continue;
    float k = 1.0f - (float)l->age / (float)l->life;
    gfx_light(l->pos, RGBA32((int)(l->color.r * k), (int)(l->color.g * k), (int)(l->color.b * k), 255), l->radius);
  }
}

void fx_draw_2d(void)
{
  if (flash_alpha > 6.0f)
    gfx_rect(0, 0, SCREEN_W, SCREEN_H, with_alpha(flash_color, (int)fminf(flash_alpha, 150.0f)));

  // One mode setup for every particle, then just a colour and a rectangle each.
  rdpq_set_mode_standard();
  rdpq_mode_combiner(RDPQ_COMBINER_FLAT);
  rdpq_mode_blender(RDPQ_BLENDER_MULTIPLY);
  for (int i = 0; i < MAX_PARTICLES; i++) {
    const Particle *q = &parts[i];
    if (q->life <= 0) continue;
    float sx, sy;
    if (!gfx_project(q->pos, &sx, &sy)) continue;
    float k = (float)q->life / (float)q->life_max;
    float half = (k > 0.4f ? q->size : 1) * 0.5f;
    if (sx < half || sy < half || sx > SCREEN_W - half || sy > SCREEN_H - half) continue;
    rdpq_set_prim_color(RGBA32(q->r, q->g, q->b, (int)(255 * fminf(1.0f, k * 1.6f))));
    rdpq_fill_rectangle(sx - half, sy - half, sx + half, sy + half);
  }

  for (int i = 0; i < MAX_NUMBERS; i++) {
    const Number *n = &numbers[i];
    if (n->age >= NUMBER_LIFE) continue;
    float sx, sy;
    if (!gfx_project(n->pos, &sx, &sy)) continue;
    float t = (float)n->age / NUMBER_LIFE;
    float rise = 1.0f - (1.0f - t) * (1.0f - t);
    sy -= 22.0f * rise + gfx_font_height(n->font);
    sx += n->dx * rise;
    if (boss_up && sy < 40 && sy > -24) sy = 40;          // under the boss's name and bar
    if (sx < 24 || sx > SCREEN_W - 24 || sy < 16 || sy > SCREEN_H - 40) continue;
    int style = t > 0.8f ? ST_DIM : n->style;
    if (n->sign) gfx_text(n->font, style, AL_CENTER, sx, sy, "%c%d", n->sign, n->value);
    else gfx_text(n->font, style, AL_CENTER, sx, sy, "%d", n->value);
  }
}
