// Cartridge saves on a 4 kbit EEPROM.
#include <libdragon.h>
#include "savefile.h"

#define INDICATOR_MIN_FRAMES 40   // keep "Saving" up long enough to be read

static eeprom_type_t type;
static bool have_profile;
static Profile stored;
static int slot = -1;             // slot holding the newest save, or -1
static uint32_t seq;
static int indicator_frames;

void savefile_init(void)
{
  type = eeprom_present();
  have_profile = false;
  slot = -1;
  seq = 0;
  if (type == EEPROM_NONE) return;

  uint8_t image[SAVE_IMAGE_SIZE];
  eeprom_read_bytes(image, 0, sizeof(image));
  slot = save_pick(image, &stored, &seq);
  have_profile = slot >= 0;
}

bool savefile_available(void) { return type != EEPROM_NONE; }

const char *savefile_type_name(void)
{
  return type == EEPROM_4K ? "4k" : type == EEPROM_16K ? "16k" : "none";
}

bool savefile_load(Profile *out)
{
  if (!have_profile) return false;
  *out = stored;
  return true;
}

bool savefile_write(const Profile *p)
{
  if (!savefile_available()) return false;
  uint8_t buf[SAVE_SLOT_SIZE];
  // While an earlier save is still being flushed, write over that same slot so
  // the last complete copy is never touched.
  int next = (slot >= 0 && eeprom_is_busy()) ? slot : save_next_slot(slot);
  save_encode(p, seq + 1, buf);
  eeprom_write_bytes(buf, (size_t)next * SAVE_SLOT_STRIDE, sizeof(buf));
  slot = next;
  seq++;
  stored = *p;
  have_profile = true;
  indicator_frames = INDICATOR_MIN_FRAMES;
  return true;
}

uint32_t savefile_seq(void) { return seq; }

void savefile_frame(void)
{
  if (indicator_frames > 0) indicator_frames--;
}

bool savefile_indicator(void)
{
  return indicator_frames > 0 || (savefile_available() && eeprom_is_busy());
}
