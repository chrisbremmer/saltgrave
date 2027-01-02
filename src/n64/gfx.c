#include "gfx.h"
#include <stdarg.h>

#define MAT_POOL 512
#define MAX_DRAWS 384
#define MAX_LIGHTS 4
#define CHAR_POINT_LIGHTS 2    // of those, how many also light characters

#define CAM_ELEVATION 0.8378f      // radians above the horizon (48 degrees)
#define CAM_DISTANCE 16.9f         // metres; with the FOV below, ~7.8 m across the view top to bottom
#define CAM_FOV 0.4538f            // 26 degrees
#define FOG_NEAR 18.0f
#define FOG_FAR 29.0f

typedef struct {
  uint8_t mesh;
  T3DMat4FP *mat;
  color_t tint;
} DrawCmd;

typedef struct {
  T3DVec3 pos;
  uint8_t color[4];
  float size;
} Light;

static T3DViewport viewport;
static rspq_block_t *mesh_block[MESH_COUNT];
static sprite_t *mesh_tex[MTEX_COUNT];
static T3DMat4FP *mat_pool[FB_COUNT];
static T3DMat4FP *identity_mat;
static int mat_used, frame_idx;
static DrawCmd draws[PASS_COUNT][MAX_DRAWS];
static int draw_n[PASS_COUNT];
static Light lights[MAX_LIGHTS];
static int light_n;
static int stat_draws, stat_tris, cur_tris;
static int kind_tris[TRI_KINDS], stat_kind_tris[TRI_KINDS];
static TriKind cur_kind;
static int text_n, rect_n;               // 2D calls collected this frame
static int stat_texts, stat_rects;
// The 2D overlay of each frame is recorded into a block, one per matrix pool.
static rspq_block_t *overlay_block[FB_COUNT];
static bool overlay_open;
static rdpq_font_t *fonts[4];

static const color_t STYLE_COLORS[ST_COUNT] = {
  [ST_WHITE]  = {0xF0, 0xEC, 0xE0, 0xFF},
  [ST_GREY]   = {0xA8, 0xA4, 0x9C, 0xFF},
  [ST_GOLD]   = {0xE8, 0xC0, 0x58, 0xFF},
  [ST_RED]    = {0xF0, 0x40, 0x38, 0xFF},
  [ST_EMBER]  = {0xFF, 0x90, 0x30, 0xFF},
  [ST_MAGIC]  = {0x70, 0xA0, 0xFF, 0xFF},
  [ST_RARE]   = {0xF8, 0xE0, 0x50, 0xFF},
  [ST_LEGEND] = {0xFF, 0x78, 0x20, 0xFF},
  [ST_GREEN]  = {0x70, 0xE0, 0x70, 0xFF},
  [ST_TEAL]   = {0x60, 0xE8, 0xD0, 0xFF},
  [ST_DIM]    = {0x68, 0x64, 0x60, 0xFF},
};

// ---- Transforms -------------------------------------------------------------

Xf xf_identity(void) { return (Xf){{1, 0, 0}, {0, 1, 0}, {0, 0, 1}, {0, 0, 0}}; }
Xf xf_translate(float x, float y, float z) { Xf m = xf_identity(); m.t = v3(x, y, z); return m; }
Xf xf_scale(float sx, float sy, float sz) { return (Xf){{sx, 0, 0}, {0, sy, 0}, {0, 0, sz}, {0, 0, 0}}; }

Xf xf_rot_x(float a)
{
  float c = fm_cosf(a), s = fm_sinf(a);
  return (Xf){{1, 0, 0}, {0, c, s}, {0, -s, c}, {0, 0, 0}};
}

Xf xf_rot_y(float a)
{
  float c = fm_cosf(a), s = fm_sinf(a);
  return (Xf){{c, 0, -s}, {0, 1, 0}, {s, 0, c}, {0, 0, 0}};
}

Xf xf_rot_z(float a)
{
  float c = fm_cosf(a), s = fm_sinf(a);
  return (Xf){{c, s, 0}, {-s, c, 0}, {0, 0, 1}, {0, 0, 0}};
}

static inline V3 xf_dir(const Xf *m, V3 v)
{
  return v3(m->x.x * v.x + m->y.x * v.y + m->z.x * v.z,
            m->x.y * v.x + m->y.y * v.y + m->z.y * v.z,
            m->x.z * v.x + m->y.z * v.y + m->z.z * v.z);
}

V3 xf_point(const Xf *m, V3 p)
{
  V3 r = xf_dir(m, p);
  return v3(r.x + m->t.x, r.y + m->t.y, r.z + m->t.z);
}

Xf xf_mul(Xf a, Xf b)
{
  Xf r;
  r.x = xf_dir(&a, b.x);
  r.y = xf_dir(&a, b.y);
  r.z = xf_dir(&a, b.z);
  r.t = xf_point(&a, b.t);
  return r;
}

// ---- Setup ------------------------------------------------------------------

static void build_mesh_blocks(void)
{
  for (int m = 0; m < MESH_COUNT; m++) {
    const MeshDef *def = &MESH_DEFS[m];
    rspq_block_begin();
    for (int b = 0; b < def->batch_count; b++) {
      const MeshBatch *batch = &def->batches[b];
      t3d_vert_load(batch->verts, 0, batch->vert_count);
      for (int t = 0; t < batch->tri_count; t++)
        t3d_tri_draw(batch->tris[t * 3], batch->tris[t * 3 + 1], batch->tris[t * 3 + 2]);
      t3d_tri_sync();
    }
    mesh_block[m] = rspq_block_end();
  }
}

static void load_font(int id, const char *path)
{
  fonts[id] = rdpq_font_load(path);
  for (int s = 0; s < ST_COUNT; s++)
    rdpq_font_style(fonts[id], s, &(rdpq_fontstyle_t){.color = STYLE_COLORS[s]});
  rdpq_text_register_font(id, fonts[id]);
}

void gfx_init(void)
{
  // The video interface resolves the renderer's edge anti-aliasing and removes
  // its dither pattern; both are done by the display hardware at no frame cost.
  display_init(RESOLUTION_320x240, DEPTH_16_BPP, FB_COUNT, GAMMA_NONE,
               VI_DEDITHER ? FILTERS_RESAMPLE_ANTIALIAS_DEDITHER : FILTERS_RESAMPLE);
  rdpq_init();
  t3d_init((T3DInitParams){});
  viewport = t3d_viewport_create_buffered(FB_COUNT);

  for (int i = 0; i < FB_COUNT; i++)
    mat_pool[i] = malloc_uncached(sizeof(T3DMat4FP) * MAT_POOL);
  identity_mat = malloc_uncached(sizeof(T3DMat4FP));
  t3d_mat4fp_from_srt_euler(identity_mat, (float[3]){1, 1, 1}, (float[3]){0, 0, 0}, (float[3]){0, 0, 0});

  build_mesh_blocks();
  for (int i = 0; i < MTEX_COUNT; i++) mesh_tex[i] = sprite_load(MTEX_FILES[i]);
  load_font(FONT_SMALL, "rom:/font_small.font64");
  load_font(FONT_BIG, "rom:/font_big.font64");
  load_font(FONT_TITLE, "rom:/font_title.font64");
}

static uint64_t fb_wait_ticks;     // time the last frame spent waiting for a framebuffer
static surface_t *cur_fb;         // the framebuffer being drawn this frame

// ---- Frame collection ---------------------------------------------------------

// The counters run free and stick at 24 bits; read them and start again once a
// frame, so each reading is the RDP's work over one frame period.
static GfxRdp rdp_count;

#include <rspq_constants.h>        // RSPQ_PROFILE: 1 in a profiler build of libdragon

static void sample_rdp(void)
{
#if !RSPQ_PROFILE                  // the SDK's profiler reads and resets the same counters
  rdp_count = (GfxRdp){*DP_CLOCK & 0xFFFFFF, *DP_BUSY & 0xFFFFFF,
                       *DP_PIPE_BUSY & 0xFFFFFF, *DP_TMEM_BUSY & 0xFFFFFF};
  *DP_STATUS = DP_WSTATUS_RESET_CLOCK_COUNTER | DP_WSTATUS_RESET_CMD_COUNTER |
               DP_WSTATUS_RESET_PIPE_COUNTER | DP_WSTATUS_RESET_TMEM_COUNTER;
#endif
}

GfxRdp gfx_rdp_counters(void) { return rdp_count; }

void gfx_begin(void)
{
  sample_rdp();
  frame_idx = (frame_idx + 1) % FB_COUNT;
  mat_used = 0;
  light_n = 0;
  cur_tris = 0;
  memset(kind_tris, 0, sizeof kind_tris);
  cur_kind = TRI_SCENERY;
  text_n = rect_n = 0;
  for (int p = 0; p < PASS_COUNT; p++) draw_n[p] = 0;
}

void gfx_draw(DrawPass pass, int mesh, const Xf *xf, color_t tint)
{
  if (draw_n[pass] >= MAX_DRAWS || mat_used >= MAT_POOL) return;
  const float ms = WORLD_SCALE / 64.0f;     // mesh units -> world units
  T3DMat4 m = {{
    {xf->x.x * ms, xf->x.y * ms, xf->x.z * ms, 0},
    {xf->y.x * ms, xf->y.y * ms, xf->y.z * ms, 0},
    {xf->z.x * ms, xf->z.y * ms, xf->z.z * ms, 0},
    {xf->t.x * WORLD_SCALE, xf->t.y * WORLD_SCALE, xf->t.z * WORLD_SCALE, 1},
  }};
  T3DMat4FP *fp = &mat_pool[frame_idx][mat_used++];
  t3d_mat4_to_fixed(fp, &m);
  draws[pass][draw_n[pass]++] = (DrawCmd){(uint8_t)mesh, fp, tint};
  gfx_add_tris(MESH_DEFS[mesh].tri_count);
}

void gfx_light(V3 pos, color_t color, float radius)
{
  if (light_n >= MAX_LIGHTS) return;
  lights[light_n++] = (Light){
    .pos = {{pos.x * WORLD_SCALE, pos.y * WORLD_SCALE, pos.z * WORLD_SCALE}},
    .color = {color.r, color.g, color.b, 0},
    .size = radius * WORLD_SCALE,
  };
}

void gfx_camera(V3 target, float zoom)
{
  float d = CAM_DISTANCE * zoom;
  float h = fm_cosf(CAM_ELEVATION) * d * 0.70711f;
  T3DVec3 tgt = {{target.x * WORLD_SCALE, target.y * WORLD_SCALE, target.z * WORLD_SCALE}};
  T3DVec3 eye = {{tgt.v[0] + h * WORLD_SCALE, tgt.v[1] + fm_sinf(CAM_ELEVATION) * d * WORLD_SCALE,
                  tgt.v[2] + h * WORLD_SCALE}};
  t3d_viewport_set_projection(&viewport, CAM_FOV, 6.0f * WORLD_SCALE, 60.0f * WORLD_SCALE);
  t3d_viewport_look_at(&viewport, &eye, &tgt, &(T3DVec3){{0, 1, 0}});
}

bool gfx_project(V3 world, float *sx, float *sy)
{
  T3DVec3 in = {{world.x * WORLD_SCALE, world.y * WORLD_SCALE, world.z * WORLD_SCALE}};
  T3DVec3 out = {{-1000, -1000, 0}};
  t3d_viewport_calc_viewspace_pos(&viewport, &out, &in);
  *sx = out.v[0];
  *sy = out.v[1];
  return out.v[2] > 0.0f && out.v[2] < 1.0f;
}

// ---- Overlay recording -------------------------------------------------------

// The RSP queue is small, so 2D commands issued straight after the 3D passes
// block the CPU until the RSP has worked through the whole scene. Recorded
// into a block instead, they cost one queue entry and the CPU goes on to the
// next frame while the RSP draws this one.
#if VALIDATE
// The SDK's validator can read one stretch of RDP commands twice. When the RSP
// is about to switch RDP buffers it raises an interrupt; the validator reads
// the old buffer and notes that the next one will be new. If it is asked to
// look again before the RSP has written the new pointers (most likely by the
// RDP's end-of-frame interrupt, served in the same exception), it takes
// the old buffer for "the same one sent twice" and judges it again from its
// start, now against the modes it ended with. The RDP ran it once. A font's
// block sets the palette mode and the glyphs follow in the overlay's buffer,
// so re-read glyphs are judged against the next draw's mode and reported as
// "CI without TLUT", or as a combiner fault.
// The overlay block runs once a frame, so a stretch of it read twice back to
// back can only be this. The hook marks those in the log and
// tools/validator_report.py counts their messages apart from the rest.
static const char OVL_BEGIN[] = "overlay begin", OVL_END[] = "overlay end";
static struct {
  uint64_t *run, *next, *again;    // start of this stretch, the address after its last command, end of a re-read
  bool in_overlay, run_overlay;
  int repeats;
} vw;

static void validate_watch(void *ctx, uint64_t *cmd, int size)
{
  (void)ctx;
  if (vw.again && (cmd != vw.next || cmd >= vw.again)) {
    debugf("VALIDATE reread end\n");
    vw.again = NULL;
  }
  if (cmd != vw.next) {                      // the validator moved to another stretch
    if (cmd == vw.run && vw.next > cmd) {    // straight back to the start of the one it just read
      if (vw.run_overlay) {
        vw.again = vw.next;
        debugf("VALIDATE reread begin %p %p\n", cmd, vw.next);
      } else if (++vw.repeats <= 40 || vw.repeats % 500 == 0) {
        debugf("VALIDATE repeat outside the overlay %p %p (%d so far)\n", cmd, vw.next, vw.repeats);
      }
    } else {
      vw.run = cmd;
      vw.run_overlay = vw.in_overlay;
    }
  }
  vw.next = cmd + size;
  uint32_t w0 = (uint32_t)(cmd[0] >> 32), w1 = (uint32_t)cmd[0];
  if (((w0 >> 24) & 0x3F) == 0x31 && ((w0 >> 16) & 0xFF) == 0x02) {        // a debug message
    if ((w1 & 0x1FFFFFF) == (PhysicalAddr(OVL_BEGIN) & 0x1FFFFFF)) vw.in_overlay = true;
    if ((w1 & 0x1FFFFFF) == (PhysicalAddr(OVL_END) & 0x1FFFFFF)) vw.in_overlay = false;
  }
}

void gfx_validate_watch(void) { rdpq_debug_install_hook(validate_watch, NULL); }
#endif

static void overlay_begin(void)
{
  // display_get() has just returned, so the frame that last ran this slot
  // (FB_COUNT frames ago) has left the queue and its block can be freed.
  if (overlay_block[frame_idx]) rspq_block_free(overlay_block[frame_idx]);
  rspq_block_begin();
#if VALIDATE
  rdpq_debug_log_msg(OVL_BEGIN);
#endif
  overlay_open = true;
}

void gfx_overlay_end(void)
{
  if (!overlay_open) return;
  overlay_open = false;
#if VALIDATE
  rdpq_debug_log_msg(OVL_END);
#endif
  overlay_block[frame_idx] = rspq_block_end();
  rspq_block_run(overlay_block[frame_idx]);
  stat_texts = text_n;
  stat_rects = rect_n;
}

// ---- Rendering ---------------------------------------------------------------

static void run_pass(DrawPass pass)
{
  uint32_t last = 0;
  bool have = false;
  for (int i = 0; i < draw_n[pass]; i++) {
    const DrawCmd *d = &draws[pass][i];
    uint32_t packed = color_to_packed32(d->tint);
    if (!have || packed != last) {
      rdpq_set_prim_color(d->tint);
      last = packed;
      have = true;
    }
    t3d_matrix_set(d->mat, true);
    rspq_block_run(mesh_block[d->mesh]);
  }
}

// Characters and props, grouped by detail texture so each is uploaded once.
static void run_lit_pass(void)
{
  rdpq_texparms_t parms = {.s.repeats = REPEAT_INFINITE, .t.repeats = REPEAT_INFINITE};
  uint32_t last = 0;
  bool have = false;
  for (int tex = 0; tex < MTEX_COUNT; tex++) {
    bool loaded = false;
    for (int i = 0; i < draw_n[PASS_LIT]; i++) {
      const DrawCmd *d = &draws[PASS_LIT][i];
      if (MESH_DEFS[d->mesh].tex != tex) continue;
      if (!loaded) {
        rdpq_sync_pipe();
        rdpq_sprite_upload(TILE0, mesh_tex[tex], &parms);
        loaded = true;
      }
      uint32_t packed = color_to_packed32(d->tint);
      if (!have || packed != last) {
        rdpq_set_prim_color(d->tint);
        last = packed;
        have = true;
      }
      t3d_matrix_set(d->mat, true);
      rspq_block_run(mesh_block[d->mesh]);
    }
  }
}

static void set_fog(bool on)
{
  if (on) {
    rdpq_mode_fog(RDPQ_FOG_STANDARD);
    rdpq_set_fog_color(RGBA32(17, 13, 22, 0xFF));
    t3d_fog_set_range(FOG_NEAR * WORLD_SCALE, FOG_FAR * WORLD_SCALE);
    t3d_fog_set_enabled(true);
  } else {
    rdpq_mode_fog(0);
    t3d_fog_set_enabled(false);
  }
}

#if LEVEL_LIGHTS == 2
static int brightness(const Light *l) { return l->color[0] + l->color[1] + l->color[2]; }
#endif

void gfx_render_world(void (*draw_level)(void))
{
  static const uint8_t black[4] = {0, 0, 0, 0xFF};
  // Characters get a warm key from over the camera's left shoulder and a cold
  // rim from behind and to the right, so their outlines lift off the dark floor.
  // The rim comes from well behind: only the edge turned away from the key
  // catches it, against a lower ambient, so it shows as an edge and not a fill.
  static const uint8_t ambient[4] = {76, 72, 94, 0xFF};
  static const uint8_t key[4] = {220, 188, 148, 0xFF};
  static const uint8_t rim[4] = {96, 176, 255, 0xFF};
  T3DVec3 key_dir = {{-0.10f, 0.80f, 0.60f}};
  T3DVec3 rim_dir = {{0.16f, 0.22f, -0.96f}};   // behind and to screen-right
  t3d_vec3_norm(&key_dir);
  t3d_vec3_norm(&rim_dir);

  uint64_t wait_t0 = get_ticks();
  cur_fb = display_get();                    // blocks until a framebuffer is free
  fb_wait_ticks = get_ticks() - wait_t0;
  rdpq_attach(cur_fb, display_get_zbuf());
  t3d_frame_start();
  t3d_viewport_attach(&viewport);
  t3d_screen_clear_color(RGBA32(17, 13, 22, 0xFF));
  t3d_screen_clear_depth();

  // 1. The level: baked torchlight in the vertex colours, with the hero's
  //    glow and any spell flashes added on top.
  t3d_state_set_lighting_mode(T3D_LIGHTING_MODE_ADD);
  rdpq_mode_combiner(RDPQ_COMBINER_TEX_SHADE);
  // No fog here: fog with anti-aliasing forces the two-cycle pipeline, which
  // would double the cost of the floor that fills the whole screen. The level
  // fades into the dark through its baked light instead.
  set_fog(false);
  rdpq_mode_antialias(AA_STANDARD);
  t3d_light_set_ambient(black);
  int lit_n = light_n;
  for (int i = 0; i < light_n; i++)
    t3d_light_set_point(i, lights[i].color, &lights[i].pos, lights[i].size, false);
#if LEVEL_LIGHTS == 2
  // A/B: the hero's glow and only the brightest of the others.
  if (light_n > 2) {
    int best = 1;
    for (int i = 2; i < light_n; i++)
      if (brightness(&lights[i]) > brightness(&lights[best])) best = i;
    t3d_light_set_point(1, lights[best].color, &lights[best].pos, lights[best].size, false);
    lit_n = 2;
  }
#endif
  // On the paving the hero's glow is held back a quarter: figures are to be the
  // lightest things on it, his own feet included.
  if (light_n > 0) {
    uint8_t soft[4] = {lights[0].color[0] * 3 / 4, lights[0].color[1] * 3 / 4, lights[0].color[2] * 3 / 4, 0};
    t3d_light_set_point(0, soft, &lights[0].pos, lights[0].size, false);
  }
  t3d_light_set_count(lit_n);
  t3d_state_set_drawflags(T3D_FLAG_SHADED | T3D_FLAG_DEPTH | T3D_FLAG_TEXTURED | T3D_FLAG_CULL_BACK);
  t3d_matrix_push_pos(1);
  t3d_matrix_set(identity_mat, true);
  if (draw_level) {
    cur_kind = TRI_LEVEL;
    draw_level();
  }

  // 2. Floor decals: blended, depth-tested but not written.
  set_fog(false);
  // Multiply mode: the level's additive mode would add full light to every
  // channel, alpha included, and flatten the decals' soft edges.
  t3d_state_set_lighting_mode(T3D_LIGHTING_MODE_MUL);
  rdpq_mode_combiner(RDPQ_COMBINER1((SHADE, 0, PRIM, 0), (SHADE, 0, PRIM, 0)));
  rdpq_mode_blender(RDPQ_BLENDER_MULTIPLY);
  rdpq_mode_zbuf(true, false);
  t3d_state_set_drawflags(T3D_FLAG_SHADED | T3D_FLAG_DEPTH | T3D_FLAG_NO_LIGHT);
  t3d_state_set_depth_offset(-0x30);
  run_pass(PASS_DECAL);
  t3d_state_set_depth_offset(0);

  // 3. Characters and props: lit, and pulled toward the tint colour by its alpha
  //    (hit flashes, telegraph pulses, elite auras).
  t3d_state_set_lighting_mode(T3D_LIGHTING_MODE_MUL);
  rdpq_mode_antialias(AA_STANDARD);
  rdpq_mode_zbuf(true, true);
  rdpq_mode_blender(0);
  rdpq_mode_combiner(RDPQ_COMBINER2((TEX0, 0, SHADE, 0), (0, 0, 0, SHADE),
                                    (PRIM, COMBINED, PRIM_ALPHA, COMBINED), (0, 0, 0, COMBINED)));
  set_fog(true);
  t3d_light_set_ambient(ambient);
  // Per character vertex: the hero's glow (at half strength, so it does not
  // turn cold enemies tan), one more point light, the key and the rim.
  int points = light_n < CHAR_POINT_LIGHTS ? light_n : CHAR_POINT_LIGHTS;
  if (points > 0) {
    uint8_t glow[4] = {lights[0].color[0] / 2, lights[0].color[1] / 2, lights[0].color[2] / 2, 0};
    t3d_light_set_point(0, glow, &lights[0].pos, lights[0].size, false);
  }
#if LEVEL_LIGHTS == 2
  // Characters keep the light they always had in the second slot.
  if (points > 1) t3d_light_set_point(1, lights[1].color, &lights[1].pos, lights[1].size, false);
#endif
  t3d_light_set_directional(points, key, &key_dir);
  t3d_light_set_directional(points + 1, rim, &rim_dir);
  t3d_light_set_count(points + 2);
  t3d_state_set_drawflags(T3D_FLAG_SHADED | T3D_FLAG_DEPTH | T3D_FLAG_TEXTURED | T3D_FLAG_CULL_BACK);
  run_lit_pass();

  // 4. Things that glow: unlit and never fogged.
  set_fog(false);
  rdpq_mode_blender(0);
  rdpq_mode_combiner(RDPQ_COMBINER1((PRIM, SHADE, PRIM_ALPHA, SHADE), (0, 0, 0, SHADE)));
  t3d_state_set_drawflags(T3D_FLAG_SHADED | T3D_FLAG_DEPTH | T3D_FLAG_CULL_BACK | T3D_FLAG_NO_LIGHT);
  run_pass(PASS_GLOW);

  // 5. Blended effects.
  rdpq_mode_combiner(RDPQ_COMBINER1((SHADE, 0, PRIM, 0), (SHADE, 0, PRIM, 0)));
  rdpq_mode_blender(RDPQ_BLENDER_MULTIPLY);
  rdpq_mode_zbuf(true, false);
  t3d_state_set_drawflags(T3D_FLAG_SHADED | T3D_FLAG_DEPTH | T3D_FLAG_NO_LIGHT);
  run_pass(PASS_ALPHA);

  t3d_matrix_pop(1);
  rdpq_sync_pipe();

  stat_draws = draw_n[PASS_DECAL] + draw_n[PASS_LIT] + draw_n[PASS_GLOW] + draw_n[PASS_ALPHA];
  stat_tris = cur_tris;
  memcpy(stat_kind_tris, kind_tris, sizeof stat_kind_tris);
  overlay_begin();
}

void gfx_render_blank(color_t color)
{
  uint64_t wait_t0 = get_ticks();
  cur_fb = display_get();                    // blocks until a framebuffer is free
  fb_wait_ticks = get_ticks() - wait_t0;
  rdpq_attach(cur_fb, display_get_zbuf());
  rdpq_clear(color);
  stat_draws = 0;
  stat_tris = 0;
  memset(stat_kind_tris, 0, sizeof stat_kind_tris);
  overlay_begin();
}

void gfx_end(void)
{
  gfx_overlay_end();
  rdpq_detach_show();
}

#if SHOTS
#define LETTERBOX 0x3019           // dim magenta: plainly not part of the picture

// One row of a window, from held pixels or from the frame.
static void capture_row(uint16_t *out, const GfxShot *s, int w, int y)
{
  if (s->from) {
    memcpy(out, s->from + y * w, w * 2);
    return;
  }
  int sy = s->y0 + y;
  const uint16_t *row = (const uint16_t *)((const uint8_t *)UncachedAddr(cur_fb->buffer) + sy * cur_fb->stride);
  for (int x = 0; x < w; x++) {
    int sx = s->x0 + x;
    out[x] = sx >= 0 && sx < cur_fb->width && sy >= 0 && sy < cur_fb->height ? row[sx] : LETTERBOX;
  }
}

void gfx_end_capture(const GfxShot *shots, int count)
{
  static const char B64[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
  gfx_overlay_end();
  rdpq_detach_wait();                        // the RDP has finished drawing into cur_fb
  for (int k = 0; k < count; k++) {
    GfxShot s = shots[k];
    if (s.w <= 0 || s.h <= 0) { s.x0 = s.y0 = 0; s.w = cur_fb->width; s.h = cur_fb->height; }   // the whole frame
    if (s.hold) {
      for (int y = 0; y < s.h; y++) capture_row(s.hold + y * s.w, &s, s.w, y);
      continue;
    }
    debugf("SHOT begin %s %d %d\n", s.name, s.w, s.h);
    char line[448];
    uint16_t row[SCREEN_W];
    for (int y = 0; y < s.h; y++) {
      capture_row(row, &s, s.w, y);
      int bytes = s.w * 2;
      for (int half = 0; half < 2; half++) {   // half a row per line keeps lines short
        const uint8_t *p = (const uint8_t *)row + half * (bytes / 2);
        int n = bytes / 2, o = 0;
        for (int i = 0; i < n; i += 3) {
          uint32_t v = (uint32_t)p[i] << 16 | (i + 1 < n ? p[i + 1] : 0) << 8 | (i + 2 < n ? p[i + 2] : 0);
          line[o++] = B64[v >> 18];
          line[o++] = B64[(v >> 12) & 63];
          line[o++] = i + 1 < n ? B64[(v >> 6) & 63] : '=';
          line[o++] = i + 2 < n ? B64[v & 63] : '=';
        }
        line[o] = 0;
        debugf("S:%s\n", line);
      }
    }
    debugf("SHOT end\n");
  }
  display_show(cur_fb);
}
#endif

int gfx_draw_count(void) { return stat_draws; }
uint64_t gfx_fb_wait_ticks(void) { return fb_wait_ticks; }
int gfx_text_count(void) { return stat_texts; }
int gfx_rect_count(void) { return stat_rects; }
int gfx_tri_count(void) { return stat_tris; }
void gfx_add_tris(int n) { cur_tris += n; kind_tris[cur_kind] += n; }
void gfx_tri_kind(TriKind k) { cur_kind = k; }
int gfx_tri_count_of(TriKind k) { return stat_kind_tris[k]; }

bool gfx_box_visible(const int16_t lo[3], const int16_t hi[3])
{
  T3DVec3 min = {{lo[0], lo[1], lo[2]}}, max = {{hi[0], hi[1], hi[2]}};
  return t3d_frustum_vs_aabb(&viewport.viewFrustum, &min, &max);
}

bool gfx_sphere_visible(V3 centre, float radius)
{
  float r = radius * WORLD_SCALE;
  T3DVec3 min = {{centre.x * WORLD_SCALE - r, centre.y * WORLD_SCALE - r, centre.z * WORLD_SCALE - r}};
  T3DVec3 max = {{centre.x * WORLD_SCALE + r, centre.y * WORLD_SCALE + r, centre.z * WORLD_SCALE + r}};
  return t3d_frustum_vs_aabb(&viewport.viewFrustum, &min, &max);
}

// ---- 2D ----------------------------------------------------------------------

int gfx_font_height(int font)
{
  return font == FONT_SMALL ? 12 : font == FONT_BIG ? 18 : 34;
}

static int font_ascent(int font)
{
  return font == FONT_SMALL ? 10 : font == FONT_BIG ? 15 : 29;
}

// The mode the last rectangle left the RDP in, so that a run of rectangles of
// one kind sets it once. Text and sprites leave another, and so does a new frame.
enum { RECT_UNSET = 0, RECT_OPAQUE, RECT_BLENDED };
static uint8_t rect_mode;

void gfx_text(int font, int style, int align, float x, float y, const char *fmt, ...)
{
  char buf[160];
  va_list args;
  va_start(args, fmt);
  vsnprintf(buf, sizeof(buf), fmt, args);
  va_end(args);
  rdpq_textparms_t parms = {.style_id = (int16_t)style, .disable_aa_fix = true};
  float px = x;
  text_n++;
  rect_mode = RECT_UNSET;
  rdpq_set_mode_standard();
  if (align == AL_CENTER) {
    parms.align = ALIGN_CENTER;
    parms.width = 640;
    px = x - 320;
  } else if (align == AL_RIGHT) {
    parms.align = ALIGN_RIGHT;
    parms.width = 640;
    px = x - 640;
  }
  rdpq_text_print(&parms, font, px, y + font_ascent(font), buf);
}

int gfx_text_box(int font, int style, float x, float y, int width, const char *text)
{
  rdpq_textparms_t parms = {.style_id = (int16_t)style, .width = (int16_t)width,
                            .wrap = WRAP_WORD, .disable_aa_fix = true};
  rect_mode = RECT_UNSET;
  rdpq_textmetrics_t m = rdpq_text_print(&parms, font, x, y + font_ascent(font), text);
  return m.nlines;
}

void gfx_rect(float x0, float y0, float x1, float y1, color_t c)
{
  if (rect_n++ == 0) rect_mode = RECT_UNSET;      // the first of this frame's overlay
  uint8_t want = c.a < 255 ? RECT_BLENDED : RECT_OPAQUE;
  if (want != rect_mode) {
    rect_mode = want;
    rdpq_mode_begin();                     // one mode update on the RSP, not three
    rdpq_set_mode_standard();
    rdpq_mode_combiner(RDPQ_COMBINER_FLAT);
    rdpq_mode_blender(want == RECT_BLENDED ? RDPQ_BLENDER_MULTIPLY : 0);
    rdpq_mode_end();
  }
  rdpq_set_prim_color(c);
  rdpq_fill_rectangle(x0, y0, x1, y1);
}

void gfx_frame_rect(float x0, float y0, float x1, float y1, color_t c)
{
  gfx_rect(x0, y0, x1, y0 + 1, c);
  gfx_rect(x0, y1 - 1, x1, y1, c);
  gfx_rect(x0, y0 + 1, x0 + 1, y1 - 1, c);
  gfx_rect(x1 - 1, y0 + 1, x1, y1 - 1, c);
}

void gfx_sprite(sprite_t *s, float x, float y, color_t tint)
{
  rect_mode = RECT_UNSET;
  rdpq_mode_begin();
  rdpq_set_mode_standard();
  rdpq_mode_combiner(RDPQ_COMBINER_TEX_FLAT);
  rdpq_mode_alphacompare(1);
  rdpq_mode_blender(tint.a < 255 ? RDPQ_BLENDER_MULTIPLY : 0);
  rdpq_mode_end();
  rdpq_set_prim_color(tint);
  rdpq_sprite_blit(s, x, y, NULL);
}

color_t gfx_style_color(int style) { return STYLE_COLORS[style]; }
