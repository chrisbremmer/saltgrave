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
static bool save_pending;          // a calm moment was reached; write the profile
static bool inv_changed;
static bool show_perf;

// Frame timing, in milliseconds. "cpu" is the game's own work: everything in a
// frame except the render call, which also waits for the display.
static float frame_ms, cpu_ms;
static uint64_t render_ticks;
#if AUTOPLAY
static float perf_sum, perf_max, perf_cpu_sum;
static int perf_frames;
static uint64_t perf_since;
#endif

#if AUTOPLAY
static Bot bot;
static bool legendary_shown;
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
  world_init(&world, &profile, seed);
  scene_reset(&world);
  fx_reset();
  hud_reset(&world);
  input_flush();                   // presses made on the previous screen do not carry over
  cam = v3(world.player.pos.x, 0.9f, world.player.pos.z);
  cam_zoom = 1.0f;
  sim_debt = 0;
  save_pending = false;
  sound_music(MUSIC_CRYPT);
#if AUTOPLAY
  bot_init(&bot, seed, 90);
#endif
  debugf("RUN start depth=%d level=%d seed=%lu\n", world.depth, world.player.level, (unsigned long)seed);
  set_state(GS_PLAY);
}

static void open_title(void)
{
  Profile saved;
  bool have = savefile_load(&saved);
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

  // The camera eases after the hero, and leans in when a run ends.
  const Player *p = &world.player;
  cam.x += (p->pos.x - cam.x) * 0.24f;
  cam.z += (p->pos.z - cam.z) * 0.24f;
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
#if AUTOPLAY
      if (state_frames >= AUTO_TITLE_FRAMES) title_choice(savefile_load(&profile) ? TITLE_CONTINUE : TITLE_NEW);
#else
      title_choice(ui_title_update(m));
#endif
      break;

    case GS_INTRO:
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
#if AUTOPLAY
      if (state_frames >= AUTO_TITLE_FRAMES) close_inventory();
#else
      if (!ui_inventory_update(&world, m, &inv_changed)) close_inventory();
#endif
      break;

    case GS_DEAD:
    case GS_VICTORY:
      simulate(dt);                          // keeps the death and exit animations moving
#if AUTOPLAY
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

static void draw_perf(void)
{
  gfx_rect(SAFE_X - 2, 28, SAFE_X + 150, 62, RGBA32(0, 0, 0, 150));
  gfx_text(FONT_SMALL, ST_WHITE, AL_LEFT, SAFE_X, 30, "%.1f fps  %.1f ms  cpu %.1f",
           (double)display_get_fps(), (double)frame_ms, (double)cpu_ms);
  gfx_text(FONT_SMALL, ST_WHITE, AL_LEFT, SAFE_X, 40, "tris %d  draws %d", gfx_tri_count(), gfx_draw_count());
  gfx_text(FONT_SMALL, ST_WHITE, AL_LEFT, SAFE_X, 50, "heap %d KB  enemies %d  %s", heap_used_kb(),
           world_enemies_alive(&world), STATE_NAME[state]);
}

// Hand the collected frame to the renderer, timing the call.
static void render(bool blank)
{
  uint64_t t0 = get_ticks();
  if (blank) gfx_render_blank(RGBA32(4, 3, 7, 255));
  else gfx_render_world(levelmesh_draw);
  render_ticks = get_ticks() - t0;
}

static void draw(void)
{
  gfx_begin();
  if (state == GS_INTRO) {
    render(true);
    ui_intro_draw(state_frames);
  } else if (state == GS_TITLE) {
    V3 focus = ui_title_focus(&world.level, title_time);
    gfx_camera(focus, 1.0f);
    levelmesh_set_focus(v2(focus.x, focus.z));
    scene_draw(&world, title_time);
    render(false);
    ui_title_draw(title_time, savefile_available());
  } else {
    V3 shake = fx_shake();
    gfx_camera(v3(cam.x + shake.x, cam.y + shake.y, cam.z + shake.z), cam_zoom);
    levelmesh_set_focus(v2(cam.x, cam.z));
    scene_draw(&world, anim_time);
    fx_draw_world();
    render(false);
    fx_draw_2d();
    if (state == GS_PLAY) hud_draw(&world);
    else if (state == GS_INVENTORY) ui_inventory_draw(&world);
    else if (state == GS_DEAD) ui_death_draw(&world, state_frames);
    else ui_victory_draw(&world, state_frames);
  }
  // Saves happen on every kind of screen, so the notice is drawn here.
  if (savefile_indicator()) {
    int style = (frame_no / 8) & 1 ? ST_GREY : ST_WHITE;
    if (state == GS_INVENTORY) gfx_text(FONT_SMALL, style, AL_RIGHT, SAFE_R, SAFE_B - 11, "Saving");
    else gfx_text(FONT_SMALL, style, AL_LEFT, SAFE_X, SAFE_Y, "Saving");
  }
  if (show_perf) draw_perf();
}

// ---- Performance log ----------------------------------------------------------------

#if AUTOPLAY
static void perf_frame(void)
{
  perf_sum += frame_ms;
  perf_cpu_sum += cpu_ms;
  perf_max = fmaxf(perf_max, frame_ms);
  perf_frames++;
  uint64_t now = get_ticks();
  if (TICKS_TO_US(now - perf_since) < PERF_LOG_SECONDS * 1000000ull) return;
  int room = level_room_at(&world.level, world.player.pos, 0.0f);
  debugf("PERF fps=%.1f frame_ms_avg=%.2f frame_ms_max=%.2f tris=%d draws=%d enemies=%d heap_used_kb=%d "
         "room=%d state=%s cpu_ms_avg=%.2f\n",
         (double)display_get_fps(), (double)(perf_sum / perf_frames), (double)perf_max, gfx_tri_count(),
         gfx_draw_count(), world_enemies_alive(&world), heap_used_kb(), room, STATE_NAME[state],
         (double)(perf_cpu_sum / perf_frames));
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
  display_set_fps_limit(TICK_HZ);
  levelmesh_init();
  sound_init();
  hud_init();
  ui_init();
  savefile_init();

  heap_stats_t heap;
  sys_get_heap_stats(&heap);
  debugf("BOOT ram_kb=%d expansion_pak=%d heap_total_kb=%d heap_used_kb=%d eeprom=%s autoplay=%d\n",
         get_memory_size() / 1024, is_memory_expanded() ? 1 : 0, heap.total / 1024, heap.used / 1024,
         savefile_type_name(), AUTOPLAY);

  open_title();
  uint64_t frame_start = get_ticks();
#if AUTOPLAY
  perf_since = frame_start;
#endif

  for (;;) {
    float dt = display_get_delta_time();
    frame_no++;
    state_frames++;

    input_poll();
    update(dt);
    draw();
    sound_frame();
    savefile_frame();

    gfx_end();

    // Frame time is the whole period, limiter included, so a dropped frame
    // shows up in it; CPU time leaves out the render call and its waiting.
    uint64_t now = get_ticks();
    frame_ms = TICKS_TO_US(now - frame_start) / 1000.0f;
    cpu_ms = TICKS_TO_US(now - frame_start - render_ticks) / 1000.0f;
    frame_start = now;
#if AUTOPLAY
    perf_frame();
#endif
  }
}
