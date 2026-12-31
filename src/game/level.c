#include "level.h"

// Door lookup: index+1 of the Door covering each tile, 0 for none. Kept
// outside Level so Level stays a plain value type that can be memcpy'd.
static uint8_t door_at[MAP_H][MAP_W];

static void carve(Level *L, int x0, int z0, int x1, int z1, uint8_t t)
{
  for (int z = z0; z <= z1; z++)
    for (int x = x0; x <= x1; x++)
      L->tile[z][x] = t;
}

static int add_room(Level *L, int x0, int z0, int x1, int z1, RoomKind kind,
                    int waves, const char *name)
{
  Room *r = &L->rooms[L->room_count];
  *r = (Room){.x0 = (uint8_t)x0, .z0 = (uint8_t)z0, .x1 = (uint8_t)x1, .z1 = (uint8_t)z1,
              .kind = (uint8_t)kind, .state = ROOM_IDLE, .wave = 0,
              .waves = (uint8_t)waves, .name = name};
  carve(L, x0, z0, x1, z1, T_FLOOR);
  return L->room_count++;
}

static void add_door(Level *L, int x0, int z0, int x1, int z1, int room)
{
  Door *d = &L->doors[L->door_count];
  *d = (Door){.x0 = (uint8_t)x0, .z0 = (uint8_t)z0, .x1 = (uint8_t)x1, .z1 = (uint8_t)z1,
              .room = (uint8_t)room, .closed = 0};
  carve(L, x0, z0, x1, z1, T_DOOR);
  L->door_count++;
  for (int z = z0; z <= z1; z++)
    for (int x = x0; x <= x1; x++)
      door_at[z][x] = (uint8_t)L->door_count;
}

// The vertical-slice dungeon: five rooms climbing north-west from the sluice
// gate to the Prior's chancel, with an optional reliquary off the ossuary.
//
//            [E chancel]
//                 |
//            [D nave]----[B ossuary]----[C reliquary, north of B]
//                              |
//                         [A sluice]  <- start
void level_build(Level *L)
{
  memset(L, 0, sizeof(*L));
  memset(door_at, 0, sizeof(door_at));

  int a = add_room(L, 27, 30, 33, 36, ROOM_FIGHT, 3, "The Sluice");
  int b = add_room(L, 26, 18, 35, 25, ROOM_FIGHT, 4, "Ossuary Hall");
  int c = add_room(L, 28, 9, 33, 13, ROOM_TREASURE, 3, "The Reliquary");
  int d = add_room(L, 11, 17, 21, 26, ROOM_FIGHT, 5, "The Flooded Nave");
  int e = add_room(L, 10, 2, 21, 12, ROOM_BOSS, 1, "Prior's Chancel");

  // Corridors (two tiles wide) and the gates at either end.
  add_door(L, 30, 29, 31, 29, a);
  carve(L, 30, 27, 31, 28, T_FLOOR);
  add_door(L, 30, 26, 31, 26, b);

  add_door(L, 25, 21, 25, 22, b);
  carve(L, 23, 21, 24, 22, T_FLOOR);
  add_door(L, 22, 21, 22, 22, d);

  add_door(L, 30, 17, 31, 17, b);
  carve(L, 30, 15, 31, 16, T_FLOOR);
  add_door(L, 30, 14, 31, 14, c);

  add_door(L, 15, 16, 16, 16, d);
  carve(L, 15, 14, 16, 15, T_FLOOR);
  add_door(L, 15, 13, 16, 13, e);

  // Obstacles and dressing.
  static const uint8_t pillars[][2] = {
    {28, 20}, {33, 20}, {28, 23}, {33, 23},   // ossuary
    {13, 19}, {19, 19}, {13, 24}, {19, 24},   // nave
    {12, 4},  {19, 4},  {12, 10}, {19, 10},   // chancel
  };
  for (int i = 0; i < COUNT_OF(pillars); i++)
    L->tile[pillars[i][1]][pillars[i][0]] = T_PILLAR;
  carve(L, 14, 20, 18, 23, T_WATER);

  // Wrap everything walkable in walls.
  for (int z = 0; z < MAP_H; z++) {
    for (int x = 0; x < MAP_W; x++) {
      if (L->tile[z][x] != T_VOID) continue;
      bool near = false;
      for (int dz = -1; dz <= 1 && !near; dz++) {
        for (int dx = -1; dx <= 1; dx++) {
          int nx = x + dx, nz = z + dz;
          if (nx < 0 || nz < 0 || nx >= MAP_W || nz >= MAP_H) continue;
          uint8_t t = L->tile[nz][nx];
          if (t != T_VOID && t != T_WALL) { near = true; break; }
        }
      }
      if (near) L->tile[z][x] = T_WALL;
    }
  }

  L->player_start = v2(31.0f * TILE_SIZE, 35.5f * TILE_SIZE);
  L->chest_pos = v2(31.0f * TILE_SIZE, 10.5f * TILE_SIZE);
  L->chest_room = c;
  L->boss_room = e;
}

uint8_t level_tile(const Level *L, int tx, int tz)
{
  if (tx < 0 || tz < 0 || tx >= MAP_W || tz >= MAP_H) return T_VOID;
  return L->tile[tz][tx];
}

bool level_solid(const Level *L, int tx, int tz)
{
  if (tx < 0 || tz < 0 || tx >= MAP_W || tz >= MAP_H) return true;
  switch (L->tile[tz][tx]) {
    case T_FLOOR:
    case T_WATER:
      return false;
    case T_DOOR: {
      int di = door_at[tz][tx];
      return di ? L->doors[di - 1].closed != 0 : false;
    }
    default:
      return true;
  }
}

bool level_solid_at(const Level *L, V2 p)
{
  return level_solid(L, level_tile_of(p.x), level_tile_of(p.z));
}

bool level_resolve_circle(const Level *L, V2 *pos, float radius)
{
  bool hit = false;
  for (int iter = 0; iter < 2; iter++) {
    int tx0 = level_tile_of(pos->x - radius), tx1 = level_tile_of(pos->x + radius);
    int tz0 = level_tile_of(pos->z - radius), tz1 = level_tile_of(pos->z + radius);
    for (int tz = tz0; tz <= tz1; tz++) {
      for (int tx = tx0; tx <= tx1; tx++) {
        if (!level_solid(L, tx, tz)) continue;
        float minx = tx * TILE_SIZE, maxx = minx + TILE_SIZE;
        float minz = tz * TILE_SIZE, maxz = minz + TILE_SIZE;
        float cx = clampf(pos->x, minx, maxx);
        float cz = clampf(pos->z, minz, maxz);
        float dx = pos->x - cx, dz = pos->z - cz;
        float d2 = dx * dx + dz * dz;
        if (d2 >= radius * radius) continue;
        hit = true;
        if (d2 > 1e-8f) {
          float d = sqrtf(d2);
          float push = (radius - d) / d;
          pos->x += dx * push;
          pos->z += dz * push;
        } else {
          // Centre is inside the tile: leave through the nearest open edge.
          float best = 1e9f;
          V2 out = *pos;
          if (!level_solid(L, tx - 1, tz) && pos->x - minx < best) {
            best = pos->x - minx; out = v2(minx - radius, pos->z);
          }
          if (!level_solid(L, tx + 1, tz) && maxx - pos->x < best) {
            best = maxx - pos->x; out = v2(maxx + radius, pos->z);
          }
          if (!level_solid(L, tx, tz - 1) && pos->z - minz < best) {
            best = pos->z - minz; out = v2(pos->x, minz - radius);
          }
          if (!level_solid(L, tx, tz + 1) && maxz - pos->z < best) {
            best = maxz - pos->z; out = v2(pos->x, maxz + radius);
          }
          *pos = out;
        }
      }
    }
  }
  return hit;
}

bool level_los(const Level *L, V2 a, V2 b)
{
  V2 d = v2_sub(b, a);
  float len = v2_len(d);
  int steps = (int)(len / 0.4f) + 1;
  for (int i = 0; i <= steps; i++) {
    V2 p = v2_add(a, v2_scale(d, (float)i / (float)steps));
    if (level_solid_at(L, p)) return false;
  }
  return true;
}

int level_room_at(const Level *L, V2 p, float inset)
{
  for (int i = 0; i < L->room_count; i++) {
    const Room *r = &L->rooms[i];
    if (p.x >= r->x0 * TILE_SIZE + inset && p.x <= (r->x1 + 1) * TILE_SIZE - inset &&
        p.z >= r->z0 * TILE_SIZE + inset && p.z <= (r->z1 + 1) * TILE_SIZE - inset)
      return i;
  }
  return -1;
}

void level_set_room_doors(Level *L, int room, bool closed)
{
  for (int i = 0; i < L->door_count; i++)
    if (L->doors[i].room == room) L->doors[i].closed = closed ? 1 : 0;
}

void level_flow(const Level *L, int tx, int tz, bool ignore_doors,
                uint8_t dist[MAP_H][MAP_W])
{
  static uint16_t queue[MAP_W * MAP_H];
  memset(dist, FLOW_UNREACHABLE, MAP_W * MAP_H);
  if (tx < 0 || tz < 0 || tx >= MAP_W || tz >= MAP_H) return;
  int head = 0, tail = 0;
  dist[tz][tx] = 0;
  queue[tail++] = (uint16_t)(tz * MAP_W + tx);
  static const int8_t nb[4][2] = {{1, 0}, {-1, 0}, {0, 1}, {0, -1}};
  while (head < tail) {
    int cur = queue[head++];
    int cx = cur % MAP_W, cz = cur / MAP_W;
    int nd = dist[cz][cx] + 1;
    if (nd >= FLOW_UNREACHABLE) continue;
    for (int i = 0; i < 4; i++) {
      int nx = cx + nb[i][0], nz = cz + nb[i][1];
      if (nx < 0 || nz < 0 || nx >= MAP_W || nz >= MAP_H) continue;
      if (dist[nz][nx] != FLOW_UNREACHABLE) continue;
      uint8_t t = L->tile[nz][nx];
      bool open = (t == T_FLOOR || t == T_WATER) ||
                  (t == T_DOOR && (ignore_doors || !level_solid(L, nx, nz)));
      if (!open) continue;
      dist[nz][nx] = (uint8_t)nd;
      queue[tail++] = (uint16_t)(nz * MAP_W + nx);
    }
  }
}

V2 level_flow_dir(const Level *L, const uint8_t dist[MAP_H][MAP_W], V2 p)
{
  int tx = level_tile_of(p.x), tz = level_tile_of(p.z);
  if (tx < 0 || tz < 0 || tx >= MAP_W || tz >= MAP_H) return v2(0, 0);
  int here = dist[tz][tx];
  if (here == 0 || here == FLOW_UNREACHABLE) return v2(0, 0);
  int best = here, bx = tx, bz = tz;
  for (int dz = -1; dz <= 1; dz++) {
    for (int dx = -1; dx <= 1; dx++) {
      if (!dx && !dz) continue;
      int nx = tx + dx, nz = tz + dz;
      if (nx < 0 || nz < 0 || nx >= MAP_W || nz >= MAP_H) continue;
      int d = dist[nz][nx];
      if (d == FLOW_UNREACHABLE) continue;
      // Diagonal steps must not cut a solid corner.
      if (dx && dz && (level_solid(L, tx + dx, tz) || level_solid(L, tx, tz + dz))) continue;
      // Prefer the straighter of two equally good steps for steadier paths.
      if (d < best || (d == best && (bx != tx || bz != tz) && !(dx && dz) && (bx != tx && bz != tz))) {
        best = d; bx = nx; bz = nz;
      }
    }
  }
  if (bx == tx && bz == tz) return v2(0, 0);
  return v2_norm_or(v2_sub(level_tile_center(bx, bz), p), v2(0, 0));
}
