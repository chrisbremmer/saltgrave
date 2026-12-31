#include "levelmesh.h"

#define CHUNK 4                          // tiles per chunk side
#define CHUNKS_X (MAP_W / CHUNK)
#define CHUNKS_Z (MAP_H / CHUNK)
#define WALL_TALL 3.2f
#define WALL_LOW 0.7f
#define PILLAR_H 2.3f
#define FOUNDATION 2.5f                  // how far outer wall faces drop into the dark
#define TEX_PX 64                        // texels per tile

enum { MAT_FLOOR = 0, MAT_WALL, MAT_WATER, MAT_COUNT };

typedef struct {
  int16_t pos[3];
  uint16_t norm;
  uint32_t rgba;
  int16_t uv[2];
} BVert;

static sprite_t *tex[MAT_COUNT];
static rspq_block_t *chunk_block[CHUNKS_Z][CHUNKS_X][MAT_COUNT];
static uint16_t chunk_tris[CHUNKS_Z][CHUNKS_X][MAT_COUNT];
static void *vert_allocs[640];
static int vert_alloc_n;
static Torch torches[MAX_TORCHES];
static int torch_n;
static int tri_total;
static V2 focus;
static uint32_t frame;

// Batch under construction.
static BVert bv[70];
static uint8_t bt[3 * 96];
static int bv_n, bt_n, batch_tris;
static const Level *lv;

// ---- Tile queries -------------------------------------------------------------

static bool is_open(int x, int z)
{
  uint8_t t = level_tile(lv, x, z);
  return t == T_FLOOR || t == T_WATER || t == T_DOOR || t == T_PILLAR;
}

static float wall_h(int x, int z)
{
  if (level_tile(lv, x, z) != T_WALL) return 0.0f;
  // A wall may stand tall only if nothing walkable hides behind it.
  bool hides = is_open(x - 1, z) || is_open(x, z - 1) || is_open(x - 1, z - 1);
  return hides ? WALL_LOW : WALL_TALL;
}

float levelmesh_wall_height(const Level *L, int tx, int tz)
{
  lv = L;
  return wall_h(tx, tz);
}

// ---- Baked lighting -------------------------------------------------------------

static void room_tint(float x, float z, float out[3])
{
  static const float tints[][3] = {
    {0.74f, 0.82f, 0.76f},   // The Sluice: damp green
    {0.88f, 0.82f, 0.70f},   // Ossuary Hall: bone
    {0.94f, 0.80f, 0.56f},   // The Reliquary: old gold
    {0.68f, 0.78f, 0.90f},   // The Flooded Nave: cold blue
    {0.80f, 0.68f, 0.90f},   // Prior's Chancel: violet
  };
  int r = level_room_at(lv, v2(x, z), -2.4f);
  const float *t = (r >= 0 && r < 5) ? tints[r] : (const float[3]){0.80f, 0.80f, 0.80f};
  out[0] = t[0]; out[1] = t[1]; out[2] = t[2];
}

static uint32_t bake(float x, float y, float z, float nx, float ny, float nz, float gain)
{
  float c[3] = {0.085f, 0.095f, 0.135f};       // what little light there is with no torch
  for (int i = 0; i < torch_n; i++) {
    const Torch *t = &torches[i];
    float dx = t->pos.x - x, dy = t->pos.y - y, dz = t->pos.z - z;
    float d2 = dx * dx + dy * dy + dz * dz;
    if (d2 >= t->radius * t->radius) continue;
    float d = sqrtf(d2);
    float att = 1.0f - d / t->radius;
    att *= att;
    float ndl = d > 0.01f ? (dx * nx + dy * ny + dz * nz) / d : 1.0f;
    if (ndl < 0.3f) ndl = 0.3f;
    float k = att * ndl * 1.25f;
    c[0] += t->r * k; c[1] += t->g * k; c[2] += t->b * k;
  }
  float tint[3];
  room_tint(x, z, tint);
  uint32_t out = 0;
  for (int i = 0; i < 3; i++) {
    float v = c[i] * tint[i] * gain * 255.0f;
    out = (out << 8) | (uint32_t)clampi((int)v, 0, 255);
  }
  return (out << 8) | 0xFF;
}

// ---- Batch builder ---------------------------------------------------------------

static void flush(void)
{
  if (bv_n == 0) return;
  int pairs = (bv_n + 1) / 2;
  T3DVertPacked *out = malloc_uncached(sizeof(T3DVertPacked) * pairs);
  assertf(vert_alloc_n < (int)(sizeof(vert_allocs) / sizeof(vert_allocs[0])), "level too large");
  vert_allocs[vert_alloc_n++] = out;
  if (bv_n & 1) bv[bv_n] = bv[bv_n - 1];
  for (int i = 0; i < pairs; i++) {
    const BVert *a = &bv[i * 2], *b = &bv[i * 2 + 1];
    out[i] = (T3DVertPacked){
      .posA = {a->pos[0], a->pos[1], a->pos[2]}, .normA = a->norm,
      .posB = {b->pos[0], b->pos[1], b->pos[2]}, .normB = b->norm,
      .rgbaA = a->rgba, .rgbaB = b->rgba,
      .stA = {a->uv[0], a->uv[1]}, .stB = {b->uv[0], b->uv[1]},
    };
  }
  t3d_vert_load(out, 0, bv_n);
  for (int i = 0; i < bt_n; i++) t3d_tri_draw(bt[i * 3], bt[i * 3 + 1], bt[i * 3 + 2]);
  t3d_tri_sync();
  batch_tris += bt_n;
  bv_n = bt_n = 0;
}

static int add_vert(const BVert *v)
{
  for (int i = 0; i < bv_n; i++)
    if (memcmp(&bv[i], v, sizeof(BVert)) == 0) return i;
  bv[bv_n] = *v;
  return bv_n++;
}

static BVert mk(float x, float y, float z, float nx, float ny, float nz, uint32_t rgba,
                float u, float v)
{
  BVert b;
  memset(&b, 0, sizeof(b));
  b.pos[0] = (int16_t)lroundf(x * WORLD_SCALE);
  b.pos[1] = (int16_t)lroundf(y * WORLD_SCALE);
  b.pos[2] = (int16_t)lroundf(z * WORLD_SCALE);
  b.norm = t3d_vert_pack_normal(&(T3DVec3){{nx, ny, nz}});
  b.rgba = rgba;
  b.uv[0] = (int16_t)lroundf(u * 32.0f);
  b.uv[1] = (int16_t)lroundf(v * 32.0f);
  return b;
}

// Corners counter-clockwise seen from the visible side.
static void quad(BVert a, BVert b, BVert c, BVert d)
{
  if (bv_n + 4 > 70 || bt_n + 2 > 96) flush();
  int ia = add_vert(&a), ib = add_vert(&b), ic = add_vert(&c), id = add_vert(&d);
  uint8_t *t = &bt[bt_n * 3];
  t[0] = (uint8_t)ia; t[1] = (uint8_t)ib; t[2] = (uint8_t)ic;
  t[3] = (uint8_t)ia; t[4] = (uint8_t)ic; t[5] = (uint8_t)id;
  bt_n += 2;
}

// ---- Geometry -----------------------------------------------------------------

static void floor_tile(int x, int z, int cx0, int cz0, bool water)
{
  float x0 = x * TILE_SIZE, z0 = z * TILE_SIZE, x1 = x0 + TILE_SIZE, z1 = z0 + TILE_SIZE;
  float u0 = (x - cx0) * TEX_PX, v0 = (z - cz0) * TEX_PX;
  float px = water ? 32.0f : TEX_PX;
  float y = water ? -0.02f : 0.0f;
  float gain = water ? 1.25f : 1.0f;
  if (water) { u0 = (x - cx0) * px; v0 = (z - cz0) * px; }
  quad(mk(x0, y, z1, 0, 1, 0, bake(x0, y, z1, 0, 1, 0, gain), u0, v0 + px),
       mk(x1, y, z1, 0, 1, 0, bake(x1, y, z1, 0, 1, 0, gain), u0 + px, v0 + px),
       mk(x1, y, z0, 0, 1, 0, bake(x1, y, z0, 0, 1, 0, gain), u0 + px, v0),
       mk(x0, y, z0, 0, 1, 0, bake(x0, y, z0, 0, 1, 0, gain), u0, v0));
}

// A box's camera-facing sides (+X and +Z) and its top.
static void block(float x0, float z0, float x1, float z1, float h, float bottom_x, float bottom_z,
                  bool side_x, bool side_z, float cap_gain, float u_org, float v_org)
{
  const float top_dim = h > 2.0f ? 0.5f : 0.85f;
  float vt = 0.0f;
  if (side_x) {
    float vb = (h - bottom_x) * 0.5f * TEX_PX;
    float ua = (z1 - v_org) * 0.5f * TEX_PX, ub = (z0 - v_org) * 0.5f * TEX_PX;
    uint32_t lo_a = bottom_x < 0 ? 0x000000FF : bake(x1, bottom_x, z1, 1, 0, 0, 1.0f);
    uint32_t lo_b = bottom_x < 0 ? 0x000000FF : bake(x1, bottom_x, z0, 1, 0, 0, 1.0f);
    quad(mk(x1, bottom_x, z1, 1, 0, 0, lo_a, ua, vb), mk(x1, bottom_x, z0, 1, 0, 0, lo_b, ub, vb),
         mk(x1, h, z0, 1, 0, 0, bake(x1, h, z0, 1, 0, 0, top_dim), ub, vt),
         mk(x1, h, z1, 1, 0, 0, bake(x1, h, z1, 1, 0, 0, top_dim), ua, vt));
  }
  if (side_z) {
    float vb = (h - bottom_z) * 0.5f * TEX_PX;
    float ua = (x0 - u_org) * 0.5f * TEX_PX, ub = (x1 - u_org) * 0.5f * TEX_PX;
    uint32_t lo_a = bottom_z < 0 ? 0x000000FF : bake(x0, bottom_z, z1, 0, 0, 1, 1.0f);
    uint32_t lo_b = bottom_z < 0 ? 0x000000FF : bake(x1, bottom_z, z1, 0, 0, 1, 1.0f);
    quad(mk(x0, bottom_z, z1, 0, 0, 1, lo_a, ua, vb), mk(x1, bottom_z, z1, 0, 0, 1, lo_b, ub, vb),
         mk(x1, h, z1, 0, 0, 1, bake(x1, h, z1, 0, 0, 1, top_dim), ub, vt),
         mk(x0, h, z1, 0, 0, 1, bake(x0, h, z1, 0, 0, 1, top_dim), ua, vt));
  }
  float ua = (x0 - u_org) * 0.5f * TEX_PX, ub = (x1 - u_org) * 0.5f * TEX_PX;
  float va = (z0 - v_org) * 0.5f * TEX_PX, vb = (z1 - v_org) * 0.5f * TEX_PX;
  uint32_t cap[4];
  const float cx[4] = {x0, x1, x1, x0}, cz[4] = {z1, z1, z0, z0};
  for (int i = 0; i < 4; i++)
    cap[i] = cap_gain <= 0.0f ? 0x06060AFF : bake(cx[i], h, cz[i], 0, 1, 0, cap_gain);
  quad(mk(x0, h, z1, 0, 1, 0, cap[0], ua, vb), mk(x1, h, z1, 0, 1, 0, cap[1], ub, vb),
       mk(x1, h, z0, 0, 1, 0, cap[2], ub, va), mk(x0, h, z0, 0, 1, 0, cap[3], ua, va));
}

static void wall_tile(int x, int z, int cx0, int cz0)
{
  float h = wall_h(x, z);
  float x0 = x * TILE_SIZE, z0 = z * TILE_SIZE;
  float hx = wall_h(x + 1, z), hz = wall_h(x, z + 1);
  bool void_x = level_tile(lv, x + 1, z) == T_VOID, void_z = level_tile(lv, x, z + 1) == T_VOID;
  block(x0, z0, x0 + TILE_SIZE, z0 + TILE_SIZE, h,
        void_x ? -FOUNDATION : hx, void_z ? -FOUNDATION : hz,
        hx < h, hz < h, h > 2.0f ? 0.0f : 0.6f, cx0 * TILE_SIZE, cz0 * TILE_SIZE);
}

static void pillar_tile(int x, int z, int cx0, int cz0)
{
  float x0 = x * TILE_SIZE, z0 = z * TILE_SIZE;
  float uo = cx0 * TILE_SIZE, vo = cz0 * TILE_SIZE;
  // A worn plinth and a column; every third one has snapped off short.
  float h = ((x * 7 + z * 3) % 3 == 0) ? PILLAR_H * 0.55f : PILLAR_H;
  block(x0 + 0.1f, z0 + 0.1f, x0 + 1.9f, z0 + 1.9f, 0.3f, 0, 0, true, true, 0.8f, uo, vo);
  block(x0 + 0.35f, z0 + 0.35f, x0 + 1.65f, z0 + 1.65f, h, 0.3f, 0.3f, true, true, 0.75f, uo, vo);
}

static void add_torch(V3 pos, float yaw, float r, float g, float b, float radius, bool sconce)
{
  if (torch_n >= MAX_TORCHES) return;
  torches[torch_n++] = (Torch){pos, yaw, r, g, b, radius, sconce};
}

static void place_torches(void)
{
  torch_n = 0;
  for (int z = 0; z < MAP_H; z++) {
    for (int x = 0; x < MAP_W; x++) {
      if (wall_h(x, z) < 2.0f) continue;
      int room = level_room_at(lv, level_tile_center(x, z), -2.4f);
      float r = 1.0f, g = 0.60f, b = 0.26f;
      if (room == lv->boss_room) { r = 0.28f; g = 0.95f; b = 0.78f; }      // corpse-light
      else if (room == 3) { r = 0.85f; g = 0.72f; b = 0.55f; }
      if (is_open(x + 1, z) && z % 3 == 1)
        add_torch(v3((x + 1) * TILE_SIZE + 0.28f, 2.05f, (z + 0.5f) * TILE_SIZE), 1.5708f, r, g, b, 9.5f, true);
      else if (is_open(x, z + 1) && x % 3 == 1)
        add_torch(v3((x + 0.5f) * TILE_SIZE, 2.05f, (z + 1) * TILE_SIZE + 0.28f), 0.0f, r, g, b, 9.5f, true);
    }
  }
  // Fill lights: the brine glows faintly, and so does the reliquary's chest.
  float wx = 0, wz = 0;
  int wn = 0;
  for (int z = 0; z < MAP_H; z++)
    for (int x = 0; x < MAP_W; x++)
      if (level_tile(lv, x, z) == T_WATER) { wx += x + 0.5f; wz += z + 0.5f; wn++; }
  if (wn) add_torch(v3(wx / wn * TILE_SIZE, 0.6f, wz / wn * TILE_SIZE), 0, 0.10f, 0.55f, 0.60f, 9.0f, false);
  add_torch(v3(lv->chest_pos.x, 1.2f, lv->chest_pos.z), 0, 0.9f, 0.7f, 0.25f, 5.0f, false);
}

void levelmesh_init(void)
{
  tex[MAT_FLOOR] = sprite_load("rom:/floor.sprite");
  tex[MAT_WALL] = sprite_load("rom:/wall.sprite");
  tex[MAT_WATER] = sprite_load("rom:/water.sprite");
}

void levelmesh_build(const Level *L)
{
  rspq_wait();
  for (int z = 0; z < CHUNKS_Z; z++)
    for (int x = 0; x < CHUNKS_X; x++)
      for (int m = 0; m < MAT_COUNT; m++)
        if (chunk_block[z][x][m]) { rspq_block_free(chunk_block[z][x][m]); chunk_block[z][x][m] = NULL; }
  for (int i = 0; i < vert_alloc_n; i++) free_uncached(vert_allocs[i]);
  vert_alloc_n = 0;
  tri_total = 0;

  lv = L;
  place_torches();

  for (int cz = 0; cz < CHUNKS_Z; cz++) {
    for (int cx = 0; cx < CHUNKS_X; cx++) {
      int x0 = cx * CHUNK, z0 = cz * CHUNK;
      for (int m = 0; m < MAT_COUNT; m++) {
        bool any = false;
        for (int z = z0; z < z0 + CHUNK && !any; z++)
          for (int x = x0; x < x0 + CHUNK && !any; x++) {
            uint8_t t = level_tile(L, x, z);
            any = (m == MAT_FLOOR && (t == T_FLOOR || t == T_DOOR || t == T_PILLAR)) ||
                  (m == MAT_WALL && (t == T_WALL || t == T_PILLAR)) ||
                  (m == MAT_WATER && t == T_WATER);
          }
        if (!any) continue;
        batch_tris = 0;
        rspq_block_begin();
        for (int z = z0; z < z0 + CHUNK; z++) {
          for (int x = x0; x < x0 + CHUNK; x++) {
            uint8_t t = level_tile(L, x, z);
            if (m == MAT_FLOOR && (t == T_FLOOR || t == T_DOOR || t == T_PILLAR)) floor_tile(x, z, x0, z0, false);
            if (m == MAT_WATER && t == T_WATER) floor_tile(x, z, x0, z0, true);
            if (m == MAT_WALL && t == T_WALL) wall_tile(x, z, x0, z0);
            if (m == MAT_WALL && t == T_PILLAR) pillar_tile(x, z, x0, z0);
          }
        }
        flush();
        chunk_block[cz][cx][m] = rspq_block_end();
        chunk_tris[cz][cx][m] = (uint16_t)batch_tris;
        tri_total += batch_tris;
      }
    }
  }
}

void levelmesh_set_focus(V2 f) { focus = f; }

// Is a floor point within (or within `margin` metres of) the camera's view?
bool levelmesh_visible(V2 p, float margin)
{
  V2 d = v2_sub(p, focus);
  float right = (d.x - d.z) * 0.70711f;
  float up = (-d.x - d.z) * 0.70711f;
  return fabsf(right) < 7.2f + margin && up < 6.4f + margin && up > -6.6f - margin;
}

void levelmesh_draw(void)
{
  frame++;
  for (int m = 0; m < MAT_COUNT; m++) {
    bool bound = false;
    for (int cz = 0; cz < CHUNKS_Z; cz++) {
      for (int cx = 0; cx < CHUNKS_X; cx++) {
        if (!chunk_block[cz][cx][m]) continue;
        V2 c = v2((cx + 0.5f) * CHUNK * TILE_SIZE, (cz + 0.5f) * CHUNK * TILE_SIZE);
        // Chunks are 8 m across; tall walls below the screen edge still poke into view.
        V2 d = v2_sub(c, focus);
        float up = (-d.x - d.z) * 0.70711f;
        if (!levelmesh_visible(c, 6.0f) && !(up < 0 && levelmesh_visible(c, 9.0f))) continue;
        if (!bound) {
          rdpq_sprite_upload(TILE0, tex[m], &(rdpq_texparms_t){
            .s.repeats = REPEAT_INFINITE, .t.repeats = REPEAT_INFINITE});
          if (m == MAT_WATER) {
            int ofs = (int)(frame * 6) % (32 * 32);
            t3d_state_set_vertex_fx(T3D_VERTEX_FX_UV_OFFSET, (int16_t)ofs, (int16_t)(ofs / 2 * 2 % (32 * 32)));
          }
          bound = true;
        }
        rspq_block_run(chunk_block[cz][cx][m]);
        gfx_add_tris(chunk_tris[cz][cx][m]);
      }
    }
    if (bound && m == MAT_WATER) t3d_state_set_vertex_fx(T3D_VERTEX_FX_NONE, 0, 0);
  }
}

int levelmesh_torch_count(void) { return torch_n; }
const Torch *levelmesh_torch(int i) { return &torches[i]; }
int levelmesh_tri_total(void) { return tri_total; }
