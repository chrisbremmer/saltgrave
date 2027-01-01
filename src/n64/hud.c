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
#define MAX_LABELS 8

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

static sprite_t *icons[HUD_SLOTS];
static Banner banners[BANNER_QUEUE];
static int banner_count, banner_age;
static LogLine logs[LOG_LINES];
static int notice_age;
static int cd_max[HUD_SLOTS];        // longest cooldown seen since the slot was last ready
static int denied[HUD_SLOTS];        // ticks left of the "cannot use" flash
static float hp_lag, boss_lag;       // trailing bar segments that show recent damage
static uint32_t pulse;
static bool boss_named;              // the title card has been shown for this boss
static int card_x;                   // centre of that card; 0 until it is first drawn
static float vitals_a, slots_a;      // how solid each bottom group is drawn

static const color_t PANEL = {10, 8, 14, 176};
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

// A bronze-capped stud on a corner of the frame.
static void stud(float x, float y)
{
  gfx_rect(x, y, x + 5, y + 5, RGBA32(6, 5, 8, 255));
  gfx_rect(x + 1, y + 1, x + 4, y + 4, RGBA32(150, 122, 78, 255));
  gfx_rect(x + 1, y + 1, x + 3, y + 2, RGBA32(232, 216, 170, 255));
}

// The one frame every panel shares: a dark outline, two pixels of bevelled iron
// lit from the top left, an inner accent line and a stud on each corner.
static void plate(float x0, float y0, float x1, float y1, color_t fill, color_t accent)
{
  const color_t outline = {4, 3, 6, 255}, lit = {128, 120, 112, 255}, dark = {62, 56, 58, 255};
  gfx_rect(x0 + 4, y0 + 4, x1 - 4, y1 - 4, fill);
  gfx_frame_rect(x0, y0, x1, y1, outline);
  gfx_rect(x0 + 1, y0 + 1, x1 - 1, y0 + 3, lit);
  gfx_rect(x0 + 1, y0 + 3, x0 + 3, y1 - 1, lit);
  gfx_rect(x0 + 3, y1 - 3, x1 - 1, y1 - 1, dark);
  gfx_rect(x1 - 3, y0 + 3, x1 - 1, y1 - 3, dark);
  gfx_frame_rect(x0 + 3, y0 + 3, x1 - 3, y1 - 3, accent);
  stud(x0, y0);
  stud(x1 - 5, y0);
  stud(x0, y1 - 5);
  stud(x1 - 5, y1 - 5);
}

void hud_panel(float x0, float y0, float x1, float y1, color_t border)
{
  plate(x0, y0, x1, y1, PLATE, border);
}

void hud_init(void)
{
  icons[SLOT_DODGE] = sprite_load("rom:/icon_dodge.sprite");
  icons[SLOT_SWEEP] = sprite_load("rom:/icon_sweep.sprite");
  icons[SLOT_LANCE] = sprite_load("rom:/icon_lance.sprite");
  icons[SLOT_FLASK] = sprite_load("rom:/icon_potion.sprite");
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
  vitals_a = slots_a = 1.0f;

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
    card_x = 0;
  }

  if (banner_count > 0) {
    if (++banner_age >= banner_life()) {
      memmove(&banners[0], &banners[1], sizeof(Banner) * (BANNER_QUEUE - 1));
      banner_count--;
      banner_age = 0;
    }
  }
  for (int i = 0; i < LOG_LINES; i++)
    if (logs[i].age < LOG_TICKS) logs[i].age++;
  if (notice_age < NOTICE_TICKS) notice_age++;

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

// A colour with its opacity scaled by `a`.
static color_t faded(color_t c, float a)
{
  c.a = (uint8_t)(c.a * a);
  return c;
}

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

// A framed bar: `lag` is drawn pale behind `fill` to show what was just lost.
static void bar(float x, float y, float w, float h, float fill, float lag, color_t color, float a)
{
  gfx_rect(x - 1, y - 1, x + w + 1, y + h + 1, faded(RGBA32(8, 6, 10, 210), a));
  lag = clampf(lag, 0.0f, 1.0f);
  fill = clampf(fill, 0.0f, 1.0f);
  if (lag > fill) gfx_rect(x + w * fill, y, x + w * lag, y + h, faded(RGBA32(235, 225, 200, 255), a));
  if (fill > 0.0f) {
    gfx_rect(x, y, x + w * fill, y + h, faded(color, a));
    gfx_rect(x, y, x + w * fill, y + 2, faded(RGBA32(mini(255, color.r + 50), mini(255, color.g + 50),
                                                     mini(255, color.b + 50), 255), a));
  }
  gfx_frame_rect(x - 1, y - 1, x + w + 1, y + h + 1, faded(EDGE, a));
}

// The two bottom groups, in screen pixels: level and bars, then the skill boxes.
#define SLOT_SIZE 18
#define SLOT_PITCH 20
#define SLOT_Y (SAFE_B - SLOT_SIZE)
#define SLOT_X (SAFE_R - (SLOT_PITCH * (HUD_SLOTS - 1) + SLOT_SIZE))
#define BAR_X (SAFE_X + 17)
#define BAR_W 70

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

static bool group_covers(const World *w, float x0, float y0, float x1, float y1)
{
  if (body_in(w->player.pos, 1.6f, 9, x0, y0, x1, y1)) return true;
  for (int i = 0; i < MAX_ENEMIES; i++) {
    const Enemy *e = &w->enemies[i];
    if (!enemy_alive(e)) continue;
    if (body_in(e->pos, scene_enemy_head(e).y, e->type == EN_BOSS ? 24 : 10, x0, y0, x1, y1)) return true;
  }
  return false;
}

// A group gives way to whoever stands under it, easing over a few frames.
static void ease_group(float *a, bool covered)
{
  *a += clampf((covered ? 0.6f : 1.0f) - *a, -0.14f, 0.14f);
}

static void draw_vitals(const World *w)
{
  const Player *p = &w->player;
  int hp_max = maxi(1, p->stats.hp_max);
  const float a = vitals_a, x = BAR_X;
  char buf[32];

  // Kept short and low, so as little of the fight as possible is behind it.
  bar(x, 199, BAR_W, 11, (float)p->hp / hp_max, hp_lag / hp_max, RGBA32(190, 34, 30, 255), a);
  snprintf(buf, sizeof(buf), "%d/%d", maxi(0, p->hp), hp_max);
  text_a(ST_WHITE, a, AL_CENTER, x + BAR_W * 0.5f, 199, buf);

  const float ew = BAR_W;
  bar(x, 213, ew, 4, (float)p->ember / EMBER_MAX, 0, RGBA32(235, 120, 30, 255), a);
  // Notches at the two ability costs.
  gfx_rect(x + ew * LANCE_COST / EMBER_MAX, 213, x + ew * LANCE_COST / EMBER_MAX + 1, 217, faded(RGBA32(20, 12, 8, 255), a));
  gfx_rect(x + ew * SWEEP_COST / EMBER_MAX, 213, x + ew * SWEEP_COST / EMBER_MAX + 1, 217, faded(RGBA32(20, 12, 8, 255), a));
  snprintf(buf, sizeof(buf), "%d", p->ember);
  text_a(ST_EMBER, a, AL_LEFT, x + ew + 4, 210, buf);

  // The level stands to the left of the experience it is gaining.
  snprintf(buf, sizeof(buf), "%d", p->level);
  text_a(ST_GOLD, a, AL_RIGHT, x - 3, 214, buf);
  if (p->level < PLAYER_LEVEL_CAP)
    bar(x, 220, BAR_W, 3, (float)p->xp / (float)maxi(1, (int)xp_needed(p->level)), 0, RGBA32(200, 170, 80, 255), a);
}

static void draw_slots(const World *w)
{
  const Player *p = &w->player;
  static const char *const button[HUD_SLOTS] = {"B", "Z", "R", "C"};
  static const color_t tint[HUD_SLOTS] = {
    {215, 220, 235, 255}, {255, 140, 50, 255}, {255, 205, 95, 255}, {235, 70, 65, 255}};
  const int cd[HUD_SLOTS] = {p->dodge_cd, p->sweep_cd, p->lance_cd, p->potion_cd};
  const bool afford[HUD_SLOTS] = {true, p->ember >= SWEEP_COST, p->ember >= LANCE_COST, p->potions > 0};
  const float size = SLOT_SIZE, y = SLOT_Y, a = slots_a;

  for (int i = 0; i < HUD_SLOTS; i++) {
    float x = SLOT_X + SLOT_PITCH * i;
    bool ready = afford[i] && cd[i] == 0;
    color_t frame = denied[i] > 0 ? RGBA32(240, 60, 50, 255) : ready ? tint[i] : RGBA32(70, 66, 62, 255);
    gfx_rect(x, y, x + size, y + size, faded(PANEL, a));
    gfx_sprite(icons[i], x + 1, y + 1, faded(afford[i] ? tint[i] : RGBA32(84, 84, 96, 255), a));
    if (cd[i] > 0 && cd_max[i] > 0)
      gfx_rect(x + 1, y + 1, x + size - 1, y + 1 + (size - 2) * cd[i] / cd_max[i], faded(RGBA32(0, 0, 0, 170), a));
    gfx_frame_rect(x, y, x + size, y + size, faded(frame, a));
    // The button's letter sits astride the top edge of its box.
    text_a(ready ? ST_WHITE : ST_GREY, a, AL_CENTER, x + size * 0.5f, y - 7, button[i]);
    if (i == SLOT_FLASK) {
      char buf[8];
      snprintf(buf, sizeof(buf), "%d", p->potions);
      text_a(p->potions > 0 ? ST_WHITE : ST_RED, a, AL_RIGHT, x + size, y + size - 10, buf);
    }
  }
}

static void draw_boss(const World *w)
{
  if (w->boss_slot < 0) return;
  const Enemy *b = &w->enemies[w->boss_slot];
  if (!enemy_alive(b)) return;
  float hp_max = (float)maxi(1, b->hp_max);
  // Phase two stays in the Prior's bone and teal: the name pales, the bar and
  // its frame brighten and beat, and a sigil appears on either side.
  float beat = b->phase ? 0.5f + 0.5f * fm_sinf(pulse * 0.3f) : 0.0f;
  color_t fill = b->phase ? RGBA32(120 + (int)(50 * beat), 215 + (int)(25 * beat), 195 + (int)(25 * beat), 255)
                          : RGBA32(40, 170, 150, 255);
  color_t accent = b->phase ? RGBA32(110, 200 + (int)(55 * beat), 185 + (int)(50 * beat), 255)
                            : RGBA32(36, 92, 86, 255);
  // His title card has the top of the screen to itself first.
  if (banner_count > 0 && banners[0].card) return;
  // Kept to one short line and a thin bar: he stands under it for the whole fight.
  plate(52, 28, 268, 40, RGBA32(8, 8, 12, 200), accent);
  gfx_text(FONT_SMALL, b->phase ? ST_WHITE : ST_TEAL, AL_CENTER, SCREEN_W / 2, SAFE_Y, "%s", ENEMY_DEF[EN_BOSS].name);
  bar(60, 32, 200, 4, b->hp / hp_max, boss_lag / hp_max, fill, 1.0f);
  gfx_rect(160, 32, 161, 36, RGBA32(10, 8, 12, 255));    // the half-way mark where the Prior turns
  if (b->phase) {
    float half = hud_text_width(FONT_SMALL, ENEMY_DEF[EN_BOSS].name) * 0.5f + 9;
    for (int side = -1; side <= 1; side += 2) {
      float x = SCREEN_W / 2 + side * half, y = SAFE_Y + 5;
      gfx_rect(x - 1, y - 4, x + 1, y + 4, accent);
      gfx_rect(x - 2, y - 2, x + 2, y + 2, accent);
      gfx_rect(x - 4, y - 1, x + 4, y + 1, accent);
    }
  }
}

static void draw_enemy_bars(const World *w)
{
  for (int i = 0; i < MAX_ENEMIES; i++) {
    const Enemy *e = &w->enemies[i];
    if (!enemy_targetable(e) || e->type == EN_BOSS || e->hp >= e->hp_max) continue;
    if (!levelmesh_visible(e->pos, 1.0f)) continue;
    float sx, sy;
    if (!gfx_project(scene_enemy_head(e), &sx, &sy)) continue;
    float half = (e->type == EN_BRUTE ? 13 : 9) + (e->elite ? 3 : 0);
    sy -= 10;                                   // clear of the crown, which leans up-screen
    if (sx < SAFE_X + half || sx > SAFE_R - half || sy < SAFE_Y || sy > SAFE_B - 50) continue;
    float fill = clampf((float)e->hp / (float)maxi(1, e->hp_max), 0.0f, 1.0f);
    gfx_rect(sx - half - 1, sy - 1, sx + half + 1, sy + 3, e->elite ? RGBA32(232, 192, 88, 255) : RGBA32(8, 6, 10, 220));
    gfx_rect(sx - half, sy, sx + half, sy + 2, RGBA32(40, 14, 14, 255));
    gfx_rect(sx - half, sy, sx - half + 2 * half * fill, sy + 2, RGBA32(220, 50, 40, 255));
  }
}

// Names over loot on the floor, nudged apart so a pile of drops stays legible.
static void draw_drop_labels(const World *w)
{
  struct { float x0, y0, x1; } placed[MAX_LABELS];
  int n = 0;
  char name[36];
  for (int i = 0; i < MAX_DROPS && n < MAX_LABELS; i++) {
    const Drop *d = &w->drops[i];
    if (!d->active || d->kind != DROP_ITEM || d->age < 10) continue;
    if (v2_dist2(d->pos, w->player.pos) > 11.0f * 11.0f) continue;
    float sx, sy;
    if (!gfx_project(v3(d->pos.x, 1.2f, d->pos.z), &sx, &sy)) continue;
    item_name(&d->item, name, sizeof(name));
    float half = hud_text_width(FONT_SMALL, name) * 0.5f + 3;
    sx = clampf(sx, SAFE_X + half, SAFE_R - half);
    if (sy < SAFE_Y + 30 || sy > SAFE_B - 56) continue;
    for (int pass = 0; pass < MAX_LABELS; pass++) {
      bool moved = false;
      for (int k = 0; k < n; k++) {
        if (sx + half > placed[k].x0 && sx - half < placed[k].x1 && fabsf(sy - placed[k].y0) < 13) {
          sy = placed[k].y0 - 13;
          moved = true;
        }
      }
      if (!moved) break;
    }
    if (sy < SAFE_Y + 30) continue;
    placed[n].x0 = sx - half;
    placed[n].x1 = sx + half;
    placed[n].y0 = sy;
    n++;
    gfx_rect(sx - half, sy - 1, sx + half, sy + 12, RGBA32(6, 5, 9, 170));
    gfx_text(FONT_SMALL, hud_rarity_style(d->item.rarity), AL_CENTER, sx, sy, "%s", name);
  }
}

// The card goes in the top corner away from where the Prior is rising, chosen
// once so that it does not jump about while he walks.
static void place_card(const World *w)
{
  if (card_x || banner_count == 0 || !banners[0].card || w->boss_slot < 0) return;
  float sx = 0, sy = 0;
  V2 at = w->enemies[w->boss_slot].pos;
  gfx_project(v3(at.x, 1.5f, at.z), &sx, &sy);
  card_x = sx >= SCREEN_W / 2 ? SAFE_X + 88 : SAFE_R - 88;
}

static void draw_banner(void)
{
  if (banner_count == 0) return;
  const Banner *b = &banners[0];
  int life = banner_life();
  if (b->card) {                            // high up, above where he rises
    int cx = card_x ? card_x : SAFE_X + 88;
    plate(cx - 88, SAFE_Y + 2, cx + 88, SAFE_Y + 40, RGBA32(9, 8, 13, 200), gfx_style_color(b->style));
    gfx_text(FONT_BIG, b->style, AL_CENTER, cx, SAFE_Y + 5, "%s", b->title);
    gfx_text(FONT_SMALL, ST_WHITE, AL_CENTER, cx, SAFE_Y + 24, "%s", b->sub);
    return;
  }
  bool faint = banner_age < 2 || banner_age > life - 6;
  float half = fmaxf(hud_text_width(FONT_BIG, b->title), hud_text_width(FONT_SMALL, b->sub)) * 0.5f + 12;
  half = fminf(half + 4, (SAFE_R - SAFE_X) * 0.5f);
  float y = boss_lag > 0 ? 46 : 20;         // a strip at the top, clear of the fight
  float y1 = y + (b->sub[0] ? 35 : 23);
  if (faint) gfx_rect(160 - half, y - 4, 160 + half, y1, RGBA32(6, 5, 9, 80));   // arriving or leaving
  else plate(160 - half, y - 4, 160 + half, y1, RGBA32(9, 8, 13, 176), gfx_style_color(b->style));
  gfx_text(FONT_BIG, faint ? ST_DIM : b->style, AL_CENTER, 160, y, "%s", b->title);
  if (b->sub[0]) gfx_text(FONT_SMALL, faint ? ST_DIM : ST_WHITE, AL_CENTER, 160, y + 20, "%s", b->sub);
}

static void prompt(int style, const char *text)
{
  float half = hud_text_width(FONT_SMALL, text) * 0.5f + 6;
  gfx_rect(160 - half, 159, 160 + half, 175, RGBA32(6, 5, 9, 170));
  gfx_text(FONT_SMALL, style, AL_CENTER, 160, 161, "%s", text);
}

static void draw_prompts(const World *w)
{
  const Player *p = &w->player;
  if (notice_age < NOTICE_TICKS) {
    prompt(ST_RED, "Your bag is full - Start to make room");
  } else if (w->exit_active) {
    float d = v2_dist(p->pos, w->exit_pos);
    if (d < 1.5f) {
      prompt(ST_TEAL, "Descending");
      bar(120, 177, 80, 3, w->exit_charge / (float)SEC(1.5f), 0, RGBA32(80, 220, 200, 255), 1.0f);
    } else if (d < 16.0f) {
      prompt(ST_TEAL, "Stand in the sigil to descend");
    }
  } else if (w->chest_state == CHEST_CLOSED && v2_dist(p->pos, w->level.chest_pos) < 10.0f) {
    prompt(ST_GOLD, "The reliquary is unsealed");
  }

  for (int i = 0; i < LOG_LINES; i++) {
    const LogLine *l = &logs[i];
    if (l->age >= LOG_TICKS) continue;
    // Solid until the last quarter second, then gone.
    char buf[sizeof(l->text) + 2] = "+ ";
    strcat(buf, l->text);
    float a = fminf(1.0f, (float)(LOG_TICKS - l->age) / (TICK_HZ / 4.0f));
    text_a(l->style, a, AL_LEFT, SAFE_X, 120 + 13 * i, buf);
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
  draw_danger(w);
  draw_enemy_bars(w);
  draw_drop_labels(w);
  draw_boss(w);
  place_card(w);
  draw_banner();
  draw_prompts(w);
  ease_group(&vitals_a, group_covers(w, SAFE_X, 198, BAR_X + BAR_W + 18, SAFE_B));
  ease_group(&slots_a, group_covers(w, SLOT_X, SLOT_Y - 7, SAFE_R, SAFE_B));
  draw_vitals(w);
  draw_slots(w);
  if (w->boss_slot < 0 && banner_count == 0)
    gfx_text(FONT_SMALL, ST_WHITE, AL_RIGHT, SAFE_R, SAFE_Y, "Depth %d", w->depth + 1);
}
