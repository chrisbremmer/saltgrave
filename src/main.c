// Temporary bring-up loop: the bot plays while the renderer is developed.
#include <libdragon.h>
#include "n64/gfx.h"
#include "n64/levelmesh.h"
#include "n64/scene.h"
#include "game/world.h"
#include "game/bot.h"

static World world;
static Bot bot;

int main(void)
{
  debug_init_isviewer();
  debug_init_usblog();
  dfs_init(DFS_DEFAULT_LOCATION);
  joypad_init();
  gfx_init();
  levelmesh_init();

  Profile prof;
  profile_new(&prof);
  world_init(&world, &prof, 1234);
  bot_init(&bot, 99, 90);
  scene_reset(&world);
  debugf("BOOT ok level_tris=%d torches=%d\n", levelmesh_tri_total(), levelmesh_torch_count());

  float time = 0;
  int frame = 0;
  for (;;) {
    Input in = bot_think(&bot, &world);
    world_step(&world, &in);
    bot_manage_inventory(&world);
    scene_tick(&world);
    time += 1.0f / 30.0f;

    V3 focus = v3(world.player.pos.x, 0.9f, world.player.pos.z);
    gfx_begin();
    gfx_camera(focus, 1.0f);
    levelmesh_set_focus(world.player.pos);
    scene_draw(&world, time);
    gfx_render_world(levelmesh_draw);
    gfx_text(FONT_SMALL, ST_WHITE, AL_LEFT, 24, 16, "fps %.1f tris %d draws %d", display_get_fps(), gfx_tri_count(), gfx_draw_count());
    gfx_text(FONT_BIG, ST_GOLD, AL_CENTER, 160, 200, "Saltgrave");
    gfx_end();
    if (++frame % 150 == 0) debugf("frame %d fps %.1f tris %d\n", frame, display_get_fps(), gfx_tri_count());
  }
}
