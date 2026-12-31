// Tile-based dungeon layout: rooms, corridors, doors, collision and paths.
#ifndef LEVEL_H
#define LEVEL_H

#include "g_base.h"

#define MAP_W 40
#define MAP_H 40
#define TILE_SIZE 2.0f      // metres per tile
#define MAX_ROOMS 8
#define MAX_DOORS 12
#define FLOW_UNREACHABLE 255

typedef enum {
  T_VOID = 0,   // outside the dungeon, never visible
  T_FLOOR,
  T_WATER,      // floor variant: ankle-deep brine, visual only
  T_WALL,
  T_PILLAR,     // free-standing obstacle inside a room
  T_DOOR,       // gate tile; solid while its Door is closed
} TileType;

typedef enum {
  ROOM_FIGHT = 0,
  ROOM_TREASURE,   // fight, then a chest unlocks
  ROOM_BOSS,
} RoomKind;

typedef enum {
  ROOM_IDLE = 0,   // not entered yet
  ROOM_ACTIVE,     // doors locked, encounter running
  ROOM_CLEARED,
} RoomState;

typedef struct {
  uint8_t x0, z0, x1, z1;   // interior rectangle in tiles, inclusive
  uint8_t kind;             // RoomKind
  uint8_t state;            // RoomState
  uint8_t wave;             // next wave to spawn
  uint8_t waves;            // total waves
  const char *name;
} Room;

typedef struct {
  uint8_t x0, z0, x1, z1;   // tile rectangle, inclusive
  uint8_t room;             // room this gate locks
  uint8_t closed;
} Door;

typedef struct {
  uint8_t tile[MAP_H][MAP_W];
  Room rooms[MAX_ROOMS];
  int room_count;
  Door doors[MAX_DOORS];
  int door_count;
  V2 player_start;
  V2 chest_pos;             // in the treasure room
  int chest_room;
  int boss_room;
} Level;

void level_build(Level *L);

static inline int level_tile_of(float w) { return (int)floorf(w / TILE_SIZE); }
static inline V2 level_tile_center(int tx, int tz) {
  return v2((tx + 0.5f) * TILE_SIZE, (tz + 0.5f) * TILE_SIZE);
}

uint8_t level_tile(const Level *L, int tx, int tz);
bool level_solid(const Level *L, int tx, int tz);
bool level_solid_at(const Level *L, V2 p);

// Push a circle out of solid tiles. Returns true if it was touching any.
bool level_resolve_circle(const Level *L, V2 *pos, float radius);

// True if the straight segment a-b crosses no solid tile.
bool level_los(const Level *L, V2 a, V2 b);

// Room whose interior contains p (shrunk by `inset` metres), or -1.
int level_room_at(const Level *L, V2 p, float inset);

void level_set_room_doors(Level *L, int room, bool closed);

// Breadth-first distance (in tile steps) from (tx,tz) to every reachable tile.
// Closed doors block the search unless ignore_doors is set.
void level_flow(const Level *L, int tx, int tz, bool ignore_doors,
                uint8_t dist[MAP_H][MAP_W]);

// Direction to walk from p to descend the flow field (unit vector, or zero
// when already at the goal or unreachable).
V2 level_flow_dir(const Level *L, const uint8_t dist[MAP_H][MAP_W], V2 p);

#endif
