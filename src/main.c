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
// neither read nor written, and the numbers stay on screen to be photographed.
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
#define END_SCREEN_LOCK 90         // frames before a death/victory screen takes input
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

static void tris_frame(int tris)
{
  int b = tris / TRI_BUCKET;
  tri_hist[b < 47 ? b : 47]++;
  tri_frames++;
  tri_sum += tris;
  if (tris > tri_max) tri_max = tris;
  if (tris > 6500) tri_over++;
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
  memset(tri_hist, 0, sizeof tri_hist);
  tri_frames = tri_max = tri_over = 0;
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
// not interrupted; otherwise a later one in the same run is taken.
#define BURST_FRAMES 8
#define BURST_W 176
#define BURST_H 144
#define CONTACT_PRE 6
#define CONTACT_FRAMES 12
#define MAX_CAPS 96
enum { M_CUT1, M_CUT2, M_CUT3, M_SWEEP, M_LANCE, M_DODGE, M_HURT, M_HERO_DIE,
       M_SPAWN, M_HUSK_STRIKE, M_HUSK_DIE, M_SPIT_SHOT, M_SPIT_DIE, M_BRUTE_SWIPE, M_BRUTE_CHARGE, M_BRUTE_DIE,
       M_BOSS_RISE, M_BOSS_CLEAVE, M_BOSS_SLAM, M_BOSS_VOLLEY, M_BOSS_SUMMON, M_BOSS_DIE, M_COUNT };
static const char *const M_NAME[M_COUNT] = {
  "hero-cut1", "hero-cut2", "hero-cut3", "hero-sweep", "hero-lance", "hero-dodge", "hero-hurt", "hero-die",
  "enemy-spawn", "husk-strike", "husk-die", "spitter-shot", "spitter-die", "brute-swipe", "brute-charge", "brute-die",
  "boss-rise", "boss-cleave", "boss-slam", "boss-volley", "boss-summon", "boss-die"};
static const uint8_t M_HAS_CONTACT[M_COUNT] = {
  [M_CUT1] = 1, [M_CUT2] = 1, [M_CUT3] = 1, [M_SWEEP] = 1, [M_LANCE] = 1,
  [M_HUSK_STRIKE] = 1, [M_SPIT_SHOT] = 1, [M_BRUTE_SWIPE] = 1, [M_BRUTE_CHARGE] = 1,
  [M_BOSS_CLEAVE] = 1, [M_BOSS_SLAM] = 1};

// The last few windows of a subject, kept so a strip can begin before the
// event that says it is wanted.
typedef struct { uint16_t *px; int n; uint32_t tick[CONTACT_PRE]; } Ring;

typedef struct {
  bool on, done;
  bool committed;      // an enemy attack that can no longer be called off
  bool charging;       // the brute has been seen mid-charge
  int slot, type;      // enemy followed; slot -1 is the hero
  int frame, step, wait;
  V2 at;
} Strip;

static Strip strip[M_COUNT], contact[M_COUNT];
static Ring ring[M_COUNT], hero_ring;

static GfxShot cap[MAX_CAPS];             // what to take from this frame
static char cap_name[MAX_CAPS][36];
static int cap_n;

static void window_at(V2 at, int *x, int *y)
{
  float sx = SCREEN_W / 2, sy = SCREEN_H / 2;
  // draw() has not run for this tick yet, so the camera of the last frame is
  // used, which is at most a pixel or two behind.
  gfx_project(v3(at.x, 0.9f, at.z), &sx, &sy);
  *x = (int)sx - BURST_W / 2;             // not clamped: off-screen is letterboxed
  *y = (int)sy - BURST_H / 2 - 8;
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
  *c = (GfxShot){.name = cap_name[cap_n], .w = BURST_W, .h = BURST_H, .from = from};
  snprintf(cap_name[cap_n], sizeof(cap_name[0]), "m-%s%s-%d", M_NAME[move], is_contact ? "-contact" : "", frame);
  if (!from) window_at(at, &c->x0, &c->y0);
  cap_n++;
}

static void ring_push(Ring *r, V2 at)
{
  if (!r->px || cap_n >= MAX_CAPS) return;
  int k = r->n++ % CONTACT_PRE;
  GfxShot *c = &cap[cap_n++];
  *c = (GfxShot){.w = BURST_W, .h = BURST_H, .hold = r->px + k * BURST_W * BURST_H};
  window_at(at, &c->x0, &c->y0);
  r->tick[k] = world.tick;
}

static bool ring_open(Ring *r)
{
  r->n = 0;
  if (!r->px) r->px = malloc(CONTACT_PRE * BURST_W * BURST_H * sizeof(uint16_t));
  if (!r->px) debugf("STRIP nomem\n");
  return r->px != NULL;
}

// The attack lands on this frame: write out what led up to it. The frames from
// here on are written as they happen.
static void contact_land(int move, Ring *r)
{
  Strip *c = &contact[move];
  int held = r->n < CONTACT_PRE ? r->n : CONTACT_PRE;
  uint32_t first = held ? r->tick[(r->n - held) % CONTACT_PRE] : world.tick;
  debugf("STRIP start %s-contact step=1 run=%d tick=%lu\n", M_NAME[move], shot_run + 1, (unsigned long)first);
  debugf("STRIP contact %s-contact frame=%d tick=%lu\n", M_NAME[move], held + 1, (unsigned long)world.tick);
  for (int i = 0; i < held; i++)
    cap_add(move, true, i, c->at, r->px + (r->n - held + i) % CONTACT_PRE * BURST_W * BURST_H);
  c->frame = held;
  c->step = held + CONTACT_FRAMES - CONTACT_PRE;   // frames the finished strip will have
  c->done = true;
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

// A charge ends where it ends and the volley is loosed from range: these two
// need not be near the middle of the screen.
static bool anywhere_ok(int move) { return move == M_BRUTE_CHARGE || move == M_BOSS_VOLLEY; }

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

static void motion_start(int which, int slot, int step)
{
  Strip *s = &strip[which];
  if (s->on || s->done) return;
  *s = (Strip){.on = true, .slot = slot, .step = step < 1 ? 1 : step,
               .type = slot < 0 ? 0 : world.enemies[slot].type,
               .at = slot < 0 ? world.player.pos : world.enemies[slot].pos};
  debugf("STRIP start %s step=%d run=%d tick=%lu\n", M_NAME[which], s->step, shot_run + 1,
         (unsigned long)world.tick);
}

// Start whatever can start on this tick.
static void motion_triggers(void)
{
  const Player *p = &world.player;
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
    if (e->state == ES_NONE || e->state_t > 1) continue;
    bool boss = e->type == EN_BOSS;
    if (e->state == ES_SPAWN) {
      if (in_view(e->pos, boss, i)) motion_start(boss ? M_BOSS_RISE : M_SPAWN, i, boss ? 8 : 3);
    } else if (e->state == ES_DYING) {
      // A fall is also hidden by the hero standing over it.
      if (in_view(e->pos, boss, i) && (boss || !in_front(p->pos, e->pos)))
        motion_start(boss ? M_BOSS_DIE : e->type == EN_HUSK ? M_HUSK_DIE : e->type == EN_SPITTER ? M_SPIT_DIE
                     : M_BRUTE_DIE, i, boss ? 8 : 3);
    } else if (e->state == ES_WINDUP && e->state_t == 0) {
      int which = strike_of(e);
      if (!in_view(e->pos, anywhere_ok(which), i)) continue;
      int span = enemy_windup_ticks(e) + 12;              // the wind-up, the strike and the recovery
      if (which == M_BRUTE_CHARGE) span += 14;
      motion_start(which, i, (span + BURST_FRAMES - 1) / BURST_FRAMES);
      Strip *c = &contact[which];
      if (M_HAS_CONTACT[which] && !c->on && !c->done && ring_open(&ring[which]))
        *c = (Strip){.on = true, .slot = i, .type = e->type, .at = e->pos};
    }
  }
}

// Called once a tick, after the rules have run.
static void motion_watch(void)
{
  const Player *p = &world.player;
  if (state != GS_PLAY && state != GS_DEAD && state != GS_VICTORY) return;
  motion_triggers();

  // The hero's attacks: they share one ring, which runs until all are taken.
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
    if (c->done) continue;
    wanted = true;
    // A cut must connect: a swing through empty air shows no contact.
    bool lands = m == M_SWEEP ? swept : m == M_LANCE ? thrown
                 : p->state == PS_ATTACK && (p->combo > 2 ? 2 : p->combo) == m - M_CUT1 &&
                   p->state_t == windup + 1 && hit;
    if (lands && hero_ring.px && in_view(p->pos, false, -1)) {
      *c = (Strip){.on = true, .slot = -1, .at = p->pos};
      contact_land(m, &hero_ring);
    }
  }

  // Enemy attacks in progress.
  for (int m = 0; m < M_COUNT; m++) {
    Strip *c = &contact[m];
    if (!c->on || c->done || c->slot < 0) continue;
    subject_at(c);
    int got = strike_progress(c, m);
    if (got > 0 && in_view(c->at, anywhere_ok(m), c->slot)) contact_land(m, &ring[m]);
    else if (got != 0) c->on = false;         // called off or hidden: wait for another
  }

  // The frames of contact strips, from the landing tick on, then the rings.
  for (int m = 0; m < M_COUNT; m++) {
    Strip *c = &contact[m];
    if (!c->on) { continue; }
    V2 at = subject_at(c);
    if (c->done) {
      cap_add(m, true, c->frame, at, NULL);
      if (++c->frame >= c->step) {
        c->on = false;
        free(ring[m].px);                     // its held frames went out on an earlier tick
        ring[m].px = NULL;
      }
    } else {
      ring_push(&ring[m], at);
    }
  }
  if (wanted) {
    if (hero_ring.px || ring_open(&hero_ring)) ring_push(&hero_ring, p->pos);
  } else if (hero_ring.px && !contact[M_LANCE].on && !contact[M_SWEEP].on && !contact[M_CUT3].on &&
             !contact[M_CUT2].on && !contact[M_CUT1].on) {
    free(hero_ring.px);
    hero_ring.px = NULL;
  }

  // The sampled strips.
  for (int m = 0; m < M_COUNT; m++) {
    Strip *s = &strip[m];
    if (!s->on) continue;
    V2 at = subject_at(s);
    if (s->slot >= 0 && !s->committed && (M_HAS_CONTACT[m] || m == M_BOSS_VOLLEY || m == M_BOSS_SUMMON)) {
      int got = strike_progress(s, m);
      // A charge is the move from the moment it starts.
      if (m == M_BRUTE_CHARGE && s->charging && got == 0) s->committed = true;
      if (got > 0) s->committed = true;
      if (got < 0 || (got > 0 && m != M_BRUTE_CHARGE && !in_view(at, anywhere_ok(m), s->slot))) {
        debugf("STRIP drop %s\n", M_NAME[m]);
        s->on = false;
        continue;
      }
    }
    if (s->wait > 0) { s->wait--; continue; }
    cap_add(m, false, s->frame, at, NULL);
    s->wait = s->step - 1;
    if (++s->frame >= BURST_FRAMES) { s->on = false; s->done = true; }
  }
}

// At the end of the run: say which strips never found a usable subject.
static void motion_missing(void)
{
  for (int m = 0; m < M_COUNT; m++) {
    if (!strip[m].done && !strip[m].on) debugf("STRIP missing %s\n", M_NAME[m]);
    if (M_HAS_CONTACT[m] && !contact[m].done) debugf("STRIP missing %s-contact\n", M_NAME[m]);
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
#define LATE_MS 41.7f              // a period of three or more NTSC refreshes
#define PLACE_CORRIDOR MAX_ROOMS
#define PLACE_INVENTORY (MAX_ROOMS + 1)
#define PLACES (MAX_ROOMS + 2)

// The RDP's counters tick at the RCP's 62.5 MHz.
static float rdp_ms(uint32_t ticks) { return ticks / 62500.0f; }

typedef struct {
  int frames, over, late, loads, tris_peak;
  float ms_sum, ms_max, work_sum, work_max, cpu_sum;
  float period_sum, buf_sum, span_sum, tmem_sum;      // the RDP counters, in ms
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
#endif

static float meter_pct(float part, float whole) { return whole > 0.0f ? 100.0f * part / whole : 0.0f; }

static void meter_add(Meter *m, float work, int tris)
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
  for (int i = 0; i < PT_COUNT; i++) m->part[i] += part_ms[i];
}

static void meter_restart(void)
{
  window = (Meter){0};
  window_since = get_ticks();
}

#if BENCH
// A window is the worst so far if its mean work is the highest.
static void bench_rank(const Meter *m, int room, bool inventory)
{
  if (m->frames < 30) return;
  if (worst.frames && m->work_sum / m->frames <= worst.work_sum / worst.frames) return;
  worst = *m;
  worst_room = room;
  worst_inventory = inventory;
}

static void bench_report(void)
{
  bench_rank(&window, level_room_at(&world.level, world.player.pos, 0.0f), false);
  debugf("BENCH done peak_tris=%d worst_work_ms=%.2f worst_period_ms=%.2f\n", run_tris, (double)run_work_max,
         (double)run_ms_max);
  for (int i = 0; i < PLACES; i++) {
    const Meter *m = &place[i];
    if (!m->frames) continue;
    debugf("BENCH place=%d frames=%d work_ms=%.2f period_ms=%.2f cpu_ms=%.2f load_pct=%.1f over33=%d late=%d "
           "tris_peak=%d\n", i, m->frames, (double)(m->work_sum / m->frames), (double)(m->ms_sum / m->frames),
           (double)(m->cpu_sum / m->frames), (double)meter_pct(m->buf_sum, m->period_sum), m->over, m->late,
           m->tris_peak);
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
  if (frame_ms > LOAD_LOOP_MS) {
    window.loads++;
    return;
  }
  float work = cpu_ms + rdp_ms(gfx_rdp_counters().buf_busy);
  meter_add(&window, work, tris);
#if BENCH
  if (state == GS_PLAY || state == GS_INVENTORY) {
    int room = level_room_at(&world.level, world.player.pos, 0.0f);
    meter_add(&place[state == GS_INVENTORY ? PLACE_INVENTORY : room >= 0 ? room : PLACE_CORRIDOR], work, tris);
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
#endif
#if BENCH
  bench_inv_done = false;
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
#endif
  debugf("RUN start depth=%d level=%d seed=%lu\n", world.depth, world.player.level, (unsigned long)seed);
  set_state(GS_PLAY);
}

static void open_title(void)
{
  Profile saved;
  bool have = savefile_load(&saved);
#if SHOTS || BENCH
  have = false;                    // always the same fresh character
#endif
  if (have) {
    profile = saved;
    debugf("LOAD ok level=%d depth=%d\n", saved.level, saved.depth);
  } else {
    profile_new(&profile);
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
    profile_new(&profile);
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
  // While the boss lives the view leans a little down-screen: his bar runs along the bottom.
  bool boss_up = world.boss_slot >= 0 && enemy_alive(&world.enemies[world.boss_slot]);
  cam_lean += ((boss_up ? -0.15f : 0.0f) - cam_lean) * 0.05f;
  cam.x += (p->pos.x - cam_lean - cam.x) * 0.24f;
  cam.z += (p->pos.z - cam_lean - cam.z) * 0.24f;
  cam_zoom += ((world.run_state == RUN_PLAYING ? 1.0f : 0.86f) - cam_zoom) * 0.04f;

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
#elif BENCH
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
    gfx_text(FONT_SMALL, ST_WHITE, AL_LEFT, SAFE_X, 50, "measuring %d s...  floor%d vi%d light%d hud%d",
             PERF_LOG_SECONDS, FLOOR_FAST, VI_DEDITHER, LEVEL_LIGHTS, HUD);
    return;
  }
  float n = (float)h->frames;
  gfx_text(FONT_SMALL, ST_GOLD, AL_LEFT, SAFE_X, 50, "#%d %s  floor%d vi%d light%d hud%d", held_no,
           held_inventory ? "inventory" : room_name(held_room), FLOOR_FAST, VI_DEDITHER, LEVEL_LIGHTS, HUD);
  gfx_text(FONT_SMALL, ST_WHITE, AL_LEFT, SAFE_X, 62, "work ms  mean %.1f  worst %.1f  over33 %d",
           (double)(h->work_sum / n), (double)h->work_max, h->over);
  gfx_text(FONT_SMALL, ST_WHITE, AL_LEFT, SAFE_X, 74, "period   mean %.1f  worst %.1f  late %d",
           (double)(h->ms_sum / n), (double)h->ms_max, h->late);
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
static void draw_summary(void)
{
  gfx_rect(SAFE_X - 2, 20, SAFE_R + 2, 220, RGBA32(0, 0, 0, 255));
  gfx_text(FONT_SMALL, ST_GOLD, AL_LEFT, SAFE_X, 22, "BENCH done  floor%d vi%d light%d hud%d",
           FLOOR_FAST, VI_DEDITHER, LEVEL_LIGHTS, HUD);
  const Meter *w = &worst;
  float n = w->frames ? (float)w->frames : 1.0f;
  gfx_text(FONT_SMALL, ST_WHITE, AL_LEFT, SAFE_X, 36, "worst window: %s",
           worst_inventory ? "inventory" : room_name(worst_room));
  gfx_text(FONT_SMALL, ST_WHITE, AL_LEFT, SAFE_X, 48, "work %.1f/%.1f  period %.1f/%.1f",
           (double)(w->work_sum / n), (double)w->work_max, (double)(w->ms_sum / n), (double)w->ms_max);
  gfx_text(FONT_SMALL, ST_WHITE, AL_LEFT, SAFE_X, 60, "cpu %.1f  load %.0f%%  over33 %d late %d",
           (double)(w->cpu_sum / n), (double)meter_pct(w->buf_sum, w->period_sum), w->over, w->late);
  gfx_text(FONT_SMALL, ST_WHITE, AL_LEFT, SAFE_X, 74, "run: tris %d  worst %.1f/%.1f",
           run_tris, (double)run_work_max, (double)run_ms_max);
  static const char *const HEAD[] = {"frames", "work", "per.", "load", "over", "late"};
  static const int COL[] = {164, 194, 222, 249, 273, 296};
  for (int c = 0; c < 6; c++) gfx_text(FONT_SMALL, ST_GREY, AL_RIGHT, COL[c], 90, "%s", HEAD[c]);
  float y = 104;
  for (int i = 0; i < PLACES; i++) {
    const Meter *r = &place[i];
    if (!r->frames) continue;
    float f = (float)r->frames;
    const char *name = i == PLACE_INVENTORY ? "inventory" : room_name(i < PLACE_CORRIDOR ? i : -1);
    if (!strncmp(name, "The ", 4)) name += 4;            // the columns need the room
    gfx_text(FONT_SMALL, ST_WHITE, AL_LEFT, SAFE_X, y, "%s", name);
    gfx_text(FONT_SMALL, ST_WHITE, AL_RIGHT, COL[0], y, "%d", r->frames);
    gfx_text(FONT_SMALL, ST_WHITE, AL_RIGHT, COL[1], y, "%.1f", (double)(r->work_sum / f));
    gfx_text(FONT_SMALL, ST_WHITE, AL_RIGHT, COL[2], y, "%.1f", (double)(r->ms_sum / f));
    gfx_text(FONT_SMALL, ST_WHITE, AL_RIGHT, COL[3], y, "%.0f", (double)meter_pct(r->buf_sum, r->period_sum));
    gfx_text(FONT_SMALL, ST_WHITE, AL_RIGHT, COL[4], y, "%d", r->over);
    gfx_text(FONT_SMALL, ST_WHITE, AL_RIGHT, COL[5], y, "%d", r->late);
    y += 12;
  }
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
    if (state == GS_PLAY) fx_draw_2d();   // floating numbers belong to play, not to menus
    if (state == GS_PLAY) { if (HUD) hud_draw(&world); }
    else if (state == GS_INVENTORY) ui_inventory_draw(&world);
    else if (state == GS_DEAD) ui_death_draw(&world, state_frames);
    else ui_victory_draw(&world, state_frames);
  }
  // Saves happen on every kind of screen, so the notice is drawn here.
  if (savefile_indicator()) {
    int style = (frame_no / 8) & 1 ? ST_GREY : ST_WHITE;
    if (state == GS_INVENTORY) gfx_text(FONT_SMALL, style, AL_RIGHT, SAFE_R, SAFE_B - 12, "Saving");
    else if (state == GS_PLAY) gfx_text(FONT_SMALL, style, AL_RIGHT, SAFE_R, SAFE_Y + 13, "Saving");   // clear of the vitals plate
    else gfx_text(FONT_SMALL, style, AL_LEFT, SAFE_X, SAFE_Y, "Saving");
  }
#if BENCH
  if (state == GS_DEAD || state == GS_VICTORY) draw_summary();
  else if (perf_page == 2) draw_perf();
  else draw_held();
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
#if VALIDATE
  // Before gfx_init() so the validator sees every RDP command from the first.
  rdpq_init();
  rdpq_debug_start();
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
         "floor_fast=%d vi_dedither=%d level_lights=%d hud=%d bench=%d validate=%d\n",
         get_memory_size() / 1024, is_memory_expanded() ? 1 : 0, heap.total / 1024, heap.used / 1024,
         savefile_type_name(), AUTOPLAY, FLOOR_FAST, VI_DEDITHER, LEVEL_LIGHTS, HUD, BENCH, VALIDATE);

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
