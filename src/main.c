// Saltgrave: the game loop.
//
// A small state machine (title, opening card, play, inventory, death,
// victory) around a simulation that always advances in fixed 30 Hz ticks, so
// the game plays at the same speed on NTSC, on PAL and through a slow frame.
// Every event a tick produces is handed to the effects, sound and HUD layers.
//
// Built with AUTOPLAY=1 the game needs no controller: a bot plays, and frame
// timings are written to the debug log for profiling in an emulator.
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
#define END_SCREEN_LOCK 60         // frames before a death/victory screen takes input
#define AUTO_TITLE_FRAMES 90
#define AUTO_SCREEN_FRAMES 150
#define PERF_LOG_SECONDS 5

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
static bool show_perf;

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
static float perf_sum, perf_max, perf_cpu_sum;
static int perf_frames;
static uint64_t perf_since;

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
static int shot_x, shot_y, shot_w, shot_h;      // window to dump; shot_w = 0 is the whole frame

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
// played and, the first time each move happens, a short run of frames is dumped
// from a window that follows whoever is doing it. tools/shots.py lays each
// burst out as one strip, in time order.
#define BURST_FRAMES 8
#define BURST_W 176
#define BURST_H 144
enum { M_CUT1, M_CUT2, M_CUT3, M_SWEEP, M_LANCE, M_DODGE, M_HURT, M_HERO_DIE,
       M_SPAWN, M_HUSK_STRIKE, M_HUSK_DIE, M_SPIT_SHOT, M_SPIT_DIE, M_BRUTE_SWIPE, M_BRUTE_CHARGE, M_BRUTE_DIE,
       M_BOSS_RISE, M_BOSS_CLEAVE, M_BOSS_SLAM, M_BOSS_VOLLEY, M_BOSS_SUMMON, M_BOSS_DIE, M_COUNT };
static const char *const M_NAME[M_COUNT] = {
  "hero-cut1", "hero-cut2", "hero-cut3", "hero-sweep", "hero-lance", "hero-dodge", "hero-hurt", "hero-die",
  "enemy-spawn", "husk-strike", "husk-die", "spitter-shot", "spitter-die", "brute-swipe", "brute-charge", "brute-die",
  "boss-rise", "boss-cleave", "boss-slam", "boss-volley", "boss-summon", "boss-die"};
static bool m_done[M_COUNT];
static int m_cur = -1, m_frame, m_step, m_wait, m_slot;   // m_slot: enemy slot followed, -1 the hero

static void motion_start(int which, int slot, int step)
{
  if (m_cur >= 0 || m_done[which]) return;
  m_done[which] = true;
  m_cur = which;
  m_slot = slot;
  m_step = step < 1 ? 1 : step;
  m_frame = m_wait = 0;
}

// Called once a tick, after the rules have run.
static void motion_watch(void)
{
  const Player *p = &world.player;
  if (m_cur < 0 && (state == GS_PLAY || state == GS_DEAD || state == GS_VICTORY)) {
    if (p->state == PS_ATTACK && p->state_t <= 1) motion_start(M_CUT1 + (p->combo > 2 ? 2 : p->combo), -1, 2);
    if (p->state == PS_SWEEP && p->state_t <= 1) motion_start(M_SWEEP, -1, 3);
    if (p->state == PS_LANCE && p->state_t <= 1) motion_start(M_LANCE, -1, 2);
    if (p->state == PS_DODGE && p->state_t <= 1) motion_start(M_DODGE, -1, 2);
    if (p->state == PS_DEAD && p->state_t <= 1) motion_start(M_HERO_DIE, -1, 5);
    if (p->hurt_flash > 0 && p->state != PS_DEAD && p->state != PS_DODGE) motion_start(M_HURT, -1, 1);
    for (int i = 0; i < MAX_ENEMIES && m_cur < 0; i++) {
      const Enemy *e = &world.enemies[i];
      if (e->state == ES_NONE || e->state_t > 1) continue;
      float dx = e->pos.x - p->pos.x, dz = e->pos.z - p->pos.z;
      bool boss = e->type == EN_BOSS;
      if (!boss && dx * dx + dz * dz > 7.0f * 7.0f) continue;   // off screen: wait for a nearer one
      if (e->state == ES_SPAWN) motion_start(boss ? M_BOSS_RISE : M_SPAWN, i, boss ? 8 : 3);
      else if (e->state == ES_DYING)
        motion_start(boss ? M_BOSS_DIE : e->type == EN_HUSK ? M_HUSK_DIE : e->type == EN_SPITTER ? M_SPIT_DIE : M_BRUTE_DIE,
                     i, boss ? 8 : 3);
      else if (e->state == ES_WINDUP) {
        int span = enemy_windup_ticks(e) + 12;              // the wind-up, the strike and the recovery
        int which = boss ? (e->attack == ATK_SLAM ? M_BOSS_SLAM : e->attack == ATK_VOLLEY ? M_BOSS_VOLLEY
                            : e->attack == ATK_SUMMON ? M_BOSS_SUMMON : M_BOSS_CLEAVE)
                  : e->type == EN_HUSK ? M_HUSK_STRIKE : e->type == EN_SPITTER ? M_SPIT_SHOT
                  : e->attack == ATK_CHARGE ? M_BRUTE_CHARGE : M_BRUTE_SWIPE;
        if (which == M_BRUTE_CHARGE) span += 14;
        motion_start(which, i, (span + BURST_FRAMES - 1) / BURST_FRAMES);
      }
    }
  }
  if (m_cur < 0 || shot_pending) return;
  if (m_wait > 0) { m_wait--; return; }
  // The window follows its subject; draw() has not run for this tick yet, so the
  // camera of the last frame is used, which is at most a pixel or two behind.
  V2 at = m_slot < 0 ? p->pos : world.enemies[m_slot].pos;
  float sx = SCREEN_W / 2, sy = SCREEN_H / 2;
  gfx_project(v3(at.x, 0.9f, at.z), &sx, &sy);
  shot_x = (int)sx - BURST_W / 2;
  shot_y = (int)sy - BURST_H / 2 - 8;
  if (shot_x < 0) shot_x = 0;
  if (shot_y < 0) shot_y = 0;
  if (shot_x > SCREEN_W - BURST_W) shot_x = SCREEN_W - BURST_W;
  if (shot_y > SCREEN_H - BURST_H) shot_y = SCREEN_H - BURST_H;
  shot_w = BURST_W;
  shot_h = BURST_H;
  snprintf(shot_name, sizeof(shot_name), "m-%s-%d", M_NAME[m_cur], m_frame);
  shot_pending = true;
  m_wait = m_step - 1;
  if (++m_frame >= BURST_FRAMES) m_cur = -1;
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

// ---- Saving ---------------------------------------------------------------------

static void save_profile(void)
{
#if SHOTS
  return;                          // a screenshot run never touches the save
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
#if SHOTS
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
  // While the boss lives the view leans up-screen, so the fight sits clear of his bar.
  bool boss_up = world.boss_slot >= 0 && enemy_alive(&world.enemies[world.boss_slot]);
  cam_lean += ((boss_up ? 0.62f : 0.0f) - cam_lean) * 0.05f;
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
  if (m->perf) show_perf = !show_perf;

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
#if AUTOPLAY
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
        debugf("SHOTS done\n");
      }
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

// The RDP's counters tick at the RCP's 62.5 MHz.
static float rdp_ms(uint32_t ticks) { return ticks / 62500.0f; }

static void draw_perf(void)
{
  gfx_rect(SAFE_X - 2, 28, SAFE_R, 116, RGBA32(0, 0, 0, 150));
  GfxRdp r = gfx_rdp_counters();
  gfx_text(FONT_SMALL, ST_WHITE, AL_LEFT, SAFE_X, 90, "rdp %.1f buf %.1f pipe %.1f tmem %.1f",
           (double)rdp_ms(r.clock), (double)rdp_ms(r.buf_busy), (double)rdp_ms(r.pipe_busy),
           (double)rdp_ms(r.tmem_busy));
  gfx_text(FONT_SMALL, ST_WHITE, AL_LEFT, SAFE_X, 102, "floor %d vi %d lights %d hud %d",
           FLOOR_FAST, VI_DEDITHER, LEVEL_LIGHTS, HUD);
  gfx_text(FONT_SMALL, ST_WHITE, AL_LEFT, SAFE_X, 66, "sim %.1f scene %.1f rdr %.1f hud %.1f",
           (double)part_ms[PT_SIM], (double)part_ms[PT_SCENE], (double)part_ms[PT_RENDER],
           (double)part_ms[PT_HUD]);
  gfx_text(FONT_SMALL, ST_WHITE, AL_LEFT, SAFE_X, 78, "snd %.1f wait %.1f  text %d rect %d",
           (double)part_ms[PT_SOUND], (double)part_ms[PT_END], gfx_text_count(), gfx_rect_count());
  gfx_text(FONT_SMALL, ST_WHITE, AL_LEFT, SAFE_X, 30, "%.1f fps  %.1f ms  cpu %.1f",
           (double)display_get_fps(), (double)frame_ms, (double)cpu_ms);
  gfx_text(FONT_SMALL, ST_WHITE, AL_LEFT, SAFE_X, 42, "tris %d  draws %d", gfx_tri_count(), gfx_draw_count());
  gfx_text(FONT_SMALL, ST_WHITE, AL_LEFT, SAFE_X, 54, "heap %d KB  enemies %d  %s", heap_used_kb(),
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
    else gfx_text(FONT_SMALL, style, AL_LEFT, SAFE_X, SAFE_Y, "Saving");
  }
  if (show_perf) draw_perf();
  gfx_overlay_end();
}

// ---- Performance log ----------------------------------------------------------------

#if AUTOPLAY
static void perf_frame(void)
{
  static float part_sum[PT_COUNT], rdp_sum[4];
  GfxRdp r = gfx_rdp_counters();
  rdp_sum[0] += rdp_ms(r.clock); rdp_sum[1] += rdp_ms(r.buf_busy);
  rdp_sum[2] += rdp_ms(r.pipe_busy); rdp_sum[3] += rdp_ms(r.tmem_busy);
  for (int i = 0; i < PT_COUNT; i++) part_sum[i] += part_ms[i];
  perf_sum += frame_ms;
  perf_cpu_sum += cpu_ms;
  perf_max = fmaxf(perf_max, frame_ms);
  perf_frames++;
  if (state == GS_PLAY) tris_frame(gfx_tri_count());
  uint64_t now = get_ticks();
  if (TICKS_TO_US(now - perf_since) < PERF_LOG_SECONDS * 1000000ull) return;
  int room = level_room_at(&world.level, world.player.pos, 0.0f);
  debugf("PERF fps=%.1f frame_ms_avg=%.2f frame_ms_max=%.2f tris=%d draws=%d enemies=%d heap_used_kb=%d "
         "room=%d state=%s cpu_ms_avg=%.2f sim_ms=%.2f scene_ms=%.2f render_ms=%.2f hud_ms=%.2f sound_ms=%.2f "
         "wait_ms=%.2f texts=%d rects=%d rdp_clock_ms=%.2f rdp_buf_ms=%.2f rdp_pipe_ms=%.2f rdp_tmem_ms=%.2f\n",
         (double)display_get_fps(), (double)(perf_sum / perf_frames), (double)perf_max, gfx_tri_count(),
         gfx_draw_count(), world_enemies_alive(&world), heap_used_kb(), room, STATE_NAME[state],
         (double)(perf_cpu_sum / perf_frames), (double)(part_sum[PT_SIM] / perf_frames),
         (double)(part_sum[PT_SCENE] / perf_frames), (double)(part_sum[PT_RENDER] / perf_frames),
         (double)(part_sum[PT_HUD] / perf_frames), (double)(part_sum[PT_SOUND] / perf_frames),
         (double)(part_sum[PT_END] / perf_frames), gfx_text_count(), gfx_rect_count(),
         (double)(rdp_sum[0] / perf_frames), (double)(rdp_sum[1] / perf_frames),
         (double)(rdp_sum[2] / perf_frames), (double)(rdp_sum[3] / perf_frames));
  for (int i = 0; i < 4; i++) rdp_sum[i] = 0;
  for (int i = 0; i < PT_COUNT; i++) part_sum[i] = 0;
  perf_sum = perf_max = perf_cpu_sum = 0;
  perf_frames = 0;
  perf_since = now;
}
#endif

// ---- Entry --------------------------------------------------------------------------

int main(void)
{
  debug_init_isviewer();
  debug_init_usblog();
  dfs_init(DFS_DEFAULT_LOCATION);
  joypad_init();
  gfx_init();
#if !SHOTS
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
         "floor_fast=%d vi_dedither=%d level_lights=%d hud=%d\n",
         get_memory_size() / 1024, is_memory_expanded() ? 1 : 0, heap.total / 1024, heap.used / 1024,
         savefile_type_name(), AUTOPLAY, FLOOR_FAST, VI_DEDITHER, LEVEL_LIGHTS, HUD);

  open_title();
  uint64_t frame_start = get_ticks();
#if AUTOPLAY
  perf_since = frame_start;
#endif

  for (;;) {
    float dt = display_get_delta_time();
#if SHOTS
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
      gfx_end_capture(shot_name, shot_x, shot_y, shot_w, shot_h);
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
#if AUTOPLAY
    perf_frame();
#endif
  }
}
