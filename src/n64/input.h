// Controller input for port 1: turns the pad into the simulation's Input for
// gameplay, and into edge-triggered, key-repeating actions for menus.
#ifndef INPUT_H
#define INPUT_H

#include "game/world.h"

typedef struct {
  bool up, down, left, right;   // pressed, or auto-repeating while held
  bool ok;                      // A
  bool back;                    // B
  bool start;                   // Start
  bool discard;                 // C-left
  bool perf;                    // L
  bool any;                     // any face button or Start
} MenuInput;

// Read the pad. Call once per displayed frame.
void input_poll(void);

// Input for one simulation tick. Buttons pressed since the last call count as
// held for this tick, so a tap between two ticks is never lost.
Input input_game(void);
// Forget pending presses and ignore buttons that are down right now until they
// are released; call when gameplay starts or resumes.
void input_flush(void);

// This frame's menu actions.
const MenuInput *input_menu(void);

// Controller mapping: one action per line for documentation, and a two-line
// summary short enough for the title screen.
const char *input_mapping_text(void);
const char *input_mapping_brief(int line);

#endif
