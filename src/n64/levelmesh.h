// Turns the logic layer's tile map into the crypt you see: floors, cut-away
// walls with pilasters, columns, torches and furniture, with torchlight and
// contact shadows baked into vertex colours.
#ifndef LEVELMESH_H
#define LEVELMESH_H

#include "gfx.h"
#include "game/level.h"

#define MAX_TORCHES 80
#define MAX_LEVEL_PROPS 160

typedef struct {
  V3 pos;          // flame position, metres
  float yaw;       // which way the sconce faces
  float r, g, b;   // light colour
  float radius;
  bool has_sconce; // a wall torch
  bool brazier;    // a standing fire bowl; neither flag = invisible fill light
} Torch;

// A piece of furniture: a model the scene draws, with no collision of its own.
typedef struct {
  V3 pos;
  float yaw, scale;
  uint8_t mesh;
  uint8_t shade;   // 0 = fully lit ... 255 = black; from the baked light where it stands
} LevelProp;

void levelmesh_init(void);                 // load textures (once)
void levelmesh_build(const Level *L);      // (re)build geometry for a level
void levelmesh_set_focus(V2 focus);        // where the camera looks; drives culling
void levelmesh_draw(void);                 // called by gfx_render_world

int levelmesh_torch_count(void);
const Torch *levelmesh_torch(int i);
int levelmesh_prop_count(void);
const LevelProp *levelmesh_prop(int i);
// Height of the wall on a tile (0 for open floor); used to place gates.
float levelmesh_wall_height(const Level *L, int tx, int tz);
bool levelmesh_visible(V2 p, float margin);
int levelmesh_tri_total(void);

#endif
