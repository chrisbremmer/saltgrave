// Toolchain smoke test: a lit, spinning cube drawn with Tiny3D.
// Proves compiler + RDK + Tiny3D + emulator work together before any game code.
#include <libdragon.h>
#include <t3d/t3d.h>

#define FB_COUNT 3

static void cube_build(T3DVertPacked *v)
{
  // 6 faces, 4 verts each, one normal per face so the lighting reads as flat.
  static const int8_t face[6][4][3] = {
    {{-1,-1, 1},{ 1,-1, 1},{ 1, 1, 1},{-1, 1, 1}}, // +Z
    {{ 1,-1,-1},{-1,-1,-1},{-1, 1,-1},{ 1, 1,-1}}, // -Z
    {{ 1,-1, 1},{ 1,-1,-1},{ 1, 1,-1},{ 1, 1, 1}}, // +X
    {{-1,-1,-1},{-1,-1, 1},{-1, 1, 1},{-1, 1,-1}}, // -X
    {{-1, 1, 1},{ 1, 1, 1},{ 1, 1,-1},{-1, 1,-1}}, // +Y
    {{-1,-1,-1},{ 1,-1,-1},{ 1,-1, 1},{-1,-1, 1}}, // -Y
  };
  static const float normal[6][3] = {
    {0,0,1},{0,0,-1},{1,0,0},{-1,0,0},{0,1,0},{0,-1,0}
  };
  static const uint32_t color[6] = {
    0xC8502AFF, 0x8A3A22FF, 0xD9A441FF, 0x6B5A4AFF, 0xE8D8B0FF, 0x3A2A2AFF
  };
  for (int f = 0; f < 6; f++) {
    uint16_t n = t3d_vert_pack_normal(&(T3DVec3){{normal[f][0], normal[f][1], normal[f][2]}});
    for (int i = 0; i < 4; i++) {
      int idx = f * 4 + i;
      int16_t *pos = t3d_vertbuffer_get_pos(v, idx);
      for (int a = 0; a < 3; a++) pos[a] = face[f][i][a] * 16;
      *t3d_vertbuffer_get_norm(v, idx) = n;
      *t3d_vertbuffer_get_color(v, idx) = color[f];
    }
  }
}

int main(void)
{
  debug_init_isviewer();
  debug_init_usblog();

  display_init(RESOLUTION_320x240, DEPTH_16_BPP, FB_COUNT, GAMMA_NONE, FILTERS_RESAMPLE);
  rdpq_init();
  joypad_init();
  t3d_init((T3DInitParams){});
  rdpq_text_register_font(FONT_BUILTIN_DEBUG_MONO, rdpq_font_load_builtin(FONT_BUILTIN_DEBUG_MONO));

  heap_stats_t heap;
  sys_get_heap_stats(&heap);
  debugf("SMOKE boot ok: ram=%d KB heap_total=%d KB heap_used=%d KB expansion=%d eeprom=%d\n",
         get_memory_size() / 1024, heap.total / 1024, heap.used / 1024,
         is_memory_expanded(), (int)eeprom_present());

  T3DViewport viewport = t3d_viewport_create_buffered(FB_COUNT);
  T3DMat4FP *matFP = malloc_uncached(sizeof(T3DMat4FP) * FB_COUNT);
  T3DVertPacked *verts = malloc_uncached(sizeof(T3DVertPacked) * 12);
  cube_build(verts);

  rspq_block_begin();
  t3d_vert_load(verts, 0, 24);
  for (int f = 0; f < 6; f++) {
    t3d_tri_draw(f * 4, f * 4 + 1, f * 4 + 2);
    t3d_tri_draw(f * 4, f * 4 + 2, f * 4 + 3);
  }
  t3d_tri_sync();
  rspq_block_t *cube = rspq_block_end();

  const T3DVec3 camPos = {{0, 30, 70}};
  const T3DVec3 camTarget = {{0, 0, 0}};
  uint8_t ambient[4] = {40, 30, 30, 0xFF};
  uint8_t sun[4] = {0xFF, 0xE0, 0xC0, 0xFF};
  T3DVec3 sunDir = {{0.4f, 1.0f, 0.6f}};
  t3d_vec3_norm(&sunDir);

  float angle = 0.0f;
  int frame = 0;
  for (;;) {
    int fb = frame % FB_COUNT;
    angle += 0.03f;

    t3d_viewport_set_projection(&viewport, T3D_DEG_TO_RAD(55.0f), 10.0f, 200.0f);
    t3d_viewport_look_at(&viewport, &camPos, &camTarget, &(T3DVec3){{0, 1, 0}});
    t3d_mat4fp_from_srt_euler(&matFP[fb],
      (float[3]){1, 1, 1}, (float[3]){angle * 0.7f, angle, 0}, (float[3]){0, 0, 0});

    rdpq_attach(display_get(), display_get_zbuf());
    t3d_frame_start();
    t3d_viewport_attach(&viewport);
    rdpq_mode_combiner(RDPQ_COMBINER_SHADE);
    t3d_screen_clear_color(RGBA32(14, 10, 18, 0xFF));
    t3d_screen_clear_depth();
    t3d_light_set_ambient(ambient);
    t3d_light_set_directional(0, sun, &sunDir);
    t3d_light_set_count(1);
    t3d_state_set_drawflags(T3D_FLAG_SHADED | T3D_FLAG_DEPTH | T3D_FLAG_CULL_BACK);

    t3d_matrix_push(&matFP[fb]);
    rspq_block_run(cube);
    t3d_matrix_pop(1);

    rdpq_sync_pipe();
    rdpq_text_printf(NULL, FONT_BUILTIN_DEBUG_MONO, 24, 28, "SALTGRAVE toolchain smoke test");
    rdpq_text_printf(NULL, FONT_BUILTIN_DEBUG_MONO, 24, 216, "%.1f fps  frame %d", display_get_fps(), frame);
    rdpq_detach_show();

    if (frame == 120) {
      debugf("SMOKE frame 120 reached, fps=%.1f\n", display_get_fps());
    }
    frame++;
  }
}
