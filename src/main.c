// Saltgrave: the game loop.
//
// A small state machine (title, opening card, play, inventory, death,
// victory) around a simulation that always advances in fixed 30 Hz ticks, so
// the game plays at the same speed on NTSC, on PAL and through a slow frame.
// Every event a tick produces is handed to the effects, sound and HUD layers.
//
// Built with AUTOPLAY=1 the game needs no controller: a bot plays, and frame
// timings are written to the debug log for profiling in an emulator.
//
// Built with BENCH=1 it is the measuring ROM for a console: the bot plays the
// same fight every time, one tick per frame with no frame-rate cap, the save is
// neither read nor written. One short line shows it is alive (L brings up the
// pages), and it ends on a summary to be photographed.
#include <libdragon.h>
#include <stdarg.h>
#include <stdio.h>
#include "n64/gfx.h"
#include "n64/levelmesh.h"
#include "n64/scene.h"
#include "n64/fx.h"
#include "n64/hud.h"
#include "n64/ui.h"
#include "n64/input.h"
#include "n64/sound.h"
#include "n64/savefile.h"
#include "game/world.h"
#if AUTOPLAY
#include "game/bot.h"
#endif

#define MAX_STEPS_PER_FRAME 3      // enough for 25 fps PAL plus a dropped frame
#define AUTO_TITLE_FRAMES 90
#define AUTO_SCREEN_FRAMES 150
#define PERF_LOG_SECONDS 5
#define BENCH_SEED 0x5A17u         // the fight a BENCH=1 ROM plays, the same as the screenshot run's
#define BENCH_INVENTORY_TICK 1500  // it opens the inventory once, to measure that screen too
#define BENCH_INVENTORY_FRAMES 420 // long enough for a whole window inside it

typedef enum { GS_TITLE = 0, GS_INTRO, GS_PLAY, GS_INVENTORY, GS_DEAD, GS_VICTORY } GameState;

static const char *const STATE_NAME[] = {"title", "intro", "play", "inventory", "dead", "victory"};

static World world;
static Profile profile;            // the character as last exported from a run
static GameState state;
static int state_frames;           // displayed frames since the state began
static uint32_t frame_no;          // displayed frames since boot; seeds each run
static float sim_debt;             // seconds of simulation owed
static float anim_time;            // seconds of simulated time, for scene animation
static float title_time;
static V3 cam;                     // smoothed camera target
static float cam_zoom = 1.0f;
static float cam_lean;              // metres the target is pushed up-screen (boss fight)
static bool save_pending;          // a calm moment was reached; write the profile
static bool inv_changed;
static int perf_page;              // L cycles: off, the held 5 s page, the live page
#if BENCH
static bool bench_inv_done;
#endif

// Frame timing, in milliseconds. "cpu" is the game's own work: everything in a
// frame except the render call, which also waits for the display.
static float frame_ms, cpu_ms;
// Where the frame goes: rules, building the scene, the render call (which also
// absorbs any wait for room in the RSP queue), the 2D overlay, sound, and
// waiting on the display (for a free framebuffer and at the end of the frame).
enum { PT_SIM, PT_SCENE, PT_RENDER, PT_HUD, PT_SOUND, PT_END, PT_COUNT };
static float part_ms[PT_COUNT];
static uint64_t render_ticks, render_end_ticks;
#if AUTOPLAY
// Triangles per frame over a whole run. The budget in docs/ART_BIBLE.md is a
// typical figure and a peak, so the log carries the distribution, not a sample.
#define TRI_BUCKET 250
static uint16_t tri_hist[48];
static int tri_frames, tri_max, tri_over;
static uint32_t tri_sum;

// Whose they were: summed over every frame, over the frames past the peak
// budget, and as they stood in the heaviest frame. The last two slots are the
// enemy bodies in view and the enemies alive.
enum { TB_ALL, TB_OVER, TB_PEAK, TB_SETS, TB_BODIES = TRI_KINDS, TB_ALIVE, TB_COLS };
static uint32_t tri_by[TB_SETS][TB_COLS];
static int tri_bodies_max, tri_peak_room;
static uint32_t tri_peak_tick;

static void tris_frame(int tris)
{
  int b = tris / TRI_BUCKET;
  tri_hist[b < 47 ? b : 47]++;
  tri_frames++;
  tri_sum += tris;
  uint32_t now[TB_COLS];
  for (int k = 0; k < TRI_KINDS; k++) now[k] = (uint32_t)gfx_tri_count_of((TriKind)k);
  now[TB_BODIES] = (uint32_t)scene_foes_drawn();
  now[TB_ALIVE] = (uint32_t)world_enemies_alive(&world);
  tri_bodies_max = maxi(tri_bodies_max, (int)now[TB_BODIES]);
  for (int c = 0; c < TB_COLS; c++) {
    tri_by[TB_ALL][c] += now[c];
    if (tris > 6500) tri_by[TB_OVER][c] += now[c];
    if (tris > tri_max) tri_by[TB_PEAK][c] = now[c];
  }
  if (tris > tri_max) {
    tri_peak_room = world.active_room;
    tri_peak_tick = world.tick;
    tri_max = tris;
  }
  if (tris > 6500) tri_over++;
}

static void tris_by(const char *name, const uint32_t *v, int frames)
{
  int n = frames > 0 ? frames : 1;
  debugf("TRISBY %s frames=%d level=%lu scenery=%lu foes=%lu missiles=%lu hero=%lu fx=%lu bodies=%.1f alive=%.1f\n", name, frames,
         (unsigned long)(v[TRI_LEVEL] / n), (unsigned long)(v[TRI_SCENERY] / n), (unsigned long)(v[TRI_FOES] / n),
         (unsigned long)(v[TRI_MISSILES] / n), (unsigned long)(v[TRI_HERO] / n), (unsigned long)(v[TRI_FX] / n),
         (double)v[TB_BODIES] / n, (double)v[TB_ALIVE] / n);
}

static void tris_report(void)
{
  int seen = 0, p95 = 0;
  for (int b = 0; b < 48 && tri_frames; b++) {
    seen += tri_hist[b];
    if (seen * 20 >= tri_frames * 19) { p95 = (b + 1) * TRI_BUCKET; break; }
  }
  debugf("TRIS frames=%d mean=%d p95_below=%d max=%d over_6500=%d\n", tri_frames,
         tri_frames ? (int)(tri_sum / tri_frames) : 0, p95, tri_max, tri_over);
  tris_by("mean", tri_by[TB_ALL], tri_frames);
  tris_by("over_6500", tri_by[TB_OVER], tri_over);
  tris_by("peak", tri_by[TB_PEAK], 1);
  debugf("TRISPEAK tick=%lu room=%d bodies_max=%d\n", (unsigned long)tri_peak_tick, tri_peak_room, tri_bodies_max);
  memset(tri_hist, 0, sizeof tri_hist);
  memset(tri_by, 0, sizeof tri_by);
  tri_frames = tri_max = tri_over = tri_bodies_max = 0;
  tri_sum = 0;
}
#endif

#if AUTOPLAY
static Bot bot;
static bool legendary_shown;
#endif

// Built with SHOTS=1 the bot plays one fixed-seed run at one tick per frame
// and chosen frames are dumped to the debug log: first a tour of every room,
// then the title, the run itself, the inventory, victory, and a forced death.
// The rules are deterministic, so the same frames come out of every build and
// two builds can be compared picture by picture.
#if SHOTS
#define SHOT_SEED 0x5A17u
#define TOUR_FRAMES 6              // frames spent on each stop of the room tour
#define SHOT_EVERY 200             // ticks between gameplay shots
#define MOTION (SHOTS == 2)        // dump bursts of frames, a few ticks apart, instead of the tour
static char shot_name[40];
static bool shot_pending, shots_done, inv_shot_done, boss_shot_done;
static int shot_no, shot_run, boss_ticks;

__attribute__((format(printf, 1, 2)))
static void shot(const char *fmt, ...)
{
  char label[28];
  va_list ap;
  va_start(ap, fmt);
  vsnprintf(label, sizeof(label), fmt, ap);
  va_end(ap);
  snprintf(shot_name, sizeof(shot_name), "%02d-%s", ++shot_no, label);
  shot_pending = true;
}

static int tour_stops(void) { return MOTION ? 0 : world.level.room_count * 2; }

// Each room is seen twice: its far corner, where the tall walls meet, and its middle.
static V3 tour_focus(int stop)
{
  const Room *r = &world.level.rooms[stop / 2];
  float x = stop % 2 ? (r->x0 + r->x1 + 1) * 0.5f : r->x0 + 2.2f;
  float z = stop % 2 ? (r->z0 + r->z1 + 1) * 0.5f : r->z0 + 2.2f;
  return v3(x * TILE_SIZE, 0.9f, z * TILE_SIZE);
}
#endif

#if SHOTS
// ---- Motion bursts (SHOTS=2) ------------------------------------------------------
// Stills cannot show whether a move reads. In this mode the same fixed run is
// played and each move is dumped from a window that follows whoever is doing it.
// tools/shots.py lays each burst out as one strip, in time order. There are two
// kinds, and neither touches the World:
//
//   motion-<move>          eight frames of the whole move, one every few ticks
//   motion-<move>-contact  twelve consecutive frames of an attack, six before
//                          the tick it lands and six from that tick on
//
// A strip is kept only if its subject can be seen and, for an attack, if it was
// not interrupted; otherwise a later one in the same run is taken. Softer faults
// (the HUD or a Cinder Sweep over the subject, the hero on top of it, and so on)
// are counted instead: the first attempt is kept until one with fewer comes, and
// index.txt names what is wrong with a strip that never got a clean one.
#define BURST_FRAMES 8
#define BURST_W 176
#define BURST_H 144
#define CONTACT_PRE 6
#define CONTACT_FRAMES 12
#define MAX_CAPS 96
#define SWEEP_SHOWS 24             // ticks a Cinder Sweep's ring and flames stay on screen
#define NO_STRIP 0xFFFF            // nothing kept yet
enum { M_CUT1, M_CUT2, M_CUT3, M_SWEEP, M_LANCE, M_DODGE, M_HURT, M_HERO_DIE,
       M_SPAWN, M_HUSK_STRIKE, M_HUSK_DIE, M_SPIT_SHOT, M_SPIT_DIE, M_BRUTE_SWIPE, M_BRUTE_CHARGE, M_BRUTE_DIE,
       M_BOSS_RISE, M_BOSS_CLEAVE, M_BOSS_SLAM, M_BOSS_VOLLEY, M_BOSS_SUMMON, M_BOSS_DIE, M_WADE, M_COUNT };
static const char *const M_NAME[M_COUNT] = {
  "hero-cut1", "hero-cut2", "hero-cut3", "hero-sweep", "hero-lance", "hero-dodge", "hero-hurt", "hero-die",
  "enemy-spawn", "husk-strike", "husk-die", "spitter-shot", "spitter-die", "brute-swipe", "brute-charge", "brute-die",
  "boss-rise", "boss-cleave", "boss-slam", "boss-volley", "boss-summon", "boss-die", "enemy-wade"};
static const uint8_t M_HAS_CONTACT[M_COUNT] = {
  [M_CUT1] = 1, [M_CUT2] = 1, [M_CUT3] = 1, [M_SWEEP] = 1, [M_LANCE] = 1,
  [M_HUSK_STRIKE] = 1, [M_SPIT_SHOT] = 1, [M_BRUTE_SWIPE] = 1, [M_BRUTE_CHARGE] = 1,
  [M_BOSS_CLEAVE] = 1, [M_BOSS_SLAM] = 1};

// The last few windows of a subject, kept so a strip can begin before the
// event that says it is wanted.
typedef struct {
  uint16_t *px;
  int n, w, h;
  uint32_t tick[CONTACT_PRE];
  V2 pos[CONTACT_PRE];                             // where the subject stood
  uint8_t score[CONTACT_PRE], mask[CONTACT_PRE];   // what was wrong with each of them
} Ring;

// What can be wrong with a frame that is still worth keeping.
enum { F_HUD = 1, F_SWEEP = 2, F_NEAR = 4, F_CLIP = 8, F_SHORT = 16, F_DRY = 32 };

typedef struct {
  bool on, landed;
  bool committed;      // an enemy attack that can no longer be called off
  bool charging;       // the brute has been seen mid-charge
  int slot, type;      // enemy followed; slot -1 is the hero
  int frame, step, wait;
  int score, mask;     // faults gathered by the attempt in progress
  V2 at, from;
} Strip;

static Strip strip[M_COUNT], contact[M_COUNT];
static Ring ring[M_COUNT], hero_ring;
static uint16_t best[M_COUNT], best_contact[M_COUNT];   // faults of the strip kept so far
static uint32_t sweep_until;

static GfxShot cap[MAX_CAPS];             // what to take from this frame
static char cap_name[MAX_CAPS][36];
static int cap_n;

// The Prior stands twice a man's height, so his windows are taller. His cleave
// also reaches 4.8 m to either side: only the whole screen holds that.
static bool whole_frame(int move, bool is_contact) { return is_contact && move == M_BOSS_CLEAVE; }
static bool tall_move(int move) { return move >= M_BOSS_RISE && move <= M_BOSS_DIE; }

static void window_size(int move, bool is_contact, int *w, int *h)
{
  bool whole = whole_frame(move, is_contact), tall = move >= 0 && tall_move(move);
  *w = whole ? SCREEN_W : tall ? 208 : BURST_W;
  *h = whole ? SCREEN_H : tall ? 192 : BURST_H;
}

static void window_at(V2 at, int w, int h, int *x, int *y)
{
  if (w >= SCREEN_W) { *x = *y = 0; return; }
  float sx = SCREEN_W / 2, sy = SCREEN_H / 2;
  // draw() has not run for this tick yet, so the camera of the last frame is
  // used, which is at most a pixel or two behind.
  gfx_project(v3(at.x, h > BURST_H ? 1.6f : 0.9f, at.z), &sx, &sy);
  *x = (int)sx - w / 2;                   // not clamped: off-screen is letterboxed
  *y = (int)sy - h / 2 - 8;
}

// The screen box round a standing figure (`slot` -1: the hero).
static bool body_box(V2 at, int slot, float *x0, float *y0, float *x1, float *y1)
{
  int type = slot < 0 ? -1 : world.enemies[slot].type;
  float tall = type == EN_BOSS ? 3.4f : type == EN_BRUTE ? 2.2f : type == EN_SPITTER ? 1.3f : 1.7f;
  float half = type == EN_BOSS ? 36.0f : type == EN_BRUTE ? 34.0f : 14.0f;   // arms out
  float fx, fy, hx, hy;
  if (!gfx_project(v3(at.x, 0.1f, at.z), &fx, &fy) || !gfx_project(v3(at.x, tall, at.z), &hx, &hy)) return false;
  *x0 = fminf(fx, hx) - half;
  *x1 = fmaxf(fx, hx) + half;
  *y0 = hy;
  *y1 = fy;
  return true;
}

// Is any of the figure behind the vitals plate, the skill boxes or the boss bar?
static bool under_hud(V2 at, int slot)
{
  float x0, y0, x1, y1;
  if (!body_box(at, slot, &x0, &y0, &x1, &y1)) return false;
  bool boss_bar = world.boss_slot >= 0 && enemy_alive(&world.enemies[world.boss_slot]);
  static const float HUD_BOX[3][4] = {{24, 16, 134, 52}, {218, 206, 296, 224}, {23, 207, 195, 225}};
  for (int i = 0; i < (boss_bar ? 3 : 2); i++)
    if (x0 < HUD_BOX[i][2] && x1 > HUD_BOX[i][0] && y0 < HUD_BOX[i][3] && y1 > HUD_BOX[i][1]) return true;
  return false;
}

static bool clipped(V2 at, int slot)
{
  float x0, y0, x1, y1;
  return !body_box(at, slot, &x0, &y0, &x1, &y1) || x0 < 0 || y0 < 0 || x1 > SCREEN_W || y1 > SCREEN_H;
}

// The faults of one frame of a move, as a weight; their names go into *mask.
static int frame_faults(int move, bool is_contact, V2 at, int slot, int *mask)
{
  int score = 0;
  if (!whole_frame(move, is_contact) && under_hud(at, slot)) { score += 4; *mask |= F_HUD; }
  // These are looked for right out to the screen's edges (see anywhere_ok).
  if ((move == M_SPIT_SHOT || move == M_SPIT_DIE || move == M_SPAWN) && clipped(at, slot)) {
    score += 4;
    *mask |= F_CLIP;
  }
  bool swept = world.player.state == PS_SWEEP || world.tick < sweep_until;
  if (swept && move != M_SWEEP && (is_contact || move == M_BRUTE_SWIPE || move == M_SPAWN || move == M_WADE)) {
    score += 4;
    *mask |= F_SWEEP;
  }
  if ((move == M_SPIT_SHOT || move == M_SPIT_DIE) && v2_dist(world.player.pos, at) < 3.0f) {
    score += 1;
    *mask |= F_NEAR;
  }
  if (move == M_WADE &&
      level_tile(&world.level, level_tile_of(at.x), level_tile_of(at.z)) != T_WATER) {
    score += 4;
    *mask |= F_DRY;
  }
  return score;
}

// Is a body at `o` standing between one at `at` and the camera?
static bool in_front(V2 o, V2 at)
{
  V2 d = v2_sub(o, at);
  float front = (d.x + d.z) * 0.70711f, side = (d.x - d.z) * 0.70711f;
  return front > 0.2f && front < 1.8f && fabsf(side) < 0.8f;
}

// On the screen's middle 60% (unless `anywhere`), with no wall or pillar within
// 2 m towards the camera and, for an enemy (`slot`, else -1), no other enemy
// standing just in front of it.
static bool in_view(V2 at, bool anywhere, int slot)
{
  float sx, sy;
  if (!gfx_project(v3(at.x, 0.9f, at.z), &sx, &sy)) return false;
  float m = anywhere ? 0.0f : 0.2f;
  if (sx < SCREEN_W * m || sx > SCREEN_W * (1 - m) || sy < SCREEN_H * m || sy > SCREEN_H * (1 - m)) return false;
  for (float d = 0.25f; d <= 2.0f; d += 0.25f)
    for (int side = -1; side <= 1; side++) {     // the body has some width
      float x = at.x + (d + side * 0.35f) * 0.70711f, z = at.z + (d - side * 0.35f) * 0.70711f;
      uint8_t t = level_tile(&world.level, level_tile_of(x), level_tile_of(z));
      if (t == T_WALL || t == T_PILLAR) return false;
    }
  for (int i = 0; slot >= 0 && i < MAX_ENEMIES; i++) {
    const Enemy *o = &world.enemies[i];
    if (i != slot && o->state != ES_NONE && in_front(o->pos, at)) return false;
  }
  return true;
}

static V2 subject_at(Strip *s)
{
  if (s->slot < 0) s->at = world.player.pos;
  else {
    const Enemy *e = &world.enemies[s->slot];
    if (e->state != ES_NONE && e->type == s->type) s->at = e->pos;
  }
  return s->at;
}

static void cap_add(int move, bool is_contact, int frame, V2 at, const uint16_t *from)
{
  if (cap_n >= MAX_CAPS) return;
  GfxShot *c = &cap[cap_n];
  int w, h;
  window_size(move, is_contact, &w, &h);
  *c = (GfxShot){.name = cap_name[cap_n], .w = w, .h = h, .from = from};
  snprintf(cap_name[cap_n], sizeof(cap_name[0]), "m-%s%s-%d", M_NAME[move], is_contact ? "-contact" : "", frame);
  if (!from) window_at(at, c->w, c->h, &c->x0, &c->y0);
  cap_n++;
}

static void ring_push(Ring *r, int move, V2 at, int slot)
{
  if (!r->px || cap_n >= MAX_CAPS) return;
  int k = r->n++ % CONTACT_PRE;
  GfxShot *c = &cap[cap_n++];
  *c = (GfxShot){.w = r->w, .h = r->h, .hold = r->px + k * r->w * r->h};
  window_at(at, r->w, r->h, &c->x0, &c->y0);
  r->tick[k] = world.tick;
  r->pos[k] = at;
  int mask = 0;
  r->score[k] = move < 0 ? 0 : frame_faults(move, true, at, slot, &mask);   // the hero's shared ring: see below
  r->mask[k] = mask | (move < 0 && (world.player.state == PS_SWEEP || world.tick < sweep_until) ? F_SWEEP : 0);
}

static void ring_close(Ring *r)
{
  free(r->px);
  r->px = NULL;
}

static bool ring_open(Ring *r, int w, int h)
{
  r->n = 0;
  if (r->px && (r->w != w || r->h != h)) ring_close(r);
  r->w = w;
  r->h = h;
  if (!r->px) r->px = malloc(CONTACT_PRE * w * h * sizeof(uint16_t));
  if (!r->px) debugf("STRIP nomem\n");
  return r->px != NULL;
}

static void faults_report(int move, bool is_contact, int mask)
{
  static const char *const WHY[] = {"hud", "sweep", "hero-near", "off-screen", "short-charge", "left-water"};
  char text[80];
  int n = 0;
  text[0] = 0;
  for (int i = 0; i < 6; i++)
    if (mask & (1 << i)) n += snprintf(text + n, sizeof(text) - n, "%s%s", n ? "," : "", WHY[i]);
  debugf("STRIP done %s%s faults=%s\n", M_NAME[move], is_contact ? "-contact" : "", n ? text : "none");
}

// The attack lands on this frame: write out what led up to it. The frames from
// here on are written as they happen. False if the strip kept so far is no worse.
static bool contact_land(int move, Ring *r)
{
  Strip *c = &contact[move];
  int held = r->n < CONTACT_PRE ? r->n : CONTACT_PRE;
  c->score = c->mask = 0;
  for (int i = 0; i < held; i++) {
    int k = (r->n - held + i) % CONTACT_PRE;
    c->score += r->score[k] + (r == &hero_ring && move != M_SWEEP && (r->mask[k] & F_SWEEP) ? 4 : 0);
    c->mask |= r->mask[k] & (move == M_SWEEP ? ~F_SWEEP : ~0);
  }
  // A charge must be seen running: long enough, and still moving just before it stops.
  if (move == M_BRUTE_CHARGE &&
      (v2_dist(c->from, c->at) < 3.0f || (held && v2_dist(r->pos[(r->n - held) % CONTACT_PRE], c->at) < 1.5f))) {
    c->score += 16;
    c->mask |= F_SHORT;
  }
  // The landing frame counts now, before anything is queued: a strip dropped
  // later on this same tick would free the ring under the frames queued here.
  int landing_mask = 0;
  if (c->score + frame_faults(move, true, c->at, c->slot, &landing_mask) >= best_contact[move]) return false;
  uint32_t first = held ? r->tick[(r->n - held) % CONTACT_PRE] : world.tick;
  debugf("STRIP start %s-contact step=1 run=%d tick=%lu\n", M_NAME[move], shot_run + 1, (unsigned long)first);
  debugf("STRIP contact %s-contact frame=%d tick=%lu\n", M_NAME[move], held + 1, (unsigned long)world.tick);
  for (int i = 0; i < held; i++)
    cap_add(move, true, i, c->at, r->px + (r->n - held + i) % CONTACT_PRE * r->w * r->h);
  c->frame = held;
  c->step = held + CONTACT_FRAMES - CONTACT_PRE;   // frames the finished strip will have
  c->landed = true;
  return true;
}

// Which strike strip an enemy's wind-up belongs to.
static int strike_of(const Enemy *e)
{
  if (e->type == EN_BOSS)
    return e->attack == ATK_SLAM ? M_BOSS_SLAM : e->attack == ATK_VOLLEY ? M_BOSS_VOLLEY
         : e->attack == ATK_SUMMON ? M_BOSS_SUMMON : M_BOSS_CLEAVE;
  return e->type == EN_HUSK ? M_HUSK_STRIKE : e->type == EN_SPITTER ? M_SPIT_SHOT
       : e->attack == ATK_CHARGE ? M_BRUTE_CHARGE : M_BRUTE_SWIPE;
}

// A charge ends where it ends, and the volley and the spit are loosed from
// range: these need not be near the middle of the screen. (The camera follows
// the hero, so the middle holds nothing more than 3 m from him.)
static bool anywhere_ok(int move) { return move == M_BRUTE_CHARGE || move == M_BOSS_VOLLEY || move == M_SPIT_SHOT; }

// Follow an enemy's attack. Returns 1 on the tick it lands, -1 if it was called
// off first (staggered, killed, cut short by the boss's second phase), else 0.
// The ticks are those of enemy.c.
static int strike_progress(Strip *s, int move)
{
  const Enemy *e = &world.enemies[s->slot];
  bool mine = e->state != ES_NONE && e->type == s->type && strike_of(e) == move;
  if (move == M_BOSS_SLAM) {          // lands on the circle's fuse, not the Prior's state
    if (mine && e->state == ES_ATTACK) s->committed = true;
    for (int i = 0; i < world.event_count; i++)
      if (world.events[i].type == EV_SLAM) return 1;
    return s->committed || (mine && e->state == ES_WINDUP) ? 0 : -1;
  }
  if (!mine) return -1;
  if (move == M_BRUTE_CHARGE) {       // lands where the charge ends
    if (e->state == ES_CHARGE) s->charging = true;
    else if (s->charging && (e->state == ES_STUNNED || e->state == ES_RECOVER)) return 1;
    return e->state == ES_WINDUP || e->state == ES_CHARGE ? 0 : -1;
  }
  int at = move == M_SPIT_SHOT || move == M_BOSS_VOLLEY || move == M_BOSS_SUMMON ? 1 : 2;
  if (e->state == ES_ATTACK && e->state_t >= at) return 1;
  return e->state == ES_WINDUP || e->state == ES_ATTACK ? 0 : -1;
}

// False if this one is not taken: one is being written, or the one kept is as good.
static bool motion_start(int which, int slot, int step)
{
  Strip *s = &strip[which];
  if (s->on || !best[which]) return false;
  V2 at = slot < 0 ? world.player.pos : world.enemies[slot].pos;
  int mask = 0, score = frame_faults(which, false, at, slot, &mask);
  if ((which == M_BOSS_VOLLEY || which == M_BOSS_SLAM) && clipped(at, slot)) { score += 8; mask |= F_CLIP; }
  if (score >= best[which]) return false;
  score -= frame_faults(which, false, at, slot, &mask);     // the first frame counts itself
  *s = (Strip){.on = true, .slot = slot, .step = step < 1 ? 1 : step,
               .type = slot < 0 ? 0 : world.enemies[slot].type, .at = at, .from = at, .score = score, .mask = mask};
  debugf("STRIP start %s step=%d run=%d tick=%lu\n", M_NAME[which], s->step, shot_run + 1,
         (unsigned long)world.tick);
  return true;
}

// Start whatever can start on this tick.
static void motion_triggers(void)
{
  const Player *p = &world.player;
  for (int i = 0; i < world.event_count; i++)
    if (world.events[i].type == EV_SWEEP) sweep_until = world.tick + SWEEP_SHOWS;
  if (p->state == PS_DEAD && p->state_t <= 1) motion_start(M_HERO_DIE, -1, 5);   // one chance only
  if (in_view(p->pos, false, -1)) {
    if (p->state == PS_ATTACK && p->state_t <= 1) motion_start(M_CUT1 + (p->combo > 2 ? 2 : p->combo), -1, 2);
    if (p->state == PS_SWEEP && p->state_t <= 1) motion_start(M_SWEEP, -1, 3);
    if (p->state == PS_LANCE && p->state_t <= 1) motion_start(M_LANCE, -1, 2);
    if (p->state == PS_DODGE && p->state_t <= 1) motion_start(M_DODGE, -1, 2);
    if (p->hurt_flash > 0 && p->state != PS_DEAD && p->state != PS_DODGE) motion_start(M_HURT, -1, 1);
  }
  for (int i = 0; i < MAX_ENEMIES; i++) {
    const Enemy *e = &world.enemies[i];
    if (e->state == ES_NONE) continue;
    bool boss = e->type == EN_BOSS;
    // Someone in the brine, for the foam round a wader's legs.
    if (!boss && e->state != ES_SPAWN && e->state != ES_DYING && enemy_alive(e) &&
        level_tile(&world.level, level_tile_of(e->pos.x), level_tile_of(e->pos.z)) == T_WATER &&
        in_view(e->pos, false, i))
      motion_start(M_WADE, i, 3);
    if (e->state_t > 1) continue;
    if (e->state == ES_SPAWN) {
      if (in_view(e->pos, true, i)) motion_start(boss ? M_BOSS_RISE : M_SPAWN, i, boss ? 8 : 3);
    } else if (e->state == ES_DYING) {
      // A fall is also hidden by the hero standing over it.
      if (in_view(e->pos, boss || e->type == EN_SPITTER, i) && (boss || !in_front(p->pos, e->pos)))
        motion_start(boss ? M_BOSS_DIE : e->type == EN_HUSK ? M_HUSK_DIE : e->type == EN_SPITTER ? M_SPIT_DIE
                     : M_BRUTE_DIE, i, boss ? 8 : 3);
    } else if (e->state == ES_WINDUP && e->state_t == 0) {
      int which = strike_of(e);
      if (!in_view(e->pos, anywhere_ok(which), i)) continue;
      int span = enemy_windup_ticks(e) + 12;              // the wind-up, the strike and the recovery
      if (which == M_BRUTE_CHARGE) span += 14;
      motion_start(which, i, (span + BURST_FRAMES - 1) / BURST_FRAMES);
      Strip *c = &contact[which];
      int w, h;
      window_size(which, true, &w, &h);
      if (M_HAS_CONTACT[which] && !c->on && best_contact[which] && ring_open(&ring[which], w, h))
        *c = (Strip){.on = true, .slot = i, .type = e->type, .at = e->pos, .from = e->pos};
    }
  }
}

// Called once a tick, after the rules have run.
static void motion_watch(void)
{
  const Player *p = &world.player;
  if (state != GS_PLAY && state != GS_DEAD && state != GS_VICTORY) return;
  motion_triggers();

  // The hero's attacks: they share one ring, which runs until all are clean.
  static const uint8_t hero_moves[] = {M_CUT1, M_CUT2, M_CUT3, M_SWEEP, M_LANCE};
  bool hit = false, swept = false, thrown = false, wanted = false;
  for (int i = 0; i < world.event_count; i++) {
    hit |= world.events[i].type == EV_HIT;
    swept |= world.events[i].type == EV_SWEEP;
    thrown |= world.events[i].type == EV_LANCE;
  }
  int windup = 0, active, recover;
  if (p->state == PS_ATTACK) player_attack_timing(p, &windup, &active, &recover);
  for (int i = 0; i < COUNT_OF(hero_moves); i++) {
    int m = hero_moves[i];
    Strip *c = &contact[m];
    if (!best_contact[m]) continue;
    wanted = true;
    if (c->on) continue;
    // A cut must connect: a swing through empty air shows no contact.
    bool lands = m == M_SWEEP ? swept : m == M_LANCE ? thrown
                 : p->state == PS_ATTACK && (p->combo > 2 ? 2 : p->combo) == m - M_CUT1 &&
                   p->state_t == windup + 1 && hit;
    if (lands && hero_ring.px && in_view(p->pos, false, -1)) {
      *c = (Strip){.on = true, .slot = -1, .at = p->pos};
      c->on = contact_land(m, &hero_ring);
    }
  }

  // Enemy attacks in progress.
  for (int m = 0; m < M_COUNT; m++) {
    Strip *c = &contact[m];
    if (!c->on || c->landed || c->slot < 0) continue;
    subject_at(c);
    int got = strike_progress(c, m);
    if (got == 0) continue;
    if (got > 0 && in_view(c->at, anywhere_ok(m), c->slot) && contact_land(m, &ring[m])) continue;
    c->on = false;                          // called off, hidden or no better: wait for another
    ring_close(&ring[m]);
  }

  // The frames of contact strips, from the landing tick on, then the rings.
  for (int m = 0; m < M_COUNT; m++) {
    Strip *c = &contact[m];
    if (!c->on) { continue; }
    V2 at = subject_at(c);
    if (c->landed) {
      c->score += frame_faults(m, true, at, c->slot, &c->mask);
      if (c->score >= best_contact[m]) {
        debugf("STRIP drop %s-contact\n", M_NAME[m]);
        c->on = false;
      } else {
        cap_add(m, true, c->frame, at, NULL);
        if (++c->frame >= c->step) {
          c->on = false;
          best_contact[m] = c->score;
          faults_report(m, true, c->mask);
        }
      }
      if (!c->on) ring_close(&ring[m]);       // its held frames went out on an earlier tick
    } else {
      ring_push(&ring[m], m, at, c->slot);
    }
  }
  if (wanted) {
    if (hero_ring.px || ring_open(&hero_ring, BURST_W, BURST_H)) ring_push(&hero_ring, -1, p->pos, -1);
  } else if (hero_ring.px && !contact[M_LANCE].on && !contact[M_SWEEP].on && !contact[M_CUT3].on &&
             !contact[M_CUT2].on && !contact[M_CUT1].on) {
    ring_close(&hero_ring);
  }

  // The sampled strips.
  for (int m = 0; m < M_COUNT; m++) {
    Strip *s = &strip[m];
    if (!s->on) continue;
    V2 at = subject_at(s);
    bool drop = false;
    if (s->slot >= 0 && !s->committed && (M_HAS_CONTACT[m] || m == M_BOSS_VOLLEY || m == M_BOSS_SUMMON)) {
      int got = strike_progress(s, m);
      // A charge is the move from the moment it starts.
      if (m == M_BRUTE_CHARGE && s->charging && got == 0) s->committed = true;
      if (got > 0) s->committed = true;
      drop = got < 0 || (got > 0 && m != M_BRUTE_CHARGE && !in_view(at, anywhere_ok(m), s->slot));
    }
    if (m == M_WADE) {                       // a wader that dies or goes is not wading
      const Enemy *e = &world.enemies[s->slot];
      drop = e->state == ES_NONE || e->state == ES_DYING || e->type != s->type;
    }
    if (!drop && s->wait > 0) { s->wait--; continue; }
    if (!drop) {
      s->score += frame_faults(m, false, at, s->slot, &s->mask);
      if (m == M_BRUTE_CHARGE && s->frame == BURST_FRAMES - 1 && v2_dist(s->from, at) < 3.0f) {
        s->score += 16;
        s->mask |= F_SHORT;
      }
      drop = s->score >= best[m];
    }
    if (drop) {
      debugf("STRIP drop %s\n", M_NAME[m]);
      s->on = false;
      continue;
    }
    cap_add(m, false, s->frame, at, NULL);
    s->wait = s->step - 1;
    if (++s->frame >= BURST_FRAMES) {
      s->on = false;
      best[m] = s->score;
      faults_report(m, false, s->mask);
    }
  }
}

// At the end of the run: say which strips never found a usable subject.
static void motion_missing(void)
{
  for (int m = 0; m < M_COUNT; m++) {
    // A half-written attempt must not replace a finished one.
    if (strip[m].on && best[m] != NO_STRIP) debugf("STRIP drop %s\n", M_NAME[m]);
    if (contact[m].on && contact[m].landed && best_contact[m] != NO_STRIP) debugf("STRIP drop %s-contact\n", M_NAME[m]);
    if (best[m] == NO_STRIP && !strip[m].on) debugf("STRIP missing %s\n", M_NAME[m]);
    if (M_HAS_CONTACT[m] && best_contact[m] == NO_STRIP) debugf("STRIP missing %s-contact\n", M_NAME[m]);
  }
}
#endif

static void set_state(GameState next)
{
  state = next;
  state_frames = 0;
}

static int heap_used_kb(void)
{
  heap_stats_t h;
  sys_get_heap_stats(&h);
  return h.used / 1024;
}

// ---- Measuring ----------------------------------------------------------------------
// Per-frame timings gathered into five-second windows (and, in a BENCH build,
// per place over the whole run). Two times are kept for each frame:
//   ms    the loop period, what the player gets. The display only swaps on a
//         vertical blank, so with the cap off it is never under one refresh.
//   work  what the frame would take on its own: CPU time plus the time the
//         RDP had commands waiting. The two run side by side, so this is an
//         upper estimate, and time spent only in the RSP is in neither.
#define LOAD_LOOP_MS 250.0f        // a longer loop is a level build, not a frame
#define OVER_MS 33.34f             // work beyond this does not fit in 30 fps
#if BENCH
#define LATE_MS 34.5f              // uncapped, a loop this long has not kept up with 30 fps
#else
#define LATE_MS 41.7f              // capped, a period of three or more NTSC refreshes
#endif
#define PLACE_CORRIDOR MAX_ROOMS
#define PLACE_INVENTORY (MAX_ROOMS + 1)
#define PLACES (MAX_ROOMS + 2)

// The RDP's counters tick at the RCP's 62.5 MHz.
static float rdp_ms(uint32_t ticks) { return ticks / 62500.0f; }

typedef struct {
  int frames, over, late, loads, tris_peak;
  float ms_sum, ms_max, work_sum, work_max, cpu_sum;
  float period_sum, buf_sum, span_sum, tmem_sum;      // the RDP counters, in ms
  float rsp_sum;                                      // BENCH: see the RSP timer below
  int rsp_n;
  float part[PT_COUNT];
} Meter;

static Meter window, held;
static uint64_t window_since;
static int held_no, held_room;
static bool held_inventory;
#if BENCH
static Meter place[PLACES], worst;
static int worst_room, run_tris;
static bool worst_inventory;
static float run_work_max, run_ms_max;
static int page_frames;            // measured frames that also drew a page (L): they cost extra
#endif

#if BENCH
// ---- The RSP timer ------------------------------------------------------------
// A syncpoint goes in after each frame's last command and the RSP raises an
// interrupt when it gets there. A frame's RSP time runs from when its commands
// started to be queued, or from the previous frame's syncpoint if the RSP was
// still busy then, to its own. It is an upper bound: it includes the RSP waiting
// for the RDP or for the CPU to queue more, and the audio mixed in between.
#define RSP_SLOTS 8
static rspq_syncpoint_t rsp_sync[RSP_SLOTS];
static uint64_t rsp_from[RSP_SLOTS], rsp_last_done;
static volatile uint32_t rsp_sent, rsp_seen;
static uint64_t rsp_ticks;          // not yet collected by the meter
static int rsp_count;

// In the SP interrupt, or with interrupts off.
static void rsp_collect(void)
{
  while (rsp_seen != rsp_sent && rspq_syncpoint_check(rsp_sync[rsp_seen % RSP_SLOTS])) {
    uint64_t now = get_ticks(), from = rsp_from[rsp_seen % RSP_SLOTS];
    if (rsp_last_done > from) from = rsp_last_done;
    if (now - from < TICKS_FROM_MS(250)) {      // longer is a level build
      rsp_ticks += now - from;
      rsp_count++;
    }
    rsp_last_done = now;
    rsp_seen++;
  }
}

// Called after gfx_end(); `from` is when the frame's first command could be queued.
static void rsp_mark(uint64_t from)
{
  if (rsp_sent - rsp_seen >= RSP_SLOTS) return;
  // Interrupts stay on here: creating a syncpoint can wait on an earlier one.
  rspq_syncpoint_t sync = rspq_syncpoint_new();
  disable_interrupts();
  rsp_sync[rsp_sent % RSP_SLOTS] = sync;
  rsp_from[rsp_sent % RSP_SLOTS] = from;
  rsp_sent++;
  rsp_collect();
  enable_interrupts();
  rspq_flush();
}
#endif

static float meter_pct(float part, float whole) { return whole > 0.0f ? 100.0f * part / whole : 0.0f; }

static void meter_add(Meter *m, float work, int tris, float rsp_ms, int rsp_n)
{
  GfxRdp r = gfx_rdp_counters();
  m->frames++;
  m->over += work > OVER_MS;
  m->late += frame_ms > LATE_MS;
  m->tris_peak = maxi(m->tris_peak, tris);
  m->ms_sum += frame_ms;
  m->ms_max = fmaxf(m->ms_max, frame_ms);
  m->work_sum += work;
  m->work_max = fmaxf(m->work_max, work);
  m->cpu_sum += cpu_ms;
  m->period_sum += rdp_ms(r.clock);
  m->buf_sum += rdp_ms(r.buf_busy);
  m->span_sum += rdp_ms(r.pipe_busy);
  m->tmem_sum += rdp_ms(r.tmem_busy);
  m->rsp_sum += rsp_ms;
  m->rsp_n += rsp_n;
  for (int i = 0; i < PT_COUNT; i++) m->part[i] += part_ms[i];
}

static void meter_restart(void)
{
  window = (Meter){0};
  window_since = get_ticks();
}

#if BENCH
// A window is the worst so far if its mean period is the longest: work holds
// no RSP time, so it would pass over a window the RSP made slow.
static void bench_rank(const Meter *m, int room, bool inventory)
{
  if (m->frames < 30) return;
  if (worst.frames && m->ms_sum / m->frames <= worst.ms_sum / worst.frames) return;
  worst = *m;
  worst_room = room;
  worst_inventory = inventory;
}

static void bench_report(void)
{
  bench_rank(&window, level_room_at(&world.level, world.player.pos, 0.0f), false);
  debugf("BENCH done peak_tris=%d worst_work_ms=%.2f worst_period_ms=%.2f page_frames=%d\n", run_tris,
         (double)run_work_max, (double)run_ms_max, page_frames);
  for (int i = 0; i < PLACES; i++) {
    const Meter *m = &place[i];
    if (!m->frames) continue;
    debugf("BENCH place=%d frames=%d work_ms=%.2f period_ms=%.2f cpu_ms=%.2f load_pct=%.1f over33=%d late=%d "
           "tris_peak=%d period_max_ms=%.2f rsp_ms=%.2f\n", i, m->frames, (double)(m->work_sum / m->frames),
           (double)(m->ms_sum / m->frames), (double)(m->cpu_sum / m->frames),
           (double)meter_pct(m->buf_sum, m->period_sum), m->over, m->late, m->tris_peak, (double)m->ms_max,
           (double)(m->rsp_sum / maxi(1, m->rsp_n)));
  }
}
#endif

// Called once a loop, after the frame has been timed.
static void meter_frame(void)
{
  int tris = gfx_tri_count();
#if AUTOPLAY
  if (state == GS_PLAY) tris_frame(tris);
#endif
  // The loop that builds a level takes long enough to wrap the RDP's 24-bit
  // counters, and one such value would swamp five seconds of averages.
  float rsp_ms = 0.0f;
  int rsp_n = 0;
#if BENCH
  disable_interrupts();
  rsp_ms = TICKS_TO_US(rsp_ticks) / 1000.0f;
  rsp_n = rsp_count;
  rsp_ticks = 0;
  rsp_count = 0;
  enable_interrupts();
#endif
  if (frame_ms > LOAD_LOOP_MS) {
    window.loads++;
    return;
  }
  float work = cpu_ms + rdp_ms(gfx_rdp_counters().buf_busy);
  meter_add(&window, work, tris, rsp_ms, rsp_n);
#if BENCH
  if (state == GS_PLAY || state == GS_INVENTORY) {
    int room = level_room_at(&world.level, world.player.pos, 0.0f);
    meter_add(&place[state == GS_INVENTORY ? PLACE_INVENTORY : room >= 0 ? room : PLACE_CORRIDOR], work, tris,
              rsp_ms, rsp_n);
    page_frames += perf_page != 0;
    run_tris = maxi(run_tris, tris);
    run_work_max = fmaxf(run_work_max, work);
    run_ms_max = fmaxf(run_ms_max, frame_ms);
  }
#endif

  if (TICKS_TO_US(get_ticks() - window_since) < PERF_LOG_SECONDS * 1000000ull) return;
  held = window;
  held_no++;
  held_room = level_room_at(&world.level, world.player.pos, 0.0f);
  held_inventory = state == GS_INVENTORY;
#if BENCH
  if (state == GS_PLAY || state == GS_INVENTORY) bench_rank(&held, held_room, held_inventory);
#endif
#if AUTOPLAY
  const Meter *h = &held;
  float n = (float)h->frames;
  debugf("PERF fps=%.1f frame_ms_avg=%.2f frame_ms_max=%.2f tris=%d draws=%d enemies=%d heap_used_kb=%d "
         "room=%d state=%s cpu_ms_avg=%.2f sim_ms=%.2f scene_ms=%.2f render_ms=%.2f hud_ms=%.2f sound_ms=%.2f "
         "wait_ms=%.2f texts=%d rects=%d period_ms=%.2f rdp_buf_ms=%.2f rdp_load_pct=%.1f rdp_span_ms=%.2f "
         "rdp_tmem_ms=%.2f work_ms_avg=%.2f work_ms_max=%.2f over33=%d late=%d tris_peak=%d loads=%d\n",
         (double)display_get_fps(), (double)(h->ms_sum / n), (double)h->ms_max, tris, gfx_draw_count(),
         world_enemies_alive(&world), heap_used_kb(), held_room, STATE_NAME[state],
         (double)(h->cpu_sum / n), (double)(h->part[PT_SIM] / n), (double)(h->part[PT_SCENE] / n),
         (double)(h->part[PT_RENDER] / n), (double)(h->part[PT_HUD] / n), (double)(h->part[PT_SOUND] / n),
         (double)(h->part[PT_END] / n), gfx_text_count(), gfx_rect_count(), (double)(h->period_sum / n),
         (double)(h->buf_sum / n), (double)meter_pct(h->buf_sum, h->period_sum), (double)(h->span_sum / n),
         (double)(h->tmem_sum / n), (double)(h->work_sum / n), (double)h->work_max, h->over, h->late,
         h->tris_peak, h->loads);
#if BENCH
  debugf("PERFRSP rsp_ms=%.2f frames=%d\n", (double)(h->rsp_sum / maxi(1, h->rsp_n)), h->rsp_n);
#endif
#endif
  meter_restart();
}

// ---- Saving ---------------------------------------------------------------------

static void save_profile(void)
{
#if SHOTS || BENCH
  return;                          // screenshot and benchmark runs never touch the save
#endif
  if (savefile_write(&profile)) debugf("SAVE ok seq=%lu\n", (unsigned long)savefile_seq());
  else debugf("SAVE skipped: no eeprom\n");
}

static void checkpoint(void)
{
  world_export_profile(&world, &profile);
  save_profile();
}

// ---- State changes ----------------------------------------------------------------

static void start_run(void)
{
  uint32_t seed = frame_no * 2654435761u + profile.kills + profile.deaths;
#if SHOTS
  seed = SHOT_SEED + profile.depth;
#elif BENCH
  seed = BENCH_SEED + profile.depth;
#elif DEPTH
  seed = BENCH_SEED + profile.depth + 977u * profile.deaths;   // a lost run is not played again move for move
#endif
#if BENCH
  bench_inv_done = false;
  page_frames = 0;
  meter_restart();                 // the first window starts with the run, not the title
#endif
  world_init(&world, &profile, seed);
  scene_reset(&world);
  fx_reset();
  hud_reset(&world);
  input_flush();                   // presses made on the previous screen do not carry over
  cam = v3(world.player.pos.x, 0.9f, world.player.pos.z);
  cam_zoom = 1.0f;
  cam_lean = 0.0f;
  sim_debt = 0;
  save_pending = false;
  sound_music(MUSIC_CRYPT);
#if AUTOPLAY
  bot_init(&bot, seed, 90);
#endif
#if SHOTS
  if (shot_run == 1) bot_init(&bot, seed, 0);   // the second run exists to be lost
  sweep_until = 0;                              // the new run counts its ticks from the start
#endif
  debugf("RUN start depth=%d level=%d seed=%lu\n", world.depth, world.player.level, (unsigned long)seed);
  set_state(GS_PLAY);
}

// The character a new game starts with. A DEPTH=n measuring build starts with
// the one the balance simulator assumes at that depth.
static void profile_fresh(void)
{
#if DEPTH
  profile_for_depth(&profile, DEPTH, 777);
#else
  profile_new(&profile);
#endif
}

static void open_title(void)
{
  Profile saved;
  bool have = savefile_load(&saved);
#if SHOTS || BENCH || DEPTH
  have = false;                    // always the same character
#endif
  if (have) {
    profile = saved;
    debugf("LOAD ok level=%d depth=%d\n", saved.level, saved.depth);
  } else {
    profile_fresh();
    debugf("LOAD none\n");
  }
  // A quiet copy of the dungeon to drift through behind the menu.
  world_init(&world, &profile, 1);
  scene_reset(&world);
  fx_reset();
  ui_title_open(have ? &saved : NULL);
  sound_music(MUSIC_CRYPT);
  set_state(GS_TITLE);
}

static void title_choice(TitleChoice choice)
{
  if (choice == TITLE_CONTINUE) {
    start_run();
  } else if (choice == TITLE_NEW) {
    profile_fresh();
    save_profile();
    set_state(GS_INTRO);
  }
}

static void open_inventory(void)
{
  inv_changed = false;
  ui_inventory_open();
  set_state(GS_INVENTORY);
}

static void close_inventory(void)
{
  if (inv_changed) checkpoint();
  input_flush();
  sim_debt = 0;
  set_state(GS_PLAY);
}

static void end_run(GameState screen)
{
  world_export_profile(&world, &profile);
  debugf("%s depth=%d level=%d kills=%lu ticks=%lu damage_taken=%lu\n",
         screen == GS_DEAD ? "DEATH" : "VICTORY", world.depth, world.player.level,
         (unsigned long)world.kills, (unsigned long)world.tick, (unsigned long)world.damage_taken);
#if AUTOPLAY
  tris_report();
#endif
#if BENCH
  bench_report();
#endif
  save_profile();
  set_state(screen);
}

// ---- Simulation -------------------------------------------------------------------

static void sim_tick(void)
{
  Input in = {0};
  if (state == GS_PLAY) {
#if AUTOPLAY
    in = bot_think(&bot, &world);
#else
    in = input_game();
#endif
  }
  world_step(&world, &in);
  scene_tick(&world);
  for (int i = 0; i < world.event_count; i++) {
    const Event *e = &world.events[i];
    fx_event(&world, e);
    sound_event(&world, e);
    hud_event(&world, e);
    if (e->type == EV_ROOM_CLEAR) save_pending = true;
  }
  fx_tick(&world);
  hud_tick(&world);
  anim_time += TICK_DT;

#if BENCH
  if (state == GS_PLAY && !bench_inv_done && world.tick >= BENCH_INVENTORY_TICK && world.run_state == RUN_PLAYING) {
    bench_inv_done = true;
    open_inventory();
    meter_restart();
  }
#endif

#if SHOTS
  if (MOTION) {
    motion_watch();
    if (state == GS_PLAY && shot_run == 1 && world.tick >= 240 && world.player.hp > 1) world.player.hp = 1;
  } else if (state == GS_PLAY && shot_run == 0) {
    if (world.tick % SHOT_EVERY == SHOT_EVERY / 2) shot("play-t%04lu", (unsigned long)world.tick);
    if (!boss_shot_done && world.boss_slot >= 0 && ++boss_ticks == 75) {
      boss_shot_done = true;
      shot("boss-arrives");
    }
    if (!inv_shot_done && world.tick == 1500) open_inventory();
  } else if (state == GS_PLAY) {
    if (world.tick == 150) shot("second-run-depth-2");
    if (world.tick >= 240 && world.player.hp > 1) world.player.hp = 1;
  }
#endif

  // The camera eases after the hero, and leans in when a run ends.
  const Player *p = &world.player;
  // While the Prior stands or falls near by, the view moves far enough toward him
  // to hold him whole, but never so far that the hero nears an edge. All of it in
  // metres as seen on screen: up is (-1,-1) on the floor, right is (1,-1), and a
  // metre of floor or of height shows as 0.74 or 0.67 of a metre going up.
  static float cam_side;
  float want_up = 0.0f, want_side = 0.0f, want_y = 0.9f;
  const Enemy *boss = NULL;               // by type: the rules drop boss_slot the moment he dies
  for (int i = 0; i < MAX_ENEMIES; i++)
    if (world.enemies[i].type == EN_BOSS && world.enemies[i].state != ES_NONE) boss = &world.enemies[i];
  float want_zoom = 1.0f;
  if (boss) {
    if (boss->state != ES_DYING) want_up = -0.16f; // his bar runs along the bottom
    float dx = boss->pos.x - p->pos.x, dz = boss->pos.z - p->pos.z;
    float near = clampf((10.5f - sqrtf(dx * dx + dz * dz)) / 2.5f, 0.0f, 1.0f);
    float up = (-dx - dz) * 0.5255f, side = (dx - dz) * 0.7071f;    // his feet, from the hero's
    bool show = boss->state == ES_SPAWN || boss->state == ES_DYING;
    bool tall = boss->state == ES_SPAWN ||
                (boss->state != ES_DYING && (boss->attack == ATK_SLAM || boss->attack == ATK_SUMMON) &&
                 boss->state != ES_CHASE);
    // How far he reaches above and below his feet; dying, he ends up lying toward where he faces.
    float high = tall ? 4.0f : 3.0f, low = 0.0f;
    if (boss->state == ES_DYING) {
      float lies = (-boss->facing.x - boss->facing.z) * 0.5255f * 3.4f;
      high = fmaxf(3.0f, lies + 0.6f);
      low = fminf(0.0f, lies);
    }
    float lean = show ? 0.70f : 0.35f;
    float v = up * lean;
    v = fmaxf(v, up + high - 3.15f);              // his top under the upper edge
    v = fminf(v, up + low + (boss->state == ES_DYING ? 2.4f : 1.35f));   // his feet above the bar
    v = fminf(v, 1.6f);                           // the hero stays 40 pixels off the bottom
    v = fmaxf(v, -1.4f);                          // and off the top
    float h = clampf(side * lean, -3.2f, 3.2f);
    want_up += (v * 0.9523f + 0.16f) * near;      // per floor axis: 1 / (0.74 * 1.414)
    want_side = h * 0.7071f * near;
    if (tall) want_y += 0.35f * near;
    if (tall || show) want_zoom = 1.0f + 0.07f * near;   // a step back, to get all of him in
  }
  cam_lean += (want_up - cam_lean) * 0.18f;
  cam_side = world.tick < 2 ? 0.0f : cam_side + (want_side - cam_side) * 0.18f;
  cam.x += (p->pos.x - cam_lean + cam_side - cam.x) * 0.24f;
  cam.z += (p->pos.z - cam_lean - cam_side - cam.z) * 0.24f;
  cam.y += (want_y - cam.y) * 0.18f;
  cam_zoom += ((world.run_state == RUN_PLAYING ? want_zoom : 0.86f) - cam_zoom) *
              (want_zoom > cam_zoom && world.run_state == RUN_PLAYING ? 0.12f : 0.04f);

#if AUTOPLAY
  if (state == GS_PLAY && world.run_state == RUN_PLAYING && bot_manage_inventory(&world)) {
    for (int i = 0; i < EQUIP_SLOTS && !legendary_shown; i++) {
      if (p->equip[i].rarity != RARITY_LEGENDARY) continue;
      legendary_shown = true;        // show off the first legendary the bot puts on
      open_inventory();
      ui_inventory_show_equipped(i);
    }
  }
#endif

  if (state == GS_PLAY && world.run_state == RUN_DEAD) end_run(GS_DEAD);
  else if (state == GS_PLAY && world.run_state == RUN_VICTORY) end_run(GS_VICTORY);
}

// Run however many ticks the last frame's duration calls for.
static void simulate(float dt)
{
  sim_debt += dt;
  int steps = 0;
  while (sim_debt >= TICK_DT * 0.5f && steps < MAX_STEPS_PER_FRAME) {
    sim_debt -= TICK_DT;
    steps++;
    sim_tick();
    if (state == GS_INVENTORY) break;
  }
  if (sim_debt > TICK_DT) sim_debt = 0;      // too far behind: slow down rather than spiral

  if (state == GS_PLAY) {
    sound_music(world.boss_slot >= 0 ? MUSIC_PRIOR : MUSIC_CRYPT);
    if (save_pending) {
      save_pending = false;
      checkpoint();
    }
  }
}

// ---- Per-state update ---------------------------------------------------------------

static void update(float dt)
{
  const MenuInput *m = input_menu();
  if (m->perf) perf_page = (perf_page + 1) % 3;

  switch (state) {
    case GS_TITLE:
      title_time += dt;
#if SHOTS
      if (state_frames <= tour_stops() * TOUR_FRAMES) {
        if (state_frames % TOUR_FRAMES == 0) {
          int stop = state_frames / TOUR_FRAMES - 1;
          shot("room%d-%s", stop / 2 + 1, stop % 2 ? "middle" : "corner");
        }
      } else if (state_frames == tour_stops() * TOUR_FRAMES + 30 && !MOTION) {
        shot("title");
      } else if (state_frames >= tour_stops() * TOUR_FRAMES + 40) {
        title_choice(TITLE_NEW);
      }
#elif BENCH || DEPTH
      if (state_frames >= AUTO_TITLE_FRAMES) title_choice(TITLE_NEW);
#elif AUTOPLAY
      if (state_frames >= AUTO_TITLE_FRAMES) title_choice(savefile_load(&profile) ? TITLE_CONTINUE : TITLE_NEW);
#else
      title_choice(ui_title_update(m));
#endif
      break;

    case GS_INTRO:
#if SHOTS
      if (state_frames == 45 && !MOTION) shot("intro");
#endif
#if AUTOPLAY
      if (state_frames >= AUTO_TITLE_FRAMES) start_run();
#else
      if (state_frames > 20 && (m->ok || m->start)) {
        sound_play(SFX_UI_OK);
        start_run();
      }
#endif
      break;

    case GS_PLAY:
      if (m->start) open_inventory();
      else simulate(dt);
      break;

    case GS_INVENTORY:
#if SHOTS
      if (state_frames == 30 && !inv_shot_done && !MOTION) {
        inv_shot_done = true;
        shot("inventory");
      }
#endif
#if BENCH
      if (state_frames >= BENCH_INVENTORY_FRAMES) close_inventory();
#elif AUTOPLAY
      if (state_frames >= AUTO_TITLE_FRAMES) close_inventory();
#else
      if (!ui_inventory_update(&world, m, &inv_changed)) close_inventory();
#endif
      break;

    case GS_DEAD:
    case GS_VICTORY:
      simulate(dt);                          // keeps the death and exit animations moving
#if SHOTS
      if (state_frames == 100 && !MOTION) shot(state == GS_DEAD ? "death" : "victory");
      if (state_frames == 104 && shot_run == 0) {
        shot_run = 1;                        // one more run, to see the death screen
        start_run();
      } else if (state_frames == 104 && !shots_done) {
        shots_done = true;
        if (MOTION) motion_missing();
        debugf("SHOTS done\n");
      }
#elif BENCH
      // The run is over: the summary stays up until the console is reset.
#elif AUTOPLAY
      if (state_frames >= AUTO_SCREEN_FRAMES) start_run();
#else
      if (state_frames > END_SCREEN_LOCK && (m->ok || m->start)) {
        sound_play(SFX_UI_OK);
        start_run();
      }
#endif
      break;
  }
}

// ---- Drawing ------------------------------------------------------------------------

// ---- The held page ------------------------------------------------------------------
// Numbers gathered over five seconds and then left still, so they can be read
// and photographed.

static const char *room_name(int room)
{
  return room >= 0 ? world.level.rooms[room].name : "corridor";
}

// ares leaves the buffer counter at (all but) zero: report that as no counter.
static bool has_load(const Meter *m) { return m->buf_sum > 0.05f * m->frames; }

static void draw_held(void)
{
  gfx_rect(SAFE_X - 2, 48, SAFE_R, 124, RGBA32(0, 0, 0, 255));   // opaque: no blending to measure
  const Meter *h = &held;
  if (!h->frames) {
    gfx_text(FONT_SMALL, ST_WHITE, AL_LEFT, SAFE_X, 50, "measuring %d s...  floor%d vi%d light%d hud%d d%d",
             PERF_LOG_SECONDS, FLOOR_FAST, VI_DEDITHER, LEVEL_LIGHTS, HUD, world.depth);
    return;
  }
  float n = (float)h->frames;
  gfx_text(FONT_SMALL, ST_GOLD, AL_LEFT, SAFE_X, 50, "#%d %s  floor%d vi%d light%d hud%d d%d", held_no,
           held_inventory ? "inventory" : room_name(held_room), FLOOR_FAST, VI_DEDITHER, LEVEL_LIGHTS, HUD, world.depth);
  gfx_text(FONT_SMALL, ST_WHITE, AL_LEFT, SAFE_X, 62, "work ms  mean %.1f  worst %.1f  over33 %d",
           (double)(h->work_sum / n), (double)h->work_max, h->over);
#if BENCH
  gfx_text(FONT_SMALL, ST_WHITE, AL_LEFT, SAFE_X, 74, "period %.1f/%.1f  late %d  rsp %.1f",
           (double)(h->ms_sum / n), (double)h->ms_max, h->late, (double)(h->rsp_sum / maxi(1, h->rsp_n)));
#else
  gfx_text(FONT_SMALL, ST_WHITE, AL_LEFT, SAFE_X, 74, "period   mean %.1f  worst %.1f  late %d",
           (double)(h->ms_sum / n), (double)h->ms_max, h->late);
#endif
  if (has_load(h))
    gfx_text(FONT_SMALL, ST_WHITE, AL_LEFT, SAFE_X, 86, "cpu %.1f  load %.0f%% %.1fms  tris %d",
             (double)(h->cpu_sum / n), (double)meter_pct(h->buf_sum, h->period_sum), (double)(h->buf_sum / n),
             h->tris_peak);
  else     // no RDP counters here, so work is the CPU alone
    gfx_text(FONT_SMALL, ST_WHITE, AL_LEFT, SAFE_X, 86, "cpu %.1f  load n/a (work=cpu)  tris %d",
             (double)(h->cpu_sum / n), h->tris_peak);
  gfx_text(FONT_SMALL, ST_GREY, AL_LEFT, SAFE_X, 98, "sim %.1f scene %.1f rdr %.1f hud %.1f",
           (double)(h->part[PT_SIM] / n), (double)(h->part[PT_SCENE] / n), (double)(h->part[PT_RENDER] / n),
           (double)(h->part[PT_HUD] / n));
  gfx_text(FONT_SMALL, ST_GREY, AL_LEFT, SAFE_X, 110, "snd %.1f wait %.1f span %.0f%% tmem %.0f%%",
           (double)(h->part[PT_SOUND] / n), (double)(h->part[PT_END] / n),
           (double)meter_pct(h->span_sum, h->period_sum), (double)meter_pct(h->tmem_sum, h->period_sum));
}

#if BENCH
// The end of a benchmark run: the worst window, the peaks, and every place.
// Times are milliseconds, "mean/worst" where there are two.
static void draw_summary(void)
{
  gfx_rect(SAFE_X - 2, 20, SAFE_R + 2, 220, RGBA32(0, 0, 0, 255));
  gfx_text(FONT_SMALL, ST_GOLD, AL_LEFT, SAFE_X, 22, "BENCH done  floor%d vi%d light%d hud%d depth%d",
           FLOOR_FAST, VI_DEDITHER, LEVEL_LIGHTS, HUD, world.depth);
  const Meter *w = &worst;
  float n = w->frames ? (float)w->frames : 1.0f;
  gfx_text(FONT_SMALL, ST_WHITE, AL_LEFT, SAFE_X, 34, "slowest window: %s",
           worst_inventory ? "inventory" : room_name(worst_room));
  gfx_text(FONT_SMALL, ST_WHITE, AL_LEFT, SAFE_X, 46, "period %.1f/%.1f  late %d  over33 %d",
           (double)(w->ms_sum / n), (double)w->ms_max, w->late, w->over);
  gfx_text(FONT_SMALL, ST_WHITE, AL_LEFT, SAFE_X, 58, "cpu %.1f  rsp %.1f  load %.0f%%  work %.1f",
           (double)(w->cpu_sum / n), (double)(w->rsp_sum / maxi(1, w->rsp_n)),
           (double)meter_pct(w->buf_sum, w->period_sum), (double)(w->work_sum / n));
  gfx_text(FONT_SMALL, ST_WHITE, AL_LEFT, SAFE_X, 70, "run: tris %d  worst %.1f/%.1f",
           run_tris, (double)run_work_max, (double)run_ms_max);
  if (page_frames)
    gfx_text(FONT_SMALL, ST_RED, AL_LEFT, SAFE_X, 82, "L page drawn on %d frames: run again", page_frames);
  static const char *const HEAD[] = {"n", "avg", "max", "late", "rsp", "load"};
  static const int COL[] = {139, 170, 206, 236, 267, 296};
  for (int c = 0; c < 6; c++) gfx_text(FONT_SMALL, ST_GREY, AL_RIGHT, COL[c], 96, "%s", HEAD[c]);
  float y = 110;
  for (int i = 0; i < PLACES; i++) {
    const Meter *r = &place[i];
    if (!r->frames) continue;
    float f = (float)r->frames;
    const char *name = i == PLACE_INVENTORY ? "inventory" : room_name(i < PLACE_CORRIDOR ? i : -1);
    if (!strncmp(name, "The ", 4)) name += 4;            // the columns need the room
    gfx_text(FONT_SMALL, ST_WHITE, AL_LEFT, SAFE_X, y, "%.13s", name);
    gfx_text(FONT_SMALL, ST_WHITE, AL_RIGHT, COL[0], y, "%d", r->frames);
    gfx_text(FONT_SMALL, ST_WHITE, AL_RIGHT, COL[1], y, "%.1f", (double)(r->ms_sum / f));
    gfx_text(FONT_SMALL, ST_WHITE, AL_RIGHT, COL[2], y, "%.1f", (double)r->ms_max);
    gfx_text(FONT_SMALL, ST_WHITE, AL_RIGHT, COL[3], y, "%d", r->late);
    gfx_text(FONT_SMALL, ST_WHITE, AL_RIGHT, COL[4], y, "%.1f", (double)(r->rsp_sum / maxi(1, r->rsp_n)));
    if (has_load(r))
      gfx_text(FONT_SMALL, ST_WHITE, AL_RIGHT, COL[5], y, "%.0f", (double)meter_pct(r->buf_sum, r->period_sum));
    else gfx_text(FONT_SMALL, ST_GREY, AL_RIGHT, COL[5], y, "n/a");
    y += 12;
  }
}

// All that a measured frame carries unless L asks for more: enough to see that
// the run is going and whether the core reports the RDP's load.
static void draw_bench_line(void)
{
  if (!held.frames) return;
  if (has_load(&held))
    gfx_text(FONT_SMALL, ST_GREY, AL_CENTER, 185, SAFE_Y, "#%d load %.0f%%", held_no,
             (double)meter_pct(held.buf_sum, held.period_sum));
  else gfx_text(FONT_SMALL, ST_GREY, AL_CENTER, 185, SAFE_Y, "#%d load n/a", held_no);
}
#endif

static void draw_perf(void)
{
  gfx_rect(SAFE_X - 2, 48, SAFE_R, 136, RGBA32(0, 0, 0, 150));
  GfxRdp r = gfx_rdp_counters();
  gfx_text(FONT_SMALL, ST_WHITE, AL_LEFT, SAFE_X, 110, "period %.1f load %.0f%% span %.1f tmem %.1f",
           (double)rdp_ms(r.clock), (double)meter_pct(r.buf_busy, r.clock), (double)rdp_ms(r.pipe_busy),
           (double)rdp_ms(r.tmem_busy));
  gfx_text(FONT_SMALL, ST_WHITE, AL_LEFT, SAFE_X, 122, "floor %d vi %d lights %d hud %d (span: +idle)",
           FLOOR_FAST, VI_DEDITHER, LEVEL_LIGHTS, HUD);
  gfx_text(FONT_SMALL, ST_WHITE, AL_LEFT, SAFE_X, 86, "sim %.1f scene %.1f rdr %.1f hud %.1f",
           (double)part_ms[PT_SIM], (double)part_ms[PT_SCENE], (double)part_ms[PT_RENDER],
           (double)part_ms[PT_HUD]);
  gfx_text(FONT_SMALL, ST_WHITE, AL_LEFT, SAFE_X, 98, "snd %.1f wait %.1f  text %d rect %d",
           (double)part_ms[PT_SOUND], (double)part_ms[PT_END], gfx_text_count(), gfx_rect_count());
  gfx_text(FONT_SMALL, ST_WHITE, AL_LEFT, SAFE_X, 50, "%.1f fps  %.1f ms  cpu %.1f",
           (double)display_get_fps(), (double)frame_ms, (double)cpu_ms);
  gfx_text(FONT_SMALL, ST_WHITE, AL_LEFT, SAFE_X, 62, "tris %d  draws %d", gfx_tri_count(), gfx_draw_count());
  gfx_text(FONT_SMALL, ST_WHITE, AL_LEFT, SAFE_X, 74, "heap %d KB  enemies %d  %s", heap_used_kb(),
           world_enemies_alive(&world), STATE_NAME[state]);
}

static uint64_t begin_ticks;   // waiting for a free framebuffer, inside the render call

// Hand the collected frame to the renderer, timing the call.
static void render(bool blank)
{
  uint64_t t0 = get_ticks();
  if (blank) gfx_render_blank(RGBA32(4, 3, 7, 255));
  else gfx_render_world(levelmesh_draw);
  render_end_ticks = get_ticks();
  render_ticks = render_end_ticks - t0;
  begin_ticks = gfx_fb_wait_ticks();
}

static void draw(void)
{
  gfx_begin();
  if (state == GS_INTRO) {
    render(true);
    ui_intro_draw(state_frames);
  } else if (state == GS_TITLE) {
    V3 focus = ui_title_focus(&world.level, title_time);
    bool menu = true;
#if SHOTS
    if (state_frames <= tour_stops() * TOUR_FRAMES) {
      focus = tour_focus((state_frames - 1) / TOUR_FRAMES);
      menu = false;
    }
#endif
    gfx_camera(focus, 1.0f);
    levelmesh_set_focus(v2(focus.x, focus.z));
    scene_draw(&world, title_time);
    render(false);
    if (menu) ui_title_draw(title_time, savefile_available());
  } else {
    V3 shake = fx_shake();
    gfx_camera(v3(cam.x + shake.x, cam.y + shake.y, cam.z + shake.z), cam_zoom);
    levelmesh_set_focus(v2(cam.x, cam.z));
    scene_draw(&world, anim_time);
    fx_draw_world();
    render(false);
    if (state == GS_PLAY) fx_draw_2d(true);   // floating numbers belong to play, not to menus
    else if (state == GS_DEAD || state == GS_VICTORY) fx_draw_2d(false);   // the dust of a fall still settles
    if (state == GS_PLAY) { if (HUD) hud_draw(&world); }
    else if (state == GS_INVENTORY) ui_inventory_draw(&world);
    else if (state == GS_DEAD) ui_death_draw(&world, state_frames);
    else ui_victory_draw(&world, state_frames);
  }
  // Saves happen on every kind of screen, so the notice is drawn here.
  if (savefile_indicator()) {
    int style = (frame_no / 8) & 1 ? ST_GREY : ST_WHITE;
    if (state == GS_INVENTORY) gfx_text(FONT_SMALL, style, AL_RIGHT, SAFE_R, SAFE_B - 12, "Saving");
    else if (state == GS_PLAY) gfx_text(FONT_SMALL, style, AL_RIGHT, SAFE_R, hud_notice_y(), "Saving");   // under the depth, or under a banner there
    else gfx_text(FONT_SMALL, style, AL_LEFT, SAFE_X, SAFE_Y, "Saving");
  }
#if BENCH
  if (state == GS_DEAD || state == GS_VICTORY) draw_summary();
  else if (perf_page == 1) draw_held();
  else if (perf_page == 2) draw_perf();
  else draw_bench_line();
#else
  if (perf_page == 1) draw_held();
  else if (perf_page == 2) draw_perf();
#endif
  gfx_overlay_end();
}

// ---- Entry --------------------------------------------------------------------------

int main(void)
{
  debug_init_isviewer();
  debug_init_usblog();
  dfs_init(DFS_DEFAULT_LOCATION);
  joypad_init();
#if BENCH
  // Registered before anything starts the RSP queue: handlers run newest first,
  // so this one runs after the queue's own has counted the syncpoint.
  register_SP_handler(rsp_collect);
#endif
#if VALIDATE
  // Before gfx_init() so the validator sees every RDP command from the first.
  rdpq_init();
  rdpq_debug_start();
  gfx_validate_watch();
#endif
  gfx_init();
#if !SHOTS && !BENCH
  display_set_fps_limit(TICK_HZ);
#endif
  levelmesh_init();
  sound_init();
  hud_init();
  ui_init();
  savefile_init();

  heap_stats_t heap;
  sys_get_heap_stats(&heap);
  debugf("BOOT ram_kb=%d expansion_pak=%d heap_total_kb=%d heap_used_kb=%d eeprom=%s autoplay=%d "
         "floor_fast=%d vi_dedither=%d level_lights=%d hud=%d bench=%d validate=%d depth=%d\n",
         get_memory_size() / 1024, is_memory_expanded() ? 1 : 0, heap.total / 1024, heap.used / 1024,
         savefile_type_name(), AUTOPLAY, FLOOR_FAST, VI_DEDITHER, LEVEL_LIGHTS, HUD, BENCH, VALIDATE, DEPTH);

#if SHOTS
  memset(best, 0xFF, sizeof best);             // NO_STRIP
  memset(best_contact, 0xFF, sizeof best_contact);
#endif

  open_title();
  uint64_t frame_start = get_ticks();
  window_since = frame_start;

  for (;;) {
    float dt = display_get_delta_time();
#if SHOTS || BENCH
    dt = TICK_DT;                    // exactly one tick per frame, whatever the frame rate
#endif
    frame_no++;
    state_frames++;

    input_poll();
    uint64_t t_a = get_ticks();
    update(dt);
    uint64_t t_b = get_ticks();
    draw();
    uint64_t t_c = get_ticks();
    sound_frame();
    savefile_frame();
    uint64_t t_d = get_ticks();

#if SHOTS
    if (shot_pending) {
      shot_pending = false;
      gfx_end_capture(&(GfxShot){.name = shot_name}, 1);
    } else if (cap_n) {
      gfx_end_capture(cap, cap_n);
      cap_n = 0;
    } else
#endif
    gfx_end();
#if BENCH
    rsp_mark(render_end_ticks - render_ticks + begin_ticks);
#endif

    // Frame time is the whole period, limiter included, so a dropped frame
    // shows up in it; CPU time leaves out the render call and its waiting.
    uint64_t now = get_ticks();
    frame_ms = TICKS_TO_US(now - frame_start) / 1000.0f;
    cpu_ms = TICKS_TO_US(now - frame_start - render_ticks) / 1000.0f;
    part_ms[PT_SIM] = TICKS_TO_US(t_b - t_a) / 1000.0f;
    part_ms[PT_SCENE] = TICKS_TO_US(render_end_ticks - render_ticks - t_b) / 1000.0f;
    part_ms[PT_HUD] = TICKS_TO_US(t_c - render_end_ticks) / 1000.0f;
    part_ms[PT_RENDER] = TICKS_TO_US(render_ticks - begin_ticks) / 1000.0f;
    part_ms[PT_SOUND] = TICKS_TO_US(t_d - t_c) / 1000.0f;
    part_ms[PT_END] = TICKS_TO_US(now - t_d + begin_ticks) / 1000.0f;
    frame_start = now;
    meter_frame();
  }
}
