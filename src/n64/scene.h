// Draws the simulation: poses every character from its logic state, and adds
// props, pickups, projectiles, telegraphs, shadows and lights to the frame.
#ifndef SCENE_H
#define SCENE_H

#include "gfx.h"
#include "game/world.h"

void scene_reset(const World *w);              // new run: rebuild level, reset animation state
void scene_tick(const World *w);               // once per simulation tick
void scene_draw(const World *w, float time);   // submit this frame's draws
int scene_foes_drawn(void);                    // enemy bodies the last scene_draw put in view

color_t scene_rarity_color(int rarity);
// Where an enemy's health bar / a floating label should sit.
V3 scene_enemy_head(const Enemy *e);
V2 scene_enemy_at(const World *w, const Enemy *e);   // where it is drawn: a corpse slides off the hero

#endif
