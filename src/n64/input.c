// Controller input for port 1.
//
// The camera is fixed and looks toward (-1, -1) on the ground plane, so "up"
// on the stick means north-west in the world and "right" means north-east.
#include <libdragon.h>
#include "input.h"

#define STICK_DEAD 12.0f      // raw units ignored around the centre
#define STICK_FULL 85.0f      // raw units that count as full tilt
#define MENU_TILT 48          // raw units that count as a menu direction
#define REPEAT_DELAY 12       // frames before a held direction repeats
#define REPEAT_RATE 4         // frames between repeats

static joypad_inputs_t pad;
static uint8_t held_now;      // BTN_* held this frame
static uint8_t latched;       // BTN_* pressed since the last input_game()
static MenuInput menu;
static int repeat_frames[4];  // up, down, left, right

static uint8_t ignore_mask;

static uint8_t game_buttons(joypad_buttons_t b)
{
  uint8_t m = 0;
  if (b.a) m |= BTN_ATTACK;
  if (b.b) m |= BTN_DODGE;
  if (b.z) m |= BTN_SWEEP;
  if (b.r) m |= BTN_LANCE;
  if (b.c_down) m |= BTN_POTION;
  return m;
}

static bool repeating(int index, bool down)
{
  if (!down) {
    repeat_frames[index] = 0;
    return false;
  }
  int f = repeat_frames[index]++;
  return f == 0 || (f >= REPEAT_DELAY && (f - REPEAT_DELAY) % REPEAT_RATE == 0);
}

void input_poll(void)
{
  joypad_poll();
  pad = joypad_get_inputs(JOYPAD_PORT_1);
  joypad_buttons_t pressed = joypad_get_buttons_pressed(JOYPAD_PORT_1);

  // A button held through a screen change counts again only once it is released.
  uint8_t down = game_buttons(pad.btn);
  ignore_mask &= down;
  held_now = down & (uint8_t)~ignore_mask;
  latched |= game_buttons(pressed) & (uint8_t)~ignore_mask;

  menu.up = repeating(0, pad.btn.d_up || pad.stick_y > MENU_TILT);
  menu.down = repeating(1, pad.btn.d_down || pad.stick_y < -MENU_TILT);
  menu.left = repeating(2, pad.btn.d_left || pad.stick_x < -MENU_TILT);
  menu.right = repeating(3, pad.btn.d_right || pad.stick_x > MENU_TILT);
  menu.ok = pressed.a;
  menu.back = pressed.b;
  menu.start = pressed.start;
  menu.discard = pressed.c_left;
  menu.perf = pressed.l;
  menu.any = pressed.a || pressed.b || pressed.start;
}

Input input_game(void)
{
  // Screen-space direction: analog stick with a dead zone, or the D-pad.
  float sx = pad.stick_x, sy = pad.stick_y;
  float len = sqrtf(sx * sx + sy * sy);
  float mag = clampf((len - STICK_DEAD) / (STICK_FULL - STICK_DEAD), 0.0f, 1.0f);
  if (mag > 0.0f) {
    sx = sx / len * mag;
    sy = sy / len * mag;
  } else {
    sx = (pad.btn.d_right ? 1.0f : 0.0f) - (pad.btn.d_left ? 1.0f : 0.0f);
    sy = (pad.btn.d_up ? 1.0f : 0.0f) - (pad.btn.d_down ? 1.0f : 0.0f);
    if (sx != 0.0f && sy != 0.0f) {
      sx *= 0.70711f;
      sy *= 0.70711f;
    }
  }

  // Screen-up is (-1, -1) / sqrt(2) in the world; screen-right is (1, -1) / sqrt(2).
  Input in = {
    .move = v2((sx - sy) * 0.70711f, (-sx - sy) * 0.70711f),
    .held = (uint8_t)(held_now | latched),
  };
  latched = 0;
  return in;
}

void input_flush(void)
{
  latched = 0;
  held_now = 0;
  ignore_mask = game_buttons(pad.btn);
}

const MenuInput *input_menu(void) { return &menu; }

const char *input_mapping_text(void)
{
  return "Control Stick / D-Pad: move\n"
         "A: attack (three-hit combo)\n"
         "B: dodge roll\n"
         "Z: Cinder Sweep (35 Ember)\n"
         "R: Brand Lance (25 Ember)\n"
         "C-Down: drink a flask\n"
         "Start: inventory\n"
         "L: performance overlay\n"
         "Inventory - A: equip, C-Left twice: discard, B or Start: close";
}

const char *input_mapping_brief(int line)
{
  return line == 0 ? "A Attack   B Dodge   Z Cinder Sweep   R Brand Lance"
                   : "C-Down Flask   Start Inventory";
}
