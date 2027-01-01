#include "levelmesh.h"
#include "sound.h"

#define CHUNK 2                          // tiles per chunk side
#define CHUNKS_X (MAP_W / CHUNK)
#define CHUNKS_Z (MAP_H / CHUNK)
#define WALL_TALL 3.4f
#define WALL_LOW 0.55f                   // knee height; also the top a standing brazier sits on
#define BASE_H 0.5f                      // height of the dressed base course
#define TORCH_H 2.05f
#define BRAZIER_LIGHT_H 1.60f            // braziers are baked from here, however low the bowl stands
#define FOUNDATION 2.5f                  // how far outer wall faces drop into the dark
#define PX 16.0f                         // texels per metre: a 64-texel texture spans two tiles,
                                         // so it is magnified about 2x on screen and filtered smooth
#define PILASTER_D 0.2f
#define LIP 0.2f                         // width of the pale edge on every cap
#define FLOOR_DIM 0.78f                  // paving outside the pools of fire, so fighters stand off it
#define POST_NEAR 1.1f                   // gate piers between the camera and a room
#define WATER_Y -0.1875f                 // the pool lies sunk below the paving (3 model units)
#define FOAM_Y (WATER_Y + 0.0625f)       // one unit proud of the water, so the two never fight

enum { MAT_FLOOR_A = 0, MAT_FLOOR_B, MAT_WALL_A, MAT_WALL_B, MAT_TRIM, MAT_WATER, MAT_SEAL, MAT_WALL_C, MAT_COUNT };
enum { PIL_COLUMN = 0, PIL_BROKEN, PIL_BRAZIER, PIL_SARCOPHAGUS, PIL_STATUE };
enum { TH_CORRIDOR = 0, TH_SLUICE, TH_OSSUARY, TH_RELIQUARY, TH_NAVE, TH_CHANCEL };

// What makes each room its own place.
typedef struct {
  uint8_t floor, wall;
  float tint[3];           // colour cast of the stone
  float torch[3];          // colour of its fires
  uint8_t pillar[2];       // what stands on its pillar tiles, alternating
  int16_t banner;          // mesh hung between its torches, or -1
  uint8_t ledge, clutter;  // meshes for wall tops and wall feet
} Theme;

static const Theme themes[] = {
  [TH_CORRIDOR]  = {MAT_FLOOR_A, MAT_WALL_A, {0.80f, 0.80f, 0.80f}, {1.00f, 0.60f, 0.26f},
                    {PIL_COLUMN, PIL_BROKEN}, -1, MESH_URN, MESH_RUBBLE},
  [TH_SLUICE]    = {MAT_FLOOR_A, MAT_WALL_A, {0.74f, 0.86f, 0.78f}, {1.00f, 0.60f, 0.26f},
                    {PIL_COLUMN, PIL_BROKEN}, -1, MESH_URN, MESH_RUBBLE},
  [TH_OSSUARY]   = {MAT_FLOOR_A, MAT_WALL_B, {0.92f, 0.86f, 0.74f}, {1.00f, 0.62f, 0.28f},
                    {PIL_SARCOPHAGUS, PIL_COLUMN}, -1, MESH_CANDLES, MESH_BONES},
  [TH_RELIQUARY] = {MAT_FLOOR_B, MAT_WALL_A, {1.00f, 0.83f, 0.66f}, {1.00f, 0.68f, 0.30f},
                    {PIL_STATUE, PIL_BRAZIER}, MESH_BANNER_A, MESH_CANDLES, MESH_RUBBLE},
  [TH_NAVE]      = {MAT_FLOOR_A, MAT_WALL_A, {0.68f, 0.80f, 0.94f}, {0.85f, 0.72f, 0.55f},
                    {PIL_BROKEN, PIL_COLUMN}, -1, MESH_URN, MESH_RUBBLE},
  [TH_CHANCEL]   = {MAT_FLOOR_B, MAT_WALL_B, {0.96f, 0.90f, 1.00f}, {0.28f, 0.95f, 0.78f},
                    {PIL_BRAZIER, PIL_BRAZIER}, MESH_BANNER_B, MESH_CANDLES, MESH_BONES},
};

typedef struct {
  int16_t pos[3];
  uint16_t norm;
  uint32_t rgba;
  int16_t uv[2];
} BVert;

// A vertical plane to hang quads on: `t` runs along it from its origin.
// axis 0 faces +X (t runs toward -Z), axis 1 faces +Z (t runs toward +X).
typedef struct {
  int axis;
  float ox, oz;
} Face;

// Floor materials are flat at y = 0 and never overlap one another, so they are
// drawn before everything else with no depth test: they only write depth. They
// keep anti-aliasing, because without it (FLOOR_FAST 2) ragged dark lines show
// where floor meets the flat trim and the pool. A new floor material needs an
// entry here and nothing else.
static const bool MAT_IS_FLOOR[MAT_COUNT] = {[MAT_FLOOR_A] = true, [MAT_FLOOR_B] = true, [MAT_SEAL] = true};

static sprite_t *tex[MAT_COUNT];
static rspq_block_t *chunk_block[CHUNKS_Z][CHUNKS_X][MAT_COUNT];
static uint16_t chunk_tris[CHUNKS_Z][CHUNKS_X][MAT_COUNT];
// The box round everything a chunk emitted, in vertex units, for culling.
static struct { int16_t lo[3], hi[3]; } chunk_box[CHUNKS_Z][CHUNKS_X], *cur_box;
static void *vert_allocs[2600];
static int vert_alloc_n;
static Torch torches[MAX_TORCHES];
static int torch_n;
static LevelProp props[MAX_LEVEL_PROPS];
static int prop_n;
static int tri_total;
static V2 focus;
static uint32_t frame;

static uint8_t theme_map[MAP_H][MAP_W];
static uint8_t torch_face[MAP_H][MAP_W];   // bit 0: torch on the +X face, bit 1: on the +Z face

// Batch under construction.
static BVert bv[70];
static uint8_t bt[3 * 96];
static int bv_n, bt_n, batch_tris;
static int cur_mat;
static const Level *lv;

// ---- Tile queries -------------------------------------------------------------

static uint32_t hash2(int x, int z)
{
  uint32_t h = (uint32_t)x * 374761393u + (uint32_t)z * 668265263u;
  h = (h ^ (h >> 13)) * 1274126177u;
  return h ^ (h >> 16);
}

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

static const Theme *theme_at(int x, int z)
{
  if (x < 0 || z < 0 || x >= MAP_W || z >= MAP_H) return &themes[TH_CORRIDOR];
  return &themes[theme_map[z][x]];
}

static void map_themes(void)
{
  static const uint8_t plain[] = {TH_SLUICE, TH_OSSUARY, TH_NAVE};
  for (int z = 0; z < MAP_H; z++) {
    for (int x = 0; x < MAP_W; x++) {
      int r = level_room_at(lv, level_tile_center(x, z), -2.4f);   // rooms own their walls
      uint8_t th = TH_CORRIDOR;
      if (r == lv->boss_room) th = TH_CHANCEL;
      else if (r == lv->chest_room) th = TH_RELIQUARY;
      else if (r >= 0) th = plain[(r > lv->chest_room ? r - 1 : r) % 3];
      theme_map[z][x] = th;
    }
  }
}

// ---- Baked lighting -------------------------------------------------------------

// The build asks for light at points of one chunk at a time, and most torches
// cannot reach it, so the few that can are listed first. A point outside the
// listed box looks at every torch, so the result never depends on the list.
static uint8_t near_torch[MAX_TORCHES];
static int near_n;
static float near_x0, near_x1 = -1.0f, near_z0, near_z1 = -1.0f;   // empty box: no list yet

// Shared corners are asked for again and again: remember a chunk's answers.
#define LIT_CACHE 256
static struct { float key[6], c[3]; uint32_t chunk; } lit_cache[LIT_CACHE];
static uint32_t lit_chunk;

static void near_torches(float x0, float z0, float x1, float z1)
{
  lit_chunk++;                              // forgets the cached light
  near_x0 = x0; near_x1 = x1; near_z0 = z0; near_z1 = z1;
  near_n = 0;
  for (int i = 0; i < torch_n; i++) {
    const Torch *t = &torches[i];
    float dx = t->pos.x - clampf(t->pos.x, x0, x1), dz = t->pos.z - clampf(t->pos.z, z0, z1);
    if (dx * dx + dz * dz < t->radius * t->radius) near_torch[near_n++] = (uint8_t)i;
  }
}

static void light_at(float x, float y, float z, float nx, float ny, float nz, float c[3])
{
  c[0] = 0.150f; c[1] = 0.190f; c[2] = 0.295f;     // what little light there is with no torch
  if (theme_at(level_tile_of(x), level_tile_of(z)) == &themes[TH_CHANCEL]) {
    c[0] = 0.260f; c[1] = 0.260f; c[2] = 0.350f;   // the chancel's shadow stays readable
  }
  bool near = x >= near_x0 && x <= near_x1 && z >= near_z0 && z <= near_z1;
  int n = near ? near_n : torch_n;
  for (int i = 0; i < n; i++) {
    const Torch *t = &torches[near ? near_torch[i] : i];
    float ly = t->brazier ? BRAZIER_LIGHT_H : t->pos.y;
    float dx = t->pos.x - x, dy = ly - y, dz = t->pos.z - z;
    float d2 = dx * dx + dy * dy + dz * dz;
    if (d2 >= t->radius * t->radius) continue;
    float d = sqrtf(d2);
    float att = 1.0f - d / t->radius;
    att *= att;
    float ndl = d > 0.01f ? (dx * nx + dy * ny + dz * nz) / d : 1.0f;
    if (ndl < 0.3f) ndl = 0.3f;
    float k = att * ndl * 1.6f;
    c[0] += t->r * k; c[1] += t->g * k; c[2] += t->b * k;
  }
}

static void light_cached(float x, float y, float z, float nx, float ny, float nz, float c[3])
{
  const float key[6] = {x, y, z, nx, ny, nz};
  uint32_t bits[6], h = 0;
  memcpy(bits, key, sizeof(bits));
  for (int i = 0; i < 6; i++) h = (h ^ bits[i]) * 2654435761u;
  h >>= 24;                                  // 8 bits: LIT_CACHE entries
  if (lit_cache[h].chunk != lit_chunk || memcmp(lit_cache[h].key, key, sizeof(key)) != 0) {
    memcpy(lit_cache[h].key, key, sizeof(key));
    lit_cache[h].chunk = lit_chunk;
    light_at(x, y, z, nx, ny, nz, lit_cache[h].c);
  }
  memcpy(c, lit_cache[h].c, sizeof(lit_cache[h].c));
}

static uint32_t bake(float x, float y, float z, float nx, float ny, float nz, float gain)
{
  float c[3];
  light_cached(x, y, z, nx, ny, nz, c);
  const float *tint = theme_at(level_tile_of(x - nx * 0.05f), level_tile_of(z - nz * 0.05f))->tint;
  uint32_t out = 0;
  for (int i = 0; i < 3; i++) {
    float v = c[i] * tint[i] * gain * 255.0f;
    out = (out << 8) | (uint32_t)clampi((int)v, 0, 255);
  }
  return (out << 8) | 0xFF;
}

// How much a floor point is shadowed by what stands next to it.
static float floor_ao(float x, float z)
{
  float ao = 1.0f;
  for (int i = 0; i < 4; i++) {
    int tx = level_tile_of(x + ((i & 1) ? 0.05f : -0.05f));
    int tz = level_tile_of(z + ((i & 2) ? 0.05f : -0.05f));
    uint8_t t = level_tile(lv, tx, tz);
    float k = 1.0f;
    if (t == T_WALL) k = wall_h(tx, tz) > 2.0f ? 0.42f : 0.62f;
    else if (t == T_PILLAR) k = 0.50f;
    else if (t == T_VOID) k = 0.35f;
    if (k < ao) ao = k;
  }
  return ao;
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
  for (int i = 0; i < bv_n; i++)
    for (int a = 0; a < 3; a++) {
      if (bv[i].pos[a] < cur_box->lo[a]) cur_box->lo[a] = bv[i].pos[a];
      if (bv[i].pos[a] > cur_box->hi[a]) cur_box->hi[a] = bv[i].pos[a];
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
static void tri(BVert a, BVert b, BVert c)
{
  if (bv_n + 3 > 70 || bt_n + 1 > 96) flush();
  uint8_t *t = &bt[bt_n * 3];
  t[0] = (uint8_t)add_vert(&a); t[1] = (uint8_t)add_vert(&b); t[2] = (uint8_t)add_vert(&c);
  bt_n += 1;
}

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

static float face_px = PX;               // texels per metre for vertical faces being built
static float face_u0 = -1.0f;            // fixed left texel of a face, or -1 to run on

static V3 face_pos(const Face *f, float t, float y)
{
  return f->axis == 0 ? v3(f->ox, y, f->oz - t) : v3(f->ox + t, y, f->oz);
}

// One vertical quad on a face, lit at its four corners. g0/g1 scale the light
// at the bottom and top edge (g < 0 forces black, for edges lost in the dark).
static void face_quad(const Face *f, float t0, float t1, float y0, float y1, float g0, float g1, float v_top)
{
  float nx = f->axis == 0 ? 1.0f : 0.0f, nz = 1.0f - nx;
  const float ts[4] = {t0, t1, t1, t0}, ys[4] = {y0, y0, y1, y1};
  // The texture runs on across neighbouring tiles: odd tiles start half way along it.
  float along = f->axis == 0 ? f->oz : f->ox;
  float u0 = face_u0 >= 0.0f ? face_u0 : fmodf(floorf(along / TILE_SIZE + 0.001f) * TILE_SIZE * face_px, 64.0f);
  BVert v[4];
  for (int i = 0; i < 4; i++) {
    V3 p = face_pos(f, ts[i], ys[i]);
    float g = i < 2 ? g0 : g1;
    uint32_t c = g < 0.0f ? 0x000000FFu : bake(p.x, p.y, p.z, nx, 0, nz, g);
    v[i] = mk(p.x, p.y, p.z, nx, 0, nz, c, u0 + ts[i] * face_px, (v_top - ys[i]) * face_px);
  }
  quad(v[0], v[1], v[2], v[3]);
}

static float sat(float t) { return t < 0 ? 0 : t > 1 ? 1 : t; }

static uint32_t rgb_clamped(float r, float g, float b)
{
  return ((uint32_t)clampi((int)r, 0, 255) << 24) | ((uint32_t)clampi((int)g, 0, 255) << 16) |
         ((uint32_t)clampi((int)b, 0, 255) << 8) | 0xFF;
}

static float brightness(uint32_t c)
{
  return ((c >> 24) + ((c >> 16) & 0xFF) + ((c >> 8) & 0xFF)) / 3.0f;
}

// Baked light with a minimum, so that a cap far from any fire is still stone.
static uint32_t cap_colour(float x, float y, float z, float gain, int least)
{
  // High tops are lit as if at chest height: the torches hang below them.
  uint32_t c = bake(x, fminf(y, 0.9f), z, 0, 1, 0, gain);
  int r = (int)(c >> 24), g = (int)((c >> 16) & 0xFF), b = (int)((c >> 8) & 0xFF);
  if (r < least) r = least;
  if (g < least) g = least;
  if (b < least + least / 8) b = least + least / 8;   // a touch cool, like the shadow
  return ((uint32_t)r << 24) | ((uint32_t)g << 16) | ((uint32_t)b << 8) | 0xFF;
}

// One vertex of a cap's pale edge. It samples a plain part of the trim texture,
// clear of the dark joints.
static BVert lip_vert(float x, float y, float z, float gain, float along, float across)
{
  return mk(x, y, z, 0, 1, 0, cap_colour(x, y, z, gain * 1.45f, 88), along, across);
}

// The top of something, with a pale lip along whichever camera-facing edges
// (+X, +Z) are exposed. The pieces are mitred so no vertex sits mid-edge.
static void cap(float x0, float z0, float x1, float z1, float y, float gain, bool lip_x, bool lip_z)
{
  float xi = lip_x ? x1 - LIP : x1, zi = lip_z ? z1 - LIP : z1;
  const float cx[4] = {x0, xi, xi, x0}, cz[4] = {zi, zi, z0, z0};
  BVert v[4];
  for (int i = 0; i < 4; i++)
    v[i] = mk(cx[i], y, cz[i], 0, 1, 0, cap_colour(cx[i], y, cz[i], gain, 40),
              (cx[i] - x0) * PX, (cz[i] - z0) * PX);
  quad(v[0], v[1], v[2], v[3]);
  float w = (x1 - x0) * PX, d = (z1 - z0) * PX, wi = (xi - x0) * PX, di = (zi - z0) * PX;
  if (lip_x)
    quad(lip_vert(xi, y, zi, gain, di, 9), lip_vert(x1, y, z1, gain, d, 13),
         lip_vert(x1, y, z0, gain, 0, 13), lip_vert(xi, y, z0, gain, 0, 9));
  if (lip_z)
    quad(lip_vert(x0, y, z1, gain, 0, 13), lip_vert(x1, y, z1, gain, w, 13),
         lip_vert(xi, y, zi, gain, wi, 9), lip_vert(x0, y, zi, gain, 0, 9));
}

// One vertex of a lowered wall's top: dressed kerb stone, warm and never lost
// in the dark, since nothing else says where the wall is.
static BVert kerbed_vert(float x, float y, float z, float r, float g, float b, float u, float v)
{
  float k = 0.80f + 0.20f * sat(brightness(bake(x, fminf(y, 0.9f), z, 0, 1, 0, 1.0f)) / 150.0f);
  if (y > 2.0f) k *= 0.62f;                              // a tall wall's head stays in the gloom
  return mk(x, y, z, 0, 1, 0, rgb_clamped(r * k, g * k, b * k), u, v);
}

// The top of a lowered wall or pier: a run of kerb blocks, jointed every two
// metres along `along_z`, with a pale nosing on the edges that face the camera.
// It samples the trim texture between its margins, so the top is not a framed lid.
static void kerb_top(float x0, float z0, float x1, float z1, float y, bool along_z, bool lip_x, bool lip_z)
{
  const float wide = 0.22f;
  float xi = lip_x ? x1 - wide : x1, zi = lip_z ? z1 - wide : z1;
  const float cx[4] = {x0, xi, xi, x0}, cz[4] = {zi, zi, z0, z0};
  BVert v[4];
  for (int i = 0; i < 4; i++) {
    float run = along_z ? (cz[i] - z0) * PX : (cx[i] - x0) * PX;
    float across = along_z ? (cx[i] - x0) * 8.0f : (cz[i] - z0) * 8.0f;
    v[i] = kerbed_vert(cx[i], y, cz[i], 118.0f, 106.0f, 98.0f, run, 7.0f + across);
  }
  quad(v[0], v[1], v[2], v[3]);
  if (lip_x)
    quad(kerbed_vert(xi, y, zi, 255, 236, 204, 9, 9), kerbed_vert(x1, y, z1, 255, 236, 204, 9, 13),
         kerbed_vert(x1, y, z0, 255, 236, 204, 31, 13), kerbed_vert(xi, y, z0, 255, 236, 204, 31, 9));
  if (lip_z)
    quad(kerbed_vert(x0, y, z1, 255, 236, 204, 1, 13), kerbed_vert(x1, y, z1, 255, 236, 204, 31, 13),
         kerbed_vert(xi, y, zi, 255, 236, 204, 31, 9), kerbed_vert(x0, y, zi, 255, 236, 204, 1, 9));
}

// A squared gate pier: dark dressed sides under a kerb-stone head.
static void pier(float x0, float z0, float x1, float z1, float y0, float y1)
{
  Face fx = {0, x1, z1}, fz = {1, x0, z1};
  face_quad(&fx, 0, z1 - z0, y0, y1, 0.6f, 0.95f, y1);
  face_quad(&fz, 0, x1 - x0, y0, y1, 0.6f, 0.95f, y1);
  kerb_top(x0, z0, x1, z1, y1, z1 - z0 > x1 - x0, true, true);
}

// A box's camera-facing sides (+X and +Z) and its top.
static void box(float x0, float z0, float x1, float z1, float y0, float y1, float gain, float top_gain)
{
  Face fx = {0, x1, z1}, fz = {1, x0, z1};
  face_quad(&fx, 0, z1 - z0, y0, y1, gain * 0.7f, gain, y1);
  face_quad(&fz, 0, x1 - x0, y0, y1, gain * 0.7f, gain, y1);
  cap(x0, z0, x1, z1, y1, top_gain, true, true);
}

// The fight rooms have a dressed-stone medallion in the middle of the floor:
// gives the eye a place to rest and marks the centre of the arena.
static bool medallion(int x, int z, float *mx, float *mz, float *hx, float *hz)
{
  int i = level_room_at(lv, level_tile_center(x, z), 0.0f);
  if (i < 0 || i == lv->chest_room) return false;
  const Room *r = &lv->rooms[i];
  int w = r->x1 - r->x0 + 1, d = r->z1 - r->z0 + 1;
  int mw = (w & 1) ? 3 : (i == lv->boss_room ? 4 : 2), md = (d & 1) ? 3 : (i == lv->boss_room ? 4 : 2);
  int tx = r->x0 + (w - mw) / 2, tz = r->z0 + (d - md) / 2;
  *hx = mw * TILE_SIZE * 0.5f; *hz = md * TILE_SIZE * 0.5f;
  *mx = tx * TILE_SIZE + *hx; *mz = tz * TILE_SIZE + *hz;
  return x >= tx && x < tx + mw && z >= tz && z < tz + md;
}

// Slow changes of tone across the paving.
static float floor_tone(float x, float z, int x_tile, int z_tile)
{
  // Keyed on the vertex's own position, so tiles that share it agree.
  return 0.96f + (hash2((int)lroundf(x) / 2, (int)lroundf(z) / 2) & 15) * 0.0055f;
}

// The room whose floor holds this point, edges included, or -1.
static int room_at_point(float x, float z)
{
  for (int i = 0; i < lv->room_count; i++) {
    const Room *r = &lv->rooms[i];
    if (x >= r->x0 * TILE_SIZE - 0.01f && x <= (r->x1 + 1) * TILE_SIZE + 0.01f &&
        z >= r->z0 * TILE_SIZE - 0.01f && z <= (r->z1 + 1) * TILE_SIZE + 0.01f) return i;
  }
  return -1;
}

// Distance from a floor point to the nearest brine within two tiles.
static float brine_dist(float x, float z)
{
  float d = 4.0f;
  int cx = level_tile_of(x), cz = level_tile_of(z);
  for (int tz = cz - 2; tz <= cz + 2; tz++)
    for (int tx = cx - 2; tx <= cx + 2; tx++) {
      if (level_tile(lv, tx, tz) != T_WATER) continue;
      float ex = fmaxf(fmaxf(tx * TILE_SIZE - x, x - (tx + 1) * TILE_SIZE), 0.0f);
      float ez = fmaxf(fmaxf(tz * TILE_SIZE - z, z - (tz + 1) * TILE_SIZE), 0.0f);
      d = fminf(d, sqrtf(ex * ex + ez * ez));
    }
  return d;
}

// Lift a floor colour toward `to` by how near it is to the heart of a pool.
// It only ever brightens, so a torch beside the pool is not put out.
static void pool(float c[3], float d, float core, float radius, const float to[3], float strength)
{
  float w = sat((radius - d) / (radius - core));
  w = w * w * (3.0f - 2.0f * w) * strength;
  for (int i = 0; i < 3; i++)
    if (to[i] > c[i]) c[i] += (to[i] - c[i]) * w;
}

// Each room's paving, composed by hand: a fifth down wherever no fire reaches,
// darker again toward the walls, and one pool where the eye should go. All of
// it is a function of the point alone, so tiles that share a corner agree.
static uint32_t compose_floor(float x, float z, uint32_t baked)
{
  float c[3] = {(float)(baked >> 24), (float)((baked >> 16) & 0xFF), (float)((baked >> 8) & 0xFF)};
  float fire = sat((brightness(baked) - 80.0f) / 90.0f);     // pools keep their light
  float k = FLOOR_DIM + (1.0f - FLOOR_DIM) * fire;
  int i = room_at_point(x, z);
  if (i < 0) return rgb_clamped(c[0] * k, c[1] * k, c[2] * k);
  const Room *r = &lv->rooms[i];
  const Theme *th = theme_at((r->x0 + r->x1) / 2, (r->z0 + r->z1) / 2);
  float hw = (r->x1 - r->x0 + 1) * TILE_SIZE * 0.5f, hd = (r->z1 - r->z0 + 1) * TILE_SIZE * 0.5f;
  float dx = x - r->x0 * TILE_SIZE - hw, dz = z - r->z0 * TILE_SIZE - hd;
  float d = sqrtf(dx * dx + dz * dz);
  float edge = sat((fmaxf(fabsf(dx) / hw, fabsf(dz) / hd) - 0.45f) / 0.55f);
  k *= 1.0f - 0.22f * edge * (1.0f - fire);
  for (int a = 0; a < 3; a++) c[a] *= k;

  if (th == &themes[TH_SLUICE]) {                  // a shaft of pale daylight on the inlay
    static const float pale[3] = {190.0f, 212.0f, 250.0f};
    pool(c, d, 0.9f, 2.8f, pale, 0.75f);
  } else if (th == &themes[TH_OSSUARY]) {          // candlelight gathered on the middle
    static const float candle[3] = {255.0f, 206.0f, 134.0f};
    for (int a = 0; a < 3; a++) c[a] *= 1.0f - 0.16f * sat((d - 2.5f) / 3.0f) * (1.0f - fire);
    pool(c, d, 1.4f, 4.4f, candle, 0.95f);
  } else if (th == &themes[TH_RELIQUARY]) {        // warm umber, and gold round the chest
    float lum = (c[0] + c[1] + c[2]) / 3.0f;       // (blue slate under amber light read olive)
    c[0] += (lum * 1.28f - c[0]) * 0.90f;
    c[1] += (lum * 0.91f - c[1]) * 0.90f;
    c[2] += (lum * 0.72f - c[2]) * 0.90f;
    static const float gold[3] = {255.0f, 222.0f, 140.0f};
    for (int a = 0; a < 3; a++) c[a] *= 0.80f + 0.20f * fire;
    float ex = x - lv->chest_pos.x, ez = z - lv->chest_pos.z;
    pool(c, sqrtf(ex * ex + ez * ez), 1.3f, 3.4f, gold, 1.0f);
  } else if (th == &themes[TH_NAVE]) {             // the pool's edge, cold and pale
    static const float foam_light[3] = {150.0f, 218.0f, 228.0f};
    pool(c, brine_dist(x, z), 0.2f, 2.2f, foam_light, 0.75f);
  }
  return rgb_clamped(c[0], c[1], c[2]);
}

// The chancel's plain paving is dim slate that falls away a little from the
// middle, so that the teal Prior reads against it. The amber inlay spills a
// metre of warmth onto it and each teal brazier lays a broad pool.
static uint32_t arena_colour(float x, float z, uint32_t baked)
{
  const Room *r = &lv->rooms[lv->boss_room];
  float dx = x - (r->x0 + r->x1 + 1) * 0.5f * TILE_SIZE, dz = z - (r->z0 + r->z1 + 1) * 0.5f * TILE_SIZE;
  float lum = brightness(baked) * (1.0f - 0.30f * clampf((sqrtf(dx * dx + dz * dz) - 3.5f), 0.0f, 1.0f));
  // Never darker than a cold slate, or the joints are lost.
  float c[3] = {fmaxf(lum * 0.80f, 76.0f), fmaxf(lum * 0.77f, 96.0f), fmaxf(lum * 0.92f, 124.0f)};
  float mx = 0, mz = 0, hx = 0, hz = 0;
  medallion((r->x0 + r->x1) / 2, (r->z0 + r->z1) / 2, &mx, &mz, &hx, &hz);   // where the inlay lies
  float ox = fmaxf(fabsf(x - mx) - hx, 0.0f), oz = fmaxf(fabsf(z - mz) - hz, 0.0f);
  float spill = clampf(1.0f - sqrtf(ox * ox + oz * oz), 0.0f, 1.0f) * 0.85f;
  static const float warm[3] = {210.0f, 150.0f, 84.0f};
  for (int i = 0; i < 3; i++) c[i] += (warm[i] - c[i]) * spill;
  for (int i = 0; i < torch_n; i++) {
    const Torch *t = &torches[i];
    if (!t->brazier) continue;
    float ex = t->pos.x - x, ez = t->pos.z - z, d2 = ex * ex + ez * ez;
    if (t->g > t->r) {                                   // the Prior's fires: a 3 m pool
      float k = clampf((3.6f - sqrtf(d2)) / 2.4f, 0.0f, 1.0f);
      c[0] += k * 40.0f; c[1] += k * 150.0f; c[2] += k * 118.0f;
    } else if (d2 < 3.6f * 3.6f) {
      float k = 1.0f - sqrtf(d2) / 3.6f;
      c[0] += t->r * k * 170.0f; c[1] += t->g * k * 170.0f; c[2] += t->b * k * 170.0f;
    }
  }
  return rgb_clamped(c[0], c[1], c[2]);
}

// Distance from a point on the brine to the nearest stone. It is the same from
// every tile that shares the point, so fades have no steps along tile edges.
static float shore_dist(int x, int z, float vx, float vz)
{
  float d = 4.0f;
  for (int tz = z - 2; tz <= z + 2; tz++)
    for (int tx = x - 2; tx <= x + 2; tx++) {
      if (level_tile(lv, tx, tz) == T_WATER) continue;
      float ex = fmaxf(fmaxf(tx * TILE_SIZE - vx, vx - (tx + 1) * TILE_SIZE), 0.0f);
      float ez = fmaxf(fmaxf(tz * TILE_SIZE - vz, vz - (tz + 1) * TILE_SIZE), 0.0f);
      d = fminf(d, sqrtf(ex * ex + ez * ez));
    }
  return d;
}

// A point of the brine in tile (x, z): nearly black in a half-metre band inside
// the stone, and open water beyond. The 32-texel texture repeats every two tiles
// across and every four along, so it has to wrap exactly on those boundaries.
static BVert water_vert(int x, int z, float vx, float y, float vz, bool foam)
{
  float u = (x & 1) * 16.0f + (vx - x * TILE_SIZE) * 8.0f;
  float v = (z & 3) * 8.0f + (vz - z * TILE_SIZE) * 4.0f;
  // Flat and dark: whoever wades in it must read against it. Its normals point
  // down so that the hero's glow and spells, added per vertex, do not touch it.
  // Vertex colours are about twice what shows; this is #0c2430 on screen,
  // with slow patches so the repeating streaks do not look ruled.
  float gain = 0.90f + (hash2((int)lroundf(vx) + 5, (int)lroundf(vz) + 9) & 15) * 0.013f;
  uint32_t c = rgb_clamped(25.0f * gain, 73.0f * gain, 98.0f * gain);
  bool band = shore_dist(x, z, vx, vz) < 0.75f;
  if (band) c = 0x0F2A41FFu;                               // #07141f on screen
  if (foam) {
    // Broken pale scum (#b8d8d8): alpha 30 to 105, washed away here and there.
    uint32_t h = hash2((int)lroundf(vx * 2) + 31, (int)lroundf(vz * 2) + 17);
    if ((h & 15) >= 4) {
      float a = (30 + (int)((h >> 4) % 76)) / 255.0f;
      c = rgb_clamped((c >> 24) + (368.0f - (c >> 24)) * a, ((c >> 16) & 0xFF) + (432.0f - ((c >> 16) & 0xFF)) * a,
                      ((c >> 8) & 0xFF) + (432.0f - ((c >> 8) & 0xFF)) * a);
    }
  }
  // Nearby flames lay a warm sheen on the brine.
  float warm = 0.0f;
  for (int i = 0; i < torch_n; i++) {
    const Torch *f = &torches[i];
    if (!(f->has_sconce || f->brazier) || f->r <= f->b) continue;
    float ex = f->pos.x - vx, ez = f->pos.z - vz, d2 = ex * ex + ez * ez;
    if (d2 >= 10.0f * 10.0f) continue;
    float k = 1.0f - sqrtf(d2) / 10.0f;
    warm = fmaxf(warm, k * k);
  }
  warm *= band ? 0.05f : 0.14f;                           // only a trace: no pale wash
  c = rgb_clamped((c >> 24) + warm * 210.0f, ((c >> 16) & 0xFF) + warm * 120.0f, ((c >> 8) & 0xFF) * (1.0f - warm));
  return mk(vx, y, vz, 0, -1, 0, c, u, v);
}

// How far the foam reaches from a point on the shore line.
static float foam_reach(float x, float z)
{
  return 0.16f + (hash2((int)lroundf(x), (int)lroundf(z)) & 7) * 0.046f;
}

// The foam along every stone edge of a water tile, mitred where two edges meet,
// with a small square where only a corner of stone touches it.
static void foam(int x, int z)
{
  static const int8_t side[4][2] = {{-1, 0}, {0, 1}, {1, 0}, {0, -1}};   // counter-clockwise
  float cx = (x + 0.5f) * TILE_SIZE, cz = (z + 0.5f) * TILE_SIZE;
  for (int s = 0; s < 4; s++) {
    int nx = side[s][0], nz = side[s][1];
    int ax = nz, az = -nx;                  // along the edge, so that the quads face up
    if (level_tile(lv, x + nx, z + nz) == T_WATER) continue;
    bool shut0 = level_tile(lv, x - ax, z - az) != T_WATER;
    bool shut1 = level_tile(lv, x + ax, z + az) != T_WATER;
    BVert out[3], in[3];
    for (int i = 0; i < 3; i++) {
      float ox = cx + nx + ax * (i - 1), oz = cz + nz + az * (i - 1);
      float w = foam_reach(ox, oz);
      float slide = i == 0 && shut0 ? w : i == 2 && shut1 ? -w : 0.0f;
      out[i] = water_vert(x, z, ox, FOAM_Y, oz, true);
      in[i] = water_vert(x, z, ox - nx * w + ax * slide, FOAM_Y, oz - nz * w + az * slide, false);
    }
    for (int i = 0; i < 2; i++) quad(out[i], out[i + 1], in[i + 1], in[i]);
  }
  for (int s = 0; s < 4; s++) {
    int nx = side[s][0], nz = side[s][1], mx = side[(s + 1) & 3][0], mz = side[(s + 1) & 3][1];
    if (level_tile(lv, x + nx, z + nz) != T_WATER || level_tile(lv, x + mx, z + mz) != T_WATER) continue;
    if (level_tile(lv, x + nx + mx, z + nz + mz) == T_WATER) continue;
    float ox = cx + nx + mx, oz = cz + nz + mz, w = foam_reach(ox, oz);
    quad(water_vert(x, z, ox, FOAM_Y, oz, true),
         water_vert(x, z, ox - nx * w, FOAM_Y, oz - nz * w, false),
         water_vert(x, z, ox - (nx + mx) * w, FOAM_Y, oz - (nz + mz) * w, false),
         water_vert(x, z, ox - mx * w, FOAM_Y, oz - mz * w, false));
  }
}

// One vertex of the kerb round the brine, one unit proud of the paving. It
// samples the same plain part of the trim texture as a cap's edge, which is
// about half grey, so these colours show near #6c7884.
static BVert kerb_vert(float x, float z, float along, float across)
{
  float k = 0.80f + 0.20f * clampf(brightness(bake(x, 0.0f, z, 0, 1, 0, 1.0f)) / 160.0f, 0.0f, 1.25f);
  return mk(x, 0.0625f, z, 0, 1, 0, rgb_clamped(196.0f * k, 236.0f * k, 255.0f * k), along, across);
}

// The side of the kerb where it drops to the brine: slate (#2a333d on screen).
static void kerb_side(const Face *f, float t0, float t1)
{
  float nx = f->axis == 0 ? 1.0f : 0.0f, nz = 1.0f - nx;
  const float ts[4] = {t0, t1, t1, t0}, ys[4] = {WATER_Y, WATER_Y, 0.0625f, 0.0625f};
  BVert v[4];
  for (int i = 0; i < 4; i++) {
    V3 p = face_pos(f, ts[i], ys[i]);
    v[i] = mk(p.x, p.y, p.z, nx, 0, nz, 0x566A80FFu, ts[i] * PX, i < 2 ? 13.0f : 9.0f);
  }
  quad(v[0], v[1], v[2], v[3]);
}

// The paving's edge round the brine: a stone kerb and its side face. Only the
// two sides that look toward the camera are ever seen.
static void water_lip(int x, int z)
{
  float x0 = x * TILE_SIZE, z0 = z * TILE_SIZE;
  uint8_t west = level_tile(lv, x - 1, z), north = level_tile(lv, x, z - 1);
  bool w = west != T_WATER && west != T_VOID, n = north != T_WATER && north != T_VOID;
  const float wide = 0.25f;
  for (int i = 0; i < 2; i++) {
    if (w) kerb_side(&(Face){0, x0, z0 + TILE_SIZE}, i, i + 1);
    if (n) kerb_side(&(Face){1, x0, z0}, i, i + 1);
  }
  if (w)
    quad(kerb_vert(x0 - wide, z0 + TILE_SIZE, 0, 9), kerb_vert(x0, z0 + TILE_SIZE, 0, 13),
         kerb_vert(x0, z0, TILE_SIZE * PX, 13), kerb_vert(x0 - wide, z0, TILE_SIZE * PX, 9));
  if (n) {
    float a = w ? x0 - wide : x0;              // close the corner where two kerbs meet
    quad(kerb_vert(a, z0, 0, 13), kerb_vert(x0 + TILE_SIZE, z0, TILE_SIZE * PX, 13),
         kerb_vert(x0 + TILE_SIZE, z0 - wide, TILE_SIZE * PX, 9), kerb_vert(a, z0 - wide, 0, 9));
  }
}

// An inlay is laid as designed stonework: a course of long warm stones round its
// edge, a square block at each corner, and a heart of contrasting paving that
// brightens toward the middle. It reuses the floor's metre grid, one quad each.
static void inlay_tile(int x, int z, float mx, float mz, float hx, float hz)
{
  bool chancel = theme_at(x, z) == &themes[TH_CHANCEL];
  // The sluice and the ossuary have a heart of pale dressed stone, so that the
  // light falling on it has something to show on.
  bool pale = theme_at(x, z) == &themes[TH_SLUICE] || theme_at(x, z) == &themes[TH_OSSUARY];
  int heart = theme_at(x, z)->floor == MAT_FLOOR_B || pale ? MAT_TRIM : MAT_FLOOR_B;
  for (int j = 0; j < 2; j++) {
    for (int i = 0; i < 2; i++) {
      // Metres from the inlay's corner to this quad's.
      float qx = x * TILE_SIZE + i - (mx - hx), qz = z * TILE_SIZE + j - (mz - hz);
      bool side_x = qx < 0.5f || qx > 2 * hx - 1.5f, side_z = qz < 0.5f || qz > 2 * hz - 1.5f;
      bool border = side_x || side_z;
      // The chancel's heart carries the drowned-sun seal, 4 m across.
      bool seal = chancel && !border && fabsf(qx + 0.5f - hx) < 2.0f && fabsf(qz + 0.5f - hz) < 2.0f;
      int mat = border ? MAT_TRIM : seal ? MAT_SEAL : heart;
      if (cur_mat != mat) continue;
      // Elsewhere the heart repeats the diamond tile, the first quarter of its texture.
      float from_x = heart == MAT_FLOOR_B ? floorf((qx - 0.5f) * 0.5f) * 2.0f : 0.0f;
      float from_z = heart == MAT_FLOOR_B ? floorf((qz - 0.5f) * 0.5f) * 2.0f : 0.0f;
      static const int8_t corner[4][2] = {{0, 1}, {1, 1}, {1, 0}, {0, 0}};
      BVert v[4];
      for (int k = 0; k < 4; k++) {
        float lx = qx + corner[k][0], lz = qz + corner[k][1];
        float vx = mx - hx + lx, vz = mz - hz + lz;
        float ex = fminf(lx, 2 * hx - lx), ez = fminf(lz, 2 * hz - lz);   // in from the edge
        float g = floor_ao(vx, vz) * floor_tone(vx, vz, x, z);
        float u, t;
        if (side_x && side_z) { u = ex * 32.0f; t = ez * 32.0f; }          // corner block
        else if (side_z) { u = (lx - 1.0f) * PX; t = ez * PX; }
        else if (side_x) { u = (lz - 1.0f) * PX; t = ex * PX; }
        else {
          u = (lx - 1.0f - from_x) * PX; t = (lz - 1.0f - from_z) * PX;
          if (seal) { u = (lx - (hx - 2.0f)) * PX; t = (lz - (hz - 2.0f)) * PX; }
          g *= fminf(ex, ez) < 1.5f ? 0.98f : theme_at(x, z) == &themes[TH_SLUICE] ? 1.08f : pale ? 1.28f : 1.34f;
        }
        if (border) g *= side_x && side_z ? 1.22f : 0.94f;
        uint32_t c = bake(vx, 0, vz, 0, 1, 0, g);
        if (chancel) {                                    // amber, apart from the teal Prior
          float lum = brightness(c);
          c = rgb_clamped(lum * 1.22f, lum * 0.99f, lum * 0.68f);
        } else if (!border) {                             // muted, so grey-teal husks stand off it
          c = rgb_clamped((c >> 24) * 0.84f, ((c >> 16) & 0xFF) * 0.80f, ((c >> 8) & 0xFF) * 0.66f);
        } else {                                          // a warm stone, apart from the slate
          uint32_t cg = ((c >> 16) & 0xFF) * 15 / 16, cb = ((c >> 8) & 0xFF) * 3 / 4;
          c = (c & 0xFF0000FFu) | (cg << 16) | (cb << 8);
        }
        if (!chancel) c = compose_floor(vx, vz, c);
        v[k] = mk(vx, 0, vz, 0, 1, 0, c, u, t);
      }
      quad(v[0], v[1], v[2], v[3]);
    }
  }
}

// The chest stands on a dais of two pale slabs, under its own light.
static bool on_dais(int x, int z)
{
  if (level_room_at(lv, level_tile_center(x, z), 0.0f) != lv->chest_room) return false;
  V2 d = v2_sub(level_tile_center(x, z), lv->chest_pos);
  return fabsf(d.x) < TILE_SIZE && fabsf(d.z) < TILE_SIZE * 0.25f;
}

// Is this one of the two ring tiles nearest the chest?
static bool by_chest(const Room *r, int x, int z)
{
  float own = v2_len(v2_sub(level_tile_center(x, z), lv->chest_pos));
  int nearer = 0;
  for (int tz = r->z0 + 1; tz <= r->z1 - 1; tz++)
    for (int tx = r->x0 + 1; tx <= r->x1 - 1; tx++) {
      if (tx != r->x0 + 1 && tx != r->x1 - 1 && tz != r->z0 + 1 && tz != r->z1 - 1) continue;
      float d = v2_len(v2_sub(level_tile_center(tx, tz), lv->chest_pos));
      if (d < own - 0.01f || (d < own + 0.01f && (tz < z || (tz == z && tx < x)))) nearer++;
    }
  return nearer < 2;
}

static void floor_tile(int x, int z, bool water)
{
  float x0 = x * TILE_SIZE, z0 = z * TILE_SIZE;
  float y = 0.0f;
  // Each texture covers a 2x2 block of tiles. So that the paving does not repeat
  // in an obvious grid, each row of flagstone blocks is slid along by its own
  // amount. Mirroring blocks instead would break the courses where they meet.
  int slide = !water && cur_mat == MAT_FLOOR_A ? (int)(hash2(7, z >> 1) & 63) : 0;
  // The set stone of the reliquary and chancel keeps its diamond for one ring,
  // a tile in from the walls. The rest is one of the three plain quarters of the
  // texture, each tile a shade of its own.
  int qu = x & 1, qv = z & 1;
  float shade = 1.0f;
  if (!water && cur_mat == MAT_FLOOR_B) {
    uint32_t h = hash2(x + 11, z + 23);
    int room = level_room_at(lv, level_tile_center(x, z), 0.0f);
    bool ring = false;
    if (room >= 0) {
      const Room *r = &lv->rooms[room];
      int in_x = x - r->x0 < r->x1 - x ? x - r->x0 : r->x1 - x;
      int in_z = z - r->z0 < r->z1 - z ? z - r->z0 : r->z1 - z;
      ring = (in_x < in_z ? in_x : in_z) == 1 && !(room == lv->chest_room && by_chest(r, x, z));
    }
    int quarter = ring ? 0 : 1 + (int)(h % 3);
    qu = quarter & 1; qv = quarter >> 1;
    shade = 0.96f + ((h >> 8) & 15) * (0.08f / 15.0f);
  }
  BVert g[3][3];
  for (int j = 0; j < 3; j++) {
    for (int i = 0; i < 3; i++) {
      float vx = x0 + i * 1.0f, vz = z0 + j * 1.0f;
      if (water) {
        // Beside stone the middle line moves to half a metre out, to hold the dark band.
        if (i == 1) vx += level_tile(lv, x - 1, z) != T_WATER ? -0.5f : level_tile(lv, x + 1, z) != T_WATER ? 0.5f : 0.0f;
        if (j == 1) vz += level_tile(lv, x, z - 1) != T_WATER ? -0.5f : level_tile(lv, x, z + 1) != T_WATER ? 0.5f : 0.0f;
        g[j][i] = water_vert(x, z, vx, WATER_Y, vz, false);
        continue;
      }
      float u = (qu * 2 + i) * PX + slide, v = (qv * 2 + j) * PX;
      float g_here = floor_ao(vx, vz) * floor_tone(vx, vz, x, z) * shade;
      uint32_t c = bake(vx, y, vz, 0, 1, 0, g_here);
      if (theme_at(x, z) != &themes[TH_CHANCEL]) c = compose_floor(vx, vz, c);
      else if (cur_mat == MAT_FLOOR_B) c = arena_colour(vx, vz, c);
      g[j][i] = mk(vx, y, vz, 0, 1, 0, c, u, v);
    }
  }
  for (int j = 0; j < 2; j++)
    for (int i = 0; i < 2; i++)
      quad(g[j + 1][i], g[j + 1][i + 1], g[j][i + 1], g[j][i]);
  if (water) foam(x, z);
}

// The drop below an outer wall. It falls from the stone into a vertex colour
// that, over the stone texture, comes out close to the clear colour, so the edge
// of the world reads as depth and not as a hole.
static void foundation(const Face *f, float y0, float y1, float g1, float v_top)
{
  float nx = f->axis == 0 ? 1.0f : 0.0f, nz = 1.0f - nx;
  const float ts[4] = {0, 2, 2, 0}, ys[4] = {y0, y0, y1, y1};
  float along = f->axis == 0 ? f->oz : f->ox;
  float u0 = fmodf(floorf(along / TILE_SIZE + 0.001f) * TILE_SIZE * face_px, 64.0f);
  BVert v[4];
  for (int i = 0; i < 4; i++) {
    V3 p = face_pos(f, ts[i], ys[i]);
    uint32_t c = i < 2 ? 0x261E30FFu : bake(p.x, p.y, p.z, nx, 0, nz, g1);
    v[i] = mk(p.x, p.y, p.z, nx, 0, nz, c, u0 + ts[i] * face_px, (v_top - ys[i]) * face_px);
  }
  quad(v[0], v[1], v[2], v[3]);
}

// One visible side of a wall tile.
static void wall_side(const Face *f, float lo, float h, int wall_mat, bool pilaster)
{
  bool tall = h > 2.0f;
  bool niche = wall_mat == MAT_WALL_C;
  bool bones = wall_mat == MAT_WALL_B || niche;
  face_px = bones ? 24.0f : PX;                        // the ossuary wall is finer work
  if (cur_mat == wall_mat) {
    if (lo < 0.0f) {                                     // foundation dropping into the void
      foundation(f, lo, 0, 0.45f, h);
      lo = 0.0f;
    }
    face_u0 = niche ? 8.0f : -1.0f;                      // the niche sits mid panel
    for (int i = 0; i < 2; i++) {
      float t0 = i, t1 = i + 1;
      if (tall) {
        // Skulls fade into shadow at the foot and head, so they do not fight the actors.
        face_quad(f, t0, t1, BASE_H, TORCH_H, bones ? 0.60f : 0.95f, 1.0f, h);
        face_quad(f, t0, t1, TORCH_H, h, 1.0f, 0.38f, h);
      } else if (lo < h) {
        // Dark below the kerb stone, so the lowered wall reads as an edge.
        face_quad(f, t0, t1, lo, h, lo < 0.01f ? 0.45f : 0.55f, bones ? 0.65f : 0.72f, h);
      }
    }
    face_u0 = -1.0f;
  }
  if (cur_mat == MAT_TRIM && tall) {
    for (int i = 0; i < 2; i++)                          // base course
      if (lo < BASE_H) face_quad(f, i, i + 1, lo, BASE_H, lo < 0.01f ? 0.55f : 0.8f, 0.9f, BASE_H);
    if (pilaster) {
      // A shallow buttress that carries the torch: its front and the one side we can see.
      Face front = *f, side;
      if (f->axis == 0) { front.ox += PILASTER_D; side = (Face){1, f->ox, f->oz - 0.6f}; }
      else { front.oz += PILASTER_D; side = (Face){0, f->ox + 1.4f, f->oz + PILASTER_D}; }
      const float rows[4] = {0.0f, BASE_H, TORCH_H, h};
      const float gains[4] = {0.6f, 1.0f, 1.1f, 0.4f};
      for (int r = 0; r < 3; r++) {
        face_quad(&front, 0.6f, 1.4f, rows[r], rows[r + 1], gains[r], gains[r + 1], h);
        face_quad(&side, 0, PILASTER_D, rows[r], rows[r + 1], gains[r] * 0.8f, gains[r + 1] * 0.8f, h);
      }
    }
  }
  face_px = PX;
}

// A door on a room's +X or +Z side stands between the camera and that room, so
// its piers stay short; on the far side they rise and frame the doorway.
static float post_h(int dx, int dz)
{
  bool near = level_room_at(lv, level_tile_center(dx - 1, dz), 0.0f) >= 0 ||
              level_room_at(lv, level_tile_center(dx, dz - 1), 0.0f) >= 0;
  return near ? POST_NEAR : 2.0f;
}

// About every third panel of a tall skull wall is plain ashlar round a niche.
// The phase keeps clear of torches (1) and banners (0).
static int panel_mat(int wall_mat, float h, int along)
{
  return wall_mat == MAT_WALL_B && h > 2.0f && along % 3 == 2 ? MAT_WALL_C : wall_mat;
}

static void wall_tile(int x, int z)
{
  float h = wall_h(x, z);
  float x0 = x * TILE_SIZE, z0 = z * TILE_SIZE, x1 = x0 + TILE_SIZE, z1 = z0 + TILE_SIZE;
  float hx = wall_h(x + 1, z), hz = wall_h(x, z + 1);
  bool void_x = level_tile(lv, x + 1, z) == T_VOID, void_z = level_tile(lv, x, z + 1) == T_VOID;
  int wall_mat = theme_at(x, z)->wall;
  if (hx < h) wall_side(&(Face){0, x1, z1}, void_x ? -FOUNDATION : hx, h, panel_mat(wall_mat, h, z), torch_face[z][x] & 1);
  if (hz < h) wall_side(&(Face){1, x0, z1}, void_z ? -FOUNDATION : hz, h, panel_mat(wall_mat, h, x), torch_face[z][x] & 2);
  if (cur_mat != MAT_TRIM) return;
  kerb_top(x0, z0, x1, z1, h, wall_h(x, z - 1) > 0.0f || wall_h(x, z + 1) > 0.0f, hx < h, hz < h);

  // Gate posts: where a low wall meets a doorway it rises into a squared pier.
  if (h < 2.0f) {
    if (level_tile(lv, x + 1, z) == T_DOOR) pier(x1 - 0.55f, z0 + 0.25f, x1, z1 - 0.25f, h, post_h(x + 1, z));
    if (level_tile(lv, x - 1, z) == T_DOOR) pier(x0, z0 + 0.25f, x0 + 0.55f, z1 - 0.25f, h, post_h(x - 1, z));
    if (level_tile(lv, x, z + 1) == T_DOOR) pier(x0 + 0.25f, z1 - 0.55f, x1 - 0.25f, z1, h, post_h(x, z + 1));
    if (level_tile(lv, x, z - 1) == T_DOOR) pier(x0 + 0.25f, z0, x1 - 0.25f, z0 + 0.55f, h, post_h(x, z - 1));
  }
}

static int pillar_kind(int x, int z)
{
  return theme_at(x, z)->pillar[(x + z) & 1];
}

// An eight-sided drum, of which only the four camera-facing sides are built.
// `top_y` gives the height of the top rim at each of the eight corners. The top
// is a broken or dressed face, never darker than `cap_least`.
static void drum(float cx, float cz, float r, float y0, const float top_y[8], float gain, float cap_gain, int cap_least)
{
  BVert lo[5], hi[5];
  for (int i = 0; i < 5; i++) {
    int k = (i + 7) % 8;                                 // corners at -45, 0, 45, 90, 135 degrees
    float a = (i - 1) * 0.785398f;
    float nx = fm_cosf(a), nz = fm_sinf(a);
    float px = cx + nx * r, pz = cz + nz * r, ty = top_y[k];
    float u = -(i - 1) * 0.785398f * r * PX;
    lo[i] = mk(px, y0, pz, nx, 0, nz, bake(px, y0, pz, nx, 0, nz, gain * 0.6f), u, (ty - y0) * PX);
    hi[i] = mk(px, ty, pz, nx, 0, nz, bake(px, ty, pz, nx, 0, nz, gain), u, 0);
  }
  for (int i = 0; i < 4; i++) quad(lo[i + 1], lo[i], hi[i], hi[i + 1]);
  BVert rim[8];
  for (int k = 0; k < 8; k++) {
    float a = k * 0.785398f;                             // corner k sits at k * 45 degrees
    float px = cx + fm_cosf(a) * r, pz = cz + fm_sinf(a) * r;
    // The texture's middle, clear of its joints, which drew a cross on the top.
    rim[k] = mk(px, top_y[k], pz, 0, 1, 0, cap_colour(px, top_y[k], pz, cap_gain, cap_least),
                16.0f + fm_cosf(a) * r * 12.0f, 16.0f + fm_sinf(a) * r * 12.0f);
  }
  for (int k = 1; k < 7; k++) tri(rim[0], rim[k + 1], rim[k]);
}

// Is this pillar tile behind the middle of its room, as the camera sees it?
static bool far_side(int x, int z)
{
  int i = level_room_at(lv, level_tile_center(x, z), 0.0f);
  if (i < 0) return false;
  const Room *r = &lv->rooms[i];
  return 2 * (x + z) + 2 < r->x0 + r->x1 + r->z0 + r->z1 + 2;
}

static void pillar_tile(int x, int z)
{
  if (cur_mat != MAT_TRIM) return;
  float x0 = x * TILE_SIZE, z0 = z * TILE_SIZE, cx = x0 + 1.0f, cz = z0 + 1.0f;
  float top[8];
  switch (pillar_kind(x, z)) {
    // Nothing in front of a room's middle stands higher than a fighter's waist:
    // from this camera anything taller hides whoever is behind it. Only the far
    // columns keep their shafts.
    case PIL_COLUMN:
    case PIL_BROKEN: {
      // Every stump stands on a round plinth. Behind the middle of its room a
      // column is a broken shaft; in front of it, where it would hide the
      // fight, only a knee-high stump is left.
      for (int k = 0; k < 8; k++) top[k] = 0.20f;
      drum(cx, cz, 0.74f, 0.0f, top, 0.9f, 0.9f, 56);
      bool tall = far_side(x, z);
      float base = tall ? 1.50f : pillar_kind(x, z) == PIL_COLUMN ? 0.62f : 0.54f;
      float jag = tall ? 0.34f : pillar_kind(x, z) == PIL_COLUMN ? 0.05f : 0.20f;
      for (int k = 0; k < 8; k++)
        top[k] = base + jag * fm_sinf(k * 0.785398f + (hash2(x, z) & 7)) +
                 (tall ? jag * 0.5f * ((hash2(x * 8 + k, z) & 7) / 7.0f - 0.5f) : 0.0f);
      drum(cx, cz, tall ? 0.46f : 0.50f, 0.20f, top, tall ? 0.90f : 0.85f, 1.45f, tall ? 172 : 104);
      break;
    }
    case PIL_BRAZIER:
      box(x0 + 0.45f, z0 + 0.45f, x0 + 1.55f, z0 + 1.55f, 0, 0.12f, 1.05f, 1.0f);
      break;
    case PIL_STATUE:
      box(x0 + 0.20f, z0 + 0.20f, x0 + 1.80f, z0 + 1.80f, 0, 0.22f, 1.0f, 0.9f);
      break;
    default:   // the sarcophagus is a model on a low slab
      box(x0 + 0.10f, z0 + 0.10f, x0 + 1.90f, z0 + 1.90f, 0, 0.14f, 1.0f, 0.9f);
      break;
  }
}

// ---- Torches and furniture ---------------------------------------------------------

static void add_torch(V3 pos, float yaw, const float c[3], float radius, bool sconce, bool brazier)
{
  if (torch_n >= MAX_TORCHES) return;
  torches[torch_n++] = (Torch){pos, yaw, c[0], c[1], c[2], radius, sconce, brazier};
}

static void add_prop(int mesh, V3 pos, float yaw, float scale)
{
  if (prop_n >= MAX_LEVEL_PROPS) return;
  props[prop_n++] = (LevelProp){pos, yaw, scale, (uint8_t)mesh, 0};
}

// Standing braziers on the chancel's knee-high camera-side walls, one opposite
// each pillar. A wall top is solid ground, so nothing can walk through them.
static const float BRAZIER_WARM[3] = {1.00f, 0.54f, 0.18f};

static bool wall_brazier(int x, int z)
{
  const Room *r = &lv->rooms[lv->boss_room];
  if (level_tile(lv, x, z) != T_WALL) return false;
  return (x == r->x1 + 1 && (z == r->z0 + 2 || z == r->z1 - 2)) ||
         (z == r->z1 + 1 && (x == r->x0 + 2 || x == r->x1 - 2));
}

static void place_torches(void)
{
  torch_n = 0;
  memset(torch_face, 0, sizeof(torch_face));
  for (int z = 0; z < MAP_H; z++) {
    for (int x = 0; x < MAP_W; x++) {
      uint8_t t = level_tile(lv, x, z);
      const Theme *th = theme_at(x, z);
      if (t == T_PILLAR && pillar_kind(x, z) == PIL_BRAZIER) {
        float reach = th == &themes[TH_CHANCEL] ? 10.5f : 9.0f;
        add_torch(v3((x + 0.5f) * TILE_SIZE, 0.95f, (z + 0.5f) * TILE_SIZE), 0, th->torch, reach, false, true);
        continue;
      }
      if (wall_brazier(x, z)) {
        add_torch(v3((x + 0.5f) * TILE_SIZE, 1.30f, (z + 0.5f) * TILE_SIZE), 0, BRAZIER_WARM, 9.0f, false, true);
        continue;
      }
      if (t == T_PILLAR && pillar_kind(x, z) == PIL_SARCOPHAGUS) {   // its candles light the floor round it
        add_torch(v3((x + 0.5f) * TILE_SIZE, 1.0f, (z + 0.5f) * TILE_SIZE), 0,
                  (const float[3]){0.85f, 0.52f, 0.22f}, 4.6f, false, false);
        continue;
      }
      if (wall_h(x, z) < 2.0f) continue;
      float out = PILASTER_D + 0.30f;
      if (is_open(x + 1, z) && z % 3 == 1) {
        torch_face[z][x] |= 1;
        add_torch(v3((x + 1) * TILE_SIZE + out, TORCH_H, (z + 0.5f) * TILE_SIZE), 1.5708f, th->torch, 9.5f, true, false);
      } else if (is_open(x, z + 1) && x % 3 == 1) {
        torch_face[z][x] |= 2;
        add_torch(v3((x + 0.5f) * TILE_SIZE, TORCH_H, (z + 1) * TILE_SIZE + out), 0.0f, th->torch, 9.5f, true, false);
      }
    }
  }
  // Fill lights: the brine glows faintly, and so does the reliquary's chest.
  float wx = 0, wz = 0;
  int wn = 0;
  for (int z = 0; z < MAP_H; z++)
    for (int x = 0; x < MAP_W; x++)
      if (level_tile(lv, x, z) == T_WATER) { wx += x + 0.5f; wz += z + 0.5f; wn++; }
  if (wn) add_torch(v3(wx / wn * TILE_SIZE, 0.6f, wz / wn * TILE_SIZE), 0, (const float[3]){0.10f, 0.55f, 0.60f}, 9.0f, false, false);
  add_torch(v3(lv->chest_pos.x, 1.2f, lv->chest_pos.z), 0, (const float[3]){1.0f, 0.78f, 0.30f}, 6.0f, false, false);
  // Cold light falls through the broken vaults onto the middle of each room,
  // so the floor where the fighting happens is never left to the hero's glow.
  static const float moon[3] = {0.34f, 0.50f, 0.78f};
  for (int i = 0; i < lv->room_count; i++) {
    const Room *r = &lv->rooms[i];
    float w = (r->x1 - r->x0 + 1) * TILE_SIZE, d = (r->z1 - r->z0 + 1) * TILE_SIZE;
    float cx = (r->x0 + r->x1 + 1) * 0.5f * TILE_SIZE, cz = (r->z0 + r->z1 + 1) * 0.5f * TILE_SIZE;
    if (i == lv->boss_room) {                            // a warm glow on the arena floor, ringed by teal fire
      add_torch(v3(cx, 3.6f, cz), 0, (const float[3]){0.92f, 0.62f, 0.22f}, 11.5f, false, false);
      continue;
    }
    // What falls into the middle is each room's own: daylight into the sluice,
    // candle glow in the ossuary, a dim ember in the reliquary.
    const Theme *th = theme_at((r->x0 + r->x1) / 2, (r->z0 + r->z1) / 2);
    const float *fall = moon;
    static const float daylight[3] = {0.46f, 0.56f, 0.76f}, tallow[3] = {0.52f, 0.36f, 0.28f},
                       ember[3] = {0.42f, 0.28f, 0.24f};
    if (th == &themes[TH_SLUICE]) fall = daylight;
    else if (th == &themes[TH_OSSUARY]) fall = tallow;
    else if (th == &themes[TH_RELIQUARY]) fall = ember;
    int n = fmaxf(w, d) > 15.0f ? 2 : 1;
    for (int k = 0; k < n; k++) {
      float t = n == 1 ? 0.0f : (k == 0 ? -0.22f : 0.22f);
      float px = cx + (w >= d ? t * w : 0.0f), pz = cz + (w >= d ? 0.0f : t * d);
      add_torch(v3(px, 3.6f, pz), 0, fall, fminf(w, d) * 0.5f + 3.2f, false, false);
    }
  }
}

static void place_props(void)
{
  prop_n = 0;
  for (int z = 0; z < MAP_H; z++) {
    for (int x = 0; x < MAP_W; x++) {
      uint8_t t = level_tile(lv, x, z);
      const Theme *th = theme_at(x, z);
      uint32_t h = hash2(x * 3 + 1, z * 5 + 2);
      float cx = (x + 0.5f) * TILE_SIZE, cz = (z + 0.5f) * TILE_SIZE;
      float jx = ((h >> 8) & 15) / 15.0f - 0.5f, jz = ((h >> 12) & 15) / 15.0f - 0.5f;
      float spin = ((h >> 16) & 63) * 0.1f;

      if (t == T_PILLAR) {
        switch (pillar_kind(x, z)) {
          case PIL_BRAZIER: add_prop(MESH_BRAZIER, v3(cx, -0.10f, cz), spin, 1.0f); break;
          case PIL_STATUE: add_prop(MESH_STATUE, v3(cx, 0.22f, cz), 0.785f, 1.0f); break;
          case PIL_SARCOPHAGUS: {
            add_prop(MESH_SARCOPHAGUS, v3(cx, 0.14f, cz), (h & 1) ? 0.0f : 1.5708f, 0.84f);
            // Candles left burning at the foot of the lid.
            add_prop(MESH_CANDLES, v3(cx + ((h & 1) ? 0.12f : 0.62f), 0.52f, cz + ((h & 1) ? 0.62f : 0.12f)),
                     spin, 0.9f);
            break;
          }
          default: break;
        }
      } else if (t == T_WALL && wall_brazier(x, z)) {
        add_prop(MESH_BRAZIER, v3(cx, WALL_LOW - 0.30f, cz), spin, 1.0f);
      } else if (t == T_WALL) {
        float wh = wall_h(x, z);
        if (wh > 2.0f && th->banner >= 0) {
          // Banners hang on the bays between torches.
          if (is_open(x + 1, z) && z % 3 == 0)
            add_prop(th->banner, v3((x + 1) * TILE_SIZE + 0.02f, 1.0f, cz), 1.5708f, 1.0f);
          else if (is_open(x, z + 1) && x % 3 == 0)
            add_prop(th->banner, v3(cx, 1.0f, (z + 1) * TILE_SIZE + 0.02f), 0.0f, 1.0f);
        } else if (wh > 0.0f && wh < 2.0f && h % 5 == 0 && theme_map[z][x] != TH_CORRIDOR) {
          add_prop(th->ledge, v3(cx + jx * 0.6f, wh, cz + jz * 0.6f), spin, 1.0f);
        }
      } else if ((t == T_FLOOR) && h % 6 == 0) {
        // Debris gathers at the foot of the back walls, where nobody walks it flat.
        bool wall_x = wall_h(x - 1, z) > 2.0f, wall_z = wall_h(x, z - 1) > 2.0f;
        if (wall_x || wall_z)
          add_prop(th->clutter, v3(wall_x ? x * TILE_SIZE + 0.42f : cx + jx, 0.0f,
                                   wall_z ? z * TILE_SIZE + 0.42f : cz + jz), spin, 1.0f);
      }
    }
  }
  for (int i = 0; i < prop_n; i++) {                     // furniture takes the light of where it stands
    float c[3];
    light_at(props[i].pos.x + 0.3f, props[i].pos.y + 0.8f, props[i].pos.z + 0.3f, 0, 1, 0, c);
    float lum = (c[0] + c[1] + c[2]) / 3.0f;
    props[i].shade = (uint8_t)clampi((int)((1.0f - lum * 1.5f) * 215.0f), 0, 215);
  }
}

// ---- Entry points -------------------------------------------------------------------

void levelmesh_init(void)
{
  tex[MAT_FLOOR_A] = sprite_load("rom:/floor_a.sprite");
  tex[MAT_FLOOR_B] = sprite_load("rom:/floor_b.sprite");
  tex[MAT_WALL_A] = sprite_load("rom:/wall_a.sprite");
  tex[MAT_WALL_B] = sprite_load("rom:/wall_b.sprite");
  tex[MAT_TRIM] = sprite_load("rom:/trim.sprite");
  tex[MAT_WATER] = sprite_load("rom:/water.sprite");
  tex[MAT_SEAL] = sprite_load("rom:/seal.sprite");
  tex[MAT_WALL_C] = sprite_load("rom:/wall_c.sprite");
}

static void build_tile(int x, int z)
{
  uint8_t t = level_tile(lv, x, z);
  switch (t) {
    case T_FLOOR:
    case T_PILLAR: {
      float mx, mz, hx, hz;
      if (medallion(x, z, &mx, &mz, &hx, &hz)) inlay_tile(x, z, mx, mz, hx, hz);
      else if (on_dais(x, z)) { if (cur_mat == MAT_TRIM) floor_tile(x, z, false); }
      else if (cur_mat == theme_at(x, z)->floor) floor_tile(x, z, false);
      if (t == T_PILLAR) pillar_tile(x, z);
      break;
    }
    case T_DOOR:
      if (cur_mat == MAT_TRIM) floor_tile(x, z, false);  // a worn threshold slab
      break;
    case T_WATER:
      if (cur_mat == MAT_WATER) floor_tile(x, z, true);
      if (cur_mat == MAT_TRIM) water_lip(x, z);
      break;
    case T_WALL:
      wall_tile(x, z);
      break;
    default:
      break;
  }
}

// The materials a tile can emit, as a bit each. It may name more than the tile
// draws (an empty block is thrown away) but never fewer: keep it with build_tile.
static unsigned tile_mats(int x, int z)
{
  const Theme *th = theme_at(x, z);
  float mx, mz, hx, hz;
  switch (level_tile(lv, x, z)) {
    case T_FLOOR:
    case T_PILLAR: {
      unsigned m = level_tile(lv, x, z) == T_PILLAR ? 1u << MAT_TRIM : 0u;
      if (!medallion(x, z, &mx, &mz, &hx, &hz)) return m | 1u << (on_dais(x, z) ? MAT_TRIM : th->floor);
      m |= 1u << MAT_TRIM | 1u << (th->floor == MAT_FLOOR_B ? MAT_TRIM : MAT_FLOOR_B);
      return th == &themes[TH_CHANCEL] ? m | 1u << MAT_SEAL : m;
    }
    case T_DOOR: return 1u << MAT_TRIM;
    case T_WATER: return 1u << MAT_WATER | 1u << MAT_TRIM;
    case T_WALL: return 1u << MAT_TRIM | 1u << th->wall | (th->wall == MAT_WALL_B ? 1u << MAT_WALL_C : 0u);
    default: return 0u;
  }
}

void levelmesh_build(const Level *L)
{
  uint64_t started = get_ticks();
  rspq_wait();
  for (int z = 0; z < CHUNKS_Z; z++)
    for (int x = 0; x < CHUNKS_X; x++)
      for (int m = 0; m < MAT_COUNT; m++)
        if (chunk_block[z][x][m]) { rspq_block_free(chunk_block[z][x][m]); chunk_block[z][x][m] = NULL; }
  for (int i = 0; i < vert_alloc_n; i++) free_uncached(vert_allocs[i]);
  vert_alloc_n = 0;
  tri_total = 0;

  // The build takes most of a second: feed the audio mixer as it goes (never
  // inside a block that is being recorded) so the music does not drop out.
  lv = L;
  sound_pump();
  map_themes();
  place_torches();
  place_props();
  sound_pump();

  for (int cz = 0; cz < CHUNKS_Z; cz++) {
    for (int cx = 0; cx < CHUNKS_X; cx++) {
      cur_box = &chunk_box[cz][cx];
      for (int a = 0; a < 3; a++) { cur_box->lo[a] = INT16_MAX; cur_box->hi[a] = INT16_MIN; }
      unsigned mats = 0;
      for (int z = cz * CHUNK; z < (cz + 1) * CHUNK; z++)
        for (int x = cx * CHUNK; x < (cx + 1) * CHUNK; x++)
          mats |= tile_mats(x, z);
      if (!mats) continue;
      float span = CHUNK * TILE_SIZE;
      near_torches(cx * span - 0.5f, cz * span - 0.5f, (cx + 1) * span + 0.5f, (cz + 1) * span + 0.5f);
      for (cur_mat = 0; cur_mat < MAT_COUNT; cur_mat++) {
        if (!(mats & 1u << cur_mat)) continue;
        batch_tris = 0;
        rspq_block_begin();
        for (int z = cz * CHUNK; z < (cz + 1) * CHUNK; z++)
          for (int x = cx * CHUNK; x < (cx + 1) * CHUNK; x++)
            build_tile(x, z);
        flush();
        rspq_block_t *block = rspq_block_end();
        sound_pump();
        if (batch_tris == 0) { rspq_block_free(block); continue; }
        chunk_block[cz][cx][cur_mat] = block;
        chunk_tris[cz][cx][cur_mat] = (uint16_t)batch_tris;
        tri_total += batch_tris;
      }
    }
  }
  near_x1 = near_z1 = -1.0f; near_x0 = near_z0 = 0.0f;   // the torches change with the level
  debugf("BUILD level_ms=%.0f tris=%d torches=%d\n", TICKS_TO_US(get_ticks() - started) / 1000.0,
         tri_total, torch_n);
}

void levelmesh_set_focus(V2 f) { focus = f; }

// Is a floor point within (or within `margin` metres of) the camera's view?
bool levelmesh_visible(V2 p, float margin)
{
  V2 d = v2_sub(p, focus);
  float right = (d.x - d.z) * 0.70711f;
  float up = (-d.x - d.z) * 0.70711f;
  return fabsf(right) < 6.0f + margin && up < 6.6f + margin && up > -5.4f - margin;
}

void levelmesh_draw(void)
{
  static uint8_t seen[CHUNKS_X * CHUNKS_Z][2];
  int seen_n = 0;
  frame++;
  for (int cz = 0; cz < CHUNKS_Z; cz++) {
    for (int cx = 0; cx < CHUNKS_X; cx++) {
      V2 c = v2((cx + 0.5f) * CHUNK * TILE_SIZE, (cz + 0.5f) * CHUNK * TILE_SIZE);
      // A generous circle first, then the chunk's real box (tall walls and all)
      // against the camera's frustum.
      if (!levelmesh_visible(c, 9.0f) || chunk_box[cz][cx].lo[0] > chunk_box[cz][cx].hi[0]) continue;
      if (!gfx_box_visible(chunk_box[cz][cx].lo, chunk_box[cz][cx].hi)) continue;
      // Insertion sort by cx + cz, largest first: the eye sits at +x,+z.
      int at = seen_n++;
      for (; at > 0 && seen[at - 1][0] + seen[at - 1][1] < cx + cz; at--) {
        seen[at][0] = seen[at - 1][0];
        seen[at][1] = seen[at - 1][1];
      }
      seen[at][0] = (uint8_t)cx;
      seen[at][1] = (uint8_t)cz;
    }
  }
  // Two rounds: the floor materials, then everything that stands on or below them.
  for (int k = 0; k < 2 * MAT_COUNT; k++) {
    int m = k % MAT_COUNT;
    if (FLOOR_FAST && k == 0) {
      rdpq_mode_zbuf(false, true);
      if (FLOOR_FAST == 2) rdpq_mode_antialias(AA_NONE);
    }
    if (FLOOR_FAST && k == MAT_COUNT) {
      rdpq_mode_zbuf(true, true);
      rdpq_mode_antialias(AA_STANDARD);
    }
    if (MAT_IS_FLOOR[m] != (k < MAT_COUNT)) continue;
    bool bound = false;
    // Nearest first, so the depth test rejects what they hide.
    for (int i = 0; i < seen_n; i++) {
      int cx = seen[i][0], cz = seen[i][1];
      if (!chunk_block[cz][cx][m]) continue;
      if (!bound) {
        rdpq_sync_pipe();
        rdpq_sprite_upload(TILE0, tex[m], &(rdpq_texparms_t){
          .s.repeats = REPEAT_INFINITE, .t.repeats = REPEAT_INFINITE});
        if (m == MAT_WATER) {
          int ofs = (int)(frame * 4) % (32 * 32);
          t3d_state_set_vertex_fx(T3D_VERTEX_FX_UV_OFFSET, (int16_t)ofs, (int16_t)(ofs / 2 * 2 % (32 * 32)));
        }
        bound = true;
      }
      rspq_block_run(chunk_block[cz][cx][m]);
      gfx_add_tris(chunk_tris[cz][cx][m]);
    }
    if (bound && m == MAT_WATER) t3d_state_set_vertex_fx(T3D_VERTEX_FX_NONE, 0, 0);
  }
}

int levelmesh_torch_count(void) { return torch_n; }
const Torch *levelmesh_torch(int i) { return &torches[i]; }
int levelmesh_prop_count(void) { return prop_n; }
const LevelProp *levelmesh_prop(int i) { return &props[i]; }
int levelmesh_tri_total(void) { return tri_total; }
