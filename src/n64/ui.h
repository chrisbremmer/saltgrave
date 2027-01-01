// Full-screen menus: title, the opening card, inventory, death and victory.
#ifndef UI_H
#define UI_H

#include "gfx.h"
#include "input.h"
#include "game/world.h"

typedef enum { TITLE_STAY = 0, TITLE_CONTINUE, TITLE_NEW } TitleChoice;

void ui_init(void);                                   // load icons (once)

// Title. The dungeon drifts past behind it: aim the camera at ui_title_focus.
void ui_title_open(const Profile *saved);             // NULL when there is no save
TitleChoice ui_title_update(const MenuInput *m);
V3 ui_title_focus(const Level *L, float time);
void ui_title_draw(float time, bool can_save);

// Opening card for a new character, drawn on a blank screen.
void ui_intro_draw(int frames);

// Inventory. The simulation is paused while it is open.
void ui_inventory_open(void);
void ui_inventory_show_equipped(int slot);            // move the cursor to a worn item (0..2)
// Returns false once the player closes it. `changed` is set if gear changed.
bool ui_inventory_update(World *w, const MenuInput *m, bool *changed);
void ui_inventory_draw(const World *w);

// End-of-run screens, drawn over the frozen scene. `frames` counts from entry.
// Input is ignored for this many frames, and no button is offered before then.
#define END_SCREEN_LOCK 90
void ui_death_draw(const World *w, int frames);
void ui_victory_draw(const World *w, int frames);

#endif
