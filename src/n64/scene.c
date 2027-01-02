#include "scene.h"
#include "levelmesh.h"

#define NO_TINT RGBA32(0, 0, 0, 0)
#define PI 3.14159265f

// Per-part animation: rotation about the part's pivot (applied Z, then X,
// then Y), an extra offset and a uniform scale.
typedef struct {
  float rx, ry, rz;
  float ox, oy, oz;
  float s;
} Pose;

static float door_closed[MAX_DOORS];   // 0 = open, 1 = fully shut
static float chest_open;
static float walk_blend;
static int dead_ticks;
static int hero_was, hero_was_t;       // the hero's state and clock a tick ago
static bool swing_chained;             // this swing came straight out of the last one
static int hero_held;                  // ticks of hit pause since his blow landed
static float hero_wade, foe_wade[MAX_ENEMIES];   // how far each figure stands below the paving
static float hero_yaw;                 // the drawn facing, which turns no faster than a body can
static int hurt_age, hurt_was;         // ticks since the hero was struck, hit pause included
static uint32_t foe_hit_tick[MAX_ENEMIES], slam_tick;   // world ticks of the last blow and floor burst
static int foe_flash[MAX_ENEMIES];
static int foes_drawn;                 // enemy bodies in view this frame
static V2 foe_aside[MAX_ENEMIES];          // how far a corpse is drawn clear of the living hero
static float time_s;

static inline float lerpf(float a, float b, float t) { return a + (b - a) * t; }
static inline float sat(float t) { return t < 0 ? 0 : t > 1 ? 1 : t; }
static inline float maxf(float a, float b) { return a > b ? a : b; }
static inline float ease(float t) { t = sat(t); return t * t * (3 - 2 * t); }
static inline float ease_out(float t) { t = sat(t); return 1.0f - (1.0f - t) * (1.0f - t); }
static inline float span(float t, float a, float b) { return sat((t - a) / (b - a)); }  // 0..1 as t runs a..b
static inline float yaw_of(V2 d) { return atan2f(d.x, d.z); }

static color_t with_alpha(color_t c, int a) { c.a = (uint8_t)clampi(a, 0, 255); return c; }

color_t scene_rarity_color(int rarity)
{
  switch (rarity) {
    case RARITY_MAGIC: return RGBA32(0x58, 0x90, 0xFF, 0xFF);
    case RARITY_RARE: return RGBA32(0xF8, 0xE0, 0x40, 0xFF);
    case RARITY_LEGENDARY: return RGBA32(0xFF, 0x70, 0x18, 0xFF);
    default: return RGBA32(0xC8, 0xC8, 0xC0, 0xFF);
  }
}

// ---- Rigs -------------------------------------------------------------------

static void poses_clear(Pose *p, int n)
{
  memset(p, 0, sizeof(Pose) * n);
  for (int i = 0; i < n; i++) p[i].s = 1.0f;
}

// Whole-figure motion beside the joints: lift, a shift along the facing, and a
// pitch (+ forward) or roll about the feet or the body's middle, and a twist
// about the body's own long axis (a corpse rolling onto its side).
typedef struct { float y, fwd, pitch, roll, twist; } Body;

// Key poses are built whole and then blended, so every move can start from and
// return to whatever the figure was doing.
static void pose_mix(Pose *out, const Pose *a, const Pose *b, float k, int n)
{
  float *o = &out[0].rx;
  const float *x = &a[0].rx, *y = &b[0].rx;
  for (int i = 0; i < n * (int)(sizeof(Pose) / sizeof(float)); i++) o[i] = lerpf(x[i], y[i], k);
}

static void body_mix(Body *out, const Body *a, const Body *b, float k)
{
  out->y = lerpf(a->y, b->y, k);
  out->fwd = lerpf(a->fwd, b->fwd, k);
  out->pitch = lerpf(a->pitch, b->pitch, k);
  out->roll = lerpf(a->roll, b->roll, k);
  out->twist = lerpf(a->twist, b->twist, k);
}

static void rig_draw(const RigPart *rig, int n, const Xf *root, const Pose *pose, color_t tint)
{
  Xf world[16];
  for (int i = 0; i < n; i++) {
    const Pose *p = &pose[i];
    Xf local = xf_translate(rig[i].pivot[0] + p->ox, rig[i].pivot[1] + p->oy, rig[i].pivot[2] + p->oz);
    if (p->ry != 0.0f) local = xf_mul(local, xf_rot_y(p->ry));
    if (p->rx != 0.0f) local = xf_mul(local, xf_rot_x(p->rx));
    if (p->rz != 0.0f) local = xf_mul(local, xf_rot_z(p->rz));
    if (p->s != 1.0f) local = xf_mul(local, xf_scale(p->s, p->s, p->s));
    world[i] = xf_mul(rig[i].parent < 0 ? *root : world[rig[i].parent], local);
    if (p->s < 0.05f) continue;      // a part shrunk away is hidden inside the body: its children still hang from it
    gfx_draw(MESH_DEFS[rig[i].mesh].emissive ? PASS_GLOW : PASS_LIT, rig[i].mesh, &world[i], tint);
  }
}

static void decal(int mesh, V2 pos, float yaw, float sx, float sz, color_t c)
{
  Xf m = xf_mul(xf_translate(pos.x, 0.04f, pos.z), xf_mul(xf_rot_y(yaw), xf_scale(sx, 1, sz)));
  gfx_draw(PASS_DECAL, mesh, &m, c);
}

static void shadow(V2 pos, float radius)
{
  decal(MESH_DISC_SOFT, pos, 0, radius, radius, RGBA32(0, 0, 0, 150));
}

// The brine pools lie sunk below the paving. A figure on one wades ankle deep,
// and its shadow and floor marks ride on the surface.
#define POOL_Y (-0.1875f)
#define WADE_Y (-0.30f)

static bool on_water(const World *w, V2 p)
{
  return level_tile(&w->level, level_tile_of(p.x), level_tile_of(p.z)) == T_WATER;
}

static void floor_mark(int mesh, V2 pos, float y, float yaw, float sx, float sz, color_t c)
{
  Xf m = xf_mul(xf_translate(pos.x, y + 0.04f, pos.z), xf_mul(xf_rot_y(yaw), xf_scale(sx, 1, sz)));
  gfx_draw(PASS_DECAL, mesh, &m, c);
}

// Contact shadow under a character: tight and light enough that the floor still
// reads through it. The hero (radius exactly 0.5) keeps a tighter, darker one;
// enemies get one soft disc each, the boss's included.
static void body_shadow(V2 pos, float y, float radius, bool wide)
{
  bool hero = radius == 0.50f;
  float r = radius * (hero ? 1.25f : wide ? 1.20f : 1.10f);
  floor_mark(MESH_DISC_SOFT, pos, y, 0, r, r, RGBA32(0, 0, 0, hero ? 200 : 150));
}

// The shadow of a falling body: it follows the chest and stretches out with it.
// On a standing figure it is the same disc as body_shadow().
static void corpse_shadow(const Xf *root, V2 pos, float y, float radius)
{
  V3 chest = xf_point(root, v3(0, 0.75f, 0));
  V2 d = v2(chest.x - pos.x, chest.z - pos.z);
  float reach = sqrtf(d.x * d.x + d.z * d.z);
  float yaw = reach > 0.05f ? yaw_of(d) : 0.0f;
  bool hero = radius == 0.50f;                       // the same discs as body_shadow()
  float r = radius * (hero ? 1.25f : 1.10f);
  floor_mark(MESH_DISC_SOFT, v2(chest.x, chest.z), y, yaw, r, r + reach * 0.6f, RGBA32(0, 0, 0, hero ? 200 : 150));
}

// ---- The Ashwarden ------------------------------------------------------------

typedef struct {
  Pose ps[PL_PARTS];
  Body b;
} Hero;

// How far to lower the hero so the lower foot stays on the floor when the legs
// bend or spread.
static float player_sink(const Pose *ps)
{
  float l = 0.86f - 0.36f * fm_cosf(ps[PL_LEG_L].rx) - 0.50f * fm_cosf(ps[PL_LEG_L].rx + ps[PL_SHIN_L].rx);
  float r = 0.86f - 0.36f * fm_cosf(ps[PL_LEG_R].rx) - 0.50f * fm_cosf(ps[PL_LEG_R].rx + ps[PL_SHIN_R].rx);
  return l < r ? l : r;
}

static void player_legs(Pose *ps, float left, float right, float shin_l, float shin_r)
{
  ps[PL_LEG_L].rx = left;
  ps[PL_LEG_R].rx = right;
  ps[PL_SHIN_L].rx = shin_l;
  ps[PL_SHIN_R].rx = shin_r;
}

// How far round from his sword side (0) toward straight ahead (1) a blow has to
// end for the blade to lie across the screen rather than along the line
// of sight.
static float player_across(float yaw)
{
  float a = remainderf(0.75f * PI - yaw, 2.0f * PI);      // from his facing to screen-right
  float b = remainderf(-0.25f * PI - yaw, 2.0f * PI);     // and to screen-left
  float best = fabsf(a - 0.28f * PI) < fabsf(b - 0.28f * PI) ? a : b;
  return 1.0f - sat(best / (0.5f * PI));
}

// The three keys of a sideways cut. dir +1 runs from the sword side across the
// body, -1 is the backhand that brings it back.
static void player_cut(Hero *wind, Hero *hit, Hero *thru, float dir)
{
  Pose *ps = wind->ps;                        // coiled: blade drawn back, weight on the rear foot
  ps[PL_TORSO].ry = 1.05f * dir;
  ps[PL_TORSO].rx = -0.18f;
  ps[PL_TORSO].rz = 0.12f * dir;
  ps[PL_ARM_R].rx = -1.55f;
  ps[PL_ARM_R].ry = 0.85f * dir;
  ps[PL_ARM_R].rz = 0.35f * dir;
  ps[PL_FOREARM_R].rx = -0.75f;
  ps[PL_SWORD].rx = 1.60f;                    // tip trailing behind the shoulder
  ps[PL_ARM_L].rx = -1.00f;                   // off hand reaches ahead
  ps[PL_ARM_L].rz = -0.20f;
  ps[PL_FOREARM_L].rx = -0.60f;
  ps[PL_CAPE].rx = 0.20f;
  ps[PL_CAPE].rz = -0.20f * dir;
  player_legs(ps, dir > 0 ? -0.30f : 0.30f, dir > 0 ? 0.30f : -0.30f, 0.55f, 0.55f);
  wind->b.fwd = -0.14f;

  ps = hit->ps;                               // contact: the blade level and out in front
  ps[PL_TORSO].ry = -0.40f * dir;
  ps[PL_TORSO].rx = 0.24f;
  ps[PL_TORSO].rz = -0.18f * dir;
  ps[PL_ARM_R].rx = -1.40f;
  ps[PL_ARM_R].ry = -0.10f * dir;
  ps[PL_ARM_R].rz = 0.20f * dir;
  ps[PL_FOREARM_R].rx = 0.0f;
  ps[PL_SWORD].rx = 2.62f;                    // blade level, in line with the swing
  ps[PL_ARM_L].rx = 0.90f;                    // off arm flung back against it
  ps[PL_ARM_L].rz = -0.85f;
  ps[PL_FOREARM_L].rx = -0.40f;
  ps[PL_CAPE].rx = 0.95f;
  ps[PL_CAPE].rz = 0.40f * dir;
  player_legs(ps, dir > 0 ? -0.80f : 0.55f, dir > 0 ? 0.55f : -0.80f,
              dir > 0 ? 0.80f : 0.25f, dir > 0 ? 0.25f : 0.80f);
  hit->b.fwd = 0.28f;

  *thru = *hit;                               // the blade carries on past the target
  thru->ps[PL_TORSO].ry = -1.25f * dir;
  thru->ps[PL_ARM_R].rx = -0.95f;
  thru->ps[PL_ARM_R].ry = -0.80f * dir;
  thru->ps[PL_SWORD].rx = 2.20f;
  thru->ps[PL_CAPE].rx = 0.70f;
  thru->ps[PL_CAPE].rz = 0.20f * dir;
  thru->b.fwd = 0.30f;
  if (dir < 0) {                              // the backhand ends out to the side, blade level, not a stick
    ps = thru->ps;
    ps[PL_TORSO].ry = 1.15f;
    ps[PL_TORSO].rx = 0.22f;
    ps[PL_ARM_R].rx = -1.03f;
    ps[PL_ARM_R].ry = 0.18f;
    ps[PL_ARM_R].rz = -0.69f;
    ps[PL_FOREARM_R].rx = -0.48f;
    ps[PL_SWORD].rx = 2.06f;
    ps[PL_SWORD].rz = -0.74f;
    ps[PL_ARM_L].rz = -1.20f;
  }
}

// The finisher: the blade cocked high, then brought down with all his weight to
// where the camera sees its whole length: `across` (see above) is 1 for ahead of
// him and 0 for out past his side.
static void player_cleave(Hero *wind, Hero *hit, Hero *thru, float across)
{
  Pose *ps = wind->ps;
  ps[PL_TORSO].rx = -0.30f;
  ps[PL_TORSO].ry = 0.45f;
  ps[PL_ARM_R].rx = -2.21f;
  ps[PL_ARM_R].ry = 0.0f;
  ps[PL_ARM_R].rz = 0.36f;
  ps[PL_FOREARM_R].rx = -0.23f;
  ps[PL_SWORD].rx = 2.97f;
  ps[PL_SWORD].rz = -0.60f;
  ps[PL_ARM_L].rx = -1.90f;                   // off hand thrown forward against the weight
  ps[PL_ARM_L].rz = -0.55f;
  ps[PL_FOREARM_L].rx = -0.50f;
  ps[PL_HEAD].rx = -0.10f;
  ps[PL_CAPE].rx = 0.05f;
  player_legs(ps, -0.25f, 0.25f, 0.15f, 0.15f);
  wind->b.y = 0.32f;
  wind->b.fwd = -0.14f;

  ps = hit->ps;                               // contact: knees folded, the blade clear of the body
  ps[PL_TORSO].rx = 0.50f;
  ps[PL_TORSO].ry = lerpf(-0.20f, -0.35f, across);
  ps[PL_TORSO].rz = -0.15f;
  ps[PL_ARM_R].rx = lerpf(-0.64f, -0.74f, across);
  ps[PL_ARM_R].ry = lerpf(0.54f, 0.18f, across);
  ps[PL_ARM_R].rz = lerpf(0.19f, 0.29f, across);
  ps[PL_FOREARM_R].rx = lerpf(-0.30f, -0.49f, across);
  ps[PL_SWORD].rx = lerpf(2.94f, 2.71f, across);
  ps[PL_SWORD].rz = lerpf(-0.86f, -0.11f, across);
  ps[PL_ARM_L].rx = 0.80f;
  ps[PL_ARM_L].rz = -1.05f;
  ps[PL_FOREARM_L].rx = -0.30f;
  ps[PL_HEAD].rx = -0.30f;                    // eyes stay on the target
  ps[PL_CAPE].rx = 0.70f;
  ps[PL_CAPE].rz = -0.25f;
  player_legs(ps, -1.15f, 0.80f, 1.45f, 0.55f);
  hit->b.fwd = 0.22f;

  *thru = *hit;                               // overshoot: the weight carries on down
  ps = thru->ps;
  ps[PL_TORSO].rx += 0.14f;
  ps[PL_TORSO].ry -= 0.14f;
  ps[PL_ARM_R].rx += 0.16f;
  ps[PL_SWORD].rx += 0.14f;
  ps[PL_CAPE].rx = 1.15f;                     // the cape arrives late
  player_legs(ps, -1.25f, 0.85f, 1.60f, 0.65f);
  thru->b.fwd = 0.28f;
}

// The hero's rig: as rig_draw(), but the blade turns its flat to the camera, so
// it never thins to a line, and the fallen hero's sword leaves his hand and
// comes to rest at `lie` (k 0..1).
static void player_rig(const Xf *root, const Pose *pose, color_t tint, const Xf *lie, float k)
{
  Xf world[PL_PARTS];
  for (int i = 0; i < PL_PARTS; i++) {
    const Pose *p = &pose[i];
    const RigPart *r = &RIG_PL[i];
    Xf local = xf_translate(r->pivot[0] + p->ox, r->pivot[1] + p->oy, r->pivot[2] + p->oz);
    if (p->ry != 0.0f) local = xf_mul(local, xf_rot_y(p->ry));
    if (p->rx != 0.0f) local = xf_mul(local, xf_rot_x(p->rx));
    if (p->rz != 0.0f) local = xf_mul(local, xf_rot_z(p->rz));
    if (p->s != 1.0f) local = xf_mul(local, xf_scale(p->s, p->s, p->s));
    world[i] = xf_mul(r->parent < 0 ? *root : world[r->parent], local);
    if (i == PL_SWORD && k > 0.0f) {
      Xf *m = &world[i];
      float size = sqrtf(m->y.x * m->y.x + m->y.y * m->y.y + m->y.z * m->y.z);
      V3 y = v3(lerpf(m->y.x / size, lie->y.x, k), lerpf(m->y.y / size, lie->y.y, k), lerpf(m->y.z / size, lie->y.z, k));
      float n = 1.0f / maxf(0.01f, sqrtf(y.x * y.x + y.y * y.y + y.z * y.z));
      y = v3(y.x * n, y.y * n, y.z * n);
      V3 z = v3(lerpf(m->z.x / size, lie->z.x, k), lerpf(m->z.y / size, lie->z.y, k), lerpf(m->z.z / size, lie->z.z, k));
      float d = z.x * y.x + z.y * y.y + z.z * y.z;
      z = v3(z.x - d * y.x, z.y - d * y.y, z.z - d * y.z);
      n = size / maxf(0.01f, sqrtf(z.x * z.x + z.y * z.y + z.z * z.z));
      z = v3(z.x * n, z.y * n, z.z * n);
      m->x = v3(y.y * z.z - y.z * z.y, y.z * z.x - y.x * z.z, y.x * z.y - y.y * z.x);
      m->y = v3(y.x * size, y.y * size, y.z * size);
      m->z = z;
      m->t = v3(lerpf(m->t.x, lie->t.x, k), lerpf(m->t.y, lie->t.y, k), lerpf(m->t.z, lie->t.z, k));
    }
    if (i == PL_BLADE) {                          // roll about its own length only
      Xf *m = &world[i];
      float len = sqrtf(m->y.x * m->y.x + m->y.y * m->y.y + m->y.z * m->y.z);
      float wide = sqrtf(m->x.x * m->x.x + m->x.y * m->x.y + m->x.z * m->x.z);
      V3 y = v3(m->y.x / len, m->y.y / len, m->y.z / len);
      float d = 0.47f * y.x + 0.74f * y.y + 0.47f * y.z;        // the way to the camera
      V3 z = v3(0.47f - d * y.x, 0.74f - d * y.y, 0.47f - d * y.z);
      float n = wide / maxf(0.05f, sqrtf(z.x * z.x + z.y * z.y + z.z * z.z));
      z = v3(z.x * n, z.y * n, z.z * n);
      m->x = v3(y.y * z.z - y.z * z.y, y.z * z.x - y.x * z.z, y.x * z.y - y.y * z.x);
      m->z = z;
    }
    gfx_draw(MESH_DEFS[r->mesh].emissive ? PASS_GLOW : PASS_LIT, r->mesh, &world[i], tint);
  }
}

static void draw_player(const World *w)
{
  const Player *p = &w->player;
  Hero h;
  poses_clear(h.ps, PL_PARTS);
  h.b = (Body){0};
  Pose *ps = h.ps;
  float yaw = hero_yaw;
  float fall = 0.0f, spin = 0.0f, squash = 1.0f;
  float t = (float)p->state_t;

  // Sign conventions: a limb hangs down its -Y axis, so a negative rx swings it
  // forward and a positive one back; the blade runs up the sword's +Y axis.
  // Idle stance: weight settled, blade held forward and up.
  float breathe = fm_sinf(time_s * 2.2f), drift = fm_sinf(time_s * 1.1f);
  ps[PL_ARM_L].rz = -0.18f - breathe * 0.04f;
  ps[PL_ARM_R].rz = 0.18f + breathe * 0.04f;
  ps[PL_ARM_R].rx = -0.40f - breathe * 0.04f;
  ps[PL_FOREARM_L].rx = -0.30f;
  ps[PL_FOREARM_R].rx = -0.55f;
  ps[PL_SWORD].rx = 1.35f + breathe * 0.07f;
  ps[PL_CAPE].rx = 0.10f + fm_sinf(time_s * 2.2f - 1.2f) * 0.06f;
  ps[PL_CAPE].rz = drift * 0.06f;
  ps[PL_TORSO].oy = breathe * 0.022f;
  ps[PL_TORSO].rx = 0.03f + breathe * 0.025f;
  ps[PL_TORSO].rz = drift * 0.025f;
  ps[PL_HEAD].rx = 0.06f;
  player_legs(ps, -0.10f, 0.12f, 0.14f, 0.10f);       // one foot a little ahead

  float phase = p->walk_phase * 4.6f;
  float stride = fm_sinf(phase) * walk_blend, lift = fm_cosf(phase) * walk_blend;
  float idle = 1.0f - walk_blend;
  ps[PL_LEG_L].rx = ps[PL_LEG_L].rx * idle + stride * 0.90f;
  ps[PL_LEG_R].rx = ps[PL_LEG_R].rx * idle - stride * 0.90f;
  ps[PL_SHIN_L].rx += maxf(0.0f, -lift) * 1.20f;
  ps[PL_SHIN_R].rx += maxf(0.0f, lift) * 1.20f;
  ps[PL_ARM_L].rx = -stride * 0.75f;
  ps[PL_FOREARM_L].rx -= walk_blend * 0.55f;
  ps[PL_ARM_R].rx += stride * 0.25f;
  ps[PL_TORSO].rx += 0.20f * walk_blend;
  ps[PL_TORSO].ry = stride * 0.16f;
  ps[PL_CAPE].rx += walk_blend * (0.62f + fm_sinf(time_s * 11.0f) * 0.12f + fabsf(stride) * 0.15f);
  ps[PL_CAPE].rz += stride * 0.14f;
  h.b.y = (fabsf(lift) - 0.4f * walk_blend) * 0.09f;   // up over each stride, down on each footfall

  const Hero base = h;
  Hero wind = base, hit = base, thru = base;

  switch (p->state) {
    case PS_ATTACK: {
      int wu, ac, rc;
      player_attack_timing(p, &wu, &ac, &rc);
      if (p->combo < 2) player_cut(&wind, &hit, &thru, p->combo == 0 ? 1.0f : -1.0f);
      // Where the backhand's side is along the line of sight, it stops short instead.
      if (p->combo == 1) pose_mix(thru.ps, thru.ps, hit.ps, sat(1.5f * player_across(yaw)), PL_PARTS);
      else player_cleave(&wind, &hit, &thru, player_across(yaw));
      // The blow lands, and the hit pause holds, on the first tick past the
      // wind-up, so that tick shows the strike in full.
      if (p->state_t <= wu) {
        // Chained cuts coil straight out of the previous follow-through.
        Hero from = base;
        if (p->combo > 0 && swing_chained) {
          Hero a = base, c = base;
          player_cut(&a, &c, &from, p->combo == 1 ? 1.0f : -1.0f);
        }
        float k = ease_out((t + 1.0f) / (p->combo == 2 ? wu - 0.5f : wu + 1.0f));
        pose_mix(h.ps, from.ps, wind.ps, k, PL_PARTS);
        body_mix(&h.b, &from.b, &wind.b, k);
        if (p->combo == 2) {
          ps[PL_TORSO].rx += 0.40f * fm_sinf(span(t + 1.0f, 0.0f, 3.0f) * PI);   // gathers before it rises
          if (p->state_t == wu) { squash = 1.06f; ps[PL_SWORD].rx -= 0.18f; }   // one last stretch upward
        }
      } else if (p->combo < 2) {
        if (p->state_t == wu + 1) {
          h = hit;
        } else {
          float carry = ease_out((t - wu - 1.0f) / 2.0f) + 0.16f * fm_sinf(span(t, wu + 2.0f, wu + 6.0f) * PI);
          float back = ease(span(t - wu - ac, rc * 0.35f, (float)rc));
          pose_mix(h.ps, hit.ps, thru.ps, carry, PL_PARTS);
          body_mix(&h.b, &hit.b, &thru.b, carry);
          pose_mix(h.ps, h.ps, base.ps, back, PL_PARTS);
          body_mix(&h.b, &h.b, &base.b, back);
        }
      } else {
        // The finisher keeps its own clock through the hit pause: two ticks of
        // squash, the drive past contact, a rebound off the floor, then home.
        int c = p->state_t - wu - 1 + hero_held;
        float drive = c <= 0 ? 0.0f : 1.0f;
        float jar = fm_sinf(span(c, 3.0f, 8.0f) * PI);
        float back = ease(span(t - wu - ac, rc * 0.35f, (float)rc));
        pose_mix(h.ps, hit.ps, thru.ps, drive, PL_PARTS);
        body_mix(&h.b, &hit.b, &thru.b, drive);
        ps[PL_TORSO].rx -= 0.26f * jar;
        ps[PL_ARM_R].rx -= 0.22f * jar;
        ps[PL_ARM_L].rx -= 0.30f * jar;
        h.b.y += 0.10f * jar;
        squash = c == 0 ? 0.85f : c == 1 ? 0.89f : c == 2 ? 1.04f : 1.0f;
        pose_mix(h.ps, h.ps, base.ps, back, PL_PARTS);
        body_mix(&h.b, &h.b, &base.b, back);
      }
      break;
    }
    case PS_DODGE: {
      // A low dash, not a ball: head up, the rear leg long behind and the blade
      // laid back along the body, then the weight caught on a bent knee.
      float tuck = ease((t + 1.0f) / 3.0f) * (1.0f - ease(span(t, 6.0f, 8.0f)));
      wind.ps[PL_TORSO].rx = 0.68f;
      wind.ps[PL_HEAD].rx = -0.55f;
      player_legs(wind.ps, -1.30f, 0.90f, 1.80f, 0.05f);
      wind.ps[PL_ARM_L].rx = -1.25f;
      wind.ps[PL_ARM_L].rz = -0.25f;
      wind.ps[PL_FOREARM_L].rx = -0.90f;
      wind.ps[PL_ARM_R].rx = 0.50f;
      wind.ps[PL_ARM_R].rz = 0.30f;
      wind.ps[PL_FOREARM_R].rx = -0.20f;
      // Tip trailing. The same angle either way round: the mix goes up and over on the
      // way in, and by the short way down to the landing on the way out.
      wind.ps[PL_SWORD].rx = p->state_t < 4 ? -2.55f : 3.73f;
      wind.ps[PL_CAPE].rx = 0.30f;
      wind.b.fwd = 0.15f;
      hit.ps[PL_TORSO].rx = 0.36f;            // the landing
      hit.ps[PL_HEAD].rx = -0.18f;
      player_legs(hit.ps, -1.05f, 0.45f, 1.45f, 0.95f);
      hit.ps[PL_ARM_L].rz = -0.9f;
      hit.ps[PL_ARM_R].rx = 0.5f;
      hit.ps[PL_ARM_R].rz = 0.5f;
      hit.ps[PL_SWORD].rx = 2.1f;
      hit.ps[PL_CAPE].rx = 0.9f;
      pose_mix(h.ps, base.ps, hit.ps, ease(span(t, 5.0f, 8.0f)), PL_PARTS);
      pose_mix(h.ps, h.ps, wind.ps, tuck, PL_PARTS);
      h.b.fwd = wind.b.fwd * tuck;
      break;
    }
    case PS_SWEEP: {
      Pose *c = wind.ps;                      // wrung up low, blade standing behind the shoulder
      c[PL_TORSO].ry = 1.30f;
      c[PL_TORSO].rx = 0.34f;
      c[PL_ARM_R].rx = -1.19f;
      c[PL_ARM_R].ry = -0.63f;
      c[PL_ARM_R].rz = 0.28f;
      c[PL_FOREARM_R].rx = -1.51f;
      c[PL_SWORD].rx = 2.63f;                 // upright at the top of the coil: never end-on to the camera
      c[PL_ARM_L].rx = -1.20f;
      c[PL_ARM_L].rz = -0.70f;
      c[PL_FOREARM_L].rx = -0.80f;
      c[PL_CAPE].rx = 0.15f;
      c[PL_CAPE].rz = -0.35f;
      player_legs(c, -1.20f, 0.80f, 1.70f, 1.10f);
      c = hit.ps;                             // unwound, everything flung wide
      c[PL_TORSO].ry = -0.45f;
      c[PL_TORSO].rx = 0.20f;
      c[PL_ARM_R].rx = 0.0f;
      c[PL_ARM_R].rz = 1.55f;
      c[PL_FOREARM_R].rx = 0.0f;
      c[PL_SWORD].rx = 3.0f;
      c[PL_ARM_L].rz = -1.35f;
      c[PL_FOREARM_L].rx = -0.2f;
      c[PL_CAPE].rx = 1.35f;
      c[PL_CAPE].rz = 0.35f;
      player_legs(c, -0.85f, 0.75f, 1.05f, 0.70f);
      // One clock for the whole turn, hit pause included: coil, whip round, run past, settle.
      int st = p->state_t + hero_held;
      static const float turned[15] = {0.0f, 0.0f, -0.02f, -0.04f, 0.03f, 0.24f, 0.40f, 0.55f,
                                       0.69f, 0.81f, 0.91f, 0.99f, 1.04f, 1.03f, 1.0f};
      spin = -turned[mini(st, 14)] * 2.0f * PI;
      if (p->state_t <= 4) {
        float k = ease_out((t + 1.0f) / 3.0f);
        pose_mix(h.ps, base.ps, wind.ps, k, PL_PARTS);
        ps[PL_TORSO].ry += 0.35f * span(t, 2.0f, 4.0f);   // still winding until it goes
        ps[PL_SWORD].rx -= 0.25f * span(t, 2.0f, 4.0f);
      } else {
        float back = ease(span(st, 11.0f, 16.0f));
        pose_mix(h.ps, hit.ps, base.ps, back, PL_PARTS);
        float rise = fm_sinf(span(st, 4.0f, 11.0f) * PI);   // up off the back foot as he whips round
        h.b.y = 0.16f * rise;
        ps[PL_ARM_R].rz -= 0.35f * rise;                   // and the blade climbs with him
        ps[PL_SWORD].rx += 0.30f * fm_sinf(span(st, 7.0f, 13.0f) * PI);
        squash = st == 5 ? 0.90f : 1.0f;
      }
      break;
    }
    case PS_LANCE: {
      Pose *c = wind.ps;                      // javelin draw: throwing hand high and back
      c[PL_ARM_L].rx = -3.60f;
      c[PL_ARM_L].rz = -0.55f;
      c[PL_FOREARM_L].rx = -1.10f;
      c[PL_ARM_R].rx = 0.70f;                 // sword arm swung back and up with the turn
      c[PL_ARM_R].rz = 0.75f;
      c[PL_FOREARM_R].rx = -0.20f;
      c[PL_SWORD].rx = -1.25f;
      c[PL_TORSO].ry = -1.22f;
      c[PL_TORSO].rx = -0.25f;
      c[PL_CAPE].rx = 0.15f;
      player_legs(c, -0.55f, 0.35f, 0.25f, 0.80f);
      wind.b.fwd = -0.18f;
      c = hit.ps;                             // thrown: arm straight out, body after it
      c[PL_ARM_L].rx = -1.55f;
      c[PL_ARM_L].rz = 0.10f;
      c[PL_FOREARM_L].rx = 0.0f;
      c[PL_ARM_R].rx = 0.90f;
      c[PL_ARM_R].rz = 0.60f;
      c[PL_SWORD].rx = 2.0f;
      c[PL_TORSO].ry = 0.70f;
      c[PL_TORSO].rx = 0.26f;
      c[PL_CAPE].rx = 1.05f;
      player_legs(c, -0.90f, 0.70f, 0.95f, 0.30f);
      hit.b.fwd = 0.28f;
      if (p->state_t <= 4) {
        float k = sat((t + 1.0f) / 5.0f);     // even steps: a new outline every tick
        pose_mix(h.ps, base.ps, wind.ps, k, PL_PARTS);
        body_mix(&h.b, &base.b, &wind.b, k);
      } else {
        Hero follow = hit;                    // the throw carries him round and down, sword arm out behind
        c = follow.ps;
        c[PL_TORSO].ry = 1.10f;
        c[PL_TORSO].rx = 0.55f;
        c[PL_ARM_L].rx = -0.35f;
        c[PL_ARM_L].rz = 0.75f;
        c[PL_FOREARM_L].rx = -0.30f;
        c[PL_ARM_R].rx = -0.13f;
        c[PL_ARM_R].ry = 0.97f;
        c[PL_ARM_R].rz = -0.52f;
        c[PL_FOREARM_R].rx = -1.21f;
        c[PL_SWORD].rx = 2.76f;
        c[PL_SWORD].rz = -0.66f;
        c[PL_CAPE].rx = 1.35f;
        c[PL_CAPE].rz = 0.30f;
        player_legs(c, -1.20f, 0.95f, 1.35f, 0.20f);
        follow.b.fwd = 0.45f;
        float carry = ease_out(span(t, 5.0f, 7.0f));
        float back = ease(span(t, 8.0f, 10.5f));
        pose_mix(h.ps, hit.ps, follow.ps, carry, PL_PARTS);
        body_mix(&h.b, &hit.b, &follow.b, carry);
        pose_mix(h.ps, h.ps, base.ps, back, PL_PARTS);
        body_mix(&h.b, &h.b, &base.b, back);
        ps[PL_ARM_L].rx += 0.35f * (1.0f - ease(span(t, 5.0f, 6.0f)));   // snaps down through level
      }
      break;
    }
    case PS_STAGGER:
      ps[PL_TORSO].rx = -0.35f;
      ps[PL_HEAD].rx = -0.3f;
      ps[PL_ARM_L].rz = -0.7f;
      ps[PL_ARM_R].rz = 0.7f;
      player_legs(ps, -0.35f, 0.30f, 0.50f, 0.45f);
      break;
    case PS_DEAD: {
      float buckle = ease(dead_ticks / 7.0f);          // knees first, then over backwards
      fall = ease((dead_ticks - 5) / 13.0f);
      // One knee stays drawn up all the way down; the arms stay near the body.
      player_legs(ps, lerpf(-0.75f * buckle, -0.95f, fall), lerpf(-0.35f * buckle, -0.12f, fall),
                  lerpf(1.35f * buckle, 1.60f, fall), lerpf(1.10f * buckle, 0.25f, fall));
      ps[PL_TORSO].rx = 0.35f * buckle * (1.0f - fall) + 0.08f * fall;
      ps[PL_TORSO].ry = 0.0f;
      ps[PL_ARM_L].rz = -0.18f - 0.20f * fall;
      ps[PL_ARM_R].rz = 0.18f + 1.12f * fall;           // the sword arm falls out to the side
      ps[PL_ARM_L].rx = -0.35f * fall;                  // one hand to the chest
      ps[PL_FOREARM_L].rx = lerpf(-0.30f, -1.50f, fall);
      ps[PL_ARM_R].rx = lerpf(-0.40f, 0.25f, fall);     // and the blade lies clear and flat
      ps[PL_FOREARM_R].rx = lerpf(-0.55f, 0.0f, fall);
      ps[PL_SWORD].rx = lerpf(1.35f, 3.08f, fall);
      ps[PL_SWORD].rz = 0.60f * fall;
      ps[PL_HEAD].rx = 0.45f * buckle * (1.0f - fall) - 0.15f * fall;
      ps[PL_HEAD].rz = 0.35f * fall;
      ps[PL_CAPE].rx = 0.10f * (1.0f - fall);
      h.b.fwd = 0.60f * fall;                           // the feet shoot out as he goes over
      h.b.twist = -0.12f * fall;                        // and he lands all but flat
      h.b.y = 0.08f * fm_sinf(span(dead_ticks, 18.0f, 22.0f) * PI);   // one bounce off the stone
      break;
    }
    default:
      break;
  }
  // A blow rocks him back, whatever he is doing: thrown, held through the hit
  // pause, then home with a lean past upright. After the pause a swing of his
  // own shows through.
  if (hurt_age < 12 && p->state != PS_DEAD && p->state != PS_DODGE) {
    static const float reel[12] = {0.75f, 1.0f, 1.0f, 1.0f, 0.90f, 0.70f, 0.45f, 0.22f, 0.0f, -0.20f, -0.16f, -0.07f};
    float k = reel[hurt_age];
    if (hurt_age > 3 && (p->state == PS_ATTACK || p->state == PS_SWEEP || p->state == PS_LANCE)) k *= 0.35f;
    if (k > 0.0f) {
      Pose struck[PL_PARTS];
      memcpy(struck, ps, sizeof(struck));
      struck[PL_TORSO].rx = -0.52f;
      struck[PL_TORSO].ry = 0.80f;                        // knocked round, one shoulder dropped
      struck[PL_TORSO].rz = 0.42f;
      struck[PL_HEAD].rx = -0.50f;
      struck[PL_HEAD].rz = 0.35f;
      struck[PL_CAPE].rx = 0.90f;                         // the cape flies up and out
      struck[PL_CAPE].rz = 0.65f;
      struck[PL_LEG_L].rz = -0.28f;                       // feet knocked apart
      struck[PL_LEG_R].rz = 0.28f;
      struck[PL_ARM_L].rz = -0.96f;
      struck[PL_ARM_R].rz = 0.96f;
      struck[PL_ARM_L].rx = struck[PL_ARM_R].rx = -0.20f;
      struck[PL_SWORD].rx = 1.90f;
      struck[PL_SWORD].rz = -1.20f;                       // the blade flung out and back
      player_legs(struck, -0.85f, 0.75f, 1.35f, 0.40f);   // a foot driven back, the hips dropped
      pose_mix(ps, ps, struck, k, PL_PARTS);
      h.b.fwd -= 0.45f * k;
      if (hurt_age == 0) squash = 0.90f;
      // The pause is a shudder, not a still.
      if (hurt_age >= 1 && hurt_age <= 3) ps[PL_TORSO].rz += (hurt_age & 1 ? 0.14f : -0.09f);
    } else {
      ps[PL_TORSO].rx -= 0.70f * k;
    }
  }
  // The hips follow the shoulders a little; the head stays on the target.
  ps[PL_HIPS].ry = ps[PL_TORSO].ry * 0.3f;
  ps[PL_HIPS].oy = ps[PL_TORSO].oy;
  ps[PL_HEAD].ry = -ps[PL_TORSO].ry * 0.6f;
  float root_y = h.b.y;
  // Only part of a running stride's drop is taken up, or the run bounces.
  float plant = p->state == PS_FREE ? 1.0f - 0.65f * walk_blend : 1.0f;
  root_y -= player_sink(ps) * plant * (1.0f - fall);

  const float scale = 1.08f;
  Xf root = xf_translate(p->pos.x, root_y + hero_wade, p->pos.z);
  root = xf_mul(root, xf_rot_y(yaw + spin));
  if (h.b.fwd != 0.0f) root = xf_mul(root, xf_translate(0, 0, h.b.fwd));
  if (fall > 0.0f) {
    root = xf_mul(root, xf_translate(0, 0.28f * fall, 0));
    root = xf_mul(root, xf_rot_x(-fall * PI * 0.5f));
    root = xf_mul(root, xf_rot_y(h.b.twist));
  }
  float wide = scale * (1.0f + (1.0f - squash) * 0.7f);   // a squash spreads what it takes off the height
  root = xf_mul(root, xf_scale(wide, scale * squash, wide));

  color_t tint = NO_TINT;
  // Kept light: a heavy tint flattens the figure and hides the roll and the flinch.
  if (hurt_age < 2 && p->state != PS_DEAD) tint = RGBA32(255, 70, 50, 36);   // two frames
  else if (p->state == PS_DODGE) tint = RGBA32(255, 170, 80, 40);
  else if (p->heal_ticks > 0) tint = RGBA32(120, 255, 120, 70);
  else if (p->state == PS_DEAD) tint = RGBA32(30, 20, 30, (int)(75 * fall));
  float ground = on_water(w, p->pos) ? POOL_Y : 0.0f;
  Xf lie = xf_identity();
  float dropped = 0.0f;
  if (p->state == PS_DEAD) {
    // The sword slips out of the hand as the knees go and lies flat beside him.
    float s = fm_sinf(yaw), c = fm_cosf(yaw);
    float hop = 0.10f * fm_sinf(span(dead_ticks, 15.0f, 19.0f) * PI);
    lie.y = v3(0.45f * c - 0.89f * s, 0.0f, -0.45f * s - 0.89f * c);   // along the blade
    lie.z = v3(0.0f, 1.0f, 0.0f);                                      // its flat, up
    lie.t = v3(p->pos.x + 0.85f * c, ground + 0.06f + hop, p->pos.z - 0.85f * s);
    dropped = ease(span(dead_ticks, 6.0f, 15.0f));
  }
  player_rig(&root, ps, tint, &lie, dropped);
  if (fall > 0.0f) corpse_shadow(&root, p->pos, ground, 0.50f);
  else body_shadow(p->pos, ground, 0.50f, false);
}

// ---- Enemies --------------------------------------------------------------------

static float enemy_scale(const Enemy *e)
{
  static const float base[EN_TYPE_COUNT] = {1.12f, 1.2f, 1.15f, 1.3f};
  return base[e->type] * (e->elite ? 1.25f : 1.0f);
}

V3 scene_enemy_head(const Enemy *e)
{
  static const float height[EN_TYPE_COUNT] = {1.75f, 1.2f, 2.3f, 3.5f};
  return v3(e->pos.x, height[e->type] * enemy_scale(e), e->pos.z);
}

// No tint goes much past 30 percent: a figure keeps its own colours in every state.
static color_t enemy_tint(const Enemy *e)
{
  // A hit flashes for two rendered frames, however long hitstop holds hit_flash.
  // Enemies sit side by side in one array, so this gives each its own slot.
  static uint8_t seen[MAX_ENEMIES], frames[MAX_ENEMIES];
  int slot = (int)(((uintptr_t)e / sizeof(Enemy)) % MAX_ENEMIES);
  if (e->hit_flash > seen[slot]) frames[slot] = 2;
  seen[slot] = e->hit_flash;
  bool flash = frames[slot] > 0;
  if (flash) frames[slot]--;

  if (e->state == ES_DYING) {                          // corpses only ever get darker
    float dying = sat((float)e->state_t / (e->type == EN_BOSS ? 60 : 20));
    if (e->type == EN_SPITTER) return RGBA32(58, 36, 72, (int)(70 * sat(dying * 2.0f)));
    return RGBA32(10, 8, 12, (int)(80 * sat((dying - 0.65f) / 0.35f)));
  }
  bool big = e->elite || e->type == EN_BOSS;
  // Elites and the boss keep their cold colours: no orange ever reaches them.
  if (flash) {
    if (e->type == EN_BOSS) return RGBA32(255, 240, 215, 38);     // he is hit constantly: barely there
    return e->elite ? RGBA32(200, 245, 255, 52) : RGBA32(255, 238, 205, 55);
  }
  if (e->state == ES_WINDUP) {                                   // the floor telegraph carries the warning
    float k = (float)e->state_t / (float)maxi(1, enemy_windup_ticks(e));
    int a = (int)(18 + 58 * sat(k) * (0.6f + 0.4f * fm_sinf(time_s * 30.0f)));
    // The Prior deepens into a dark teal: anything lighter bleached his hem and face.
    if (e->type == EN_BOSS) return RGBA32(0, 104, 92, a / 2);
    // The brute with them: orange over his teal turned him khaki and lost him on grey water.
    return big || e->type == EN_BRUTE ? RGBA32(110, 255, 215, a * 2 / 3) : RGBA32(255, 130, 40, a);
  }
  if (e->state == ES_STUNNED) return RGBA32(120, 160, 255, 24);
  // Burning shows as flame licks alone, so the figure stays its own colour.
  if (e->type == EN_BOSS && e->phase) return RGBA32(0, 112, 98, 26);
  return NO_TINT;
}

// Past 1 and back again: the settle at the end of a haul or a swing.
static inline float settle(float t) { t = sat(t) - 1.0f; return 1.0f + t * t * (2.6f * t + 1.6f); }

static void husk_pose(const Enemy *e, Pose *ps, Body *b)
{
  float phase = e->walk_phase * 5.0f;
  float s = fm_sinf(phase), c = fm_cosf(phase);
  float t = e->state_t;
  float loll = fm_sinf(time_s * 1.3f + e->pos.x * 3.0f);
  ps[HUSK_LEG_L].rx = s * 0.65f;
  ps[HUSK_LEG_R].rx = -s * 0.45f;                        // one leg drags
  ps[HUSK_SHIN_L].rx = 0.15f + maxf(0.0f, -c) * 0.8f;
  ps[HUSK_SHIN_R].rx = 0.15f + maxf(0.0f, c) * 0.5f;
  ps[HUSK_ARM_L].rx = -0.65f + s * 0.25f + loll * 0.08f;  // arms out, groping
  ps[HUSK_ARM_R].rx = -0.95f - s * 0.25f - loll * 0.08f;
  ps[HUSK_ARM_L].rz = -0.12f;
  ps[HUSK_ARM_R].rz = 0.12f;
  ps[HUSK_BODY].rx = 0.24f + fabsf(s) * 0.08f;
  ps[HUSK_BODY].rz = s * 0.11f;
  ps[HUSK_HEAD].rz = loll * 0.18f;
  ps[HUSK_HEAD].rx = 0.10f + loll * 0.05f;
  b->y = fabsf(c) * 0.04f - 0.02f;
  ps[HUSK_FOREARM_L].rx = -0.96f - loll * 0.12f;         // elbows crooked, claws leading
  ps[HUSK_FOREARM_R].rx = -0.96f + loll * 0.12f;

  // Crouch and draw both arms back, throw them out, carry on into the floor,
  // hang there, haul up.
  Pose wind[HUSK_PARTS], hit[HUSK_PARTS], low[HUSK_PARTS];
  memcpy(wind, ps, sizeof(wind));
  wind[HUSK_ARM_L].rx = wind[HUSK_ARM_R].rx = 0.90f;
  wind[HUSK_ARM_L].rz = -0.95f;                          // elbows high and wide
  wind[HUSK_ARM_R].rz = 0.95f;
  wind[HUSK_FOREARM_L].rx = wind[HUSK_FOREARM_R].rx = -1.60f;
  wind[HUSK_BODY].rx = 0.10f;
  wind[HUSK_BODY].rz = 0.0f;
  wind[HUSK_HEAD].rx = -0.45f;
  wind[HUSK_LEG_L].rx = -0.80f;
  wind[HUSK_LEG_R].rx = 0.35f;
  wind[HUSK_SHIN_L].rx = 1.30f;
  wind[HUSK_SHIN_R].rx = 1.10f;
  const Body wind_b = {-0.22f, -0.30f, 0, 0};
  memcpy(hit, wind, sizeof(hit));
  hit[HUSK_ARM_L].rx = hit[HUSK_ARM_R].rx = -2.20f;     // both claws thrown at him
  hit[HUSK_ARM_L].rz = 0.08f;
  hit[HUSK_ARM_R].rz = -0.08f;
  hit[HUSK_FOREARM_L].rx = hit[HUSK_FOREARM_R].rx = -0.10f;
  hit[HUSK_BODY].rx = 0.82f;
  hit[HUSK_HEAD].rx = -0.70f;
  hit[HUSK_LEG_L].rx = -0.95f;
  hit[HUSK_LEG_R].rx = 0.80f;
  hit[HUSK_SHIN_L].rx = 0.80f;
  hit[HUSK_SHIN_R].rx = 0.15f;
  const Body hit_b = {-0.15f, 0.75f, 0, 0};
  memcpy(low, hit, sizeof(low));
  low[HUSK_ARM_L].rx = low[HUSK_ARM_R].rx = -1.05f;      // the miss drags them to the floor
  low[HUSK_ARM_L].rz = -0.35f;
  low[HUSK_ARM_R].rz = 0.35f;
  low[HUSK_FOREARM_L].rx = low[HUSK_FOREARM_R].rx = -0.25f;
  low[HUSK_BODY].rx = 0.98f;
  low[HUSK_HEAD].rx = -0.30f;
  const Body low_b = {-0.22f, 0.72f, 0, 0};

  switch (e->state) {
    case ES_WINDUP: {
      float k = ease_out(t / 8.0f), coil = ease(span(t, 8.0f, 12.0f));
      pose_mix(ps, ps, wind, k, HUSK_PARTS);
      body_mix(b, b, &wind_b, k);
      ps[HUSK_ARM_L].rx += 0.35f * coil;                  // one last hitch back before it goes
      ps[HUSK_ARM_R].rx += 0.35f * coil;
      ps[HUSK_BODY].rx -= 0.25f * coil;
      ps[HUSK_BODY].rz = fm_sinf(time_s * 36.0f) * 0.06f * coil;
      break;
    }
    case ES_ATTACK: {                                     // there in one tick, and a little past
      float k = t < 1.0f ? 0.55f : t < 2.0f ? 1.10f : 1.0f;
      pose_mix(ps, wind, hit, k, HUSK_PARTS);
      body_mix(b, &wind_b, &hit_b, k);
      break;
    }
    case ES_RECOVER: {
      if (t < 8.0f) {
        float k = ease_out(t / 3.0f);
        pose_mix(ps, hit, low, k, HUSK_PARTS);
        body_mix(b, &hit_b, &low_b, k);
      } else {
        float k = settle(span(t, 8.0f, 13.0f));
        pose_mix(ps, low, ps, k, HUSK_PARTS);
        body_mix(b, &low_b, b, k);
      }
      break;
    }
    default:
      break;
  }
}

static void spitter_pose(const Enemy *e, Pose *ps, Body *b)
{
  float t = e->state_t;
  float breathe = fm_sinf(time_s * 3.0f + e->walk_phase);
  b->y = fabsf(fm_sinf(e->walk_phase * 6.0f)) * 0.08f;
  ps[SPIT_SAC].s = 1.0f + 0.10f * breathe;
  ps[SPIT_SNOUT].rx = 0.06f * breathe;
  float scuttle = fm_sinf(e->walk_phase * 9.0f) * 0.45f;
  ps[SPIT_LEG_FL].ry = ps[SPIT_LEG_BR].ry = scuttle;
  ps[SPIT_LEG_FR].ry = ps[SPIT_LEG_BL].ry = -scuttle;
  ps[SPIT_BODY].rz = scuttle * 0.08f;
  ps[SPIT_SPLIT].s = 0.02f;                              // shut inside him while he lives
  float coil = 0.0f, lunge = 0.0f, kick = 0.0f;
  switch (e->state) {
    case ES_WINDUP:
      coil = ease_out(t / 12.0f);
      ps[SPIT_SAC].s = 1.0f + 0.95f * ease(t / 17.0f);
      ps[SPIT_BODY].rz = fm_sinf(time_s * 38.0f) * 0.05f * coil;
      break;
    case ES_ATTACK:                                       // snaps forward, and the shot throws it back
      if (t < 1.0f) {
        lunge = 1.0f;
        ps[SPIT_SAC].s = 2.1f;
      } else {
        kick = 1.0f;
        ps[SPIT_SAC].s = 0.45f;
      }
      break;
    case ES_RECOVER:                                      // skids, rocks past level, settles
      kick = 1.0f - ease(span(t, 2.0f, 6.0f));
      lunge = 0.45f * fm_sinf(span(t, 5.0f, 10.0f) * PI);
      ps[SPIT_SAC].s = lerpf(0.45f, 1.0f, settle(span(t, 2.0f, 8.0f)));
      break;
    case ES_STAGGER:
      coil = 1.0f - ease(span(t, 3.0f, 8.0f));
      ps[SPIT_BODY].rz = fm_sinf(t * 2.2f) * 0.25f * coil;
      break;
    default:
      break;
  }
  // Coiled: rear end down, head drawn up and back, front legs off the floor.
  ps[SPIT_BODY].rx = -0.55f * coil + 0.38f * lunge;
  ps[SPIT_BODY].oz = -0.28f * coil + 0.30f * lunge;
  ps[SPIT_BODY].oy = 0.08f * coil - 0.04f * lunge;
  ps[SPIT_SNOUT].rx -= 0.40f * coil;
  ps[SPIT_SNOUT].oz = 0.12f * lunge - 0.08f * coil;
  ps[SPIT_LEG_FL].rz = -0.55f * coil;
  ps[SPIT_LEG_FR].rz = 0.55f * coil;
  ps[SPIT_LEG_BL].rz = 0.25f * coil - 0.30f * lunge;
  ps[SPIT_LEG_BR].rz = -0.25f * coil + 0.30f * lunge;
  // The recoil: flung back onto its hind legs, mouth to the ceiling.
  ps[SPIT_BODY].rx -= 0.85f * kick;
  ps[SPIT_BODY].oz -= 0.42f * kick;
  ps[SPIT_BODY].oy += 0.20f * kick;
  ps[SPIT_SNOUT].rx -= 0.45f * kick;
  ps[SPIT_LEG_FL].rz -= 0.80f * kick;
  ps[SPIT_LEG_FR].rz += 0.80f * kick;
  ps[SPIT_LEG_BL].rz -= 0.45f * kick;
  ps[SPIT_LEG_BR].rz += 0.45f * kick;
}

static void brute_pose(const Enemy *e, Pose *ps, Body *b)
{
  float s = fm_sinf(e->walk_phase * 2.6f);
  float t = e->state_t;
  float breathe = fm_sinf(time_s * 2.0f + e->pos.z);
  ps[BRUTE_LEG_L].rx = s * 0.55f;
  ps[BRUTE_LEG_R].rx = -s * 0.55f;
  ps[BRUTE_ARM_L].rx = -s * 0.45f - 0.15f;
  ps[BRUTE_ARM_R].rx = s * 0.45f - 0.15f;
  ps[BRUTE_ARM_L].rz = -0.18f - breathe * 0.05f;
  ps[BRUTE_ARM_R].rz = 0.18f + breathe * 0.05f;
  ps[BRUTE_TORSO].rx = 0.12f + breathe * 0.04f;
  ps[BRUTE_TORSO].ry = s * 0.14f;                          // shoulders roll with each step
  ps[BRUTE_TORSO].rz = s * 0.08f;
  ps[BRUTE_FOREARM_L].rx = ps[BRUTE_FOREARM_R].rx = -0.40f;
  ps[BRUTE_HEAD].rx = -0.28f;                              // chin up, so the face shows under the plate
  ps[BRUTE_HEAD].ry = -s * 0.10f;
  b->y = fabsf(fm_cosf(e->walk_phase * 2.6f)) * 0.08f - 0.03f;

  Pose wind[BRUTE_PARTS], hit[BRUTE_PARTS];
  memcpy(wind, ps, sizeof(wind));
  wind[BRUTE_ARM_R].rx = -0.20f;                           // fist hauled out and far back
  wind[BRUTE_ARM_R].ry = 0.70f;
  wind[BRUTE_ARM_R].rz = 1.75f;
  wind[BRUTE_FOREARM_R].rx = -0.90f;
  wind[BRUTE_ARM_L].rx = -1.00f;
  wind[BRUTE_ARM_L].rz = -0.45f;
  wind[BRUTE_TORSO].ry = 0.95f;
  wind[BRUTE_TORSO].rx = -0.30f;
  wind[BRUTE_TORSO].rz = -0.16f;
  wind[BRUTE_HEAD].ry = -0.45f;
  wind[BRUTE_LEG_L].rx = -0.35f;
  wind[BRUTE_LEG_R].rx = 0.30f;
  const Body wind_b = {0.02f, -0.20f, 0, 0};
  memcpy(hit, wind, sizeof(hit));
  hit[BRUTE_ARM_R].rx = -0.40f;                            // and thrown through, flat and wide
  hit[BRUTE_ARM_R].ry = -1.45f;
  hit[BRUTE_ARM_R].rz = 1.35f;
  hit[BRUTE_FOREARM_R].rx = -0.05f;
  hit[BRUTE_ARM_L].rx = 0.80f;
  hit[BRUTE_ARM_L].rz = -0.70f;
  hit[BRUTE_TORSO].ry = -0.85f;
  hit[BRUTE_TORSO].rx = 0.55f;
  hit[BRUTE_TORSO].rz = 0.15f;
  hit[BRUTE_HEAD].ry = 0.45f;
  hit[BRUTE_LEG_L].rx = -0.60f;
  hit[BRUTE_LEG_R].rx = 0.55f;
  const Body hit_b = {-0.14f, 0.35f, 0, 0};

  switch (e->state) {
    case ES_WINDUP:
      if (e->attack == ATK_CHARGE) {                       // head down, arms back, pawing the floor
        float k = ease_out(t / 12.0f);
        float ph = fmodf(t, 6.0f) / 6.0f;                  // one scrape back every six ticks
        float scrape = ph < 0.6f ? ease(ph / 0.6f) : 1.0f - ease((ph - 0.6f) / 0.4f);
        float rock = fm_sinf(t * (PI / 4.0f)) * 0.14f;
        ps[BRUTE_TORSO].rx = lerpf(ps[BRUTE_TORSO].rx, 0.96f + rock, k);
        ps[BRUTE_TORSO].ry *= 1.0f - k;
        ps[BRUTE_ARM_L].rx = ps[BRUTE_ARM_R].rx = 1.15f * k;
        ps[BRUTE_ARM_L].rz = -0.18f - 0.35f * k;
        ps[BRUTE_ARM_R].rz = 0.18f + 0.35f * k;
        ps[BRUTE_FOREARM_L].rx = ps[BRUTE_FOREARM_R].rx = -0.40f - 0.5f * k;
        ps[BRUTE_HEAD].rx = -0.65f * k;
        ps[BRUTE_LEG_L].rx = -0.35f * k;
        ps[BRUTE_LEG_R].rx = (0.10f + 0.70f * scrape) * k;
        b->y = -0.24f * k + fm_sinf(time_s * 40.0f) * 0.025f * k;   // shudder
        b->fwd = -0.20f * k;
      } else {
        float k = ease_out(t / 11.0f);
        pose_mix(ps, ps, wind, k, BRUTE_PARTS);
        body_mix(b, b, &wind_b, k);
        ps[BRUTE_ARM_R].rz += fm_sinf(time_s * 34.0f) * 0.06f * span(t, 9.0f, 13.0f);
      }
      break;
    case ES_ATTACK: {
      float k = t < 1.0f ? 0.25f : t < 2.0f ? 0.80f : t < 3.0f ? 1.14f : 1.04f;   // thrown past, then caught
      pose_mix(ps, wind, hit, k, BRUTE_PARTS);
      body_mix(b, &wind_b, &hit_b, k);
      break;
    }
    case ES_CHARGE: {
      float c = fm_sinf(e->walk_phase * 2.2f);
      ps[BRUTE_TORSO].rx = 0.75f;
      ps[BRUTE_TORSO].ry = c * 0.20f;
      ps[BRUTE_HEAD].rx = -0.55f;
      ps[BRUTE_ARM_L].rx = 0.95f + c * 0.35f;
      ps[BRUTE_ARM_R].rx = 0.95f - c * 0.35f;
      ps[BRUTE_ARM_L].rz = -0.45f;
      ps[BRUTE_ARM_R].rz = 0.45f;
      ps[BRUTE_LEG_L].rx = c * 1.0f;
      ps[BRUTE_LEG_R].rx = -c * 1.0f;
      b->y = fabsf(c) * 0.14f - 0.10f;
      break;
    }
    case ES_STUNNED: {                                     // bounces off, then hangs dazed
      float jolt = 1.0f - ease(span(t, 0.0f, 9.0f));
      float back = ease(span(t, 36.0f, 45.0f));
      float daze = (1.0f - jolt) * (1.0f - back);
      ps[BRUTE_TORSO].rx = lerpf(0.12f + 0.68f * daze, -0.45f, jolt);
      ps[BRUTE_TORSO].rz = fm_sinf(time_s * 5.0f) * 0.14f * daze;
      ps[BRUTE_HEAD].rx = 0.45f * daze - 0.5f * jolt;
      ps[BRUTE_HEAD].rz = fm_sinf(time_s * 3.1f) * 0.22f * daze;
      ps[BRUTE_ARM_L].rx = ps[BRUTE_ARM_R].rx = -0.3f * daze;
      ps[BRUTE_ARM_L].rz = -0.18f - 1.0f * jolt;
      ps[BRUTE_ARM_R].rz = 0.18f + 1.0f * jolt;
      ps[BRUTE_FOREARM_L].rx = ps[BRUTE_FOREARM_R].rx = -0.1f;
      b->y = -0.22f * daze;
      b->fwd = -0.25f * jolt;
      break;
    }
    case ES_RECOVER:
      if (e->attack == ATK_CHARGE) {                       // skids to a halt
        float k = 1.0f - ease(span(t, 2.0f, 14.0f));
        ps[BRUTE_TORSO].rx = 0.12f - 0.30f * k;
        ps[BRUTE_ARM_L].rx = ps[BRUTE_ARM_R].rx = -0.15f - 0.75f * k;
        ps[BRUTE_LEG_L].rx = -0.55f * k;
        ps[BRUTE_LEG_R].rx = 0.35f * k;
        b->y = -0.12f * k;
      } else {
        float k = settle(span(t, 7.0f, 19.0f));
        float swung = fm_sinf(span(t, 0.0f, 7.0f) * PI);   // the weight carries on round
        hit[BRUTE_TORSO].ry -= 0.25f * swung;
        hit[BRUTE_ARM_R].ry -= 0.30f * swung;
        pose_mix(ps, hit, ps, k, BRUTE_PARTS);
        body_mix(b, &hit_b, b, k);
      }
      break;
    default:
      break;
  }
}

// ---- The Drowned Prior's key poses ------------------------------------------
// He folds at the waist: ROBE is everything above it and SKIRT hangs under it,
// so a key says where the skirt points in its own right. The crozier is not
// posed directly either: upright in the hand, swung in line with the arm, or
// turned over and planted head first.
typedef struct {
  Pose ps[PRIOR_PARTS];
  Body b;
  float skirt, swing, plant;
} PriorKey;

static void prior_mix(PriorKey *out, const PriorKey *a, const PriorKey *b, float k)
{
  pose_mix(out->ps, a->ps, b->ps, k, PRIOR_PARTS);     // k past 1 overshoots the key
  body_mix(&out->b, &a->b, &b->b, k);
  out->skirt = lerpf(a->skirt, b->skirt, k);
  out->swing = sat(lerpf(a->swing, b->swing, k));
  out->plant = sat(lerpf(a->plant, b->plant, k));
}

// Arrives fast, runs about a tenth past and comes back.
static float prior_snap(float k)
{
  float u = sat(k) - 1.0f;
  return 1.0f + 2.7f * u * u * u + 1.7f * u * u;
}

// A key built on `from`: both upper arms (pitch, outward swing), both forearms,
// chest, waist and head (pitch, turn), then the lift and step of the whole body.
static PriorKey prior_key(const PriorKey *from, float lx, float lz, float rx, float rz, float fl, float fr,
                          float tx, float ty, float wx, float wy, float hx, float hy, float y, float fwd)
{
  PriorKey k = *from;
  k.ps[PRIOR_ARM_L].rx = lx;  k.ps[PRIOR_ARM_L].rz = lz;
  k.ps[PRIOR_ARM_R].rx = rx;  k.ps[PRIOR_ARM_R].rz = rz;
  k.ps[PRIOR_FOREARM_L].rx = fl;
  k.ps[PRIOR_FOREARM_R].rx = fr;
  k.ps[PRIOR_TORSO].rx = tx;  k.ps[PRIOR_TORSO].ry = ty;
  k.ps[PRIOR_ROBE].rx = wx;   k.ps[PRIOR_ROBE].ry = wy;
  k.ps[PRIOR_HEAD].rx = hx;   k.ps[PRIOR_HEAD].ry = hy;
  k.b.y = y;
  k.b.fwd = fwd;
  return k;
}

// Hangs the skirt and sets the crozier from the angles the arms ended up at.
// `d` is straight up as the right forearm sees it, so "upright" stays upright
// however far out the arm is swung.
static void prior_hang(Pose *ps, float skirt, float swing, float plant)
{
  ps[PRIOR_SKIRT].rx = skirt - ps[PRIOR_ROBE].rx;
  ps[PRIOR_SKIRT].rz = -0.5f * ps[PRIOR_ROBE].rz;
  float sa = ps[PRIOR_ROBE].rx + ps[PRIOR_TORSO].rx + ps[PRIOR_ARM_R].rx;
  float out = ps[PRIOR_ARM_R].rz, f = ps[PRIOR_FOREARM_R].rx;
  float dx = fm_sinf(out) * fm_cosf(sa);
  float dy = fm_cosf(f) * fm_cosf(out) * fm_cosf(sa) - fm_sinf(f) * fm_sinf(sa);
  float dz = -fm_sinf(f) * fm_cosf(out) * fm_cosf(sa) - fm_cosf(f) * fm_sinf(sa);
  float pitch = atan2f(dz, dy), lean = -asinf(clampf(dx, -1.0f, 1.0f));
  // Turned over to plant it: half a turn on, and the sideways lean mirrored.
  float over = pitch + PI * plant;
  ps[PRIOR_STAFF].rx = lerpf(over, 2.75f, swing);
  ps[PRIOR_STAFF].rz = lerpf(lean * (1.0f - 2.0f * plant), 0.0f, swing);
  // Planted, the hands ride up the shaft, so its head meets the floor and no deeper.
  ps[PRIOR_STAFF].ox = 1.1f * plant * dx;
  ps[PRIOR_STAFF].oy = 1.1f * plant * dy;
  ps[PRIOR_STAFF].oz = 1.1f * plant * dz;
}

static void prior_pose(const Enemy *e, Pose *ps, Body *b, float slam_age)
{
  float t = e->state_t;
  float speed = e->phase ? 3.4f : 2.2f;
  float sway = fm_sinf(time_s * speed);
  float total = maxi(1, enemy_windup_ticks(e));

  PriorKey rest = {.skirt = e->state == ES_CHASE ? 0.20f : 0.04f};
  memcpy(rest.ps, ps, sizeof(rest.ps));
  rest = prior_key(&rest, 0.0f, -0.25f - sway * 0.08f, -0.7f, 0.45f, -0.45f + sway * 0.08f, -0.6f,
                   0.0f, 0.0f, e->state == ES_CHASE ? 0.14f : 0.03f, 0.0f, sway * 0.04f, 0.0f, 0.25f + sway * 0.1f, 0.0f);
  rest.ps[PRIOR_ROBE].rz = sway * 0.05f;
  rest.ps[PRIOR_TORSO].rz = -sway * 0.04f;

  // Crozier high over the mitre, the whole of him drawn up and back.
  PriorKey lift = prior_key(&rest, -2.80f, -0.55f, -2.80f, 0.35f, -0.2f, -0.2f,
                            -0.30f, 0.0f, -0.22f, 0.0f, -0.20f, 0.0f, 0.82f, -0.15f);
  lift.skirt = 0.22f;
  PriorKey now = rest;

  switch (e->state) {
    case ES_WINDUP:
      switch (e->attack) {
        case ATK_MELEE: {                              // a short dip, then the long lean back
          PriorKey dip = prior_key(&rest, -0.5f, -0.2f, -0.5f, 0.3f, -0.8f, -0.8f,
                                   0.20f, -0.30f, 0.20f, -0.15f, 0.15f, 0.3f, 0.05f, 0.10f);
          PriorKey wind = prior_key(&rest, -1.55f, -0.20f, -2.70f, 1.00f, -0.2f, -0.4f,
                                    -0.32f, 0.75f, -0.26f, 0.38f, 0.22f, -0.85f, 0.72f, -0.65f);
          wind.skirt = 0.28f;
          wind.swing = 1.0f;
          float raise = span(t, total * 0.18f, total * 0.72f);
          prior_mix(&now, &rest, &dip, ease(span(t, 0.0f, total * 0.18f)));
          if (raise > 0.0f) {
            prior_mix(&now, &dip, &wind, prior_snap(raise));
            now.ps[PRIOR_TORSO].rx -= 0.10f * span(t, total * 0.72f, total);   // still creeping back
          }
          break;
        }
        case ATK_SLAM: {                               // gathers himself down, then rises
          PriorKey dip = prior_key(&rest, -0.55f, -0.4f, -0.55f, 0.4f, -0.9f, -0.9f,
                                   0.25f, 0.0f, 0.28f, 0.0f, 0.2f, 0.0f, 0.02f, 0.0f);
          float up = span(t, 3.0f, 12.0f);
          prior_mix(&now, &rest, &dip, ease(span(t, 0.0f, 3.0f)));
          if (up > 0.0f) prior_mix(&now, &dip, &lift, prior_snap(up));
          break;
        }
        case ATK_VOLLEY: {                             // hugs the light to his chest, then turns
          PriorKey hug = prior_key(&rest, -1.2f, 0.55f, -1.2f, -0.45f, -1.2f, -1.0f,
                                   0.30f, 0.0f, 0.30f, 0.0f, 0.25f, 0.0f, 0.02f, 0.0f);
          hug.ps[PRIOR_ROBE].oy = -0.16f;
          prior_mix(&now, &rest, &hug, prior_snap(span(t, 0.0f, total * 0.6f)));
          now.ps[PRIOR_ROBE].ry = ease(t / total) * 2.0f * PI;
          break;
        }
        default: {                                     // summon: folds low and small, then hauls them up
          PriorKey gather = prior_key(&rest, -0.9f, 0.55f, -0.9f, -0.35f, -1.3f, -1.3f,
                                      0.45f, 0.0f, 0.36f, 0.0f, 0.30f, 0.0f, 0.0f, 0.0f);
          gather.ps[PRIOR_ROBE].oy = -0.30f;
          PriorKey raise = prior_key(&lift, -2.60f, -1.10f, -2.60f, 1.00f, -0.2f, -0.2f,
                                     -0.30f, 0.0f, -0.20f, 0.0f, -0.25f, 0.0f, 0.75f, -0.15f);
          float up = span(t, total * 0.52f, total * 0.88f);
          prior_mix(&now, &rest, &gather, ease(span(t, 0.0f, total * 0.33f)));
          if (up > 0.0f) prior_mix(&now, &gather, &raise, prior_snap(up));
          float quake = fm_sinf(time_s * 38.0f) * 0.07f * span(t, total * 0.3f, total * 0.5f);
          now.ps[PRIOR_ARM_L].rz += quake;
          now.ps[PRIOR_ARM_R].rz -= quake;
          now.ps[PRIOR_TORSO].ry += quake * 0.6f;
          break;
        }
      }
      break;
    case ES_ATTACK:
    case ES_RECOVER: {
      bool hitting = e->state == ES_ATTACK;
      if (e->attack == ATK_MELEE) {
        // The rules land the blow two ticks in: contact there, past it, back off it, settle.
        PriorKey wind = prior_key(&rest, -1.55f, -0.20f, -2.70f, 1.00f, -0.2f, -0.4f,
                                  -0.42f, 0.75f, -0.26f, 0.38f, 0.22f, -0.85f, 0.72f, -0.65f);
        PriorKey hit = prior_key(&rest, 0.70f, -1.00f, -1.00f, -0.50f, -0.3f, -0.1f,
                                 0.36f, -0.75f, 0.36f, -0.30f, -0.42f, 0.65f, 0.05f, 0.50f);
        PriorKey over = prior_key(&rest, 0.95f, -1.25f, -0.90f, -0.45f, -0.2f, -0.1f,
                                  0.44f, -0.95f, 0.50f, -0.35f, -0.65f, 1.05f, -0.08f, 0.62f);
        PriorKey back = prior_key(&rest, 0.20f, -0.65f, -1.10f, -0.20f, -0.4f, -0.3f,
                                  0.14f, -0.65f, 0.14f, -0.20f, -0.15f, 0.50f, 0.28f, 0.40f);
        wind.skirt = 0.28f;  hit.skirt = -0.14f;  over.skirt = -0.20f;  back.skirt = 0.0f;
        wind.swing = hit.swing = over.swing = 1.0f;
        back.swing = 0.8f;
        over.ps[PRIOR_ROBE].oy = -0.10f;
        if (hitting) {
          if (t < 3.0f) prior_mix(&now, &wind, &hit, sat(0.35f + 0.35f * t));
          else now = over;
        } else {
          prior_mix(&now, &over, &back, ease_out(span(t, 0.0f, 6.0f)));
          if (t > 7.0f) prior_mix(&now, &back, &rest, ease(span(t, 7.0f, 20.0f)));
          now.b.y += 0.16f * fm_sinf(span(t, 1.0f, 9.0f) * PI);   // springs back up off the blow
        }
      } else if (e->attack == ATK_SLAM) {
        PriorKey down = prior_key(&rest, -1.80f, -0.20f, -1.75f, 0.15f, -0.2f, -0.25f,
                                  0.40f, 0.0f, 0.44f, 0.0f, -0.55f, 0.0f, -0.08f, 0.10f);
        down.ps[PRIOR_ROBE].oy = -0.24f;
        down.skirt = 0.0f;
        down.plant = 1.0f;
        // `d` is how far the crozier has fallen, `out` how far he has come up from it.
        float d, out = 0.0f;
        if (hitting) {                                 // phase two beats the floor while still attacking
          d = e->phase ? ease_out(span(t, 9.0f, 12.0f)) * (1.0f - ease(span(t, 14.0f, 20.0f))) : 0.0f;
        } else {                                       // the circles burst six ticks into the recovery
          d = span(t, 2.0f, 6.0f);
          d *= d;
          if (e->phase) d *= 1.0f - ease(span(t, 8.0f, 12.0f)) * (1.0f - ease(span(t, 13.0f, 16.0f)));
          out = e->phase ? ease(span(t, 18.0f, 22.0f)) : ease(span(t, 15.0f, 30.0f));
        }
        float held = e->phase ? 5.0f : 9.0f;
        if (slam_age < held) d = 1.0f;                 // the tick a circle bursts, he is down
        if (!e->phase) lift.b.y += 0.12f * (hitting ? span(t, 0.0f, 6.0f) : 1.0f);   // still climbing at the top
        lift.ps[PRIOR_TORSO].rx -= 0.08f;
        prior_mix(&now, &lift, &down, d);
        if (slam_age < held) {                         // it strikes, he bounces off it, and settles
          float r = fm_sinf(span(slam_age, 2.0f, held) * PI);
          now.b.y += 0.20f * r;
          now.ps[PRIOR_ROBE].oy += 0.10f * r;
          now.ps[PRIOR_TORSO].rx -= 0.18f * r;
          now.ps[PRIOR_HEAD].rx += 0.25f * r;
        }
        if (out > 0.0f) {
          PriorKey at_floor = now;
          prior_mix(&now, &at_floor, &rest, out);
        }
      } else if (e->attack == ATK_VOLLEY) {
        PriorKey hug = prior_key(&rest, -1.2f, 0.55f, -1.2f, -0.45f, -1.2f, -1.0f,
                                 0.30f, 0.0f, 0.30f, 0.0f, 0.25f, 0.0f, 0.02f, 0.0f);
        hug.ps[PRIOR_ROBE].oy = -0.16f;
        PriorKey open = prior_key(&rest, -0.5f, -1.55f, -0.2f, 1.55f, -0.1f, -0.1f,
                                  -0.32f, 0.0f, -0.18f, 0.0f, -0.22f, 0.0f, 0.42f, 0.0f);
        open.skirt = 0.0f;
        if (hitting) {
          prior_mix(&now, &hug, &open, prior_snap(span(t, -1.0f, 2.0f)));
          if (e->phase && t >= 7.0f)                   // the second ring: a snatch back and out again
            prior_mix(&now, &hug, &open, t < 10.0f ? 1.0f - 0.6f * span(t, 7.0f, 9.0f) : prior_snap(span(t, 9.0f, 12.0f)));
          now.ps[PRIOR_ROBE].ry = t * 0.7f;
        } else {
          prior_mix(&now, &open, &rest, ease(span(t, 2.0f, 14.0f)));
          now.ps[PRIOR_ROBE].ry = lerpf(12.0f * 0.7f - 2.0f * PI, 0.0f, ease_out(t / 10.0f));
        }
      } else {                                         // summon: the peak as the thralls break ground
        PriorKey raise = prior_key(&lift, -2.60f, -1.10f, -2.60f, 1.00f, -0.2f, -0.2f,
                                   -0.30f, 0.0f, -0.20f, 0.0f, -0.25f, 0.0f, 0.75f, -0.15f);
        PriorKey peak = prior_key(&raise, -2.90f, -1.35f, -2.90f, 1.25f, 0.0f, 0.0f,
                                  -0.50f, 0.0f, -0.32f, 0.0f, -0.40f, 0.0f, 1.05f, -0.25f);
        PriorKey drop = prior_key(&rest, -0.30f, -0.55f, -0.40f, 0.55f, -0.7f, -0.8f,
                                  0.24f, 0.0f, 0.22f, 0.0f, 0.20f, 0.0f, 0.08f, 0.05f);
        if (hitting) {
          prior_mix(&now, &raise, &peak, t < 1.0f ? 0.4f : 1.0f - 0.5f * ease(span(t, 3.0f, 9.0f)));
        } else {
          prior_mix(&raise, &raise, &peak, 0.5f);
          prior_mix(&now, &raise, &drop, ease(span(t, 3.0f, 9.0f)));
          if (t > 10.0f) prior_mix(&now, &drop, &rest, ease(span(t, 10.0f, 18.0f)));
        }
      }
      break;
    }
    case ES_STAGGER:
      now.ps[PRIOR_TORSO].rx = -0.3f;
      now.ps[PRIOR_HEAD].rx = -0.3f;
      break;
    default:
      break;
  }

  memcpy(ps, now.ps, sizeof(now.ps));
  *b = now.b;
  ps[PRIOR_ORB].s = 1.0f + (e->phase ? 0.35f : 0.12f) * fm_sinf(time_s * 7.0f);
  prior_hang(ps, now.skirt, now.swing, now.plant);
}

// His crozier once it has left his hand: it topples out to the side and lies
// along the floor beside him, clear of the body. `root` is his figure's frame.
static void prior_crozier(const Xf *root, float k, color_t tint)
{
  if (k <= 0.27f) return;
  float fall = span(k, 0.27f, 0.45f);
  fall *= fall;
  float bounce = fm_sinf(span(k, 0.45f, 0.55f) * PI);
  Xf m = xf_mul(*root, xf_translate(lerpf(1.03f, 1.75f, ease_out(fall)), lerpf(2.58f, 0.10f, fall) + 0.14f * bounce,
                                    lerpf(-0.40f, 0.10f, fall)));
  m = xf_mul(m, xf_rot_x(fall * PI * 0.5f));
  m = xf_mul(m, xf_rot_z(-0.45f * (1.0f - fall)));
  gfx_draw(PASS_LIT, MESH_PRIOR_STAFF, &m, tint);
}

// A hit throws the figure back, holds it while the flash shows, then lets it
// overshoot forward as it recovers; `age` is ticks since the blow. One that is
// busy with an attack takes a smaller jolt on top, so its warning still reads.
static void flinch_pose(const Enemy *e, Pose *ps, Body *b, int age)
{
  static const float reel[9] = {1.0f, 1.0f, 1.0f, 0.85f, 0.55f, 0.20f, -0.29f, -0.29f, -0.14f};
  if (age < 0 || age >= 9 || (e->state == ES_STUNNED && e->type != EN_BRUTE)) return;
  float k = reel[age];
  bool busy = e->state == ES_WINDUP || e->state == ES_ATTACK || e->state == ES_CHARGE;
  float over = maxf(0.0f, -k) * 0.60f;                 // about ten degrees past upright
  float hit = maxf(0.0f, k) * (busy ? 0.5f : 1.0f);
  switch (e->type) {
    case EN_HUSK:
      if (busy) {
        ps[HUSK_BODY].rx -= 0.60f * hit;
        ps[HUSK_HEAD].rx -= 0.60f * hit;
      } else {                                         // one arm flung out, the other hanging
        ps[HUSK_BODY].rx = lerpf(ps[HUSK_BODY].rx, -0.61f, hit) + over;
        ps[HUSK_HEAD].rx = lerpf(ps[HUSK_HEAD].rx, -0.70f, hit) + over;
        ps[HUSK_ARM_L].rx = lerpf(ps[HUSK_ARM_L].rx, 0.20f, hit);
        ps[HUSK_ARM_R].rx = lerpf(ps[HUSK_ARM_R].rx, -0.20f, hit);
        ps[HUSK_ARM_R].rz = lerpf(ps[HUSK_ARM_R].rz, 0.80f, hit);
        ps[HUSK_LEG_R].rx = lerpf(ps[HUSK_LEG_R].rx, 0.60f, hit);
        ps[HUSK_FOREARM_L].rx = lerpf(ps[HUSK_FOREARM_L].rx, -0.20f, hit);
        ps[HUSK_FOREARM_R].rx = lerpf(ps[HUSK_FOREARM_R].rx, -0.20f, hit);
      }
      b->fwd -= 0.30f * hit;
      break;
    case EN_SPITTER:                                   // rocks side to side, the sac squashed then ballooning
      hit = maxf(0.0f, k) * (busy ? 0.7f : 1.0f);
      ps[SPIT_BODY].rx += -0.44f * hit + over;
      ps[SPIT_BODY].oz -= 0.35f * hit;
      ps[SPIT_BODY].oy += 0.10f * hit;
      if (age < 5) ps[SPIT_BODY].rz += age & 1 ? -0.45f * hit : 0.45f * hit;
      ps[SPIT_SAC].s *= age < 2 ? 0.65f : age < 5 ? 1.30f : 1.0f;
      ps[SPIT_LEG_FL].rz -= 0.55f * hit;
      ps[SPIT_LEG_FR].rz += 0.55f * hit;
      break;
    case EN_BRUTE:                                     // a stagger: torso and head thrown back, a step to catch it
      hit = maxf(0.0f, k) * (e->state == ES_STUNNED ? 0.5f : busy ? 0.7f : 1.0f);
      ps[BRUTE_TORSO].rx += -0.75f * hit + over;
      ps[BRUTE_TORSO].rz += 0.24f * hit;
      ps[BRUTE_HEAD].rx += -0.60f * hit + over;
      ps[BRUTE_ARM_L].rz -= 0.60f * hit;
      ps[BRUTE_ARM_R].rz += 0.60f * hit;
      ps[BRUTE_ARM_L].rx -= 0.35f * hit;
      ps[BRUTE_ARM_R].rx -= 0.35f * hit;
      ps[BRUTE_LEG_R].rx += 0.55f * hit;
      b->fwd -= 0.40f * hit;
      b->y -= 0.08f * hit;
      break;
    default:                                           // he is hit constantly: barely a nod
      ps[PRIOR_HEAD].rx -= 0.14f * maxf(0.0f, k);
      ps[PRIOR_TORSO].rx -= 0.06f * maxf(0.0f, k);
      break;
  }
}

// Clawing up out of the floor; `k` runs 0..1 over the rise.
static void spawn_pose(const Enemy *e, Pose *ps, Body *b, float k)
{
  float low = 1.0f - ease(span(k, 0.45f, 1.0f));       // 1 = still struggling up
  float roar = fm_sinf(span(k, 0.5f, 1.0f) * PI);
  switch (e->type) {
    case EN_HUSK: {
      float claw = fm_sinf(k * 14.0f) * 0.35f;
      ps[HUSK_ARM_L].rx = lerpf(ps[HUSK_ARM_L].rx, -2.7f + claw, low);
      ps[HUSK_ARM_R].rx = lerpf(ps[HUSK_ARM_R].rx, -2.7f - claw, low);
      ps[HUSK_BODY].rx = lerpf(ps[HUSK_BODY].rx, 0.75f, low);
      ps[HUSK_HEAD].rx = lerpf(ps[HUSK_HEAD].rx, 0.5f, low) - 0.5f * roar;
      ps[HUSK_FOREARM_L].rx = lerpf(ps[HUSK_FOREARM_L].rx, -0.45f - claw, low);
      ps[HUSK_FOREARM_R].rx = lerpf(ps[HUSK_FOREARM_R].rx, -0.45f + claw, low);
      break;
    }
    case EN_SPITTER:                                   // unfolds its legs
      ps[SPIT_LEG_FL].rz = ps[SPIT_LEG_BL].rz = -0.9f * low;
      ps[SPIT_LEG_FR].rz = ps[SPIT_LEG_BR].rz = 0.9f * low;
      ps[SPIT_BODY].rx = -0.45f * roar;
      break;
    case EN_BRUTE:                                     // hauls up on its fists, then bellows
      ps[BRUTE_TORSO].rx = lerpf(ps[BRUTE_TORSO].rx, 0.85f, low) - 0.35f * roar;
      ps[BRUTE_ARM_L].rx = lerpf(ps[BRUTE_ARM_L].rx, -1.3f, low);
      ps[BRUTE_ARM_R].rx = lerpf(ps[BRUTE_ARM_R].rx, -1.3f, low);
      ps[BRUTE_ARM_L].rz -= 0.9f * roar;
      ps[BRUTE_ARM_R].rz += 0.9f * roar;
      ps[BRUTE_HEAD].rx = lerpf(ps[BRUTE_HEAD].rx, 0.4f, low) - 0.5f * roar;
      break;
    default: {                                         // rises bowed, then throws himself open
      float bow = 1.0f - ease(span(k, 0.4f, 0.62f));
      float open = prior_snap(span(k, 0.45f, 0.68f)) * (1.0f - ease(span(k, 0.82f, 1.0f)));
      ps[PRIOR_ROBE].rx += 0.34f * bow - 0.22f * open;
      ps[PRIOR_TORSO].rx = 0.40f * bow - 0.28f * open;
      ps[PRIOR_HEAD].rx = lerpf(ps[PRIOR_HEAD].rx, 0.5f, bow) - 0.45f * open;
      ps[PRIOR_ARM_L].rz -= 1.0f * open;
      ps[PRIOR_ARM_R].rz += 0.40f * open;
      ps[PRIOR_ARM_L].rx -= 1.7f * open;
      ps[PRIOR_ARM_R].rx -= 1.6f * open;
      b->y += 0.35f * open;
      prior_hang(ps, 0.05f + 0.2f * open, 0.0f, 0.0f);   // the crozier stays upright
      break;
    }
  }
}

// Falling apart; `k` runs 0..1 over the death.
static void death_pose(const Enemy *e, Pose *ps, Body *b, float k)
{
  b->y = 0.0f;
  b->fwd = -0.30f * ease_out(k * 3.0f);
  switch (e->type) {
    case EN_HUSK: {                                    // drops in four ticks, onto its back and side
      float give = ease_out(k / 0.15f), over = span(k, 0.03f, 0.20f);
      over *= over;                                       // falls faster as it goes
      ps[HUSK_LEG_L].rx = -0.95f * give;                  // both knees stay bent
      ps[HUSK_SHIN_L].rx = 1.40f * give;
      ps[HUSK_LEG_R].rx = lerpf(-0.45f * give, -0.55f, over);
      ps[HUSK_SHIN_R].rx = 1.20f * give;
      ps[HUSK_BODY].rx = lerpf(0.45f * give, 0.10f, over);   // folds, then sags flat
      ps[HUSK_BODY].rz = 0.0f;
      ps[HUSK_HEAD].rx = lerpf(0.50f * give, -0.20f, over);
      ps[HUSK_HEAD].rz = 0.45f * over;
      ps[HUSK_ARM_L].rx = lerpf(ps[HUSK_ARM_L].rx, 0.75f, give);    // one pinned under it,
      ps[HUSK_ARM_R].rx = lerpf(ps[HUSK_ARM_R].rx, -0.15f, give);   // one flung out, then
      ps[HUSK_ARM_L].rz = 0.25f * give;
      ps[HUSK_ARM_R].rz = lerpf(0.60f * give, -0.40f, over);        // dropped across it
      ps[HUSK_FOREARM_L].rx = lerpf(ps[HUSK_FOREARM_L].rx, -0.25f, give);
      ps[HUSK_FOREARM_R].rx = lerpf(ps[HUSK_FOREARM_R].rx, -1.25f, over);
      b->pitch = -1.52f * over;
      b->twist = -0.40f * over;
      b->fwd += 0.75f * over;
      b->y = lerpf(-0.28f * give, 0.13f, over) + 0.07f * fm_sinf(span(k, 0.20f, 0.40f) * PI);
      break;
    }
    case EN_SPITTER: {                                 // pops, keels over and slumps: split shell, eyes up
      float give = ease_out(k / 0.22f), lie = ease(span(k, 0.28f, 0.55f));
      b->roll = 1.05f * ease(span(k, 0.0f, 0.28f)) - 0.65f * lie;
      b->y = 0.30f * fm_sinf(span(k, 0.0f, 0.28f) * PI);
      ps[SPIT_BODY].rx = lerpf(-0.45f * give, 0.10f, lie);
      ps[SPIT_BODY].rz = 0.0f;
      ps[SPIT_BODY].oy = -0.19f * give;
      ps[SPIT_BODY].oz = 0.0f;
      ps[SPIT_SNOUT].rx = 0.45f * lie;
      ps[SPIT_SNOUT].oy = -0.06f * lie;
      ps[SPIT_SAC].s = lerpf(1.4f, 0.50f, ease(span(k, 0.15f, 0.60f)));
      ps[SPIT_SPLIT].s = lerpf(0.02f, 1.12f, ease_out(span(k, 0.05f, 0.35f)));
      ps[SPIT_LEG_FL].rz = -0.85f * give + 0.20f * lie;   // splayed flat, no two alike
      ps[SPIT_LEG_FR].rz = 0.90f * give - 0.05f * lie;
      ps[SPIT_LEG_BL].rz = -0.55f * give - 0.10f * lie;
      ps[SPIT_LEG_BR].rz = 0.75f * give - 0.35f * lie;
      ps[SPIT_LEG_FL].ry = 0.35f * lie;
      ps[SPIT_LEG_BR].ry = -0.40f * lie;
      break;
    }
    case EN_BRUTE: {                                   // reels, knees buckle, and over onto his back
      float knees = ease_out(k / 0.25f), over = span(k, 0.15f, 0.65f);
      over *= over;                                       // falls faster as it goes
      float bounce = fm_sinf(span(k, 0.65f, 0.85f) * PI);
      ps[BRUTE_TORSO].rx = lerpf(-0.55f * knees, 0.05f, over);
      ps[BRUTE_TORSO].ry = 0.0f;
      ps[BRUTE_TORSO].rz = 0.20f * knees * (1.0f - over);
      ps[BRUTE_HEAD].rx = lerpf(-0.55f * knees, 0.25f, over) - 0.35f * bounce;
      ps[BRUTE_HEAD].ry = 0.35f * over;
      ps[BRUTE_ARM_L].rx = lerpf(-1.0f * knees, -2.95f, over) + 0.30f * bounce;   // thrown out past his head
      ps[BRUTE_ARM_R].rx = lerpf(-0.6f * knees, -2.65f, over) + 0.25f * bounce;
      ps[BRUTE_ARM_L].rz = -0.70f * knees - 0.20f * over;
      ps[BRUTE_ARM_R].rz = 0.70f * knees + 0.25f * over;
      ps[BRUTE_ARM_L].ry = ps[BRUTE_ARM_R].ry = 0.0f;
      ps[BRUTE_FOREARM_L].rx = lerpf(-0.8f * knees, -0.15f, over);
      ps[BRUTE_FOREARM_R].rx = lerpf(-0.5f * knees, -0.55f, over);
      ps[BRUTE_LEG_L].rx = lerpf(-0.75f * knees, -0.35f, over) - 0.35f * bounce;  // one leg stays cocked
      ps[BRUTE_LEG_R].rx = lerpf(0.45f * knees, -0.05f, over) - 0.20f * bounce;
      b->pitch = -1.45f * over + 0.07f * bounce;
      b->twist = 0.20f * over;
      b->fwd = -0.10f * knees - 0.30f * over;
      b->y = lerpf(-0.24f * knees, 0.15f, over) + 0.07f * bounce;
      break;
    }
    default: {                                         // arms up, to his knees, then on his face
      // The dust, bursts and shake elsewhere are timed to these same fractions.
      float cry = prior_snap(span(k, 0.0f, 0.12f)), knees = span(k, 0.27f, 0.40f);
      knees *= knees;                                  // drops, rather than lowers
      float over = span(k, 0.57f, 0.73f);
      over *= over;
      float jar = fm_sinf(span(k, 0.40f, 0.50f) * PI), thud = fm_sinf(span(k, 0.73f, 0.80f) * PI);
      PriorKey from = {0};
      memcpy(from.ps, ps, sizeof(from.ps));
      PriorKey up = prior_key(&from, -2.75f, -0.95f, -2.70f, 0.95f, -0.3f, -0.3f,
                              -0.38f, 0.0f, -0.18f, 0.0f, -0.50f, 0.0f, 0.34f, -0.10f);
      // On his knees: the waist drops to a third of its height and the skirt trails out behind.
      PriorKey knelt = prior_key(&from, -0.30f, -0.40f, -0.30f, 0.40f, -0.7f, -0.7f,
                                 0.14f, 0.0f, 0.14f, 0.0f, 0.45f, 0.0f, 0.0f, 0.0f);
      PriorKey flat = prior_key(&from, -2.70f, -0.60f, -2.60f, 0.60f, -0.2f, -0.2f,
                                0.12f, 0.0f, 1.42f, 0.25f, -0.35f, 0.4f, 0.05f, -0.40f);
      knelt.ps[PRIOR_ROBE].oy = -0.46f;
      knelt.skirt = 1.12f;
      flat.ps[PRIOR_ROBE].oy = -0.58f;
      flat.skirt = 1.35f;
      up.skirt = 0.12f;
      PriorKey start = up, now;
      start.b.y = 0.25f;
      prior_mix(&now, &from, &start, cry);
      now.skirt = 0.12f * cry;
      if (knees > 0.0f) prior_mix(&now, &up, &knelt, knees);
      now.ps[PRIOR_ROBE].oy -= 0.09f * jar;            // the knees take it: down, and up again
      now.ps[PRIOR_HEAD].rx += 0.30f * jar;
      if (over > 0.0f) prior_mix(&now, &knelt, &flat, over);
      now.ps[PRIOR_ROBE].rx -= 0.16f * thud;
      now.ps[PRIOR_HEAD].rx -= 0.25f * thud;
      memcpy(ps, now.ps, sizeof(now.ps));
      *b = now.b;
      ps[PRIOR_ROBE].rz = fm_sinf(time_s * 30.0f) * 0.06f * (1.0f - knees);
      ps[PRIOR_ORB].s = 1.0f - 0.8f * knees;
      prior_hang(ps, now.skirt, 0.0f, 0.0f);
      if (k > 0.27f) ps[PRIOR_STAFF].s = 0.001f;       // it has left his hand: see prior_crozier
      break;
    }
  }
}

static float lane_len[MAX_ENEMIES];   // how far each aim line runs, held once it locks

// The run of a brute's charge, as enemy.c makes it (ES_CHARGE: 12 m/s for
// BRUTE_CHARGE_TICKS, stopped by a wall that takes away most of a step).
#define CHARGE_SPEED 12.0f
#define CHARGE_TICKS 22

static float charge_run(const World *w, const Enemy *e, int ticks)
{
  const float step = CHARGE_SPEED * TICK_DT;
  V2 at = e->pos;
  for (int i = 0; i < ticks; i++) {
    V2 want = v2_add(at, v2_scale(e->aim, step));
    at = want;
    if (level_resolve_circle(&w->level, &at, enemy_radius(e)) && v2_dist(at, want) > step * 0.5f) break;
  }
  return v2_dist(e->pos, at);
}

// The rules hit whoever is within the brute's reach of where it is, its last
// step included, so the lane runs that far past the end of the run, or to the
// first wall on the way.
static float lane_reach(const World *w, const Enemy *e, float run)
{
  const float reach = enemy_radius(e) + PLAYER_RADIUS + 0.15f;
  float extra = 0.0f;
  while (extra < reach && !level_solid_at(&w->level, v2_add(e->pos, v2_scale(e->aim, run + extra + 0.25f)))) extra += 0.25f;
  return run + fminf(extra, reach);
}

// One lane: both edges, the bar that closes them and chevrons marching the way
// he will go. As wide as the rules' hit: the hero is struck when his centre is
// within this of the brute (enemy.c).
static void charge_lane(const World *w, const Enemy *e, float length, int strength)
{
  if (length < 0.5f) return;
  float yaw = yaw_of(e->aim);
  const float width = 2.0f * (enemy_radius(e) + PLAYER_RADIUS + 0.15f);
  color_t edge = RGBA32(255, 255, 255, strength);
  decal(MESH_STRIP, e->pos, yaw, width, length, edge);
  decal(MESH_LANE_BAR, v2_add(e->pos, v2_scale(e->aim, length)), yaw, width, 1.0f, edge);
  for (float d = 0.9f + fmodf(time_s * 2.4f, 1.3f); d < length - 0.6f; d += 1.3f)
    decal(MESH_CHEVRON, v2_add(e->pos, v2_scale(e->aim, d)), yaw, width * 0.42f, 1.0f,
          RGBA32(255, 104, 66, strength * 3 / 5));
}

// Floor warnings. Each one outlines exactly what will hit (the player is caught
// when the centre of the hero is inside) and fills toward that outline over the
// wind-up, so the moment to dodge can be read off the floor. All are red-orange
// with a pale line in the edge: the colour of danger, and of nothing else.
static void telegraph(const World *w, const Enemy *e)
{
  float *len = &lane_len[e - w->enemies];
  if (e->state != ES_WINDUP) {
    *len = 0.0f;                     // nothing is carried over to the next aim, or the next enemy here
    // The charge hits all the way, so what is left of the lane stays down.
    if (e->state == ES_CHARGE) charge_lane(w, e, lane_reach(w, e, charge_run(w, e, CHARGE_TICKS - e->state_t)), 130);
    return;
  }
  int total = maxi(1, enemy_windup_ticks(e));
  float k = sat((float)(e->state_t + 1) / total);
  bool last = total - e->state_t <= 4;                       // about to strike
  float pulse = 0.5f + 0.5f * fm_sinf(time_s * 26.0f);
  float yaw = yaw_of(e->aim);
  // Quiet until it matters: the rim and the fill both come up over the wind-up,
  // and only the last ticks are at full strength. Figures must read through it.
  int strength = last ? 235 : (int)(120 + 80 * k);
  color_t edge = RGBA32(255, 255, 255, strength);
  color_t fill = RGBA32(214, 40, 14, last ? 96 + (int)(24 * pulse) : (int)(36 + 48 * k));
  int lock = e->attack == ATK_SHOT ? 11 : 13;
  switch (e->attack) {
    case ATK_MELEE: {
      // Reach and arc as tested by the rules (the husk also lunges a little).
      int mesh = e->type == EN_HUSK ? MESH_CONE : e->type == EN_BRUTE ? MESH_CONE_BRUTE : MESH_CONE_CLEAVE;
      float reach = e->type == EN_HUSK ? 1.9f * (e->elite ? 1.2f : 1.0f) + 0.3f + 0.33f + PLAYER_RADIUS
                  : e->type == EN_BRUTE ? 2.7f * (e->elite ? 1.2f : 1.0f) + PLAYER_RADIUS
                  : 4.8f + PLAYER_RADIUS;
      int grow = e->type == EN_HUSK ? MESH_CONE_FILL : e->type == EN_BRUTE ? MESH_CONE_FILL_BRUTE
                                                                           : MESH_CONE_FILL_CLEAVE;
      yaw = yaw_of(e->facing);
      if (e->type == EN_BOSS) fill.a = (uint8_t)(fill.a * 3 / 4);     // a very large sector: keep it lighter
      decal(grow, e->pos, yaw, reach * k, reach * k, fill);
      decal(mesh, e->pos, yaw, reach, reach, edge);
      break;
    }
    case ATK_SHOT: {
      bool locked = e->state_t >= lock;
      // Held from a metre past the hero; the faint band is the width of the hit.
      if (!locked || *len <= 0.0f) *len = clampf(v2_dist(e->pos, w->player.pos) + 1.0f, 2.0f, 7.0f);
      decal(MESH_FILL, e->pos, yaw, 1.5f, *len * k, with_alpha(fill, fill.a * 3 / 4));
      decal(MESH_AIM, e->pos, yaw, locked ? 0.40f : 0.28f, *len, with_alpha(edge, locked ? 225 : strength - 30));
      break;
    }
    case ATK_CHARGE: {
      float length = lane_reach(w, e, charge_run(w, e, CHARGE_TICKS));
      const float width = 2.0f * (enemy_radius(e) + PLAYER_RADIUS + 0.15f);
      // The whole lane from the first tick, darkening as the wind-up completes.
      decal(MESH_LANE_FILL, e->pos, yaw, width, length, RGBA32(192, 24, 8, (int)(40 + 50 * k)));
      charge_lane(w, e, length, strength);
      break;
    }
    case ATK_VOLLEY:
    case ATK_SUMMON: {
      bool summon = e->attack == ATK_SUMMON;
      if (!summon) {                           // bolts will fly out from him: danger, over his teal
        decal(MESH_DISC_WAVE, e->pos, -time_s, 2.8f * k, 2.8f * k, RGBA32(60, 240, 200, (int)(60 + 100 * k)));
        decal(MESH_WARN_RING, e->pos, time_s * 2.0f, 2.8f, 2.8f, RGBA32(255, 255, 255, (int)(110 + 145 * k)));
        break;
      }
      color_t c = RGBA32(190, 90, 255, 255);   // nothing is struck by a summons: his own colour
      decal(MESH_RING, e->pos, time_s * 2.0f, 3.5f, 3.5f, with_alpha(c, (int)(90 + 160 * k)));
      for (int i = 0; i < 3; i++) {            // where the thralls will rise
        float a = 2.094f * i + 0.5f;
        V2 dir = v2(fm_cosf(a), fm_sinf(a));
        V2 at = v2(e->pos.x + dir.x * 3.5f, e->pos.z + dir.z * 3.5f);
        if (level_solid_at(&w->level, at)) at = v2(e->pos.x + dir.x * 1.8f, e->pos.z + dir.z * 1.8f);
        decal(MESH_SPOT, at, 0, 0.5f + 0.6f * k, 0.5f + 0.6f * k, with_alpha(c, (int)(80 + 170 * k)));
      }
      break;
    }
    default:
      break;
  }
}

// One tongue of flame standing on `at`, turned to the camera. `lean` tips it
// toward screen left (negative: right).
static void lick(V3 at, float wide, float high, float lean, bool mirror, color_t c)
{
  Xf m = xf_mul(xf_translate(at.x, at.y, at.z),
                xf_mul(xf_rot_y(PI * 0.25f), xf_mul(xf_rot_z(lean), xf_scale(mirror ? -wide : wide, high, wide))));
  gfx_draw(PASS_ALPHA, MESH_LICK, &m, c);
}

// Fire clinging to a burning enemy: see-through licks around the feet, more of
// them on the big ones, so the body and its pose stay readable.
static void burn_flames(const Enemy *e, V2 pos, float ground, float scale)
{
  bool big = e->type == EN_BOSS || e->type == EN_BRUTE || e->elite;
  float r = enemy_radius(e) * (e->type == EN_BOSS ? 0.8f : 1.0f);
  int licks = big ? 3 : 1;
  float fade = sat(e->burn_t / 20.0f);                       // gutters as the burn runs out
  if (e->type == EN_BOSS) fade *= 0.6f;                      // his robe keeps its own colour
  floor_mark(MESH_SPOT, pos, ground, 0, r * 1.7f, r * 1.7f, RGBA32(255, 110, 25, (int)(100 * fade)));
  for (int i = 0; i < licks; i++) {
    static const float size[3] = {1.25f, 0.7f, 0.95f};
    float a = big ? time_s * 1.7f + i * 2.094f : 0.785f + fm_sinf(time_s * 3.0f) * 0.9f;
    float flick = 1.0f + 0.25f * fm_sinf(time_s * 23.0f + i * 2.4f);
    float v = (big ? size[i] : 0.95f + 0.3f * fm_sinf(time_s * 5.0f)) * scale;
    float lean = -0.3f * (fm_sinf(a) - fm_cosf(a)) * 0.707f;   // outward, as seen on screen
    lick(v3(pos.x + fm_sinf(a) * r, ground + 0.08f, pos.z + fm_cosf(a) * r), 0.6f * v, 0.72f * v * flick, lean, i & 1,
         RGBA32(255, 255, 255, (int)(180 * fade)));
  }
}

// Where an enemy is drawn, which is not always where the rules have it: a
// figure standing in the fallen hero steps aside so he can be seen, and a corpse
// slides off the living hero. Its shadow, flames and wake go with it.
static V2 enemy_drawn_at(const World *w, const Enemy *e)
{
  if (w->player.state == PS_DEAD && enemy_alive(e)) {
    V2 f = w->player.facing, rel = v2_sub(e->pos, w->player.pos);
    V2 off = v2_sub(rel, v2_scale(f, clampf(v2_dot(rel, f), -1.3f, 0.6f)));   // from the body's length
    if (v2_len(off) < enemy_radius(e) + 0.6f)
      return v2_add(e->pos, v2_scale(v2_norm_or(off, v2_perp(f)), 0.9f * ease(dead_ticks / 10.0f)));
  }
  if (e->state == ES_DYING && e->type != EN_BOSS) return v2_add(e->pos, foe_aside[e - w->enemies]);
  return e->pos;
}

V2 scene_enemy_at(const World *w, const Enemy *e)
{
  return enemy_drawn_at(w, e);
}

static void draw_enemy(const World *w, const Enemy *e)
{
  if (e->state == ES_NONE) return;
  float scale = enemy_scale(e);
  if (e->type == EN_BOSS && enemy_alive(e) && levelmesh_visible(e->pos, 3.0f))   // his corpse-light spills on the floor
    gfx_light(v3(e->pos.x, 2.6f * scale, e->pos.z), e->phase ? RGBA32(60, 170, 150, 255) : RGBA32(36, 120, 105, 255), 7.5f);
  // The figure is culled by the view itself, as a box that takes in its width
  // (crozier and all) and its height. Its warnings reach much further.
  float wide = enemy_radius(e) * scale * 1.5f;
  if (e->type == EN_BOSS) wide = maxf(wide, e->state == ES_DYING ? 3.6f : 2.0f);
  float tall = scene_enemy_head(e).y + 0.6f;
  int16_t lo[3] = {(int16_t)((e->pos.x - wide) * WORLD_SCALE), (int16_t)(-0.5f * WORLD_SCALE),
                   (int16_t)((e->pos.z - wide) * WORLD_SCALE)};
  int16_t hi[3] = {(int16_t)((e->pos.x + wide) * WORLD_SCALE), (int16_t)(tall * WORLD_SCALE),
                   (int16_t)((e->pos.z + wide) * WORLD_SCALE)};
  if (!gfx_box_visible(lo, hi)) {
    if (levelmesh_visible(e->pos, 5.0f)) telegraph(w, e);          // about 11 m from the focus
    return;
  }
  foes_drawn++;
  int slot = (int)(e - w->enemies);
  float wade = foe_wade[slot];
  float ground = on_water(w, e->pos) ? POOL_Y : 0.0f;
  float y = 0.0f, squash = 1.0f, spread = 1.0f, born = 1.0f, dying = 0.0f;
  int struck = (int)mini((int)(w->tick - foe_hit_tick[slot]), 1000);
  float slam_age = (float)mini((int)(w->tick - slam_tick), 1000);
  V2 at = enemy_drawn_at(w, e);
  color_t tint = enemy_tint(e);
  int spawn_ticks = e->type == EN_BOSS ? 60 : 20;
  int dying_ticks = e->type == EN_BOSS ? 60 : 20;

  if (e->state == ES_SPAWN) {
    born = sat((float)e->state_t / spawn_ticks);
    float k = ease(born);
    static const float depth[EN_TYPE_COUNT] = {1.9f, 1.3f, 2.8f, 4.0f};
    y = -depth[e->type] * scale * (1.0f - k);
    tint = RGBA32(20, 30, 30, (int)(76 * (1.0f - k)));
    floor_mark(MESH_RING_S, e->pos, ground, time_s * 3.0f, enemy_radius(e) + 0.4f, enemy_radius(e) + 0.4f,
               RGBA32(120, 255, 220, (int)(220 * (1.0f - k))));
  } else if (e->state == ES_DYING) {
    dying = sat((float)e->state_t / dying_ticks);
    float gone = span(dying, 0.75f, 1.0f);             // the body settles into the floor at the end
    squash = 1.0f - 0.35f * gone;
    y = -(e->type == EN_BOSS ? 0.0f : 0.40f) * gone * scale;
    if (e->type == EN_SPITTER) {                       // the sac lets go: lower and wider
      float slack = ease(span(dying, 0.20f, 0.50f));
      squash *= 1.0f - 0.28f * slack;
      spread = 1.0f + 0.14f * slack;
    }
    if (e->type == EN_BOSS) {                          // onto his knees, forward, and only then under
      float under = span(dying, 0.80f, 1.0f);
      squash = 1.0f - 0.10f * fm_sinf(span(dying, 0.73f, 0.80f) * PI);   // only as he hits the floor
      y = fm_sinf(time_s * 50.0f) * 0.04f * (1.0f - span(dying, 0.40f, 0.57f)) - under * under * 1.3f * scale;
    }
  }

  Pose ps[16];
  Body b = {0};
  const RigPart *rig;
  int parts;
  // The rules' clock stops when the hero falls, which would hold his killer in
  // mid-lunge across the body for the whole of that screen. After a moment the
  // living straighten up. A copy is posed: the rules' enemy is not touched.
  Enemy stood;
  const Enemy *shown = e;
  if (w->player.state == PS_DEAD && dead_ticks > 8 && enemy_alive(e) && e->state != ES_SPAWN) {
    stood = *e;
    stood.state = ES_CHASE;
    stood.state_t = 0;
    shown = &stood;
  }
  switch (e->type) {
    case EN_HUSK: rig = RIG_HUSK; parts = HUSK_PARTS; poses_clear(ps, parts); husk_pose(shown, ps, &b); break;
    case EN_SPITTER: rig = RIG_SPIT; parts = SPIT_PARTS; poses_clear(ps, parts); spitter_pose(shown, ps, &b); break;
    case EN_BRUTE: rig = RIG_BRUTE; parts = BRUTE_PARTS; poses_clear(ps, parts); brute_pose(shown, ps, &b); break;
    default: rig = RIG_PRIOR; parts = PRIOR_PARTS; poses_clear(ps, parts); prior_pose(shown, ps, &b, slam_age); break;
  }
  if (e->state == ES_SPAWN) spawn_pose(e, ps, &b, born);
  else if (e->state == ES_DYING) death_pose(e, ps, &b, dying);
  else {
    flinch_pose(shown, ps, &b, struck);
    bool jolted = struck < 2 && e->type != EN_BOSS;
    bool halted = e->type == EN_BRUTE && shown->attack == ATK_CHARGE && shown->state_t < 3 &&
                  (shown->state == ES_RECOVER || shown->state == ES_STUNNED);
    bool burst = e->type == EN_BOSS && shown->attack == ATK_SLAM && slam_age < 3.0f;
    bool lunged = e->type == EN_HUSK && shown->state == ES_ATTACK && shown->state_t >= 1;
    if (jolted || halted || burst) squash = 0.85f;       // the weight of it, for a couple of ticks
    if (lunged) squash = 0.85f;
    if (jolted || lunged) spread = 1.1f;
  }

  Xf root = xf_translate(at.x, y + wade + b.y * scale, at.z);
  root = xf_mul(root, xf_rot_y(yaw_of(e->facing)));
  if (squash != 1.0f) root = xf_mul(root, xf_scale(spread, squash, spread));   // toward the floor, however it lies
  if (b.fwd != 0.0f) root = xf_mul(root, xf_translate(0, 0, b.fwd * scale));
  if (b.pitch != 0.0f) root = xf_mul(root, xf_rot_x(b.pitch));
  if (b.twist != 0.0f) root = xf_mul(root, xf_rot_y(b.twist));
  if (b.roll != 0.0f) {                                // about the body's middle, not the floor
    root = xf_mul(root, xf_translate(0, 0.45f * scale, 0));
    root = xf_mul(root, xf_rot_z(b.roll));
    root = xf_mul(root, xf_translate(0, -0.45f * scale, 0));
  }
  root = xf_mul(root, xf_scale(scale, scale, scale));
  rig_draw(rig, parts, &root, ps, tint);
  if (e->type == EN_BOSS && e->state == ES_DYING) prior_crozier(&root, dying, tint);

  if (e->state == ES_DYING && (e->type == EN_HUSK || e->type == EN_BRUTE))
    corpse_shadow(&root, at, ground, enemy_radius(e) * 1.05f);
  else if (e->state != ES_SPAWN)
    body_shadow(at, ground, enemy_radius(e) * (e->type == EN_BOSS ? 0.80f : 1.05f), e->type == EN_BOSS);
  if (e->elite && enemy_alive(e)) {
    float r = enemy_radius(e) + 0.45f + fm_sinf(time_s * 4.0f) * 0.06f;
    floor_mark(MESH_RING_S, at, ground, -time_s, r, r, RGBA32(190, 170, 255, 190));   // the elite mark
  }
  if (e->burn_t > 0 && enemy_alive(e)) burn_flames(e, at, ground, scale);
  telegraph(w, e);
}

// ---- Props, pickups, projectiles ---------------------------------------------------

// A soft disc turned to face the camera: the bloom around a flame.
static void glow(V3 at, float radius, color_t c)
{
  Xf m = xf_mul(xf_translate(at.x, at.y, at.z),
                xf_mul(xf_rot_y(PI * 0.25f), xf_mul(xf_rot_x(0.733f), xf_scale(radius, 1, radius))));
  gfx_draw(PASS_ALPHA, MESH_DISC_SOFT, &m, c);
}

// How far a mesh drawn at `scale` reaches from its own origin, in metres.
static float mesh_reach(int mesh, float scale)
{
  return MESH_DEFS[mesh].radius * scale / 64.0f;
}

static void draw_torches(void)
{
  int n = levelmesh_torch_count();
  for (int i = 0; i < n; i++) {
    const Torch *t = levelmesh_torch(i);
    if (!t->has_sconce && !t->brazier) continue;
    if (!levelmesh_visible(v2(t->pos.x, t->pos.z), 2.5f)) continue;
    // Then the view itself, around everything drawn here at its largest: the
    // halo (its centre up to 0.35 above, 1.1 wide at a flicker of 1.22), the
    // bracket set 0.28 back, and a brazier's flames at up to 3.4 times their size.
    float reach = t->has_sconce ? maxf(1.4f, mesh_reach(MESH_SCONCE, 1.0f) + 0.28f)
                                : maxf(1.7f, mesh_reach(MESH_FLAME, 3.4f) + 0.3f);
    if (!gfx_sphere_visible(t->pos, maxf(reach, mesh_reach(MESH_FLAME, 1.22f)))) continue;
    float flick = 1.0f + 0.14f * fm_sinf(time_s * 17.0f + i * 1.7f) + 0.08f * fm_sinf(time_s * 31.0f + i);
    bool corpse_light = t->g > t->r;                      // the Prior's fires burn teal
    color_t tint = corpse_light ? RGBA32(60, 255, 210, 190) : NO_TINT;
    color_t halo = corpse_light ? RGBA32(70, 255, 215, 60) : RGBA32(255, 150, 50, 66);
    halo.a = (uint8_t)(halo.a * flick);
    if (t->has_sconce) {
      Xf base = xf_mul(xf_translate(t->pos.x, t->pos.y, t->pos.z), xf_rot_y(t->yaw));
      Xf sconce = xf_mul(base, xf_translate(0, 0, -0.28f));
      gfx_draw(PASS_LIT, MESH_SCONCE, &sconce, NO_TINT);
      Xf flame = xf_mul(base, xf_scale(1.0f, 1.0f * flick, 1.0f));
      gfx_draw(PASS_GLOW, MESH_FLAME, &flame, tint);
      glow(v3(t->pos.x, t->pos.y + 0.22f, t->pos.z), 0.95f * flick, halo);
    } else {
      Xf fire = xf_mul(xf_translate(t->pos.x, t->pos.y - 0.24f, t->pos.z),
                       xf_mul(xf_rot_y(time_s * 0.7f + i), xf_scale(2.5f, 2.0f * flick, 2.5f)));
      gfx_draw(PASS_GLOW, MESH_FLAME, &fire, tint);
      Xf lick = xf_mul(xf_translate(t->pos.x + 0.12f, t->pos.y - 0.24f, t->pos.z - 0.08f),
                       xf_mul(xf_rot_y(-time_s * 1.1f), xf_scale(1.5f, 2.6f / flick, 1.5f)));
      gfx_draw(PASS_GLOW, MESH_FLAME, &lick, tint);
      glow(v3(t->pos.x, t->pos.y + 0.35f, t->pos.z), 1.1f * flick, halo);
    }
  }
}

// Furniture placed by the level builder; it carries the light of where it stands.
static void draw_props(void)
{
  int n = levelmesh_prop_count();
  for (int i = 0; i < n; i++) {
    const LevelProp *p = levelmesh_prop(i);
    if (!levelmesh_visible(v2(p->pos.x, p->pos.z), 2.5f)) continue;
    // Candles also carry a halo, 0.5 above them and up to 0.6 wide.
    float reach = mesh_reach(p->mesh, p->scale);
    if (p->mesh == MESH_CANDLES) reach = maxf(maxf(reach, mesh_reach(MESH_CANDLE_FLAMES, p->scale)), 1.1f);
    if (!gfx_sphere_visible(p->pos, reach)) continue;
    Xf m = xf_mul(xf_translate(p->pos.x, p->pos.y, p->pos.z),
                  xf_mul(xf_rot_y(p->yaw), xf_scale(p->scale, p->scale, p->scale)));
    gfx_draw(PASS_LIT, p->mesh, &m, RGBA32(0, 0, 0, p->shade));
    if (p->mesh == MESH_CANDLES) {
      float flick = 1.0f + 0.2f * fm_sinf(time_s * 19.0f + i * 2.3f);
      Xf f = xf_mul(m, xf_scale(1.0f, 1.0f, 1.0f));
      gfx_draw(PASS_GLOW, MESH_CANDLE_FLAMES, &f, NO_TINT);
      glow(v3(p->pos.x, p->pos.y + 0.5f, p->pos.z), 0.5f * flick, RGBA32(255, 170, 70, 50));
    }
  }
}

static void draw_doors(const World *w)
{
  const Level *L = &w->level;
  for (int i = 0; i < L->door_count; i++) {
    const Door *d = &L->doors[i];
    if (door_closed[i] <= 0.01f) continue;
    bool along_x = d->x1 > d->x0;
    // A gate on a room's +X or +Z side stands between the camera and that room:
    // it is a chained bar at knee height between two posts, and the hero stays in view.
    V2 inner = level_tile_center(d->x0 - (along_x ? 0 : 1), d->z0 - (along_x ? 1 : 0));
    bool low = level_room_at(L, inner, 0.0f) >= 0;
    float turn = along_x ? 0.0f : PI * 0.5f;
    // The low gate is sunk no further than it is tall, so its bar shows early in the rise.
    float y = -(1.0f - ease(door_closed[i])) * (low ? 1.55f : 2.5f);
    for (int z = d->z0; z <= d->z1; z++) {
      for (int x = d->x0; x <= d->x1; x++) {
        V2 c = level_tile_center(x, z);
        if (!levelmesh_visible(c, 3.0f)) continue;
        Xf m = xf_mul(xf_translate(c.x, y, c.z), xf_rot_y(turn));
        gfx_draw(PASS_LIT, low ? MESH_GATE_LOW : MESH_GATE, &m, NO_TINT);
        if (!low) continue;
        // A post at each end of the whole doorway, just inside the piers.
        for (int end = 0; end < 2; end++) {
          if (end == 0 ? (x != d->x0 || z != d->z0) : (x != d->x1 || z != d->z1)) continue;
          float s = (end ? 1.0f : -1.0f) * (TILE_SIZE * 0.5f - 0.15f);
          Xf pm = xf_translate(c.x + (along_x ? s : 0.0f), y, c.z + (along_x ? 0.0f : s));
          gfx_draw(PASS_LIT, MESH_GATE_POST, &pm, NO_TINT);
        }
      }
    }
  }
}

static void draw_chest(const World *w)
{
  V2 c = w->level.chest_pos;
  if (!levelmesh_visible(c, 3.0f)) return;
  color_t tint = w->chest_state == CHEST_LOCKED ? RGBA32(10, 10, 20, 70) : NO_TINT;
  // Turned a little off the camera axis, so one end shows and it reads as a box.
  Xf base = xf_mul(xf_translate(c.x, 0, c.z), xf_mul(xf_rot_y(PI * 0.12f), xf_scale(1.25f, 1.25f, 1.25f)));
  gfx_draw(PASS_LIT, MESH_CHEST, &base, tint);
  Xf lid = xf_mul(base, xf_mul(xf_translate(0, 0.46f, -0.36f), xf_rot_x(-1.9f * ease(chest_open))));
  gfx_draw(PASS_LIT, MESH_CHEST_LID, &lid, tint);
  shadow(c, 0.95f);
  if (w->chest_state == CHEST_CLOSED) {
    float pulse = 0.6f + 0.4f * fm_sinf(time_s * 4.0f);
    decal(MESH_RING_S, c, time_s, 1.3f, 1.3f, RGBA32(255, 200, 80, (int)(220 * pulse)));
    Xf beam = xf_mul(xf_translate(c.x, 0.6f, c.z), xf_scale(0.5f, 4.0f, 0.5f));
    gfx_draw(PASS_ALPHA, MESH_BEAM, &beam, RGBA32(255, 200, 80, (int)(150 * pulse)));
  }
}

static void draw_exit(const World *w)
{
  if (!w->exit_active) return;
  V2 c = w->exit_pos;
  float charge = sat(w->exit_charge / 45.0f);
  float pulse = 0.7f + 0.3f * fm_sinf(time_s * 5.0f);
  decal(MESH_DISC_SOFT, c, 0, 2.3f, 2.3f, RGBA32(40, 220, 200, (int)(150 + 90 * charge)));
  decal(MESH_DISC, c, -time_s, 1.5f, 1.5f, RGBA32(60, 235, 215, (int)(100 + 120 * charge)));
  decal(MESH_RING, c, time_s * 1.5f, 1.5f, 1.5f, RGBA32(150, 255, 240, (int)(255 * pulse)));
  if (charge > 0.0f)               // the closing ring is clear until the hero stands on the exit
    decal(MESH_RING_S, c, -time_s * 2.5f, 1.5f * (1.0f - charge) + 0.1f, 1.5f * (1.0f - charge) + 0.1f,
          RGBA32(255, 255, 255, (int)(230 * charge)));
  Xf beam = xf_mul(xf_translate(c.x, 0, c.z), xf_mul(xf_rot_y(time_s), xf_scale(1.2f, 5.0f + 3.0f * charge, 1.2f)));
  gfx_draw(PASS_ALPHA, MESH_BEAM, &beam, RGBA32(80, 255, 230, (int)(90 + 100 * charge)));
  gfx_light(v3(c.x, 1.0f, c.z), RGBA32(30, 120, 105, 255), 7.0f);
}

static void halo_at(V3 at, float radius, color_t c);

static void draw_drops(const World *w)
{
  for (int i = 0; i < MAX_DROPS; i++) {
    const Drop *d = &w->drops[i];
    if (!d->active || !levelmesh_visible(d->pos, 2.0f)) continue;
    float pop = sat(d->age / 8.0f);
    float hop = fm_sinf(pop * PI) * 0.9f;
    float bob = 0.32f + fm_sinf(time_s * 3.0f + i) * 0.08f + hop;
    float spin = time_s * 2.2f + i;
    Xf m = xf_mul(xf_translate(d->pos.x, bob, d->pos.z), xf_mul(xf_rot_y(spin), xf_scale(pop, pop, pop)));
    shadow(d->pos, d->kind == DROP_ITEM ? 0.55f : 0.3f);
    if (d->kind == DROP_ORB) {
      gfx_draw(PASS_GLOW, MESH_ORB, &m, NO_TINT);
      halo_at(v3(d->pos.x, bob, d->pos.z), 0.42f * pop, RGBA32(255, 70, 60, 120));
      decal(MESH_SPOT, d->pos, 0, 0.7f, 0.7f, RGBA32(255, 40, 50, 110));
    } else if (d->kind == DROP_FLASK) {
      gfx_draw(PASS_LIT, MESH_FLASK, &m, NO_TINT);
      decal(MESH_RING_S, d->pos, spin, 0.5f, 0.5f, RGBA32(255, 90, 100, 160));
    } else {
      color_t rc = scene_rarity_color(d->item.rarity);
      int mesh = d->item.slot == SLOT_WEAPON ? MESH_ITEM_WEAPON
               : d->item.slot == SLOT_ARMOR ? MESH_ITEM_ARMOR : MESH_ITEM_CHARM;
      // Loot does not spin: it rocks about a pose that faces the camera, so its
      // outline never collapses edge-on. Only the higher tiers tint the metal.
      float rock = fm_sinf(time_s * 1.8f + i);
      float roll = d->item.slot == SLOT_WEAPON ? 0.75f : 0.0f;
      Xf face = xf_mul(xf_translate(d->pos.x, bob + 0.2f, d->pos.z), xf_rot_y(PI * 0.25f + rock * 0.4f));
      face = xf_mul(face, xf_mul(xf_rot_x(-0.6f), xf_rot_z(roll + rock * 0.08f)));
      face = xf_mul(face, xf_scale(pop, pop, pop));
      bool special = d->item.rarity >= RARITY_MAGIC;
      gfx_draw(PASS_LIT, mesh, &face, with_alpha(rc, special ? 100 : 0));
      decal(MESH_RING_S, d->pos, -spin, 0.6f, 0.6f, with_alpha(rc, special ? 200 : 100));
      if (special) {
        decal(MESH_DISC_SOFT, d->pos, 0, 0.8f, 0.8f, with_alpha(rc, 80));
        float h = d->item.rarity == RARITY_MAGIC ? 1.6f : d->item.rarity == RARITY_RARE ? 2.8f : 4.5f;
        float wd = d->item.rarity == RARITY_LEGENDARY ? 0.55f : 0.32f;
        Xf beam = xf_mul(xf_translate(d->pos.x, 0.05f, d->pos.z), xf_scale(wd, h * pop, wd));
        gfx_draw(PASS_ALPHA, MESH_BEAM, &beam, with_alpha(rc, 170 + (int)(50 * fm_sinf(time_s * 6.0f + i))));
      }
    }
  }
}

// The light a flying bolt throws on the floor, drawn out behind it.
static void trail(V2 pos, float yaw, float width, float length, color_t c)
{
  float back = length * 0.45f;
  V2 at = v2(pos.x - fm_sinf(yaw) * back, pos.z - fm_cosf(yaw) * back);
  decal(MESH_SPOT, at, yaw, width, length, c);
}

// A bolt's halo: a cheap soft disc facing the camera.
static void halo_at(V3 at, float radius, color_t c)
{
  Xf m = xf_mul(xf_translate(at.x, at.y, at.z),
                xf_mul(xf_rot_y(PI * 0.25f), xf_mul(xf_rot_x(0.733f), xf_scale(radius, 1, radius))));
  gfx_draw(PASS_ALPHA, MESH_SPOT, &m, c);
}

static void draw_projectiles(const World *w)
{
  int lit = 0, halos = 0, trails = 0;
  for (int i = 0; i < MAX_PROJECTILES; i++) {
    const Projectile *p = &w->projs[i];
    if (!p->active || !levelmesh_visible(p->pos, 2.0f)) continue;
    float yaw = yaw_of(p->vel);
    Xf at = xf_mul(xf_translate(p->pos.x, 1.0f, p->pos.z), xf_rot_y(yaw));
    bool floor_light = trails < 8;       // a volley can put 28 bolts in the air: light the floor under a few
    V3 core = v3(p->pos.x, 1.0f, p->pos.z);
    switch (p->kind) {
      case PK_SPIT: {
        // A round glob turned to the camera, its tail along the flight as the
        // screen shows it (as for the Prior's bolts below).
        float heading = atan2f(p->vel.x - p->vel.z, (p->vel.x + p->vel.z) * 0.669f);
        float throb = 1.0f + 0.14f * fm_sinf(time_s * 23.0f + i * 2.4f);
        Xf m = xf_mul(xf_translate(p->pos.x, 1.0f, p->pos.z),
                      xf_mul(xf_rot_y(PI * 0.25f), xf_mul(xf_rot_x(0.733f),
                             xf_mul(xf_rot_y(heading), xf_scale(throb, 1, throb)))));
        gfx_draw(PASS_ALPHA, MESH_GLOB, &m, RGBA32(255, 255, 255, 255));
        if (halos++ < 8) halo_at(core, 0.55f, RGBA32(190, 255, 60, 110));
        if (floor_light) { trail(p->pos, yaw, 0.4f, 0.8f, RGBA32(190, 255, 60, 150)); trails++; }
        break;
      }
      case PK_BOSS: {
        // Face the camera, then turn the tail to lie along the flight as seen
        // on screen (0.669 is the floor's foreshortening at this elevation).
        float heading = atan2f(p->vel.x - p->vel.z, (p->vel.x + p->vel.z) * 0.669f);
        float throb = 1.0f + 0.12f * fm_sinf(time_s * 19.0f + i * 2.4f);
        Xf m = xf_mul(xf_translate(p->pos.x, 1.0f, p->pos.z),
                      xf_mul(xf_rot_y(PI * 0.25f), xf_mul(xf_rot_x(0.733f),
                             xf_mul(xf_rot_y(heading), xf_scale(throb, 1, throb)))));
        // Small and faint as it leaves him, so a fresh ring of bolts does not bury him.
        float out = sat((p->age + 1) / 4.0f);
        m = xf_mul(m, xf_scale(0.4f + 0.6f * out, 1, 0.4f + 0.6f * out));
        gfx_draw(PASS_ALPHA, MESH_BOLT, &m, RGBA32(255, 255, 255, (int)(90 + 165 * out)));
        if (floor_light && out >= 1.0f) { trail(p->pos, yaw, 0.4f, 0.8f, RGBA32(50, 240, 210, 150)); trails++; }
        break;
      }
      case PK_LANCE: {
        Xf m = xf_mul(at, xf_scale(1.3f, 1.3f, 1.5f));
        gfx_draw(PASS_GLOW, MESH_LANCE, &m, NO_TINT);
        if (halos++ < 8) halo_at(core, 0.90f, RGBA32(255, 160, 50, 170));
        trail(p->pos, yaw, 0.55f, 1.6f, RGBA32(255, 150, 40, 220));
        if (lit++ < 1) gfx_light(core, RGBA32(150, 80, 30, 255), 6.0f);
        break;
      }
      default: {   // PK_WAVE
        Xf m = xf_mul(at, xf_scale(1.5f, 1.7f, 1.5f));
        m.t.y = 0.05f;
        gfx_draw(PASS_ALPHA, MESH_WAVE, &m, RGBA32(255, 255, 255, 230));
        trail(p->pos, yaw, 1.4f, 1.8f, RGBA32(255, 120, 30, 200));
        if (lit++ < 1) gfx_light(core, RGBA32(160, 80, 30, 255), 7.0f);
        break;
      }
    }
  }
}

static void draw_hazards(const World *w)
{
  for (int i = 0; i < MAX_HAZARDS; i++) {
    const Hazard *h = &w->hazards[i];
    if (!h->active) continue;
    if (h->kind == HZ_SLAM) {
      if (h->t >= h->fuse) continue;               // it has burst: the shockwave takes over
      float k = sat((float)h->t / (float)maxi(1, h->fuse));
      bool urgent = h->fuse - h->t <= 6;
      int flash = !urgent ? 200 : (h->t & 1) == 0 ? 255 : 150;
      float r = h->radius + 0.2f;                  // the rules catch the hero this far out
      decal(MESH_DISC, h->pos, 0, r * k, r * k, RGBA32(224, 40, 14, (int)(100 + 110 * k)));
      decal(MESH_WARN_RING, h->pos, time_s, r, r, RGBA32(255, 255, 255, flash));
    } else {
      float flick = 0.8f + 0.2f * fm_sinf(time_s * 19.0f + i * 2.1f);
      float fade = sat((h->fuse - h->t) / 12.0f);
      decal(MESH_DISC_SOFT, h->pos, 0, h->radius * 1.3f, h->radius * 1.3f,
            RGBA32(255, 110, 20, (int)(210 * flick * fade)));
      float v = 0.7f + 0.15f * (i % 5);
      lick(v3(h->pos.x, 0.0f, h->pos.z), 1.1f * v * fade, 1.2f * v * flick * fade, 0.2f * fm_sinf(time_s * 4.0f + i),
           i & 1, RGBA32(255, 255, 255, (int)(210 * fade)));
    }
  }
}

// The wake of whoever stands in the brine: two broken arcs of foam at the
// flanks and behind. Never a full ring, which the floor uses for other things.
static void draw_wakes(const World *w)
{
  for (int i = -1; i < MAX_ENEMIES; i++) {
    const Enemy *e = i < 0 ? NULL : &w->enemies[i];
    if (e && !enemy_alive(e)) continue;
    V2 at = e ? e->pos : w->player.pos;
    if (!on_water(w, at) || !levelmesh_visible(at, 1.0f)) continue;
    if (e) at = enemy_drawn_at(w, e);                  // the foam goes where the figure is drawn
    float pulse = fm_sinf(time_s * 2.4f + i * 1.9f);
    float r = (e ? maxf(0.5f, enemy_radius(e) + 0.15f) : 0.5f) * (1.28f + 0.09f * pulse);
    floor_mark(MESH_WAKE, at, POOL_Y, yaw_of(e ? e->facing : w->player.facing) + 0.12f * pulse, r, r,
               RGBA32(0x8a, 0xb8, 0xc0, (int)(135 + 25 * pulse)));
  }
}

// ---- Entry points -------------------------------------------------------------------

void scene_reset(const World *w)
{
  levelmesh_build(&w->level);
  memset(door_closed, 0, sizeof(door_closed));
  chest_open = w->chest_state == CHEST_OPEN ? 1.0f : 0.0f;
  walk_blend = 0.0f;
  dead_ticks = 0;
  hero_was = PS_FREE;
  hero_was_t = 0;
  swing_chained = false;
  hero_wade = 0.0f;
  memset(foe_wade, 0, sizeof(foe_wade));
  hero_yaw = yaw_of(w->player.facing);
  hurt_age = 1000;
  hurt_was = 0;
  slam_tick = (uint32_t)-1000;
  for (int i = 0; i < MAX_ENEMIES; i++) foe_hit_tick[i] = (uint32_t)-1000;
  memset(foe_flash, 0, sizeof(foe_flash));
}

// How far to slide a lesser enemy's corpse sideways so that it does not lie
// through the hero. A husk or a brute falls on its back, stretching away behind
// its feet. A spitter slumps where it is, small enough for him to hide it
// outright, so it also keeps out of the strip just up-screen of him.
static V2 corpse_clearance(const Enemy *e, V2 hero)
{
  if (e->type == EN_BOSS) return v2(0, 0);
  float size = enemy_scale(e);
  float ahead = (e->type == EN_HUSK ? 0.45f : e->type == EN_BRUTE ? -0.40f : -0.30f) * size;   // where the feet end up
  float length = (e->type == EN_HUSK ? 1.45f : e->type == EN_BRUTE ? 2.10f : 0.0f) * size;
  float half = enemy_radius(e) * size + 0.35f;
  V2 f = v2_norm_or(e->facing, v2(0, 1));
  if (e->type == EN_SPITTER) {
    V2 up = v2(-0.707f, -0.707f), from = v2_sub(v2_add(e->pos, v2_scale(f, ahead)), hero);
    V2 out = v2_sub(from, v2_scale(up, clampf(v2_dot(from, up), 0.0f, 1.5f)));
    float d = v2_len(out), keep = enemy_radius(e) + 0.85f;
    return d >= keep ? v2(0, 0) : v2_scale(v2_norm_or(out, v2_perp(up)), keep - d);
  }
  V2 rel = v2_sub(hero, v2_add(e->pos, v2_scale(f, ahead)));
  V2 off = v2_sub(rel, v2_scale(f, clampf(v2_dot(rel, f), -length, 0.0f)));   // hero from the body's length
  float gap = v2_len(off);
  if (gap >= half) return v2(0, 0);
  return v2_scale(v2_norm_or(off, v2_perp(f)), gap - half);
}

void scene_tick(const World *w)
{
  const Level *L = &w->level;
  for (int i = 0; i < L->door_count; i++) {
    float target = L->doors[i].closed ? 1.0f : 0.0f;
    door_closed[i] += clampf(target - door_closed[i], -0.07f, 0.12f);
  }
  float lid = w->chest_state == CHEST_OPEN ? 1.0f : 0.0f;
  chest_open += clampf(lid - chest_open, -0.1f, 0.06f);
  bool walking = w->player.moving && w->player.state == PS_FREE;
  walk_blend += clampf((walking ? 1.0f : 0.0f) - walk_blend, -0.2f, 0.25f);
  dead_ticks = w->player.state == PS_DEAD ? dead_ticks + 1 : 0;
  // A new swing (its clock starts over) is chained only if he was still in one.
  const Player *p = &w->player;
  if (p->state == PS_ATTACK && (hero_was != PS_ATTACK || p->state_t < hero_was_t))
    swing_chained = hero_was == PS_ATTACK;
  // The rules freeze his clock on a blow; count those ticks, so a move can keep going through them.
  if (p->state != hero_was || p->state_t < hero_was_t) hero_held = 0;
  else if (p->state_t == hero_was_t) {
    int wu, ac, rc;
    player_attack_timing(p, &wu, &ac, &rc);
    if (p->state_t >= (p->state == PS_SWEEP ? 5 : wu + 1)) hero_held = mini(hero_held + 1, 60);
  }
  hero_was = p->state;
  hero_was_t = p->state_t;
  // A blow of his own or a lance snaps the facing; otherwise he turns at most 60 degrees a tick.
  float want = yaw_of(p->state == PS_DODGE ? p->dodge_dir : p->facing);
  float turn = fmodf(want - hero_yaw + 3.0f * PI, 2.0f * PI) - PI;
  bool snap = p->state == PS_ATTACK || p->state == PS_SWEEP || p->state == PS_LANCE;
  // Wrapped, or a few laps one way would leave it more than a turn from `want` and spin him round.
  hero_yaw = snap ? want : remainderf(hero_yaw + clampf(turn, -PI / 3.0f, PI / 3.0f), 2.0f * PI);
  hurt_age = p->hurt_flash > hurt_was ? 0 : mini(hurt_age + 1, 1000);
  hurt_was = p->hurt_flash;
  for (int i = 0; i < w->event_count; i++)
    if (w->events[i].type == EV_SLAM) slam_tick = w->tick;
  for (int i = 0; i < MAX_ENEMIES; i++) {
    const Enemy *e = &w->enemies[i];
    if (e->state == ES_SPAWN) foe_hit_tick[i] = (uint32_t)-1000;
    else if (e->hit_flash > foe_flash[i]) foe_hit_tick[i] = w->tick;
    foe_flash[i] = e->hit_flash;
    V2 clear = e->state == ES_DYING ? corpse_clearance(e, p->pos) : v2(0, 0);
    if (level_solid_at(L, v2_add(e->pos, clear))) clear = v2_scale(clear, 0.4f);   // not into a wall
    if (e->state == ES_DYING && p->state != PS_DEAD) {     // eased, so it never pops as he walks by
      V2 step = v2_sub(clear, foe_aside[i]);
      float len = v2_len(step);
      foe_aside[i] = v2_add(foe_aside[i], len > 0.22f ? v2_scale(step, 0.22f / len) : step);
    } else if (e->state != ES_DYING) foe_aside[i] = v2(0, 0);
  }
  // The rules' clock stops when the run ends. Age the blows and bursts anyway,
  // or a squash stays squashed for the whole of that screen.
  if (w->run_state != RUN_PLAYING) {
    slam_tick--;
    for (int i = 0; i < MAX_ENEMIES; i++) foe_hit_tick[i]--;
  }
  // Step down into a pool and out of it over a few ticks. A figure still rising
  // out of the floor (or an empty slot) takes its depth at once.
  hero_wade += clampf((on_water(w, p->pos) ? WADE_Y : 0.0f) - hero_wade, -0.08f, 0.08f);
  for (int i = 0; i < MAX_ENEMIES; i++) {
    const Enemy *e = &w->enemies[i];
    float depth = on_water(w, e->pos) ? WADE_Y : 0.0f;
    bool settle = e->state != ES_NONE && e->state != ES_SPAWN;
    foe_wade[i] = settle ? foe_wade[i] + clampf(depth - foe_wade[i], -0.08f, 0.08f) : depth;
  }
}

void scene_draw(const World *w, float time)
{
  time_s = time;
  const Player *p = &w->player;
  // The hero's ember glow is always light 0.
  float flick = 1.0f + 0.05f * fm_sinf(time * 13.0f) + 0.03f * fm_sinf(time * 29.0f);
  int lr = (int)(124 * flick), lg = (int)(86 * flick), lb = (int)(50 * flick);
  if (p->state == PS_DEAD) { lr /= 3; lg /= 3; lb /= 3; }
  gfx_light(v3(p->pos.x, 1.6f, p->pos.z), RGBA32(lr, lg, lb, 255), 7.0f);

  gfx_tri_kind(TRI_SCENERY);
  draw_torches();
  draw_props();
  draw_doors(w);
  draw_chest(w);
  draw_exit(w);
  draw_hazards(w);
  draw_wakes(w);
  draw_drops(w);
  gfx_tri_kind(TRI_FOES);
  foes_drawn = 0;
  for (int i = 0; i < MAX_ENEMIES; i++) draw_enemy(w, &w->enemies[i]);
  gfx_tri_kind(TRI_MISSILES);
  draw_projectiles(w);
  gfx_tri_kind(TRI_HERO);
  draw_player(w);
  gfx_tri_kind(TRI_FX);          // whatever the effects queue after the scene
}

int scene_foes_drawn(void) { return foes_drawn; }
