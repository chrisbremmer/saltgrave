// Combat effects: everything that makes an event in the simulation visible
// for a moment - slashes, sparks, damage numbers, shockwaves, camera shake.
#ifndef FX_H
#define FX_H

#include "gfx.h"
#include "game/world.h"

void fx_reset(void);                                // new run
void fx_event(const World *w, const Event *e);      // feed every simulation event
void fx_tick(const World *w);                       // once per simulation tick

// Submit meshes and lights. Call after scene_draw (the hero's light must be
// added first) and before gfx_render_world.
void fx_draw_world(void);
// Particles, damage numbers and the screen flash. Call after gfx_render_world,
// before the HUD.
void fx_draw_2d(bool play);   // play: also the screen flashes and floating numbers

// Camera offset for this tick's screen shake, in metres.
V3 fx_shake(void);

#endif
