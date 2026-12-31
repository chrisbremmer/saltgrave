// Turns the logic layer's tile map into renderable geometry: floors, cut-away
// walls, pillars and wall torches, with torchlight baked into vertex colours.
#ifndef LEVELMESH_H
#define LEVELMESH_H

#include "gfx.h"
#include "game/level.h"

#define MAX_TORCHES 72

typedef struct {
  V3 pos;          // flame position, metres
  float yaw;       // which way the sconce faces
  float r, g, b;   // light colour
  float radius;
  bool has_sconce; // false for invisible fill lights (glowing water, the chest)
} Torch;

void levelmesh_init(void);                 // load textures (once)
void levelmesh_build(const Level *L);      // (re)build geometry for a level
void levelmesh_set_focus(V2 focus);        // where the camera looks; drives culling
void levelmesh_draw(void);                 // called by gfx_render_world

int levelmesh_torch_count(void);
const Torch *levelmesh_torch(int i);
// Height of the wall on a tile (0 for open floor); used to place gates.
float levelmesh_wall_height(const Level *L, int tx, int tz);
bool levelmesh_visible(V2 p, float margin);
int levelmesh_tri_total(void);

#endif
