// Persistent character profile and its on-cartridge encoding.
//
// The profile is what survives between runs: level, gear, how deep the
// character has descended. It is stored in a 4 kbit EEPROM (512 bytes) as two
// alternating slots, so a write interrupted by power loss can never destroy
// the only good copy.
#ifndef SAVE_H
#define SAVE_H

#include "g_base.h"
#include "items.h"

#define PROFILE_FLAG_CHEST_LEGEND 0x01   // the reliquary's Pyre-Tongue was claimed
#define PROFILE_FLAG_BOSS_LEGEND  0x02   // the Prior's first-kill legendary was claimed

#define PLAYER_LEVEL_CAP 20
#define PLAYER_POTIONS_MAX 4
#define DEPTH_CAP 30

typedef struct {
  uint8_t depth;        // difficulty tier of the next run, 0-based
  uint8_t level;
  uint8_t flags;
  uint8_t potions;
  uint32_t xp;          // progress toward the next level
  uint32_t kills;
  uint16_t deaths;
  uint16_t victories;
  uint32_t best_ticks;  // fastest clear, in simulation ticks; 0 = none yet
  Item equip[EQUIP_SLOTS];
  Item bag[BAG_SLOTS];
} Profile;

void profile_new(Profile *p);
// A character who has cleared the runs above `depth`: the level and rare gear
// the balance simulator assumes there. Depth 0 is profile_new. For the
// simulator and the measuring builds; the game itself never calls it.
void profile_for_depth(Profile *p, int depth, uint32_t seed);
bool profile_valid(const Profile *p);

#define SAVE_SLOT_SIZE 216
#define SAVE_SLOT_COUNT 2
#define SAVE_SLOT_STRIDE 256          // slot B starts at byte 256
#define SAVE_IMAGE_SIZE 512           // whole 4 kbit EEPROM

// Encode a profile into one slot image. `seq` orders the two slots.
void save_encode(const Profile *p, uint32_t seq, uint8_t out[SAVE_SLOT_SIZE]);

// Decode one slot. Returns false if the magic, version, checksum or contents
// are not valid; `out` is untouched in that case.
bool save_decode(const uint8_t in[SAVE_SLOT_SIZE], Profile *out, uint32_t *seq);

// Pick the newest valid slot from a full EEPROM image. Returns the slot index
// (0 or 1) or -1 when neither slot holds a valid save.
int save_pick(const uint8_t image[SAVE_IMAGE_SIZE], Profile *out, uint32_t *seq);

// Which slot the next write should go to, given what save_pick returned.
static inline int save_next_slot(int current) { return current == 0 ? 1 : 0; }

uint32_t save_crc32(const uint8_t *data, size_t len);

#endif
