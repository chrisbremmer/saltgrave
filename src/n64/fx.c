// Combat effects.
//
// Three small fixed pools - meshes (slashes, rings, flashes on the floor),
// particles and floating numbers - all advanced once per simulation tick so
// effects run at the same speed whatever the display is doing. Particles live
// in world space and are drawn as small soft dots over the finished 3D
// frame, which is far cheaper on the RDP than a quad of geometry each.
#include <libdragon.h>
#include "fx.h"
#include "scene.h"
#include "hud.h"

#define MAX_MESHFX 40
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
  int16_t hold;          // ticks at full strength before it starts to fade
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
  int32_t value;         // merged hits add up here
  int16_t age;
  uint8_t font, style;
  char sign;             // '+', '-' or 0
  int8_t dx;             // sideways drift in pixels over its life
  int8_t x0, y0;         // pixels from the projected point to its centre line and top at birth
  uint8_t climb;         // pixels it rises over its life
  int8_t side;           // -1 left, 1 right of its target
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
static int flash_left;             // ticks the full-screen flash may still last
static float hurt_alpha;           // the red frame round the screen when the hero is hit
static struct { uint8_t state; int16_t t; } seen[MAX_ENEMIES];   // to act once on a state's tick
static struct { uint8_t state; int16_t t; bool cleft; } hero_seen;
static int heal_sum, heal_wait;    // small heals are pooled into one number
static V2 heal_pos;
#define BURN_POOLS 6
static struct { V3 at; int16_t sum; uint8_t wait, owner; bool prior; } burn_pool[BURN_POOLS];   // burn ticks, per target
static int side_flip;              // which side of its target the next number starts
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
  flash_left = 0;
  hurt_alpha = 0;
  memset(seen, 0, sizeof(seen));
  memset(&hero_seen, 0, sizeof(hero_seen));
  heal_sum = heal_wait = 0;
  boss_up = false;
  side_flip = 0;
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
static const color_t DUST = {150, 142, 128, 255};

static void burst(V3 at, int n, color_t c, float speed, float up, float gravity, int life, int size, V2 push)
{
  for (int i = 0; i < n; i++) {
    float a = frand(0, TAU), s = frand(0.25f, 1.0f) * speed;
    V3 vel = v3(fm_sinf(a) * s + push.x, frand(0.3f, 1.0f) * up, fm_cosf(a) * s + push.z);
    int j = rng_range(&rng, 0, 40);
    int k = c.r == DUST.r && c.g == DUST.g ? j : 0;       // grit varies in shade, sparks in heat
    color_t tone = RGBA32(mini(255, c.r + j), c.g + k, c.b + k, 255);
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
  numbers[next_number] = (Number){.pos = at, .value = value, .font = (uint8_t)font, .style = (uint8_t)style,
                                  .sign = sign, .y0 = (int8_t)-gfx_font_height(font), .climb = 22};
  Number *n = &numbers[next_number];
  next_number = (next_number + 1) % MAX_NUMBERS;
  return n;
}

// The enemy an event at `pos` belongs to: its slot + 1, or 0.
static int owner_of(const World *w, int type, V2 pos)
{
  int owner = 0;
  float best = 4.0f;
  for (int i = 0; i < MAX_ENEMIES; i++) {
    const Enemy *o = &w->enemies[i];
    if (o->state == ES_NONE || o->type != type) continue;
    float dx = o->pos.x - pos.x, dz = o->pos.z - pos.z;
    if (dx * dx + dz * dz < best) { best = dx * dx + dz * dz; owner = i + 1; }
  }
  return owner;
}

// A number for an enemy. It starts just over the health bar, left or right by
// turns; one target never carries more than two, and blows close together add
// into one, which hops back to the blow. `at` is the crown of the head, or for
// the Prior the floor under him: his start out to the side at waist height and
// drift away, so that his face and pose stay clear.
static void foe_number(int owner, V3 at, bool prior, int value, bool crit, int style)
{
  Number *young = NULL;
  int live = 0;
  for (int i = 0; owner && i < MAX_NUMBERS; i++) {
    Number *n = &numbers[i];
    if (n->owner != owner || n->age >= NUMBER_LIFE) continue;
    live++;
    if (!young || n->age < young->age) young = n;
  }
  bool merge = young && (live >= 2 || young->quiet <= MERGE_TICKS);
  int side = merge ? young->side : young ? -young->side : (side_flip++ & 1 ? -1 : 1);
  if (prior) at = v3(at.x + 0.99f * side, 1.4f, at.z - 0.99f * side);   // 1.4 m along screen-right
  if (merge) {
    young->pos = at;
    young->value += value;
    young->age = (int16_t)mini(young->age, 4);
    young->quiet = 0;
    if (crit) { young->font = FONT_BIG; young->style = ST_GOLD; }
    return;
  }
  Number *n = number(at, value, crit ? FONT_BIG : FONT_SMALL, crit ? ST_GOLD : style, 0);
  int h = gfx_font_height(n->font);
  n->owner = (uint8_t)owner;
  n->side = (int8_t)side;
  n->x0 = (int8_t)(prior ? 0 : 9 * side);
  n->y0 = (int8_t)(prior ? -h / 2 : -12 - h);     // the bar sits 10 px over the crown
  n->dx = (int8_t)((prior ? 14 : 5) * side);
  n->climb = prior ? 8 : 7;
}

static void hit_number(const World *w, const Event *e)
{
  int owner = owner_of(w, e->b, e->pos);
  V3 at = v3(e->pos.x, e->b == EN_BRUTE ? 2.65f : 1.95f, e->pos.z);
  if (owner) at = scene_enemy_head(&w->enemies[owner - 1]);
  if (e->b == EN_BOSS) at = v3(e->pos.x, 0.0f, e->pos.z);
  foe_number(owner, at, e->b == EN_BOSS, e->value, e->a != 0, ST_WHITE);
}

// Burning ticks every few frames for a point or two. Shown one by one they pile
// up over the target, so each target's ticks are summed and shown once a second.
static void burn_number(const World *w, const Event *e)
{
  int owner = owner_of(w, e->b, e->pos);
  bool prior = e->b == EN_BOSS;
  V3 at = owner && !prior ? scene_enemy_head(&w->enemies[owner - 1]) : v3(e->pos.x, prior ? 0.0f : 1.95f, e->pos.z);
  int spare = -1;
  for (int i = 0; i < BURN_POOLS; i++) {
    if (burn_pool[i].sum == 0) { if (spare < 0) spare = i; continue; }
    if (burn_pool[i].owner != owner) continue;
    burn_pool[i].at = at;
    burn_pool[i].sum += (int16_t)e->value;
    return;
  }
  if (spare < 0) { foe_number(owner, at, prior, e->value, false, ST_EMBER); return; }
  burn_pool[spare].at = at;
  burn_pool[spare].owner = (uint8_t)owner;
  burn_pool[spare].prior = prior;
  burn_pool[spare].sum = (int16_t)e->value;
  burn_pool[spare].wait = 0;
}

static void add_trauma(float amount) { trauma = fminf(1.0f, trauma + amount); }

static void flash(color_t c, float alpha)
{
  if (alpha < flash_alpha) return;
  flash_color = c;
  flash_alpha = alpha;
  flash_left = 99;
}

// Being hit reddens only the edges of the screen: a full-screen blend would
// land on top of the heaviest effects.
static void hurt_frame(float alpha) { hurt_alpha = fmaxf(hurt_alpha, alpha); }

// ---- Events -------------------------------------------------------------------

static const color_t EMBER = {255, 150, 50, 255};
static const color_t SPARK = {255, 225, 150, 255};
static const color_t GOLD = {245, 205, 90, 255};
static const color_t TEAL = {90, 230, 205, 255};
static const color_t BLOOD = {215, 45, 40, 255};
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

// A soft cloud of grit kicked off the floor, turned to the camera.
static void puff(V3 at, float radius, int life, int alpha)
{
  V3 pos = v3(at.x + 0.15f, at.y + 0.22f, at.z + 0.15f);   // toward the camera, clear of the floor
  mesh_fx(MESH_SPOT, PASS_ALPHA, pos, radius * 0.6f, radius, life, RGBA32(198, 178, 148, alpha))->facing = true;
}

// The arc an enemy's blow leaves in the air on the tick it lands, swept the
// way its wind-up unwinds.
static void foe_slash(const Event *e)
{
  bool boss = e->b == EN_BOSS, brute = e->b == EN_BRUTE;
  float reach = boss ? 4.8f : brute ? 2.7f : 1.9f;
  color_t c = boss ? RGBA32(90, 240, 215, 245) : brute ? RGBA32(255, 84, 40, 245) : RGBA32(255, 78, 36, 255);
  MeshFx *m = mesh_fx(MESH_SLASH_FOE, PASS_ALPHA, v3(e->pos.x, boss ? 1.3f : brute ? 1.1f : 0.9f, e->pos.z),
                      reach * 0.9f, reach, 7, c);
  m->hold = 2;
  m->mirror = -1.0f;
  m->spin = -0.08f;
  m->tilt = boss ? -0.06f : -0.16f;
  m->yaw = yaw_of(e->dir) - m->spin * 2.0f;
}

static void swing(const World *w, const Event *e)
{
  bool heavy = e->a == 2;
  bool fiery = heavy && w->player.stats.legend[LEG_PYRE_TONGUE];
  float reach = heavy ? 2.9f : 2.4f;
  color_t c = fiery ? RGBA32(255, 185, 120, 255) : heavy ? RGBA32(255, 240, 200, 255) : RGBA32(255, 250, 235, 250);
  MeshFx *m = mesh_fx(MESH_SLASH, PASS_ALPHA, v3(e->pos.x, 1.0f, e->pos.z), reach * 0.9f, reach,
                      heavy ? 8 : 7, c);
  m->swing = true;
  m->delay = 1;                       // held back until the blade lands: see fx_tick
  m->hold = 3;                        // full through contact and the hit pause
  m->yaw = yaw_of(e->dir);
  m->mirror = e->a == 1 ? -1.0f : 1.0f;                 // the backhand comes from the other side
  m->spin = (heavy ? 0.10f : 0.16f) * m->mirror;
  m->tilt = heavy ? 0.0f : (e->a == 1 ? -0.22f : 0.35f);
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
      bool prior = e->b == EN_BOSS;                          // small and faint on him: he must stay teal
      flare(at, prior ? 0.3f : e->a ? 0.6f : 0.35f, prior ? 0.8f : e->a ? 1.3f : 0.8f, e->a ? 5 : 4,
            RGBA32(255, 205, 120, prior ? 80 : e->a ? 230 : 180), prior ? 1.8f : 1.1f);
      hit_number(w, e);
      add_trauma(e->a ? 0.22f : 0.06f);
      break;
    }

    case EV_BURN:
      at.y = enemy_chest(e->b);
      particle(at, v3(frand(-0.5f, 0.5f), 2.5f, frand(-0.5f, 0.5f)), 0.0f, 12, 2, EMBER);
      burn_number(w, e);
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
      if (e->a == ATK_MELEE) {
        foe_slash(e);
        if (e->b != EN_HUSK) add_trauma(e->b == EN_BOSS ? 0.35f : 0.2f);
      } else if (e->a == ATK_SHOT) {
        // The muzzle, where the shot is born: a flash, spittle and a kick of air.
        V3 snout = v3(e->pos.x + e->dir.x * 0.75f, 1.0f, e->pos.z + e->dir.z * 0.75f);
        flare(snout, 0.35f, 0.95f, 5, RGBA32(200, 255, 100, 235), 0.8f);
        puff(v3(snout.x, 0.5f, snout.z), 0.7f, 10, 210);
        burst(snout, 7, enemy_color(e->b), 2.0f, 2.0f, 8.0f, 10, 2, v2_scale(e->dir, 3.5f));
      } else if (e->a == ATK_VOLLEY) {
        at.y = 1.2f;
        burst(at, 14, enemy_color(e->b), 2.5f, 2.0f, 6.0f, 9, 2, v2_scale(e->dir, 2.5f));
      } else if (e->a == ATK_SUMMON) {
        ring(e->pos, 0.6f, 3.6f, 14, with_alpha(VIOLET, 230));
        glow(e->pos, 1.8f, 12, with_alpha(VIOLET, 160));
        add_trauma(0.3f);
      }
      break;

    case EV_WALL_SLAM:
      // Where the shoulder meets the stone, not over his back.
      at = v3(e->pos.x + e->dir.x * 0.9f, 0.4f, e->pos.z + e->dir.z * 0.9f);
      burst(at, 14, DUST, 4.5f, 4.0f, 14.0f, 16, 2, v2_scale(e->dir, -1.5f));
      add_trauma(0.55f);
      break;

    case EV_PLAYER_HURT: {
      float part = clampf((float)e->value / (float)maxi(1, p->stats.hp_max), 0.0f, 1.0f);
      burst(at, 8, BLOOD, 3.0f, 3.5f, 13.0f, 12, 2, v2_scale(e->dir, 3.0f));
      Number *n = number(v3(at.x, 0.0f, at.z), e->value, FONT_BIG, ST_RED, '-');   // by his feet
      n->x0 = side_flip++ & 1 ? -20 : 20;
      n->y0 = -5;
      n->climb = 6;
      add_trauma(0.3f + part * 1.2f);
      hurt_frame(110.0f + part * 300.0f);
      break;
    }

    case EV_PLAYER_DIE:
      burst(at, 30, EMBER, 5.0f, 6.0f, 9.0f, 30, 3, v2(0, 0));
      ring(e->pos, 0.5f, 2.8f, 20, with_alpha(EMBER, 200));
      add_trauma(1.0f);
      hurt_frame(230.0f);
      break;

    case EV_DODGE:
      at.y = 0.15f;                                  // the push-off; fx_tick adds two more along the roll
      burst(at, 7, DUST, 1.6f, 1.6f, 4.0f, 12, 2, v2_scale(e->dir, -2.0f));
      puff(at, 0.65f, 10, 225);
      break;

    case EV_SWEEP: {
      const float radius = 3.4f;
      // A white-gold front racing out and a band of fire with a hot inner rim,
      // on which the flames stand.
      ring(e->pos, 0.6f, radius * 1.08f, 5, RGBA32(255, 225, 140, 255));   // it leads the fire, and is gone
      mesh_fx(MESH_FIRE_RING, PASS_DECAL, v3(e->pos.x, 0.048f, e->pos.z), radius * 0.6f, radius, 14,
              RGBA32(255, 255, 255, 250))->delay = 1;
      flare(v3(e->pos.x, 1.0f, e->pos.z), 0.6f, 1.5f, 4, RGBA32(255, 190, 90, 190), 1.1f);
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
      // At the point of release, clear of his body and arm.
      flare(v3(at.x + e->dir.x * 1.1f, 1.3f, at.z + e->dir.z * 1.1f), 0.3f, 0.8f, 4, RGBA32(255, 180, 80, 210), 0.9f);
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
      glow(e->pos, radius * 0.7f, 9, RGBA32(80, 225, 200, 210));
      at.y = 0.2f;
      for (int i = 0; i < 6; i++) {                       // grit thrown up all round the rim
        float a = TAU * i / 6.0f + 0.4f;
        puff(v3(at.x + fm_sinf(a) * radius * 0.85f, 0.15f, at.z + fm_cosf(a) * radius * 0.85f), 0.8f, 11, 210);
      }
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
      flash_left = 4;                                     // three frames: it is a full-screen blend
      break;

    case EV_BOSS_DIE:
      for (int i = 0; i < 2; i++)
        ring(e->pos, 0.8f, 3.8f + 1.0f * i, 18, with_alpha(i == 1 ? GOLD : TEAL, 210))->delay = (int16_t)(i * 6);
      at.y = 2.2f;
      burst(at, 40, TEAL, 8.0f, 8.0f, 9.0f, 34, 3, v2(0, 0));
      burst(at, 20, GOLD, 5.0f, 9.0f, 9.0f, 34, 3, v2(0, 0));
      light(e->pos, RGBA32(200, 240, 230, 255), 14.0f, 24);
      add_trauma(1.0f);
      flash(RGBA32(230, 255, 250, 255), 200.0f);
      flash_left = 4;                                     // three frames of white, then the collapse shows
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

// Effects the rules send no event for, read off the hero's and the enemies'
// states. Each fires once: a hit pause holds state and clock, so nothing repeats.
static void watch_hero(const World *w)
{
  const Player *p = &w->player;
  bool moved = p->state != hero_seen.state || p->state_t != hero_seen.t;
  int was = hero_seen.state, was_t = hero_seen.t;
  hero_seen.state = p->state;
  hero_seen.t = p->state_t;
  V2 d = p->facing;

  // The finisher's contact: a ring and grit where the blade comes down, and a
  // bright scar along its path.
  bool cleft = p->state == PS_ATTACK && p->combo == 2 && p->hit_done;
  if (cleft && !hero_seen.cleft) {
    V2 hit = v2(p->pos.x + d.x * 1.3f, p->pos.z + d.z * 1.3f);
    ring(hit, 0.3f, 2.0f, 8, RGBA32(255, 205, 130, 235));
    MeshFx *line = mesh_fx(MESH_LINE, PASS_DECAL, v3(p->pos.x + d.x * 0.4f, 0.055f, p->pos.z + d.z * 0.4f),
                           1.8f, 1.8f, 7, RGBA32(255, 240, 200, 255));
    line->yaw = yaw_of(d);
    line->mirror = 0.3f;                                  // narrow: this scales the width alone
    burst(v3(hit.x, 0.15f, hit.z), 10, DUST, 3.5f, 3.0f, 11.0f, 13, 3, v2(0, 0));
    add_trauma(0.15f);
  }
  hero_seen.cleft = cleft;

  // The lance gathers in the throwing hand over the wind-up.
  if (p->state == PS_LANCE && p->state_t <= 4) {
    float k = p->state_t / 4.0f;
    // The left hand as draw_player throws with it: from his side up to high and
    // well behind him (local x +0.34, y 1.54, z -0.94 when fully drawn).
    float reach = fminf(1.0f, (p->state_t + 1) / 5.0f);
    float side = -0.40f + 0.74f * reach, back = -0.94f * reach;
    V3 hand = v3(p->pos.x + d.z * side + d.x * back, 0.9f + 0.64f * reach, p->pos.z - d.x * side + d.z * back);
    flare(hand, 0.3f + 0.5f * k, 0.3f + 0.5f * k, 2, RGBA32(255, 170, 60, 255), 0.8f);
    flare(hand, 0.12f + 0.2f * k, 0.12f + 0.2f * k, 2, RGBA32(255, 235, 170, 255), 0.85f);
    particle(hand, v3(frand(-1.0f, 1.0f), frand(0.2f, 1.5f), frand(-1.0f, 1.0f)), 0.0f, 6, 2, SPARK);
  }
  if (!moved) return;

  // Two short ember streaks hang behind the dash, a new pair each tick.
  if (p->state == PS_DODGE && p->state_t >= 1 && p->state_t <= 5) {
    V2 go = p->dodge_dir;
    for (int i = 0; i < 2; i++) {
      float off = i ? -0.28f : 0.22f, high = i ? 0.55f : 1.05f, length = i ? 1.0f : 1.35f;
      MeshFx *m = mesh_fx(MESH_LINE, PASS_ALPHA,
                          v3(p->pos.x - go.x * (length + 0.25f) + go.z * off, high,
                             p->pos.z - go.z * (length + 0.25f) - go.x * off),
                          length, length, 4, RGBA32(255, 132, 44, 145));
      m->yaw = yaw_of(go);
      m->mirror = 0.22f / length;                          // mesh_fx scales both ways: narrow it
    }
  }

  // Dodge: grit in mid-roll and a fuller puff on landing (a swing may cut the
  // roll short just before it).
  bool mid = p->state == PS_DODGE && p->state_t == 3;
  bool land = (p->state == PS_DODGE && p->state_t == 7) ||
              (was == PS_DODGE && p->state != PS_DODGE && was_t == 6);
  if (mid || land) {
    V3 at = v3(p->pos.x, 0.15f, p->pos.z);
    burst(at, land ? 7 : 4, DUST, land ? 2.4f : 1.2f, 1.6f, 5.0f, 12, 2, v2(0, 0));
    puff(at, land ? 0.85f : 0.6f, 11, land ? 240 : 210);
  }

  // Death: the back strikes the floor.
  if (p->state == PS_DEAD && p->state_t == 17) {
    V3 at = v3(p->pos.x - d.x * 0.4f, 0.12f, p->pos.z - d.z * 0.4f);
    // Meshes only: particles are drawn in play alone, and the run has ended.
    ring(v2(at.x, at.z), 0.4f, 1.8f, 12, RGBA32(176, 154, 124, 200));
    for (int i = -1; i <= 1; i += 2) {                    // out to both sides of him
      puff(v3(at.x - d.z * 0.8f * i, 0.12f, at.z + d.x * 0.8f * i), 0.95f, 13, 230);
      puff(v3(at.x + d.x * 0.7f * i, 0.12f, at.z + d.z * 0.7f * i), 0.75f, 13, 190);
    }
    add_trauma(0.25f);
  }
}

static void watch_enemies(const World *w)
{
  for (int i = 0; i < MAX_ENEMIES; i++) {
    const Enemy *e = &w->enemies[i];
    bool moved = e->state != seen[i].state || e->state_t != seen[i].t;
    int was = seen[i].state;
    seen[i].state = e->state;
    seen[i].t = e->state_t;
    if (!moved || e->state == ES_NONE) continue;
    V2 d = e->facing;

    // The body lands: dust all round it, whichever way it fell.
    // Both fall on their backs, so the dust is centred behind the feet.
    if (e->state == ES_DYING && e->type == EN_HUSK && e->state_t == 4) {
      V2 c = v2_sub(scene_enemy_at(w, e), v2_scale(d, e->elite ? 0.7f : 0.56f));      // half a metre at its drawn size
      for (int k = -1; k <= 1; k += 2)
        puff(v3(c.x - d.z * 0.65f * k, 0.1f, c.z + d.x * 0.65f * k), 0.8f, 11, 220);
      burst(v3(c.x, 0.12f, c.z), 7, DUST, 2.4f, 1.6f, 7.0f, 12, 2, v2(0, 0));
    } else if (e->state == ES_DYING && e->type == EN_BRUTE && e->state_t == 13) {
      V2 c = v2_sub(scene_enemy_at(w, e), v2_scale(d, e->elite ? 2.15f : 1.72f));     // a metre and a half at its drawn size
      ring(c, 0.6f, 2.4f, 11, RGBA32(176, 154, 124, 220));
      for (int k = 0; k < 4; k++) {
        float a = TAU * k / 4.0f + 0.5f;
        puff(v3(c.x + fm_sinf(a) * 1.15f, 0.12f, c.z + fm_cosf(a) * 1.15f), 0.95f, 13, 230);
      }
      burst(v3(c.x, 0.15f, c.z), 14, DUST, 4.0f, 2.6f, 10.0f, 16, 3, v2(0, 0));
      add_trauma(0.2f);
    }

    if (e->type == EN_BRUTE) {
      // The rear (right) foot, where he paws the floor.
      V3 foot = v3(e->pos.x - d.x * 0.7f - d.z * 0.4f, 0.12f, e->pos.z - d.z * 0.7f + d.x * 0.4f);
      if (e->state == ES_WINDUP && e->attack == ATK_CHARGE && e->state_t % 6 == 0) {
        burst(foot, 3, DUST, 1.4f, 2.4f, 9.0f, 12, 3, v2_scale(d, -2.5f));
        puff(foot, 0.75f, 9, 220);
      } else if (e->state == ES_CHARGE && e->state_t % 3 == 0) {
        V3 heels = v3(e->pos.x - d.x * 0.7f, 0.15f, e->pos.z - d.z * 0.7f);
        burst(heels, 3, DUST, 1.5f, 2.2f, 8.0f, 13, 3, v2_scale(d, -1.5f));
        float side = e->state_t % 6 ? 0.6f : -0.6f;        // alternate feet, clear of his bulk
        puff(v3(heels.x - d.z * side, 0.15f, heels.z + d.x * side), 0.9f, 11, 215);
      } else if (was == ES_CHARGE && (e->state == ES_RECOVER || e->state == ES_STUNNED)) {
        V3 front = v3(e->pos.x + d.x * 0.5f, 0.15f, e->pos.z + d.z * 0.5f);
        if (e->state == ES_RECOVER) burst(front, 12, DUST, 4.0f, 3.0f, 12.0f, 16, 3, v2(0, 0));   // a wall has its own
        ring(e->pos, 0.5f, 2.0f, 10, RGBA32(190, 172, 145, 210));
        add_trauma(0.25f);
      }
    } else if (e->type == EN_BOSS && e->state == ES_DYING) {
      // Of his 60 dying ticks: on his knees at 0.40, on his face at 0.73.
      if (e->state_t == 24) {
        ring(e->pos, 0.8f, 2.6f, 13, RGBA32(176, 154, 124, 200));
        for (int k = 0; k < 5; k++) {
          float a = TAU * k / 5.0f;
          puff(v3(e->pos.x + fm_sinf(a) * 1.4f, 0.15f, e->pos.z + fm_cosf(a) * 1.4f), 0.9f, 14, 220);
        }
        add_trauma(0.3f);
      } else if (e->state_t == 44) {
        V2 fell = v2(e->pos.x + d.x * 1.6f, e->pos.z + d.z * 1.6f);
        burst(v3(fell.x, 0.15f, fell.z), 30, DUST, 5.5f, 3.5f, 10.0f, 20, 3, v2(0, 0));
        ring(fell, 0.8f, 3.0f, 13, RGBA32(176, 154, 124, 210));
        for (int k = 0; k < 5; k++) {
          float a = TAU * k / 5.0f + 0.6f;
          puff(v3(fell.x + fm_sinf(a) * 1.3f, 0.15f, fell.z + fm_cosf(a) * 1.3f), 1.1f, 15, 230);
        }
        add_trauma(0.85f);
      }
    }
  }
}

void fx_tick(const World *w)
{
  watch_hero(w);
  watch_enemies(w);

  for (int i = 0; i < MAX_MESHFX; i++) {
    MeshFx *m = &meshes[i];
    if (!m->active) continue;
    if (m->delay > 0) {
      // A sword arc waits on the rules, not a count of ticks, so that a hit
      // pause during the wind-up cannot put it ahead of the blade.
      if (m->swing && w->player.state == PS_ATTACK && !w->player.hit_done) continue;
      if (--m->delay > 0) continue;
      if (m->swing) {
        // The blade lands: if the swing was interrupted there is no arc;
        // otherwise draw it from where the hero now stands.
        if (w->player.state != PS_ATTACK) { m->active = false; continue; }
        m->pos.x = w->player.pos.x;
        m->pos.z = w->player.pos.z;
        if (w->player.combo == 2) add_trauma(0.12f);
        // Where the arc crosses a body it stays faint, the Prior most of all,
        // so that it never washes him pale.
        V2 ahead = w->player.facing;
        for (int k = 0; k < MAX_ENEMIES; k++) {
          const Enemy *o = &w->enemies[k];
          if (!enemy_alive(o)) continue;
          float dx = o->pos.x - m->pos.x, dz = o->pos.z - m->pos.z;
          float reach = m->s1 + enemy_radius(o);
          if (dx * dx + dz * dz > reach * reach || dx * ahead.x + dz * ahead.z < 0.0f) continue;
          m->color.a = (uint8_t)mini(m->color.a, o->type == EN_BOSS ? 120 : 200);
        }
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
    Number *n = &numbers[i];
    if (n->age < NUMBER_LIFE) n->age++;
    if (n->quiet < 255) n->quiet++;
    // Stays over its target's health bar as the target moves (the Prior's drift free).
    if (!n->owner) continue;
    const Enemy *o = &w->enemies[n->owner - 1];
    if (enemy_targetable(o) && o->type != EN_BOSS) n->pos = scene_enemy_head(o);
  }

  boss_up = false;
  for (int i = 0; i < MAX_ENEMIES; i++)
    if (enemy_alive(&w->enemies[i]) && w->enemies[i].type == EN_BOSS) boss_up = true;

  for (int i = 0; i < MAX_FXLIGHTS; i++)
    if (lights[i].age < lights[i].life) lights[i].age++;

  for (int i = 0; i < BURN_POOLS; i++)
    if (burn_pool[i].sum > 0 && ++burn_pool[i].wait >= 30) {
      foe_number(burn_pool[i].owner, burn_pool[i].at, burn_pool[i].prior, burn_pool[i].sum, false, ST_EMBER);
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
  if (flash_left > 0 && --flash_left == 0) flash_alpha = 0;
  hurt_alpha *= 0.66f;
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
    float gone = m->age <= m->hold ? 0.0f : (float)(m->age - m->hold) / (float)(m->life - m->hold);
    if (m->pass != PASS_GLOW) c.a = (uint8_t)(c.a * (1.0f - gone * gone));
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

// The dot every particle is drawn with: solid at the heart, gone at the rim.
static void dot_upload(void)
{
  static uint8_t texels[8 * 8] __attribute__((aligned(16)));
  static bool made;
  if (!made) {
    for (int y = 0; y < 8; y++)
      for (int x = 0; x < 8; x++) {
        float dx = (x - 3.5f) / 4.0f, dy = (y - 3.5f) / 4.0f;
        texels[y * 8 + x] = (uint8_t)(255.0f * clampf((1.0f - dx * dx - dy * dy) * 1.5f, 0.0f, 1.0f));
      }
    data_cache_hit_writeback(texels, sizeof(texels));
    made = true;
  }
  surface_t dot = surface_make_linear(texels, FMT_I8, 8, 8);
  rdpq_tex_upload(TILE0, &dot, NULL);
}

void fx_draw_2d(bool play)
{
  if (play && flash_alpha > 6.0f)
    gfx_rect(0, 0, SCREEN_W, SCREEN_H, with_alpha(flash_color, (int)fminf(flash_alpha, 150.0f)));
  if (play && hurt_alpha > 10.0f) {
    color_t c = with_alpha(BLOOD, (int)fminf(hurt_alpha, 200.0f));
    const float t = 7;
    gfx_rect(0, 0, SCREEN_W, t, c);
    gfx_rect(0, SCREEN_H - t, SCREEN_W, SCREEN_H, c);
    gfx_rect(0, t, t, SCREEN_H - t, c);
    gfx_rect(SCREEN_W - t, t, SCREEN_W, SCREEN_H - t, c);
  }

  // One mode setup and one tiny texture for every particle, then just a colour
  // and a rectangle each.
  rdpq_set_mode_standard();
  rdpq_mode_combiner(RDPQ_COMBINER1((0, 0, 0, PRIM), (TEX0, 0, PRIM, 0)));
  rdpq_mode_blender(RDPQ_BLENDER_MULTIPLY);
  rdpq_mode_filter(FILTER_BILINEAR);
  dot_upload();
  for (int i = 0; i < MAX_PARTICLES; i++) {
    const Particle *q = &parts[i];
    if (q->life <= 0) continue;
    float sx, sy;
    if (!gfx_project(q->pos, &sx, &sy)) continue;
    float k = (float)q->life / (float)q->life_max;
    float half = (k > 0.4f ? q->size : 1) * 0.6f + 0.6f;    // wider than its square, and soft
    if (sx < half || sy < half || sx > SCREEN_W - half || sy > SCREEN_H - half) continue;
    rdpq_set_prim_color(RGBA32(q->r, q->g, q->b, (int)(255 * fminf(1.0f, k * 1.6f))));
    rdpq_texture_rectangle_scaled(TILE0, sx - half, sy - half, sx + half, sy + half, 0, 0, 8, 8);
  }
  // Back to the flat blended state that gfx_rect() believes is still loaded.
  rdpq_mode_combiner(RDPQ_COMBINER_FLAT);
  if (!play) return;                                   // an end screen has its own words

  // Numbers keep off each other and out of the pickup log's corner.
  struct { float x0, y0, x1, y1; } used[MAX_NUMBERS];
  int used_n = 0;
  for (int i = 0; i < MAX_NUMBERS; i++) {
    const Number *n = &numbers[i];
    if (n->age >= NUMBER_LIFE) continue;
    float sx, sy;
    if (!gfx_project(n->pos, &sx, &sy)) continue;
    float t = (float)n->age / NUMBER_LIFE, mark = sy;
    float rise = 1.0f - (1.0f - t) * (1.0f - t);
    // Full brightness to the end: it leaves by jumping upward, then is gone.
    sy += n->y0 - n->climb * rise - 3.0f * maxi(0, n->age - (NUMBER_LIFE - 4));
    sx += n->x0 + n->dx * rise;
    float high = gfx_font_height(n->font);
    int digits = n->sign ? 2 : 1;
    for (int v = n->value; v >= 10; v /= 10) digits++;
    float half = digits * (n->font == FONT_SMALL ? 3.5f : 4.5f);
    for (int k = 0; k < used_n; k++)
      if (sx + half > used[k].x0 && sx - half < used[k].x1 && sy + high - 3 > used[k].y0 && sy + 3 < used[k].y1)
        sy = used[k].y0 - high + 2;
    // Below the log, and no higher than just under its own target's health bar.
    if (sx + half > 180 && sx - half < SAFE_R && sy + high > 30 && sy < 62) sy = fmaxf(63.0f, mark - 7.0f);
    if (sx < 24 || sx > SCREEN_W - 24 || sy < 16 || sy > SCREEN_H - 40) continue;
    used[used_n].x0 = sx - half, used[used_n].x1 = sx + half;
    used[used_n].y0 = sy, used[used_n].y1 = sy + high;
    used_n++;
    if (n->sign) gfx_text(n->font, n->style, AL_CENTER, sx, sy, "%c%d", n->sign, (int)n->value);
    else gfx_text(n->font, n->style, AL_CENTER, sx, sy, "%d", (int)n->value);
  }
}
