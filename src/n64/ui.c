// Full-screen menus.
//
// Text is kept to a few large lines per screen: this is read from a sofa on a
// television, not from a monitor at arm's length.
#include <libdragon.h>
#include "ui.h"
#include "hud.h"
#include "scene.h"
#include "sound.h"

#define CX (SCREEN_W / 2)

static sprite_t *slot_icon[SLOT_COUNT];

static const color_t SHADE = {6, 5, 9, 215};
static const color_t RULE = {150, 84, 36, 255};

void ui_init(void)
{
  slot_icon[SLOT_WEAPON] = sprite_load("rom:/icon_weapon.sprite");
  slot_icon[SLOT_ARMOR] = sprite_load("rom:/icon_armor.sprite");
  slot_icon[SLOT_CHARM] = sprite_load("rom:/icon_charm.sprite");
}

// Word-wrapped text; returns the height it used.
static int paragraph(int font, int style, float x, float y, int width, const char *text)
{
  rdpq_set_mode_standard();
  return gfx_text_box(font, style, x, y, width, text) * gfx_font_height(font);
}

static void clock_text(char *buf, size_t size, uint32_t ticks)
{
  uint32_t s = ticks / TICK_HZ;
  snprintf(buf, size, "%lu:%02lu", (unsigned long)(s / 60), (unsigned long)(s % 60));
}

// ---- Title ----------------------------------------------------------------------

#define TITLE_ROOM_SECONDS 11.0f

static bool title_has_save, title_confirm;
static int title_level, title_depth;
static int title_cursor;

void ui_title_open(const Profile *saved)
{
  title_has_save = saved != NULL;
  title_confirm = false;
  title_cursor = 0;
  if (saved) {
    title_level = saved->level;
    title_depth = saved->depth + 1;
  }
}

TitleChoice ui_title_update(const MenuInput *m)
{
  if (title_confirm) {
    if (m->ok) { sound_play(SFX_UI_OK); return TITLE_NEW; }
    if (m->back) { sound_play(SFX_UI_MOVE); title_confirm = false; }
    return TITLE_STAY;
  }
  if (title_has_save && (m->up || m->down)) {
    title_cursor ^= 1;
    sound_play(SFX_UI_MOVE);
  }
  if (m->ok || m->start) {
    sound_play(SFX_UI_OK);
    if (!title_has_save) return TITLE_NEW;
    if (title_cursor == 0) return TITLE_CONTINUE;
    title_confirm = true;
  }
  return TITLE_STAY;
}

V3 ui_title_focus(const Level *L, float time)
{
  // Linger in each room in turn, drifting on a slow figure of eight.
  const Room *r = &L->rooms[(int)(time / TITLE_ROOM_SECONDS) % maxi(1, L->room_count)];
  float cx = (r->x0 + r->x1 + 1) * 0.5f * TILE_SIZE, cz = (r->z0 + r->z1 + 1) * 0.5f * TILE_SIZE;
  float rx = (r->x1 - r->x0) * 0.3f * TILE_SIZE, rz = (r->z1 - r->z0) * 0.3f * TILE_SIZE;
  return v3(cx + fm_sinf(time * 0.21f) * rx, 0.9f, cz + fm_sinf(time * 0.42f) * rz);
}

static void menu_item(float y, bool selected, const char *text)
{
  if (selected) {
    float half = hud_text_width(FONT_BIG, text) * 0.5f;
    gfx_rect(CX - half - 14, y + 5, CX - half - 8, y + 11, gfx_style_color(ST_EMBER));
    gfx_rect(CX + half + 8, y + 5, CX + half + 14, y + 11, gfx_style_color(ST_EMBER));
  }
  gfx_text(FONT_BIG, selected ? ST_GOLD : ST_GREY, AL_CENTER, CX, y, "%s", text);
}

void ui_title_draw(float time, bool can_save)
{
  // Dip to black around each cut between rooms.
  float in_room = fmodf(time, TITLE_ROOM_SECONDS);
  float edge = fminf(in_room, TITLE_ROOM_SECONDS - in_room);
  int veil = 90 + (int)(165 * clampf(1.0f - edge / 0.8f, 0.0f, 1.0f));
  gfx_rect(0, 0, SCREEN_W, SCREEN_H, RGBA32(4, 3, 7, veil));

  gfx_text(FONT_TITLE, ST_EMBER, AL_CENTER, CX, 30, "SALTGRAVE");
  gfx_rect(CX - 96, 68, CX + 96, 69, RULE);
  gfx_text(FONT_SMALL, ST_GREY, AL_CENTER, CX, 74, "A descent in salt and ember");

  if (title_confirm) {
    hud_panel(40, 100, 280, 166, RULE);
    gfx_text(FONT_BIG, ST_WHITE, AL_CENTER, CX, 108, "Begin again?");
    gfx_text(FONT_SMALL, ST_RED, AL_CENTER, CX, 130, "The saved Ashwarden will be lost");
    gfx_text(FONT_SMALL, ST_GOLD, AL_CENTER, CX, 148, "A  Yes        B  No");
  } else if (title_has_save) {
    menu_item(104, title_cursor == 0, "Continue");
    gfx_text(FONT_SMALL, title_cursor == 0 ? ST_WHITE : ST_DIM, AL_CENTER, CX, 123,
             "Level %d    Depth %d", title_level, title_depth);
    menu_item(142, title_cursor == 1, "New Game");
  } else {
    menu_item(116, true, "New Game");
  }

  if (!can_save)
    gfx_text(FONT_SMALL, ST_RED, AL_CENTER, CX, 176, "No save memory - progress will not be kept");
  gfx_text(FONT_SMALL, ST_GREY, AL_CENTER, CX, 194, "%s", input_mapping_brief(0));
  gfx_text(FONT_SMALL, ST_GREY, AL_CENTER, CX, 206, "%s", input_mapping_brief(1));
}

// ---- Opening card ---------------------------------------------------------------

void ui_intro_draw(int frames)
{
  const float x = 36;
  const int width = SCREEN_W - 2 * 36;
  gfx_text(FONT_BIG, ST_EMBER, AL_LEFT, x, 24, "The Saltgrave");
  gfx_rect(x, 45, x + width, 46, RULE);
  float y = 54;
  y += paragraph(FONT_BIG, ST_WHITE, x, y, width,
                 "The sea took the abbey in one night. Its monks did not drown. "
                 "They wait below, salted and hollow.") + 10;
  if (frames > 45)
    paragraph(FONT_BIG, ST_GOLD, x, y, width, "You are an Ashwarden. Carry the fire down.");
  if (frames > 75)
    gfx_text(FONT_SMALL, (frames / 16) & 1 ? ST_GREY : ST_WHITE, AL_RIGHT, SAFE_R, SAFE_B - 12, "A  Descend");
}

// ---- Inventory ------------------------------------------------------------------

#define CELL 24
#define CELL_PITCH 26
#define GRID_X SAFE_X
#define EQUIP_Y 42
#define BAG_Y 74
#define BAG_COLS 4
#define BAG_ROWS (BAG_SLOTS / BAG_COLS)
#define PANEL_X 136

static int inv_row, inv_col;       // row 0 is the equipped gear, rows 1.. the bag
static int inv_armed;              // bag slot waiting for a second C-left, or -1
static int inv_frames;

void ui_inventory_open(void)
{
  inv_row = 1;
  inv_col = 0;
  inv_armed = -1;
  inv_frames = 0;
  sound_play(SFX_UI_OK);
}

void ui_inventory_show_equipped(int slot)
{
  inv_row = 0;
  inv_col = clampi(slot, 0, EQUIP_SLOTS - 1);
}

static const Item *selected_item(const World *w, bool *equipped)
{
  *equipped = inv_row == 0;
  return inv_row == 0 ? &w->player.equip[inv_col] : &w->player.bag[(inv_row - 1) * BAG_COLS + inv_col];
}

bool ui_inventory_update(World *w, const MenuInput *m, bool *changed)
{
  inv_frames++;
  if (m->back || m->start) {
    sound_play(SFX_UI_MOVE);
    return false;
  }

  int row = inv_row, col = inv_col;
  if (m->up) row = (row + BAG_ROWS) % (BAG_ROWS + 1);
  if (m->down) row = (row + 1) % (BAG_ROWS + 1);
  int cols = row == 0 ? EQUIP_SLOTS : BAG_COLS;
  if (m->left) col = (col + cols - 1) % cols;
  if (m->right) col = (col + 1) % cols;
  col = mini(col, cols - 1);
  if (row != inv_row || col != inv_col) {
    inv_row = row;
    inv_col = col;
    inv_armed = -1;
    sound_play(SFX_UI_MOVE);
  }

  int bag = inv_row > 0 ? (inv_row - 1) * BAG_COLS + inv_col : -1;
  bool filled = bag >= 0 && !item_empty(&w->player.bag[bag]);
  if (m->ok) {
    if (filled && world_equip(w, bag)) {
      *changed = true;
      inv_armed = -1;
      sound_play(SFX_PICKUP);
    } else {
      sound_play(SFX_DENIED);
    }
  }
  if (m->discard) {
    if (!filled) {
      sound_play(SFX_DENIED);
    } else if (inv_armed == bag) {
      if (world_discard(w, bag)) *changed = true;
      inv_armed = -1;
      sound_play(SFX_WALLHIT);
    } else {
      inv_armed = bag;
      sound_play(SFX_UI_MOVE);
    }
  }
  return true;
}

static void draw_cell(float x, float y, const Item *it, bool cursor, bool armed, bool upgrade)
{
  bool empty = item_empty(it);
  color_t rc = scene_rarity_color(it->rarity);
  gfx_rect(x, y, x + CELL, y + CELL, RGBA32(22, 19, 28, 255));
  if (!empty) {
    gfx_sprite(slot_icon[it->slot], x + 4, y + 4, rc);
    if (upgrade) gfx_rect(x + CELL - 7, y + 2, x + CELL - 2, y + 7, RGBA32(110, 230, 110, 255));
  }
  gfx_frame_rect(x, y, x + CELL, y + CELL, empty ? RGBA32(58, 54, 60, 255) : rc);
  if (cursor) {
    color_t c = armed ? RGBA32(240, 60, 50, 255) : (inv_frames / 10) & 1 ? RGBA32(255, 255, 255, 255) : RGBA32(232, 192, 88, 255);
    gfx_frame_rect(x - 2, y - 2, x + CELL + 2, y + CELL + 2, c);
    gfx_frame_rect(x - 1, y - 1, x + CELL + 1, y + CELL + 1, c);
  }
}

// The right-hand panel: what the selected item is and how it compares.
static void draw_details(const World *w)
{
  const Player *p = &w->player;
  bool equipped;
  const Item *it = selected_item(w, &equipped);
  const float x = PANEL_X + 7;
  const int width = SAFE_R - PANEL_X - 12;
  float y = EQUIP_Y + 6;
  char buf[48];

  hud_panel(PANEL_X, EQUIP_Y, SAFE_R, 206, RGBA32(96, 88, 76, 255));
  if (item_empty(it)) {
    static const char *const slot_label[EQUIP_SLOTS] = {"No weapon", "No armor", "No charm"};
    gfx_text(FONT_BIG, ST_DIM, AL_LEFT, x, y, "%s", equipped ? slot_label[inv_col] : "Empty");
    return;
  }

  item_name(it, buf, sizeof(buf));
  y += paragraph(FONT_BIG, hud_rarity_style(it->rarity), x, y, width, buf) + 2;
  gfx_text(FONT_SMALL, ST_GREY, AL_LEFT, x, y, "%s %s", item_rarity_name(it->rarity), item_slot_name(it->slot));
  y += 13;

  if (it->slot == SLOT_WEAPON) {
    gfx_text(FONT_SMALL, ST_WHITE, AL_LEFT, x, y, "Damage %d-%d", item_weapon_min(it), item_weapon_max(it));
    y += 11;
  } else if (it->slot == SLOT_ARMOR) {
    gfx_text(FONT_SMALL, ST_WHITE, AL_LEFT, x, y, "Armor %d", item_armor_base(it));
    y += 11;
  }
  for (int i = 0; i < ITEM_MAX_AFFIX; i++) {
    if (it->aff_type[i] == AF_NONE) continue;
    item_affix_text(it, i, buf, sizeof(buf));
    gfx_text(FONT_SMALL, ST_MAGIC, AL_LEFT, x, y, "%s", buf);
    y += 11;
  }
  if (it->legend != LEG_NONE)
    y += paragraph(FONT_SMALL, ST_LEGEND, x, y + 2, width, item_legend_text(it)) + 4;

  y += 4;
  if (equipped) {
    gfx_text(FONT_SMALL, ST_GREY, AL_LEFT, x, y, "Equipped");
    return;
  }
  const Item *worn = &p->equip[it->slot - 1];
  if (item_empty(worn)) {
    gfx_text(FONT_SMALL, ST_GREEN, AL_LEFT, x, y, "Upgrade: slot is empty");
    return;
  }
  int diff = item_score(it) - item_score(worn);
  gfx_text(FONT_SMALL, diff > 0 ? ST_GREEN : diff < 0 ? ST_RED : ST_GREY, AL_LEFT, x, y, "%s",
           diff > 0 ? "Upgrade" : diff < 0 ? "Downgrade" : "No better, no worse");
  y += 11;
  int delta = 0;
  const char *what = NULL;
  if (it->slot == SLOT_WEAPON) {
    delta = (item_weapon_min(it) + item_weapon_max(it)) / 2 - (item_weapon_min(worn) + item_weapon_max(worn)) / 2;
    what = "Damage";
  } else if (it->slot == SLOT_ARMOR) {
    delta = item_armor_base(it) - item_armor_base(worn);
    what = "Armor";
  }
  if (what && delta != 0)
    gfx_text(FONT_SMALL, delta > 0 ? ST_GREEN : ST_RED, AL_LEFT, x, y, "%s %+d", what, delta);
}

void ui_inventory_draw(const World *w)
{
  const Player *p = &w->player;
  const Stats *s = &p->stats;
  gfx_rect(0, 0, SCREEN_W, SCREEN_H, SHADE);
  gfx_text(FONT_BIG, ST_GOLD, AL_LEFT, SAFE_X, SAFE_Y, "Inventory");
  gfx_text(FONT_SMALL, ST_GREY, AL_RIGHT, SAFE_R, SAFE_Y + 5, "Level %d    Depth %d", p->level, w->depth + 1);
  gfx_rect(SAFE_X, 36, SAFE_R, 37, RULE);

  for (int i = 0; i < EQUIP_SLOTS; i++)
    draw_cell(GRID_X + CELL_PITCH * i, EQUIP_Y, &p->equip[i], inv_row == 0 && inv_col == i, false, false);
  gfx_text(FONT_SMALL, ST_GREY, AL_LEFT, GRID_X + CELL_PITCH * EQUIP_SLOTS + 2, EQUIP_Y + 8, "Worn");

  for (int i = 0; i < BAG_SLOTS; i++) {
    const Item *it = &p->bag[i];
    int row = i / BAG_COLS, col = i % BAG_COLS;
    bool better = !item_empty(it) &&
                  (item_empty(&p->equip[it->slot - 1]) || item_score(it) > item_score(&p->equip[it->slot - 1]));
    draw_cell(GRID_X + CELL_PITCH * col, BAG_Y + CELL_PITCH * row, it,
              inv_row == row + 1 && inv_col == col, inv_armed == i, better);
  }

  float y = BAG_Y + CELL_PITCH * BAG_ROWS + 4;
  gfx_text(FONT_SMALL, ST_WHITE, AL_LEFT, SAFE_X, y, "Damage %d-%d", s->dmg_min, s->dmg_max);
  gfx_text(FONT_SMALL, ST_WHITE, AL_LEFT, SAFE_X, y + 11, "Life %d  Armor %d", s->hp_max, s->armor);
  gfx_text(FONT_SMALL, ST_GREY, AL_LEFT, SAFE_X, y + 22, "Crit %d%%  Haste %d%%", s->crit_pct, s->aspd_pct);
  gfx_text(FONT_SMALL, ST_GREY, AL_LEFT, SAFE_X, y + 33, "Move +%d%%  Burn +%d%%", s->move_pct, s->burn_pct);

  draw_details(w);

  if (inv_armed >= 0)
    gfx_text(FONT_SMALL, ST_RED, AL_LEFT, SAFE_X, SAFE_B - 11, "C-Left again to discard this item");
  else
    gfx_text(FONT_SMALL, ST_GREY, AL_LEFT, SAFE_X, SAFE_B - 11, "A Equip    C-Left Discard    B Close");
}

// ---- Death and victory ------------------------------------------------------------

void ui_death_draw(const World *w, int frames)
{
  char time[12];
  gfx_rect(0, 0, SCREEN_W, SCREEN_H, RGBA32(36, 2, 4, mini(170, frames * 5)));
  if (frames < 30) return;
  gfx_text(FONT_TITLE, ST_RED, AL_CENTER, CX, 44, "FALLEN");
  gfx_rect(CX - 72, 82, CX + 72, 83, RGBA32(150, 30, 30, 255));
  gfx_text(FONT_SMALL, ST_GREY, AL_CENTER, CX, 88, "The tide keeps what it takes");
  clock_text(time, sizeof(time), w->tick);
  gfx_text(FONT_BIG, ST_WHITE, AL_CENTER, CX, 112, "Kills %lu   Time %s", (unsigned long)w->kills, time);
  gfx_text(FONT_SMALL, ST_GOLD, AL_CENTER, CX, 138, "Your level and gear are kept");
  if (frames > 60)
    gfx_text(FONT_BIG, (frames / 16) & 1 ? ST_GOLD : ST_WHITE, AL_CENTER, CX, 184, "A  Rise again");
}

void ui_victory_draw(const World *w, int frames)
{
  char time[12], best[12];
  gfx_rect(0, 0, SCREEN_W, SCREEN_H, RGBA32(4, 14, 16, mini(190, frames * 5)));
  if (frames < 30) return;
  bool record = w->best_ticks == 0 || w->tick < w->best_ticks;
  clock_text(time, sizeof(time), w->tick);
  clock_text(best, sizeof(best), w->best_ticks);

  gfx_text(FONT_TITLE, ST_GOLD, AL_CENTER, CX, 22, "VICTORY");
  gfx_rect(CX - 84, 60, CX + 84, 61, RGBA32(60, 170, 150, 255));
  gfx_text(FONT_SMALL, ST_GREY, AL_CENTER, CX, 66, "The Drowned Prior is ash");
  gfx_text(FONT_BIG, ST_WHITE, AL_CENTER, CX, 86, "Time %s", time);
  if (record) gfx_text(FONT_BIG, ST_GREEN, AL_CENTER, CX, 106, "New best time");
  else gfx_text(FONT_BIG, ST_GREY, AL_CENTER, CX, 106, "Best %s", best);
  gfx_text(FONT_BIG, ST_WHITE, AL_CENTER, CX, 126, "Kills %lu", (unsigned long)w->kills);
  gfx_text(FONT_BIG, ST_WHITE, AL_CENTER, CX, 146, "Damage taken %lu", (unsigned long)w->damage_taken);
  gfx_text(FONT_BIG, ST_TEAL, AL_CENTER, CX, 170, "Next: Depth %d", mini(w->depth + 1, DEPTH_CAP) + 1);
  if (frames > 60)
    gfx_text(FONT_BIG, (frames / 16) & 1 ? ST_GOLD : ST_WHITE, AL_CENTER, CX, 194, "A  Descend");
}
