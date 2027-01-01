// In-game overlay: health and Ember, ability slots, the boss bar, banners,
// enemy health, loot labels and prompts. Everything stays inside a title-safe
// margin so nothing is lost to a television's overscan.
#ifndef HUD_H
#define HUD_H

#include "gfx.h"
#include "game/world.h"

#define SAFE_X 24                         // horizontal title-safe margin
#define SAFE_Y 16                         // vertical title-safe margin
#define SAFE_R (SCREEN_W - SAFE_X)
#define SAFE_B (SCREEN_H - SAFE_Y)

void hud_init(void);                                 // load icons (once)
void hud_reset(const World *w);                      // new run
void hud_event(const World *w, const Event *e);      // feed every simulation event
void hud_tick(const World *w);                       // once per simulation tick
void hud_draw(const World *w);                       // after fx_draw_2d
// Where the "Saving" note (right aligned on SAFE_R) goes during play: under the
// depth label, or under a banner that has taken the top right.
float hud_notice_y(void);
// Centre and top edge of an enemy's health bar on screen; false when its body is
// off the screen and no bar is drawn. Damage numbers can stand over this.
bool hud_enemy_bar_pos(const Enemy *e, float *sx, float *sy);

// Shared 2D helpers for the menu screens.
int hud_text_width(int font, const char *text);      // pixels
int hud_rarity_style(int rarity);                    // text style for a rarity tier
// A dark translucent panel with a thin border.
void hud_panel(float x0, float y0, float x1, float y1, color_t border);
// The same frame at opacity `a`, for a panel that fades in.
void hud_panel_faded(float x0, float y0, float x1, float y1, color_t border, float a);

#endif
