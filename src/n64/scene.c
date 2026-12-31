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
static float time_s;

static inline float lerpf(float a, float b, float t) { return a + (b - a) * t; }
static inline float sat(float t) { return t < 0 ? 0 : t > 1 ? 1 : t; }
static inline float maxf(float a, float b) { return a > b ? a : b; }
static inline float ease(float t) { t = sat(t); return t * t * (3 - 2 * t); }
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

// Contact shadow under a character: tight and light enough that the floor still
// reads through it. The boss gets a second, wider skirt so his edge is not hard.
static void body_shadow(V2 pos, float radius, bool wide)
{
  if (wide) decal(MESH_DISC_SOFT, pos, 0, radius * 1.5f, radius * 1.5f, RGBA32(0, 0, 0, 90));
  decal(MESH_DISC_SOFT, pos, 0, radius * 1.25f, radius * 1.25f, RGBA32(0, 0, 0, wide ? 150 : 200));
}

// ---- The Ashwarden ------------------------------------------------------------

static void draw_player(const World *w)
{
  const Player *p = &w->player;
  Pose ps[PL_PARTS];
  poses_clear(ps, PL_PARTS);
  float yaw = yaw_of(p->facing);
  float root_y = 0.0f, roll = 0.0f, fall = 0.0f, spin = 0.0f;
  float t = (float)p->state_t;

  // Sign conventions: a limb hangs down its -Y axis, so a negative rx swings it
  // forward and a positive one back; the blade runs up the sword's +Y axis.
  // Idle stance: weight settled, blade held forward and up.
  float breathe = fm_sinf(time_s * 2.2f);
  ps[PL_ARM_L].rz = -0.16f;
  ps[PL_ARM_R].rz = 0.16f;
  ps[PL_ARM_R].rx = -0.40f;
  ps[PL_FOREARM_L].rx = -0.30f;
  ps[PL_FOREARM_R].rx = -0.55f;
  ps[PL_SWORD].rx = 1.35f + breathe * 0.03f;
  ps[PL_CAPE].rx = 0.08f + breathe * 0.03f;
  ps[PL_TORSO].oy = breathe * 0.012f;
  ps[PL_HEAD].rx = 0.06f;

  float phase = p->walk_phase * 4.6f;
  float stride = fm_sinf(phase) * walk_blend, lift = fm_cosf(phase) * walk_blend;
  ps[PL_LEG_L].rx = stride * 0.85f;
  ps[PL_LEG_R].rx = -stride * 0.85f;
  ps[PL_SHIN_L].rx = 0.10f + maxf(0.0f, -lift) * 1.0f;
  ps[PL_SHIN_R].rx = 0.10f + maxf(0.0f, lift) * 1.0f;
  ps[PL_ARM_L].rx = -stride * 0.6f;
  ps[PL_FOREARM_L].rx -= walk_blend * 0.35f;
  ps[PL_ARM_R].rx += stride * 0.2f;
  ps[PL_TORSO].rx = 0.16f * walk_blend;
  ps[PL_TORSO].ry = stride * 0.10f;
  ps[PL_TORSO].oy += fabsf(lift) * 0.05f;
  ps[PL_CAPE].rx += walk_blend * (0.50f + fm_sinf(time_s * 11.0f) * 0.1f);

  switch (p->state) {
    case PS_ATTACK: {
      int wu, ac, rc;
      player_attack_timing(p, &wu, &ac, &rc);
      float k_wu = sat(t / wu), k_ac = sat((t - wu) / ac), k_rc = sat((t - wu - ac) / rc);
      ps[PL_LEG_L].rx = -0.40f;                          // planted lunge
      ps[PL_LEG_R].rx = 0.45f;
      ps[PL_SHIN_L].rx = 0.45f;
      ps[PL_SHIN_R].rx = 0.25f;
      ps[PL_SWORD].rx = 2.90f;                           // blade in line with the swing
      ps[PL_FOREARM_R].rx = -0.25f;
      if (p->combo < 2) {
        float dir = p->combo == 0 ? 1.0f : -1.0f;        // across, then back
        float twist = lerpf(0.0f, 0.85f, ease(k_wu));
        twist = lerpf(twist, -1.0f, ease(k_ac));
        twist = lerpf(twist, 0.0f, ease(k_rc));
        ps[PL_TORSO].ry = twist * dir;
        ps[PL_TORSO].rx = 0.20f;
        ps[PL_ARM_R].rx = -1.25f;
        ps[PL_ARM_R].ry = twist * dir * 0.7f;
        ps[PL_ARM_R].rz = 0.25f * dir;
        ps[PL_ARM_L].rx = 0.5f;
        ps[PL_ARM_L].rz = -0.45f;
        ps[PL_FOREARM_L].rx = -0.9f;
        ps[PL_CAPE].rx = 0.45f;
      } else {                                           // overhead finisher, both hands
        float raise = lerpf(-0.4f, -3.0f, ease(k_wu));
        raise = lerpf(raise, -0.75f, ease(k_ac));
        raise = lerpf(raise, -0.4f, ease(k_rc));
        ps[PL_ARM_R].rx = raise;
        ps[PL_ARM_L].rx = raise + 0.2f;
        ps[PL_ARM_L].rz = 0.35f;
        ps[PL_ARM_R].rz = -0.2f;
        ps[PL_FOREARM_L].rx = -0.45f;
        ps[PL_TORSO].rx = lerpf(-0.22f, 0.5f, ease(k_ac)) * (1.0f - k_rc);
        ps[PL_CAPE].rx = 0.2f + 0.7f * k_ac * (1.0f - k_rc);
        root_y = fm_sinf(k_wu * PI) * 0.25f * (1.0f - k_ac);
      }
      break;
    }
    case PS_DODGE:
      yaw = yaw_of(p->dodge_dir);
      roll = (t / 9.0f) * 2.0f * PI;
      ps[PL_TORSO].rx = 0.7f;
      ps[PL_HEAD].rx = 0.5f;
      ps[PL_LEG_L].rx = ps[PL_LEG_R].rx = -1.3f;
      ps[PL_SHIN_L].rx = ps[PL_SHIN_R].rx = 1.7f;
      ps[PL_ARM_L].rx = ps[PL_ARM_R].rx = -0.9f;
      ps[PL_FOREARM_L].rx = ps[PL_FOREARM_R].rx = -1.3f;
      ps[PL_CAPE].rx = 1.0f;
      break;
    case PS_SWEEP:
      if (t < 4) {
        root_y = -0.18f * (t / 4.0f);
        ps[PL_TORSO].ry = 0.9f * (t / 4.0f);
      } else {
        spin = -ease((t - 4.0f) / 8.0f) * 2.0f * PI;
      }
      ps[PL_ARM_R].rx = 0.0f;
      ps[PL_ARM_R].rz = 1.45f;                           // arm and blade flung wide
      ps[PL_FOREARM_R].rx = 0.0f;
      ps[PL_SWORD].rx = 3.0f;
      ps[PL_ARM_L].rz = -1.1f;
      ps[PL_FOREARM_L].rx = -0.2f;
      ps[PL_LEG_L].rx = -0.35f;
      ps[PL_LEG_R].rx = 0.35f;
      ps[PL_SHIN_L].rx = ps[PL_SHIN_R].rx = 0.5f;
      ps[PL_CAPE].rx = 1.1f;
      break;
    case PS_LANCE: {
      float k = t < 4 ? t / 4.0f : 1.0f - (t - 4.0f) / 6.0f;
      ps[PL_ARM_L].rx = -1.6f * ease(k);                 // off hand thrown forward
      ps[PL_ARM_L].rz = 0.2f;
      ps[PL_FOREARM_L].rx = -1.1f * (1.0f - ease(k));
      ps[PL_ARM_R].rx = 0.5f;
      ps[PL_TORSO].ry = -0.5f * ease(k);
      ps[PL_TORSO].rx = 0.2f;
      ps[PL_LEG_L].rx = -0.4f;
      ps[PL_LEG_R].rx = 0.3f;
      ps[PL_SHIN_L].rx = 0.4f;
      break;
    }
    case PS_STAGGER:
      ps[PL_TORSO].rx = -0.35f;
      ps[PL_HEAD].rx = -0.3f;
      ps[PL_ARM_L].rz = -0.7f;
      ps[PL_ARM_R].rz = 0.7f;
      ps[PL_SHIN_L].rx = ps[PL_SHIN_R].rx = 0.4f;
      break;
    case PS_DEAD:
      fall = ease(dead_ticks / 16.0f);
      ps[PL_ARM_L].rz = -0.9f * fall;
      ps[PL_ARM_R].rz = 0.9f * fall;
      ps[PL_SWORD].rx = 1.35f + fall * 0.6f;
      ps[PL_HEAD].rx = -0.4f * fall;
      break;
    default:
      break;
  }
  // The hips follow the shoulders a little; the head stays on the target.
  ps[PL_HIPS].ry = ps[PL_TORSO].ry * 0.3f;
  ps[PL_HIPS].oy = ps[PL_TORSO].oy;
  ps[PL_HEAD].ry = -ps[PL_TORSO].ry * 0.6f;

  const float scale = 1.08f;
  Xf root = xf_translate(p->pos.x, root_y, p->pos.z);
  root = xf_mul(root, xf_rot_y(yaw + spin));
  if (roll != 0.0f) {
    root = xf_mul(root, xf_translate(0, 0.75f, 0));
    root = xf_mul(root, xf_rot_x(roll));
    root = xf_mul(root, xf_translate(0, -0.75f, 0));
    root = xf_mul(root, xf_scale(0.9f, 0.8f, 0.9f));
  }
  if (fall > 0.0f) {
    root = xf_mul(root, xf_translate(0, 0.18f * fall, 0));
    root = xf_mul(root, xf_rot_x(-fall * PI * 0.5f));
  }
  root = xf_mul(root, xf_scale(scale, scale, scale));

  color_t tint = NO_TINT;
  if (p->hurt_flash > 4) tint = RGBA32(255, 70, 50, 110);
  else if (p->state == PS_DODGE) tint = RGBA32(255, 170, 80, 90);
  else if (p->heal_ticks > 0) tint = RGBA32(120, 255, 120, 70);
  else if (p->state == PS_DEAD) tint = RGBA32(30, 20, 30, (int)(170 * fall));
  rig_draw(RIG_PL, PL_PARTS, &root, ps, tint);
  body_shadow(p->pos, 0.50f, false);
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

static color_t enemy_tint(const Enemy *e)
{
  bool big = e->elite || e->type == EN_BOSS;
  // Elites and the boss keep their cold colours: no warm tint ever reaches them.
  if (e->type == EN_BOSS) {
    if (e->hit_flash > 3) return RGBA32(170, 255, 230, 70);       // he is hit constantly: two faint frames
  } else if (e->hit_flash > 2) {
    return e->elite ? RGBA32(200, 245, 255, 90) : RGBA32(255, 238, 205, 130);  // two or three frames
  }
  if (e->state == ES_WINDUP) {                                   // the floor telegraph carries the warning
    float k = (float)e->state_t / (float)maxi(1, enemy_windup_ticks(e));
    int a = (int)(24 + 66 * k * (0.6f + 0.4f * fm_sinf(time_s * 30.0f)));
    return big ? RGBA32(110, 255, 215, a * 2 / 3) : RGBA32(255, 130, 40, a);
  }
  if (e->state == ES_STUNNED) return RGBA32(120, 160, 255, 80);
  if (e->burn_t > 0 && !big) return RGBA32(255, 130, 30, 48);    // big ones show the flame alone
  if (e->type == EN_BOSS && e->phase) return RGBA32(30, 255, 200, 35);
  return NO_TINT;
}

static void husk_pose(const Enemy *e, Pose *ps, float *body_y)
{
  float phase = e->walk_phase * 5.0f;
  float s = fm_sinf(phase), c = fm_cosf(phase);
  float t = e->state_t;
  float loll = fm_sinf(time_s * 1.3f + e->pos.x * 3.0f);
  ps[HUSK_LEG_L].rx = s * 0.6f;
  ps[HUSK_LEG_R].rx = -s * 0.6f;
  ps[HUSK_SHIN_L].rx = 0.15f + maxf(0.0f, -c) * 0.7f;
  ps[HUSK_SHIN_R].rx = 0.15f + maxf(0.0f, c) * 0.7f;
  ps[HUSK_ARM_L].rx = -0.65f + s * 0.2f;                 // arms out, groping
  ps[HUSK_ARM_R].rx = -0.65f - s * 0.2f;
  ps[HUSK_ARM_L].rz = -0.12f;
  ps[HUSK_ARM_R].rz = 0.12f;
  ps[HUSK_BODY].rx = 0.22f;
  ps[HUSK_BODY].rz = s * 0.07f;
  ps[HUSK_HEAD].rz = loll * 0.18f;
  ps[HUSK_HEAD].rx = 0.10f + loll * 0.05f;
  switch (e->state) {
    case ES_WINDUP: {
      float k = ease(t / 13.0f);
      ps[HUSK_ARM_L].rx = ps[HUSK_ARM_R].rx = lerpf(-0.65f, -2.3f, k);
      ps[HUSK_BODY].rx = lerpf(0.22f, -0.3f, k);
      ps[HUSK_HEAD].rx = -0.35f * k;
      *body_y = -0.08f * k;
      break;
    }
    case ES_ATTACK:
      ps[HUSK_ARM_L].rx = ps[HUSK_ARM_R].rx = lerpf(-2.3f, -0.1f, sat(t / 2.0f));
      ps[HUSK_BODY].rx = 0.55f;
      ps[HUSK_HEAD].rx = 0.3f;
      break;
    case ES_RECOVER: {
      float k = ease(t / 14.0f);
      ps[HUSK_ARM_L].rx = ps[HUSK_ARM_R].rx = lerpf(-0.1f, -0.65f, k);
      ps[HUSK_BODY].rx = lerpf(0.55f, 0.22f, k);
      break;
    }
    case ES_STAGGER:
      ps[HUSK_BODY].rx = -0.45f;
      ps[HUSK_HEAD].rx = -0.4f;
      ps[HUSK_ARM_L].rz = -0.9f;
      ps[HUSK_ARM_R].rz = 0.9f;
      break;
    default:
      break;
  }
}

static void spitter_pose(const Enemy *e, Pose *ps, float *body_y)
{
  float t = e->state_t;
  float breathe = fm_sinf(time_s * 3.0f + e->walk_phase);
  *body_y = fabsf(fm_sinf(e->walk_phase * 6.0f)) * 0.08f;
  ps[SPIT_SAC].s = 1.0f + 0.08f * breathe;
  float scuttle = fm_sinf(e->walk_phase * 9.0f) * 0.45f;
  ps[SPIT_LEG_FL].ry = ps[SPIT_LEG_BR].ry = scuttle;
  ps[SPIT_LEG_FR].ry = ps[SPIT_LEG_BL].ry = -scuttle;
  ps[SPIT_BODY].rz = scuttle * 0.08f;
  switch (e->state) {
    case ES_WINDUP: {
      float k = ease(t / 17.0f);
      ps[SPIT_SAC].s = 1.0f + 0.9f * k;
      ps[SPIT_SNOUT].rx = -0.35f * k;
      ps[SPIT_BODY].rx = -0.22f * k;
      ps[SPIT_BODY].rz = fm_sinf(time_s * 38.0f) * 0.03f * k;
      break;
    }
    case ES_ATTACK:
      ps[SPIT_SAC].s = 0.7f;
      ps[SPIT_SNOUT].oz = -0.12f;
      ps[SPIT_BODY].rx = 0.2f;
      break;
    case ES_RECOVER:
      ps[SPIT_SAC].s = lerpf(0.7f, 1.0f, sat(t / 10.0f));
      break;
    case ES_STAGGER:
      ps[SPIT_BODY].rx = -0.4f;
      break;
    default:
      break;
  }
}

static void brute_pose(const Enemy *e, Pose *ps, float *body_y)
{
  float s = fm_sinf(e->walk_phase * 2.6f);
  float t = e->state_t;
  ps[BRUTE_LEG_L].rx = s * 0.55f;
  ps[BRUTE_LEG_R].rx = -s * 0.55f;
  ps[BRUTE_ARM_L].rx = -s * 0.4f - 0.15f;
  ps[BRUTE_ARM_R].rx = s * 0.4f - 0.15f;
  ps[BRUTE_ARM_L].rz = -0.18f;
  ps[BRUTE_ARM_R].rz = 0.18f;
  ps[BRUTE_TORSO].rx = 0.12f;
  ps[BRUTE_TORSO].rz = s * 0.05f;
  ps[BRUTE_FOREARM_L].rx = ps[BRUTE_FOREARM_R].rx = -0.40f;
  ps[BRUTE_HEAD].rx = 0.12f;
  *body_y = fabsf(fm_cosf(e->walk_phase * 2.6f)) * 0.05f;
  switch (e->state) {
    case ES_WINDUP:
      if (e->attack == ATK_CHARGE) {
        float k = ease(t / 21.0f);
        ps[BRUTE_TORSO].rx = 0.55f * k;
        ps[BRUTE_ARM_L].rx = ps[BRUTE_ARM_R].rx = 0.9f * k;
        ps[BRUTE_HEAD].rx = -0.4f * k;
        ps[BRUTE_LEG_R].rx = 0.5f * k;
        *body_y = -0.15f * k + fm_sinf(time_s * 40.0f) * 0.02f * k;   // shudder
      } else {
        float k = ease(t / 15.0f);
        ps[BRUTE_ARM_R].rx = -2.5f * k;
        ps[BRUTE_ARM_R].rz = 0.5f * k;
        ps[BRUTE_FOREARM_R].rx = -0.4f - 0.7f * k;
        ps[BRUTE_TORSO].ry = 0.7f * k;
      }
      break;
    case ES_ATTACK: {
      float k = sat(t / 3.0f);
      ps[BRUTE_ARM_R].rx = lerpf(-2.5f, -0.6f, k);
      ps[BRUTE_FOREARM_R].rx = lerpf(-1.1f, -0.05f, k);
      ps[BRUTE_ARM_R].rz = lerpf(0.5f, -0.6f, k);
      ps[BRUTE_TORSO].ry = lerpf(0.7f, -0.8f, k);
      ps[BRUTE_TORSO].rx = 0.35f;
      break;
    }
    case ES_CHARGE: {
      float c = fm_sinf(e->walk_phase * 2.2f);
      ps[BRUTE_TORSO].rx = 0.6f;
      ps[BRUTE_HEAD].rx = -0.45f;
      ps[BRUTE_ARM_L].rx = ps[BRUTE_ARM_R].rx = 0.9f;
      ps[BRUTE_LEG_L].rx = c * 0.9f;
      ps[BRUTE_LEG_R].rx = -c * 0.9f;
      break;
    }
    case ES_STUNNED:
      ps[BRUTE_TORSO].rx = 0.75f;
      ps[BRUTE_TORSO].rz = fm_sinf(time_s * 5.0f) * 0.12f;
      ps[BRUTE_HEAD].rx = 0.4f;
      ps[BRUTE_ARM_L].rx = ps[BRUTE_ARM_R].rx = -0.3f;
      ps[BRUTE_FOREARM_L].rx = ps[BRUTE_FOREARM_R].rx = -0.1f;
      *body_y = -0.2f;
      break;
    case ES_RECOVER:
      ps[BRUTE_TORSO].rx = lerpf(0.35f, 0.12f, sat(t / 20.0f));
      break;
    default:
      break;
  }
}

static void prior_pose(const Enemy *e, Pose *ps, float *body_y)
{
  float t = e->state_t;
  float speed = e->phase ? 3.4f : 2.2f;
  float sway = fm_sinf(time_s * speed);
  *body_y = 0.25f + sway * 0.1f;
  ps[PRIOR_ROBE].rz = sway * 0.04f;
  ps[PRIOR_ROBE].rx = 0.06f;
  ps[PRIOR_ARM_L].rz = -0.25f;
  ps[PRIOR_ARM_R].rz = 0.2f;
  ps[PRIOR_ARM_R].rx = -0.7f;        // crozier held out front
  ps[PRIOR_FOREARM_R].rx = -0.6f;
  ps[PRIOR_FOREARM_L].rx = -0.45f + sway * 0.08f;
  ps[PRIOR_ORB].s = 1.0f + (e->phase ? 0.35f : 0.12f) * fm_sinf(time_s * 7.0f);
  float staff_swing = 0.0f;         // 0 = held upright, 1 = swung in line with the arm
  ps[PRIOR_HEAD].rx = 0.1f + sway * 0.03f;
  float wk = ease(t / (float)maxi(1, enemy_windup_ticks(e)));
  switch (e->state) {
    case ES_WINDUP:
      switch (e->attack) {
        case ATK_MELEE:
          ps[PRIOR_ARM_R].rx = lerpf(-0.7f, -2.6f, wk);
          ps[PRIOR_ARM_R].rz = 0.9f * wk;
          ps[PRIOR_TORSO].ry = 0.8f * wk;
          staff_swing = wk;
          break;
        case ATK_SLAM:
          ps[PRIOR_ARM_L].rx = ps[PRIOR_ARM_R].rx = lerpf(-0.7f, -2.9f, wk);
          ps[PRIOR_HEAD].rx = -0.3f * wk;
          *body_y += 0.5f * wk;
          break;
        case ATK_VOLLEY:
          ps[PRIOR_ARM_L].rz = -1.4f * wk;
          ps[PRIOR_ARM_R].rz = 1.4f * wk;
          ps[PRIOR_ARM_R].rx = -0.7f * (1.0f - wk);
          ps[PRIOR_ROBE].ry = wk * 2.0f * PI;
          break;
        default:   // summon
          ps[PRIOR_ARM_L].rx = ps[PRIOR_ARM_R].rx = -2.2f * wk;
          ps[PRIOR_ARM_L].rz = -0.6f * wk;
          ps[PRIOR_ARM_R].rz = 0.6f * wk;
          ps[PRIOR_HEAD].rx = -0.5f * wk;
          break;
      }
      break;
    case ES_ATTACK: {
      float k = sat(t / 3.0f);
      switch (e->attack) {
        case ATK_MELEE:
          ps[PRIOR_ARM_R].rx = lerpf(-2.6f, -0.9f, k);
          ps[PRIOR_ARM_R].rz = lerpf(0.9f, -0.7f, k);
          ps[PRIOR_TORSO].ry = lerpf(0.8f, -0.9f, k);
          ps[PRIOR_TORSO].rx = 0.3f;
          ps[PRIOR_FOREARM_R].rx = -0.1f;
          staff_swing = 1.0f;
          break;
        case ATK_SLAM:
          ps[PRIOR_ARM_L].rx = ps[PRIOR_ARM_R].rx = lerpf(-2.9f, -0.2f, k);
          ps[PRIOR_TORSO].rx = 0.4f;
          break;
        case ATK_VOLLEY:
          ps[PRIOR_ARM_L].rz = -1.4f;
          ps[PRIOR_ARM_R].rz = 1.4f;
          ps[PRIOR_ARM_R].rx = 0.0f;
          ps[PRIOR_ROBE].ry = t * 0.7f;
          break;
        default:
          ps[PRIOR_ARM_L].rx = ps[PRIOR_ARM_R].rx = -2.2f;
          ps[PRIOR_HEAD].rx = -0.5f;
          break;
      }
      break;
    }
    case ES_STAGGER:
      ps[PRIOR_TORSO].rx = -0.3f;
      ps[PRIOR_HEAD].rx = -0.3f;
      break;
    default:
      break;
  }
  float upright = -(ps[PRIOR_ARM_R].rx + ps[PRIOR_FOREARM_R].rx);
  ps[PRIOR_STAFF].rx = lerpf(upright, 2.75f, staff_swing);
}

static void telegraph(const World *w, const Enemy *e)
{
  if (e->state != ES_WINDUP) return;
  int total = maxi(1, enemy_windup_ticks(e));
  float k = sat((float)e->state_t / total);
  float pulse = 0.75f + 0.25f * fm_sinf(time_s * 26.0f);
  float yaw = yaw_of(e->aim);
  color_t fill = RGBA32(255, 40, 20, (int)(45 + 110 * k * pulse));
  color_t edge = RGBA32(255, 90, 40, (int)(120 + 100 * k));
  switch (e->attack) {
    case ATK_MELEE: {
      float reach = e->type == EN_HUSK ? enemy_radius(e) + 1.6f
                  : e->type == EN_BRUTE ? 2.7f * (e->elite ? 1.2f : 1.0f) + 0.4f : 5.0f;
      yaw = yaw_of(e->facing);
      decal(MESH_CONE, e->pos, yaw, reach, reach, with_alpha(fill, 60));
      decal(MESH_CONE, e->pos, yaw, reach * k, reach * k, fill);
      if (e->type == EN_BOSS) {       // the cleave is wider than one cone
        decal(MESH_CONE, e->pos, yaw + 0.55f, reach * k, reach * k, fill);
        decal(MESH_CONE, e->pos, yaw - 0.55f, reach * k, reach * k, fill);
      }
      break;
    }
    case ATK_SHOT: {
      bool locked = e->state_t >= 11;
      color_t c = locked ? RGBA32(255, 60, 30, 200) : RGBA32(230, 230, 80, 90);
      decal(MESH_STRIP, e->pos, yaw, locked ? 0.3f : 0.16f, 9.0f, c);
      break;
    }
    case ATK_CHARGE: {
      bool locked = e->state_t >= 13;
      float width = enemy_radius(e) * 2.0f + 0.5f;
      decal(MESH_STRIP, e->pos, yaw, width, 10.0f, locked ? with_alpha(edge, 150) : fill);
      break;
    }
    case ATK_VOLLEY:
    case ATK_SUMMON:
      decal(MESH_RING, e->pos, time_s * 2.0f, 1.6f + k * 1.2f, 1.6f + k * 1.2f,
            e->attack == ATK_VOLLEY ? RGBA32(60, 240, 200, (int)(200 * k)) : RGBA32(200, 80, 255, (int)(200 * k)));
      break;
    default:
      break;
  }
  (void)w;
}

static void draw_enemy(const World *w, const Enemy *e)
{
  if (e->state == ES_NONE) return;
  if (!levelmesh_visible(e->pos, 3.0f)) return;
  float scale = enemy_scale(e);
  float y = 0.0f, squash = 1.0f, body_y = 0.0f;
  color_t tint = enemy_tint(e);
  int spawn_ticks = e->type == EN_BOSS ? 60 : 20;
  int dying_ticks = e->type == EN_BOSS ? 60 : 20;

  if (e->state == ES_SPAWN) {
    float k = ease((float)e->state_t / spawn_ticks);
    static const float depth[EN_TYPE_COUNT] = {1.9f, 1.3f, 2.8f, 4.0f};
    y = -depth[e->type] * scale * (1.0f - k);
    tint = RGBA32(20, 30, 30, (int)(200 * (1.0f - k)));
    decal(MESH_RING, e->pos, time_s * 3.0f, enemy_radius(e) + 0.4f, enemy_radius(e) + 0.4f,
          RGBA32(120, 255, 220, (int)(220 * (1.0f - k))));
  } else if (e->state == ES_DYING) {
    float k = sat((float)e->state_t / dying_ticks);
    squash = 1.0f - 0.8f * k * k;
    tint = RGBA32(10, 8, 12, (int)(60 + 195 * k));
    if (e->type == EN_BOSS) y = fm_sinf(time_s * 50.0f) * 0.06f - k * 1.2f;
  }

  Pose ps[16];
  const RigPart *rig;
  int parts;
  switch (e->type) {
    case EN_HUSK: rig = RIG_HUSK; parts = HUSK_PARTS; poses_clear(ps, parts); husk_pose(e, ps, &body_y); break;
    case EN_SPITTER: rig = RIG_SPIT; parts = SPIT_PARTS; poses_clear(ps, parts); spitter_pose(e, ps, &body_y); break;
    case EN_BRUTE: rig = RIG_BRUTE; parts = BRUTE_PARTS; poses_clear(ps, parts); brute_pose(e, ps, &body_y); break;
    default: rig = RIG_PRIOR; parts = PRIOR_PARTS; poses_clear(ps, parts); prior_pose(e, ps, &body_y); break;
  }
  if (e->state == ES_DYING) body_y = 0.0f;

  Xf root = xf_translate(e->pos.x, y + body_y * scale, e->pos.z);
  root = xf_mul(root, xf_rot_y(yaw_of(e->facing)));
  root = xf_mul(root, xf_scale(scale, scale * squash, scale));
  rig_draw(rig, parts, &root, ps, tint);

  if (e->state != ES_SPAWN)
    body_shadow(e->pos, enemy_radius(e) * (e->type == EN_BOSS ? 0.80f : 1.05f), e->type == EN_BOSS);
  if (e->type == EN_BOSS && enemy_alive(e))            // his corpse-light spills on the floor
    gfx_light(v3(e->pos.x, 2.6f * scale, e->pos.z), e->phase ? RGBA32(60, 170, 150, 255) : RGBA32(36, 120, 105, 255), 7.5f);
  if (e->elite && enemy_alive(e)) {
    float r = enemy_radius(e) + 0.45f + fm_sinf(time_s * 4.0f) * 0.06f;
    decal(MESH_RING, e->pos, -time_s, r, r, RGBA32(190, 170, 255, 190));   // the elite mark
  }
  if (e->burn_t > 0 && enemy_alive(e)) {
    Xf f = xf_mul(xf_translate(e->pos.x, 0.3f, e->pos.z),
                  xf_scale(1.6f * scale, (2.0f + fm_sinf(time_s * 23.0f) * 0.5f) * scale, 1.6f * scale));
    gfx_draw(PASS_GLOW, MESH_FLAME, &f, NO_TINT);
  }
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

static void draw_torches(void)
{
  int n = levelmesh_torch_count();
  for (int i = 0; i < n; i++) {
    const Torch *t = levelmesh_torch(i);
    if (!t->has_sconce && !t->brazier) continue;
    if (!levelmesh_visible(v2(t->pos.x, t->pos.z), 2.5f)) continue;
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
      Xf fire = xf_mul(xf_translate(t->pos.x, 1.36f, t->pos.z),
                       xf_mul(xf_rot_y(time_s * 0.7f + i), xf_scale(2.5f, 2.0f * flick, 2.5f)));
      gfx_draw(PASS_GLOW, MESH_FLAME, &fire, tint);
      Xf lick = xf_mul(xf_translate(t->pos.x + 0.12f, 1.36f, t->pos.z - 0.08f),
                       xf_mul(xf_rot_y(-time_s * 1.1f), xf_scale(1.5f, 2.6f / flick, 1.5f)));
      gfx_draw(PASS_GLOW, MESH_FLAME, &lick, tint);
      glow(v3(t->pos.x, 1.95f, t->pos.z), 1.7f * flick, halo);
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
    float y = -(1.0f - ease(door_closed[i])) * 2.5f;
    for (int z = d->z0; z <= d->z1; z++) {
      for (int x = d->x0; x <= d->x1; x++) {
        V2 c = level_tile_center(x, z);
        if (!levelmesh_visible(c, 3.0f)) continue;
        Xf m = xf_mul(xf_translate(c.x, y, c.z), xf_rot_y(along_x ? 0.0f : PI * 0.5f));
        gfx_draw(PASS_LIT, MESH_GATE, &m, NO_TINT);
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
    decal(MESH_RING, c, time_s, 1.3f, 1.3f, RGBA32(255, 200, 80, (int)(220 * pulse)));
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
  decal(MESH_DISC_SOFT, c, 0, 1.6f, 1.6f, RGBA32(40, 220, 200, (int)(110 + 120 * charge)));
  decal(MESH_RING, c, time_s * 1.5f, 1.5f, 1.5f, RGBA32(120, 255, 235, (int)(180 * pulse)));
  decal(MESH_RING, c, -time_s * 2.5f, 1.5f * (1.0f - charge) + 0.1f, 1.5f * (1.0f - charge) + 0.1f,
        RGBA32(255, 255, 255, (int)(200 * charge)));
  Xf beam = xf_mul(xf_translate(c.x, 0, c.z), xf_mul(xf_rot_y(time_s), xf_scale(1.2f, 5.0f + 3.0f * charge, 1.2f)));
  gfx_draw(PASS_ALPHA, MESH_BEAM, &beam, RGBA32(80, 255, 230, (int)(120 + 100 * charge)));
  gfx_light(v3(c.x, 1.0f, c.z), RGBA32(30, 120, 105, 255), 7.0f);
}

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
      decal(MESH_DISC_SOFT, d->pos, 0, 0.7f, 0.7f, RGBA32(255, 40, 50, 110));
    } else if (d->kind == DROP_FLASK) {
      gfx_draw(PASS_LIT, MESH_FLASK, &m, NO_TINT);
      decal(MESH_RING, d->pos, spin, 0.5f, 0.5f, RGBA32(255, 90, 100, 160));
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
      decal(MESH_RING, d->pos, -spin, 0.6f, 0.6f, with_alpha(rc, special ? 200 : 100));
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

static void draw_projectiles(const World *w)
{
  int lit = 0;
  for (int i = 0; i < MAX_PROJECTILES; i++) {
    const Projectile *p = &w->projs[i];
    if (!p->active || !levelmesh_visible(p->pos, 2.0f)) continue;
    float yaw = yaw_of(p->vel);
    Xf at = xf_mul(xf_translate(p->pos.x, 1.0f, p->pos.z), xf_rot_y(yaw));
    switch (p->kind) {
      case PK_SPIT:
        gfx_draw(PASS_GLOW, MESH_SPIT, &at, NO_TINT);
        decal(MESH_DISC_SOFT, p->pos, 0, 0.6f, 0.6f, RGBA32(190, 255, 60, 120));
        break;
      case PK_BOSS: {
        Xf m = xf_mul(xf_translate(p->pos.x, 1.0f, p->pos.z), xf_mul(xf_rot_y(time_s * 9.0f + i), xf_rot_x(time_s * 5.0f)));
        gfx_draw(PASS_GLOW, MESH_BOLT, &m, NO_TINT);
        decal(MESH_DISC_SOFT, p->pos, 0, 0.75f, 0.75f, RGBA32(60, 255, 220, 130));
        break;
      }
      case PK_LANCE: {
        Xf m = xf_mul(at, xf_scale(1.3f, 1.3f, 1.5f));
        gfx_draw(PASS_GLOW, MESH_LANCE, &m, NO_TINT);
        decal(MESH_DISC_SOFT, p->pos, 0, 1.0f, 1.0f, RGBA32(255, 140, 40, 130));
        if (lit++ < 1) gfx_light(v3(p->pos.x, 1.0f, p->pos.z), RGBA32(150, 80, 30, 255), 6.0f);
        break;
      }
      default: {   // PK_WAVE
        Xf m = xf_mul(at, xf_scale(1.5f, 1.7f, 1.5f));
        m.t.y = 0.05f;
        gfx_draw(PASS_ALPHA, MESH_WAVE, &m, RGBA32(255, 255, 255, 230));
        decal(MESH_DISC_SOFT, p->pos, 0, 1.6f, 1.6f, RGBA32(255, 120, 30, 140));
        if (lit++ < 1) gfx_light(v3(p->pos.x, 1.0f, p->pos.z), RGBA32(160, 80, 30, 255), 7.0f);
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
      float k = sat((float)h->t / (float)maxi(1, h->fuse));
      bool urgent = h->fuse - h->t <= 6;
      int flash = urgent && ((h->t & 1) == 0) ? 255 : 170;
      decal(MESH_DISC, h->pos, 0, h->radius, h->radius, RGBA32(255, 30, 20, 50));
      decal(MESH_DISC, h->pos, 0, h->radius * k, h->radius * k, RGBA32(255, 50, 20, (int)(70 + 100 * k)));
      decal(MESH_RING, h->pos, time_s, h->radius, h->radius, RGBA32(255, 120, 60, flash));
    } else {
      float flick = 0.8f + 0.2f * fm_sinf(time_s * 19.0f + i * 2.1f);
      float fade = sat((h->fuse - h->t) / 12.0f);
      decal(MESH_DISC_SOFT, h->pos, 0, h->radius * 1.2f, h->radius * 1.2f,
            RGBA32(255, 110, 20, (int)(190 * flick * fade)));
      Xf f = xf_mul(xf_translate(h->pos.x, 0.0f, h->pos.z), xf_scale(2.2f * fade, 2.4f * flick * fade, 2.2f * fade));
      gfx_draw(PASS_GLOW, MESH_FLAME, &f, NO_TINT);
    }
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

  draw_torches();
  draw_props();
  draw_doors(w);
  draw_chest(w);
  draw_exit(w);
  draw_hazards(w);
  draw_drops(w);
  for (int i = 0; i < MAX_ENEMIES; i++) draw_enemy(w, &w->enemies[i]);
  draw_projectiles(w);
  draw_player(w);
}
