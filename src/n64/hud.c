// In-game overlay.
#include <libdragon.h>
#include "hud.h"
#include "scene.h"
#include "levelmesh.h"

#define BANNER_QUEUE 3
#define BANNER_TICKS 70
#define CARD_TICKS 60
#define LOG_LINES 3
#define LOG_TICKS 120
#define NOTICE_TICKS 60
#define QUIET_TICKS 90         // messages wait this long while the boss dies
#define LABEL_REACH 1.6f       // metres: only the drop at the hero's feet is named
#define LABEL_DELAY 30         // ticks a drop lies before it is named
#define CROWD_REACH 6.0f       // metres: no names while an enemy is this close

enum { SLOT_DODGE = 0, SLOT_SWEEP, SLOT_LANCE, SLOT_FLASK, HUD_SLOTS };

typedef struct {
  char title[28];
  char sub[40];
  uint8_t style;
  uint8_t card;          // the boss's one-time title card
} Banner;

typedef struct {
  char text[36];
  uint8_t style;
  int16_t age;
} LogLine;

// A HUD group that fades while a body stands under it.
typedef struct {
  float a;               // opacity
  uint8_t hold;          // frames it stays faded after the last body left
} Group;

static sprite_t *icons[HUD_SLOTS], *icons_off[HUD_SLOTS];
static sprite_t *vitals_plate, *boss_plate;
static Banner banners[BANNER_QUEUE];
static int banner_count, banner_age;
static LogLine logs[LOG_LINES];
static int notice_age;
static int cd_max[HUD_SLOTS];        // longest cooldown seen since the slot was last ready
static int denied[HUD_SLOTS];        // ticks left of the "cannot use" flash
static float hp_lag, boss_lag;       // trailing bar segments that show recent damage
static uint32_t pulse;
static bool boss_named;              // the title card has been shown for this boss
static int boss_down_age;            // ticks since the boss died, up to QUIET_TICKS
static bool banner_top;              // the banner on screen is top right, not bottom left
static float banner_y1;              // its lower edge
static Group vitals_g, slots_g, boss_g;
static float plate_a = 1.0f;         // opacity of the frame being drawn

static const color_t EDGE = {96, 88, 76, 255};
static const color_t PLATE = {13, 11, 17, 226};      // interior of a framed panel

int hud_text_width(int font, const char *text)
{
  int adv = font == FONT_BIG ? 11 : 22;
  int w = 0;
  for (const char *c = text; *c; c++) {
    if (font != FONT_SMALL) w += *c == ' ' ? adv / 2 : adv;
    // The small face, following the ink widths in tools/gen_textures.py.
    else if (*c == ' ') w += 4;
    else if (strchr("i!.,:;'|", *c)) w += 3;
    else if (*c == 'l') w += 4;
    else if (strchr("Ij-()[]", *c)) w += 5;
    else if (strchr("cfrst", *c)) w += 6;
    else if (strchr("MWmw", *c)) w += 9;
    else w += 7;
  }
  return w;
}

int hud_rarity_style(int rarity)
{
  return rarity == RARITY_MAGIC ? ST_MAGIC : rarity == RARITY_RARE ? ST_RARE
       : rarity == RARITY_LEGENDARY ? ST_LEGEND : ST_WHITE;
}

// A colour with its opacity scaled by `a`.
static color_t faded(color_t c, float a)
{
  c.a = (uint8_t)(c.a * a);
  return c;
}

// A bronze-capped stud on a corner of the frame.
static void stud(float x, float y)
{
  gfx_rect(x, y, x + 5, y + 5, faded(RGBA32(6, 5, 8, 255), plate_a));
  gfx_rect(x + 1, y + 1, x + 4, y + 4, faded(RGBA32(150, 122, 78, 255), plate_a));
  gfx_rect(x + 1, y + 1, x + 3, y + 2, faded(RGBA32(232, 216, 170, 255), plate_a));
}

// The one frame every panel shares: a dark outline, two pixels of bevelled iron
// lit from the top left, an inner accent line and a stud on each corner.
static void plate(float x0, float y0, float x1, float y1, color_t fill, color_t accent)
{
  const color_t outline = {4, 3, 6, 255}, lit = {128, 120, 112, 255}, dark = {62, 56, 58, 255};
  gfx_rect(x0 + 4, y0 + 4, x1 - 4, y1 - 4, faded(fill, plate_a));
  gfx_frame_rect(x0, y0, x1, y1, faded(outline, plate_a));
  gfx_rect(x0 + 1, y0 + 1, x1 - 1, y0 + 3, faded(lit, plate_a));
  gfx_rect(x0 + 1, y0 + 3, x0 + 3, y1 - 1, faded(lit, plate_a));
  gfx_rect(x0 + 3, y1 - 3, x1 - 1, y1 - 1, faded(dark, plate_a));
  gfx_rect(x1 - 3, y0 + 3, x1 - 1, y1 - 3, faded(dark, plate_a));
  gfx_frame_rect(x0 + 3, y0 + 3, x1 - 3, y1 - 3, faded(accent, plate_a));
  stud(x0, y0);
  stud(x1 - 5, y0);
  stud(x0, y1 - 5);
  stud(x1 - 5, y1 - 5);
}

void hud_panel(float x0, float y0, float x1, float y1, color_t border)
{
  plate(x0, y0, x1, y1, PLATE, border);
}

void hud_panel_faded(float x0, float y0, float x1, float y1, color_t border, float a)
{
  plate_a = a;
  plate(x0, y0, x1, y1, PLATE, border);
  plate_a = 1.0f;
}

void hud_init(void)
{
  icons[SLOT_DODGE] = sprite_load("rom:/icon_dodge.sprite");
  icons[SLOT_SWEEP] = sprite_load("rom:/icon_sweep.sprite");
  icons[SLOT_LANCE] = sprite_load("rom:/icon_lance.sprite");
  icons[SLOT_FLASK] = sprite_load("rom:/icon_potion.sprite");
  icons_off[SLOT_DODGE] = sprite_load("rom:/icon_dodge_off.sprite");
  icons_off[SLOT_SWEEP] = sprite_load("rom:/icon_sweep_off.sprite");
  icons_off[SLOT_LANCE] = sprite_load("rom:/icon_lance_off.sprite");
  icons_off[SLOT_FLASK] = sprite_load("rom:/icon_potion_off.sprite");
  vitals_plate = sprite_load("rom:/hud_vitals.sprite");
  boss_plate = sprite_load("rom:/hud_boss.sprite");
}

static void banner(int style, const char *title, const char *sub)
{
  if (banner_count == BANNER_QUEUE) {                    // full: drop the one on screen
    memmove(&banners[0], &banners[1], sizeof(Banner) * (BANNER_QUEUE - 1));
    banner_count--;
    banner_age = 0;
  }
  Banner *b = &banners[banner_count++];
  snprintf(b->title, sizeof(b->title), "%.*s", (int)sizeof(b->title) - 1, title);
  snprintf(b->sub, sizeof(b->sub), "%.*s", (int)sizeof(b->sub) - 1, sub);
  b->style = (uint8_t)style;
  b->card = 0;
}

static int banner_life(void)
{
  if (banners[0].card) return CARD_TICKS;
  // Hurry the current banner along when others are waiting behind it.
  return banner_count > 1 ? BANNER_TICKS / 2 : BANNER_TICKS;
}

static void log_line(int style, const char *text)
{
  memmove(&logs[0], &logs[1], sizeof(LogLine) * (LOG_LINES - 1));
  LogLine *l = &logs[LOG_LINES - 1];
  snprintf(l->text, sizeof(l->text), "%.*s", (int)sizeof(l->text) - 1, text);
  l->style = (uint8_t)style;
  l->age = 0;
}

void hud_reset(const World *w)
{
  banner_count = banner_age = 0;
  for (int i = 0; i < LOG_LINES; i++) logs[i].age = LOG_TICKS;
  notice_age = NOTICE_TICKS;
  memset(cd_max, 0, sizeof(cd_max));
  memset(denied, 0, sizeof(denied));
  hp_lag = (float)w->player.hp;
  boss_lag = 0;
  pulse = 0;
  boss_named = false;
  boss_down_age = QUIET_TICKS;
  banner_top = false;
  vitals_g = slots_g = boss_g = (Group){1.0f, 0};

  char title[28];
  snprintf(title, sizeof(title), "Depth %d", w->depth + 1);
  banner(ST_GOLD, title, "The Saltgrave");
}

void hud_event(const World *w, const Event *e)
{
  char buf[40];
  switch (e->type) {
    case EV_ROOM_ENTER:
      // The boss room is announced by the Prior's own card as he rises.
      if (e->b != ROOM_BOSS) banner(ST_WHITE, w->level.rooms[e->a].name, "");
      break;
    case EV_ROOM_CLEAR:
      banner(ST_GREEN, "Cleared", e->b == ROOM_TREASURE ? "The reliquary is unsealed"
                                : e->b == ROOM_BOSS ? "The way down opens" : "");
      break;
    case EV_LEVEL_UP:
      snprintf(buf, sizeof(buf), "Level %d", e->value);
      banner(ST_GOLD, buf, "Life and damage rise");
      break;
    case EV_PICKUP:
      if (e->a == DROP_ITEM) {
        const Item *it = &w->player.bag[clampi(e->value, 0, BAG_SLOTS - 1)];
        item_name(it, buf, sizeof(buf));
        log_line(hud_rarity_style(it->rarity), buf);
      } else if (e->a == DROP_FLASK) {
        log_line(ST_GREEN, "Flask");
      }
      break;
    case EV_BAG_FULL:
      notice_age = 0;
      break;
    case EV_BOSS_DIE:
      boss_down_age = 0;
      break;
    case EV_DENIED:
      denied[e->a == BTN_SWEEP ? SLOT_SWEEP : e->a == BTN_LANCE ? SLOT_LANCE : SLOT_FLASK] = 8;
      break;
    default:
      break;
  }
}

void hud_tick(const World *w)
{
  const Player *p = &w->player;
  pulse++;

  if (w->boss_slot >= 0 && !boss_named) {
    boss_named = true;
    banner_count = banner_age = 0;                       // he takes the stage at once
    banner(ST_TEAL, ENEMY_DEF[EN_BOSS].name, "The gates fall shut");
    banners[0].card = 1;
  }

  // Nothing is announced over the boss's death; it all waits its turn.
  bool quiet = boss_down_age < QUIET_TICKS;
  if (quiet) boss_down_age++;

  if (!quiet && banner_count > 0) {
    if (++banner_age >= banner_life()) {
      memmove(&banners[0], &banners[1], sizeof(Banner) * (BANNER_QUEUE - 1));
      banner_count--;
      banner_age = 0;
    }
  }
  for (int i = 0; i < LOG_LINES; i++)
    if (!quiet && logs[i].age < LOG_TICKS) logs[i].age++;
  if (!quiet && notice_age < NOTICE_TICKS) notice_age++;

  const int cd[HUD_SLOTS] = {p->dodge_cd, p->sweep_cd, p->lance_cd, p->potion_cd};
  for (int i = 0; i < HUD_SLOTS; i++) {
    cd_max[i] = cd[i] > 0 ? maxi(cd_max[i], cd[i]) : 0;
    if (denied[i] > 0) denied[i]--;
  }

  hp_lag = p->hp >= hp_lag ? (float)p->hp : fmaxf((float)p->hp, hp_lag - fmaxf(0.6f, (hp_lag - p->hp) * 0.08f));
  if (w->boss_slot >= 0) {
    float hp = (float)w->enemies[w->boss_slot].hp;
    boss_lag = hp >= boss_lag ? hp : fmaxf(hp, boss_lag - fmaxf(1.0f, (boss_lag - hp) * 0.06f));
  } else {
    boss_lag = 0;
  }
}

// ---- Pieces --------------------------------------------------------------------

// Small text at opacity `a`: fill and outline thin out together, so a fading
// line never turns into a black smear. Uses the style slot after the named ones.
static void text_a(int style, float a, int align, float x, float y, const char *text)
{
  if (a < 0.99f) {
    rdpq_font_style((rdpq_font_t *)rdpq_text_get_font(FONT_SMALL), ST_COUNT,
                    &(rdpq_fontstyle_t){.color = faded(gfx_style_color(style), a)});
    style = ST_COUNT;
  }
  gfx_text(FONT_SMALL, style, align, x, y, "%s", text);
}

// What a bar holds: `lag` is drawn pale behind `fill` to show what was just lost.
static void bar_fill(float x, float y, float w, float h, float fill, float lag, color_t color, float a)
{
  lag = clampf(lag, 0.0f, 1.0f);
  fill = clampf(fill, 0.0f, 1.0f);
  if (lag > fill) gfx_rect(x + w * fill, y, x + w * lag, y + h, faded(RGBA32(235, 225, 200, 255), a));
  if (fill > 0.0f) {
    gfx_rect(x, y, x + w * fill, y + h, faded(color, a));
    gfx_rect(x, y, x + w * fill, y + (h > 3 ? 2 : 1),
             faded(RGBA32(mini(255, color.r + 50), mini(255, color.g + 50), mini(255, color.b + 50), 255), a));
  }
}

// A framed bar.
static void bar(float x, float y, float w, float h, float fill, float lag, color_t color, float a)
{
  gfx_rect(x - 1, y - 1, x + w + 1, y + h + 1, faded(RGBA32(8, 6, 10, 210), a));
  bar_fill(x, y, w, h, fill, lag, color, a);
  gfx_frame_rect(x - 1, y - 1, x + w + 1, y + h + 1, faded(EDGE, a));
}

// The hero's plate stands top left and the skill boxes bottom right, in screen
// pixels. The middle and the lower left are left to the fight.
#define SLOT_SIZE 18
#define SLOT_PITCH 20
#define SLOT_Y (SAFE_B - SLOT_SIZE)
#define SLOT_X (SAFE_R - (SLOT_PITCH * (HUD_SLOTS - 1) + SLOT_SIZE))
#define VIT_R (SAFE_X + 110)      // right and lower edges of the hero's plate
#define VIT_B (SAFE_Y + 36)
#define BAR_X (SAFE_X + 34)       // the sockets baked into hud_vitals (gen_textures.py)
#define BAR_W 70
#define EMBER_W 50
#define BOSS_X0 24                // the boss bar (hud_boss), bottom left while he lives
#define BOSS_X1 (BOSS_X0 + 170)
#define BOSS_Y (SAFE_B - 16)      // its foot is on the safe margin
#define PROMPT_Y 172

// Whether any of three heights up a body lands inside a group, allowing `pad`
// pixels for its width.
static bool body_in(V2 pos, float top, float pad, float x0, float y0, float x1, float y1)
{
  for (int i = 0; i < 3; i++) {
    float sx, sy;
    if (!gfx_project(v3(pos.x, top * 0.5f * i, pos.z), &sx, &sy)) continue;
    if (sx > x0 - pad && sx < x1 + pad && sy > y0 - pad && sy < y1 + pad) return true;
  }
  return false;
}

static int fighters_in(const World *w, float x0, float y0, float x1, float y1)
{
  int n = body_in(w->player.pos, 1.6f, 9, x0, y0, x1, y1);
  for (int i = 0; i < MAX_ENEMIES; i++) {
    const Enemy *e = &w->enemies[i];
    if (!enemy_alive(e)) continue;
    n += body_in(e->pos, scene_enemy_head(e).y, e->type == EN_BOSS ? 24 : 10, x0, y0, x1, y1);
  }
  return n;
}

// The height of a body as it is drawn: a husk stoops well below the height its
// warnings are hung from, and the Prior's mitre stops short of it too.
static float body_top(const Enemy *e)
{
  static const float crown[EN_TYPE_COUNT] = {0.76f, 1.0f, 1.0f, 0.85f};
  return scene_enemy_head(e).y * crown[e->type];
}

// Whether a living enemy's body, head to feet and as wide as it is drawn, comes
// within `pad` pixels of a rectangle; the hero counts too if `hero` is set.
static bool body_over(const World *w, bool hero, float x0, float y0, float x1, float y1, float pad)
{
  static const float wide[EN_TYPE_COUNT] = {10, 12, 20, 28};       // half widths in pixels
  for (int i = hero ? -1 : 0; i < MAX_ENEMIES; i++) {
    const Enemy *e = i < 0 ? NULL : &w->enemies[i];
    if (e && !enemy_alive(e)) continue;
    V2 pos = e ? e->pos : w->player.pos;
    float top = e ? body_top(e) : 1.6f;
    float half = e ? wide[e->type] * (e->elite ? 1.25f : 1.0f) : 9.0f;
    float fx, fy, hx, hy;
    if (!gfx_project(v3(pos.x, 0.0f, pos.z), &fx, &fy) || !gfx_project(v3(pos.x, top, pos.z), &hx, &hy)) continue;
    if (fminf(fx, hx) - half < x1 + pad && fmaxf(fx, hx) + half > x0 - pad &&
        hy < y1 + pad && fy + 4 > y0 - pad) return true;
  }
  return false;
}

// A group gives way to whoever stands under it. It fades as soon as a body comes
// within 8 px, and returns only once all have been 18 px clear for half a second,
// so one pacing along its edge does not make it flicker.
static void give_way(Group *g, const World *w, bool hero, float x0, float y0, float x1, float y1)
{
  if (body_over(w, hero, x0, y0, x1, y1, 8)) g->hold = 15;
  else if (g->hold > 0 && !body_over(w, hero, x0, y0, x1, y1, 18)) g->hold--;
  g->a += clampf((g->hold ? 0.4f : 1.0f) - g->a, -0.2f, 0.12f);
}

static void draw_vitals(const World *w)
{
  const Player *p = &w->player;
  int hp_max = maxi(1, p->stats.hp_max);
  const float a = vitals_g.a, x = BAR_X;
  const float fill_a = fmaxf(a, 0.6f);      // health stays readable when it matters

  // The frame, level well, marks and sockets are one baked sprite. The numbers
  // stay solid when it gives way.
  gfx_sprite(vitals_plate, SAFE_X, SAFE_Y, faded(RGBA32(255, 255, 255, 255), a));
  gfx_text(FONT_SMALL, ST_GREY, AL_CENTER, SAFE_X + 14, SAFE_Y + 6, "LV");
  gfx_text(FONT_SMALL, ST_GOLD, AL_CENTER, SAFE_X + 14, SAFE_Y + 18, "%d", p->level);

  bar_fill(x, SAFE_Y + 5, BAR_W, 11, (float)p->hp / hp_max, hp_lag / hp_max, RGBA32(190, 34, 30, 255), fill_a);
  gfx_text(FONT_SMALL, ST_WHITE, AL_CENTER, x + BAR_W * 0.5f, SAFE_Y + 5, "%d/%d", maxi(0, p->hp), hp_max);

  const float ey = SAFE_Y + 20, ew = EMBER_W;
  bar_fill(x, ey, ew, 5, (float)p->ember / EMBER_MAX, 0, RGBA32(235, 120, 30, 255), fill_a);
  // Notches at the two ability costs.
  const color_t notch = faded(RGBA32(20, 12, 8, 255), a);
  gfx_rect(x + ew * LANCE_COST / EMBER_MAX, ey, x + ew * LANCE_COST / EMBER_MAX + 1, ey + 5, notch);
  gfx_rect(x + ew * SWEEP_COST / EMBER_MAX, ey, x + ew * SWEEP_COST / EMBER_MAX + 1, ey + 5, notch);
  gfx_text(FONT_SMALL, ST_EMBER, AL_RIGHT, SAFE_X + 105, SAFE_Y + 18, "%d", p->ember);

  float xp = p->level < PLAYER_LEVEL_CAP ? (float)p->xp / (float)maxi(1, (int)xp_needed(p->level)) : 1.0f;
  bar_fill(x, SAFE_Y + 28, BAR_W, 3, xp, 0, RGBA32(140, 128, 230, 255), fill_a);
}

static void draw_slots(const World *w)
{
  const Player *p = &w->player;
  static const char *const button[HUD_SLOTS] = {"B", "Z", "R", "C"};
  static const color_t tint[HUD_SLOTS] = {
    {215, 220, 235, 255}, {255, 140, 50, 255}, {255, 205, 95, 255}, {235, 70, 65, 255}};
  const int cd[HUD_SLOTS] = {p->dodge_cd, p->sweep_cd, p->lance_cd, p->potion_cd};
  const bool afford[HUD_SLOTS] = {true, p->ember >= SWEEP_COST, p->ember >= LANCE_COST, p->potions > 0};
  const float size = SLOT_SIZE, y = SLOT_Y, a = slots_g.a;

  for (int i = 0; i < HUD_SLOTS; i++) {
    float x = SLOT_X + SLOT_PITCH * i;
    bool ready = afford[i] && cd[i] == 0;
    color_t frame = denied[i] > 0 ? RGBA32(240, 60, 50, 255) : ready ? tint[i] : RGBA32(74, 74, 84, 255);
    // A slot that cannot be used keeps a grey glyph on slate, never black.
    color_t back = ready ? RGBA32(16, 13, 22, 255) : RGBA32(28, 28, 36, 255);
    if (a > 0.99f) {                      // solid: the frame is one rectangle under the back
      gfx_rect(x, y, x + size, y + size, frame);
      gfx_rect(x + 1, y + 1, x + size - 1, y + size - 1, back);
    } else {
      gfx_rect(x + 1, y + 1, x + size - 1, y + size - 1, faded(back, a));
      gfx_frame_rect(x, y, x + size, y + size, faded(frame, a));
    }
    if (cd[i] > 0 && cd_max[i] > 0)       // what is left of the cooldown, behind the glyph
      gfx_rect(x + 1, y + 1, x + size - 1, y + 1 + (size - 2) * cd[i] / cd_max[i], faded(RGBA32(66, 62, 82, 255), a));
    gfx_sprite(ready ? icons[i] : icons_off[i], x + 1, y + 1, faded(RGBA32(255, 255, 255, 255), a));
    // The button's letter, in the top-left corner the glyphs leave clear.
    text_a(ready ? ST_WHITE : ST_GREY, fmaxf(a, 0.7f), AL_LEFT, x + 1, y - 1, button[i]);
    if (i == SLOT_FLASK) {
      char buf[8];
      snprintf(buf, sizeof(buf), "%d", p->potions);
      text_a(p->potions > 0 ? ST_WHITE : ST_RED, fmaxf(a, 0.7f), AL_LEFT, x + 2, y + size - 9, buf);
    }
  }
}

static void draw_boss(const World *w)
{
  if (w->boss_slot < 0) return;
  const Enemy *b = &w->enemies[w->boss_slot];
  if (!enemy_alive(b)) return;
  float hp_max = (float)maxi(1, b->hp_max);
  // His title card has the top of the screen to itself first.
  if (banner_count > 0 && banners[0].card) return;

  // The same frame as the hero's plate, bottom left. In phase two the fill pales
  // and beats, a teal line rings the frame and a sigil stands by the name.
  const float a = boss_g.a, y = BOSS_Y, x = BOSS_X0 + 5, wide = BOSS_X1 - BOSS_X0 - 10;
  const float cx = (BOSS_X0 + BOSS_X1) * 0.5f;
  int lift = b->phase ? 30 + (int)(25 * fm_sinf(pulse * 0.3f)) : 0;
  gfx_sprite(boss_plate, BOSS_X0, y, faded(RGBA32(255, 255, 255, 255), a));
  const float fill_a = fmaxf(a, 0.65f);     // what is left of him stays readable
  float fill = clampf(b->hp / hp_max, 0.0f, 1.0f), lag = clampf(boss_lag / hp_max, 0.0f, 1.0f);
  if (lag > fill) gfx_rect(x + wide * fill, y + 3, x + wide * lag, y + 13, faded(RGBA32(235, 225, 200, 255), a));
  if (fill > 0.0f) {                                   // #60e8d0 running down to #187868
    static const uint8_t shade[4][3] = {{0x60, 0xE8, 0xD0}, {0x3C, 0xB8, 0xA4}, {0x28, 0x94, 0x84}, {0x18, 0x78, 0x68}};
    static const uint8_t edge[5] = {3, 5, 8, 11, 13};
    for (int i = 0; i < 4; i++)
      gfx_rect(x, y + edge[i], x + wide * fill, y + edge[i + 1],
               faded(RGBA32(shade[i][0] + lift, mini(255, shade[i][1] + lift), mini(255, shade[i][2] + lift), 255), fill_a));
  }
  // The half-way notch where the Prior turns: pegs above and below the name.
  const color_t peg = faded(RGBA32(0xE0, 0xD8, 0xB0, 255), a);
  gfx_rect(cx - 1, y - 1, cx + 1, y + 3, peg);
  gfx_rect(cx - 1, y + 13, cx + 1, y + 16, peg);
  if (b->phase) {
    const color_t accent = faded(RGBA32(110, mini(255, 190 + lift), mini(255, 175 + lift), 255), a);
    gfx_frame_rect(BOSS_X0 - 1, y - 1, BOSS_X1 + 1, y + 17, accent);
    float half = hud_text_width(FONT_SMALL, ENEMY_DEF[EN_BOSS].name) * 0.5f + 9;
    for (int side = -1; side <= 1; side += 2) {
      float sx = cx + side * half, sy = y + 8;
      gfx_rect(sx - 1, sy - 4, sx + 1, sy + 4, accent);
      gfx_rect(sx - 2, sy - 2, sx + 2, sy + 2, accent);
      gfx_rect(sx - 4, sy - 1, sx + 4, sy + 1, accent);
    }
  }
  gfx_text(FONT_SMALL, ST_WHITE, AL_CENTER, cx, y + 3, "%s", ENEMY_DEF[EN_BOSS].name);
}

bool hud_enemy_bar_pos(const Enemy *e, float *sx, float *sy)
{
  V3 head = v3(e->pos.x, body_top(e), e->pos.z);
  float tx, ty;
  if (!gfx_project(v3(head.x, head.y * 0.5f, head.z), &tx, &ty)) return false;
  if (tx < 0 || tx >= SCREEN_W || ty < 0 || ty >= SCREEN_H) return false;     // no body, no bar
  if (!gfx_project(head, sx, sy)) return false;
  *sy -= 9;                                   // clear of the crown, which leans up-screen
  return true;
}

static void draw_enemy_bars(const World *w)
{
  for (int i = 0; i < MAX_ENEMIES; i++) {
    const Enemy *e = &w->enemies[i];
    if (!enemy_targetable(e) || e->type == EN_BOSS || e->hp >= e->hp_max) continue;
    if (!levelmesh_visible(e->pos, 1.0f)) continue;
    float sx, sy;
    if (!hud_enemy_bar_pos(e, &sx, &sy)) continue;
    float half = (e->type == EN_BRUTE ? 13 : 9) + (e->elite ? 3 : 0);
    if (sx < SAFE_X + half || sx > SAFE_R - half || sy < SAFE_Y || sy > SAFE_B - 50) continue;
    if (vitals_g.a > 0.9f && sx - half < VIT_R + 2 && sy < VIT_B + 2) continue;   // behind the hero's plate
    float fill = clampf((float)e->hp / (float)maxi(1, e->hp_max), 0.0f, 1.0f);
    gfx_rect(sx - half - 1, sy - 1, sx + half + 1, sy + 3, e->elite ? RGBA32(232, 192, 88, 255) : RGBA32(8, 6, 10, 220));
    gfx_rect(sx - half, sy, sx + half, sy + 2, RGBA32(40, 14, 14, 255));
    gfx_rect(sx - half, sy, sx - half + 2 * half * fill, sy + 2, RGBA32(220, 50, 40, 255));
  }
}

// The name of the one drop at the hero's feet, once the fighting near him is over.
static void draw_drop_labels(const World *w)
{
  const V2 hero = w->player.pos;
  if (boss_down_age < QUIET_TICKS) return;
  for (int i = 0; i < MAX_ENEMIES; i++) {
    const Enemy *e = &w->enemies[i];
    if (e->state != ES_NONE && v2_dist2(e->pos, hero) < CROWD_REACH * CROWD_REACH) return;
  }
  const Drop *near = NULL;
  float best = LABEL_REACH * LABEL_REACH;
  for (int i = 0; i < MAX_DROPS; i++) {
    const Drop *d = &w->drops[i];
    if (!d->active || d->kind != DROP_ITEM || d->age < LABEL_DELAY) continue;
    float dist = v2_dist2(d->pos, hero);
    if (dist < best) { best = dist; near = d; }
  }
  if (!near) return;

  float sx, sy, hx, feet, tx, head;
  if (!gfx_project(v3(near->pos.x, 0.0f, near->pos.z), &sx, &sy)) return;
  if (!gfx_project(v3(hero.x, 0.0f, hero.z), &hx, &feet)) return;
  if (!gfx_project(v3(hero.x, 1.7f, hero.z), &tx, &head)) return;
  char name[36];
  item_name(&near->item, name, sizeof(name));
  float half = hud_text_width(FONT_SMALL, name) * 0.5f + 3;
  sx = clampf(sx, SAFE_X + half, SAFE_R - half);
  sy += 6;                                               // under the drop, not over anyone
  if (sx + half > hx - 14 && sx - half < hx + 14 && sy + 12 > head && sy < feet) sy = feet + 4;
  if (sy < VIT_B + 2 || sy > SLOT_Y - 22) return;
  gfx_rect(sx - half, sy - 1, sx + half, sy + 12, RGBA32(6, 5, 9, 170));
  gfx_text(FONT_SMALL, hud_rarity_style(near->item.rarity), AL_CENTER, sx, sy, "%s", name);
}

// A banner takes the lower left, or the upper right when fighters stand there or
// the boss bar has it. Chosen as it arrives, so that it does not jump about.
static void banner_place(const World *w, float half, float h, float *cx, float *y0)
{
  const float low_x = SAFE_X + half, high_x = SAFE_R - half;
  const float low_y = SAFE_B - h;
  // A wide banner drops under the hero's plate rather than crowd it.
  const float high_y = high_x - half < VIT_R + 4 ? VIT_B + 2 : SAFE_Y;
  if (banner_age <= 2) {
    if (w->boss_slot >= 0 && !banners[0].card) {
      banner_top = true;
    } else {
      int low = fighters_in(w, SAFE_X, low_y, low_x + half, SAFE_B);
      banner_top = low > 0 && fighters_in(w, high_x - half, high_y, SAFE_R, high_y + h) < low;
    }
  }
  *cx = banner_top ? high_x : low_x;
  *y0 = banner_top ? high_y : low_y;
  banner_y1 = *y0 + h;
}

static void draw_banner(const World *w)
{
  if (banner_count == 0 || boss_down_age < QUIET_TICKS) return;
  const Banner *b = &banners[0];
  int life = banner_life();
  float cx, y;
  if (b->card) {
    banner_place(w, 88, 38, &cx, &y);
    plate(cx - 88, y, cx + 88, y + 38, RGBA32(9, 8, 13, 200), gfx_style_color(b->style));
    gfx_text(FONT_BIG, b->style, AL_CENTER, cx, y + 3, "%s", b->title);
    gfx_text(FONT_SMALL, ST_WHITE, AL_CENTER, cx, y + 22, "%s", b->sub);
    return;
  }
  bool faint = banner_age < 2 || banner_age > life - 6;
  float half = fmaxf(hud_text_width(FONT_BIG, b->title), hud_text_width(FONT_SMALL, b->sub)) * 0.5f + 10;
  half = fminf(half, (SLOT_X - 4 - SAFE_X) * 0.5f);     // stops short of the skill boxes
  float h = b->sub[0] ? 35 : 25;
  banner_place(w, half, h, &cx, &y);
  if (faint) gfx_rect(cx - half, y, cx + half, y + h, RGBA32(6, 5, 9, 80));     // arriving or leaving
  else plate(cx - half, y, cx + half, y + h, RGBA32(9, 8, 13, 176), gfx_style_color(b->style));
  gfx_text(FONT_BIG, faint ? ST_DIM : b->style, AL_CENTER, cx, y + (b->sub[0] ? 2 : 3), "%s", b->title);
  if (b->sub[0]) gfx_text(FONT_SMALL, faint ? ST_DIM : ST_WHITE, AL_CENTER, cx, y + 20, "%s", b->sub);
}

static void prompt(int style, const char *text)
{
  float half = hud_text_width(FONT_SMALL, text) * 0.5f + 6;
  gfx_rect(160 - half, PROMPT_Y, 160 + half, PROMPT_Y + 14, RGBA32(6, 5, 9, 170));
  gfx_text(FONT_SMALL, style, AL_CENTER, 160, PROMPT_Y + 1, "%s", text);
}

float hud_notice_y(void)
{
  bool taken = banner_count > 0 && banner_top && boss_down_age >= QUIET_TICKS;
  return taken ? banner_y1 + 2 : SAFE_Y + 13;
}

static void draw_prompts(const World *w)
{
  const Player *p = &w->player;
  if (boss_down_age < QUIET_TICKS) return;
  if (notice_age < NOTICE_TICKS) {
    prompt(ST_RED, "Bag full - Start to make room");
  } else if (w->exit_active) {
    float d = v2_dist(p->pos, w->exit_pos);
    if (d < 1.5f) {
      prompt(ST_TEAL, "Descending");
      bar(120, PROMPT_Y + 15, 80, 2, w->exit_charge / (float)SEC(1.5f), 0, RGBA32(80, 220, 200, 255), 1.0f);
    } else if (d < 16.0f) {
      prompt(ST_TEAL, "Stand in the sigil to descend");
    }
  } else if (w->chest_state == CHEST_CLOSED && v2_dist(p->pos, w->level.chest_pos) < 10.0f) {
    prompt(ST_GOLD, "The reliquary is unsealed");
  }

  // Pickups stack down the right edge, under the depth and saving notes. Each
  // stays at full strength, then lifts and is gone.
  float top = hud_notice_y() + 15;
  for (int i = 0, row = 0; i < LOG_LINES; i++) {
    const LogLine *l = &logs[i];
    if (l->age >= LOG_TICKS) continue;
    char buf[sizeof(l->text) + 2] = "+ ";
    strcat(buf, l->text);
    int lift = maxi(0, l->age - (LOG_TICKS - 8));
    gfx_text(FONT_SMALL, l->style, AL_RIGHT, SAFE_R, top + 13 * row++ - lift, "%s", buf);
  }
}

// A red pulse around the screen edge while the hero is close to death.
static void draw_danger(const World *w)
{
  const Player *p = &w->player;
  if (w->run_state != RUN_PLAYING || p->hp * 100 > p->stats.hp_max * 30) return;
  int a = 70 + (int)(50 * fm_sinf(pulse * 0.4f));
  color_t c = RGBA32(200, 20, 20, a);
  const float t = 7;
  gfx_rect(0, 0, SCREEN_W, t, c);
  gfx_rect(0, SCREEN_H - t, SCREEN_W, SCREEN_H, c);
  gfx_rect(0, t, t, SCREEN_H - t, c);
  gfx_rect(SCREEN_W - t, t, SCREEN_W, SCREEN_H - t, c);
}

void hud_draw(const World *w)
{
  give_way(&vitals_g, w, false, SAFE_X, SAFE_Y, VIT_R, VIT_B);
  give_way(&slots_g, w, true, SLOT_X, SLOT_Y, SAFE_R, SAFE_B);
  give_way(&boss_g, w, true, BOSS_X0, BOSS_Y, BOSS_X1, SAFE_B);
  draw_danger(w);
  draw_enemy_bars(w);
  draw_drop_labels(w);
  draw_boss(w);
  draw_banner(w);
  draw_prompts(w);
  draw_vitals(w);
  draw_slots(w);
  if (w->boss_slot < 0 && !(banner_count > 0 && banner_top))
    gfx_text(FONT_SMALL, ST_WHITE, AL_RIGHT, SAFE_R, SAFE_Y, "Depth %d", w->depth + 1);
}
