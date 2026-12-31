// Loot: randomized equipment with rarity tiers, affixes and legendary powers.
#ifndef ITEMS_H
#define ITEMS_H

#include "g_base.h"

typedef enum {
  SLOT_NONE = 0,     // empty inventory cell
  SLOT_WEAPON,
  SLOT_ARMOR,
  SLOT_CHARM,
  SLOT_COUNT
} ItemSlot;

typedef enum {
  RARITY_COMMON = 0,
  RARITY_MAGIC,
  RARITY_RARE,
  RARITY_LEGENDARY,
  RARITY_COUNT
} Rarity;

typedef enum {
  AF_NONE = 0,
  AF_DAMAGE,     // +% weapon damage
  AF_ASPD,       // +% attack speed
  AF_CRIT,       // +% critical strike chance
  AF_LIFE,       // + maximum life
  AF_ARMOR,      // + armor
  AF_MOVE,       // +% movement speed
  AF_EMBER,      // + Ember per hit
  AF_LEECH,      // + life per hit
  AF_BURN,       // +% burn damage
  AF_DODGE,      // -% dodge cooldown
  AF_COUNT
} AffixType;

// Legendary powers. Each one changes how an ability behaves, not just a number.
typedef enum {
  LEG_NONE = 0,
  LEG_PYRE_TONGUE,   // weapon: third combo strike throws a wave of fire
  LEG_TRIDENT_SIGIL, // charm: Brand Lance splits into three
  LEG_EMBERWAKE,     // armor: dodging leaves a burning trail
  LEG_COUNT
} LegendPower;

#define ITEM_MAX_AFFIX 3

// 12 bytes, no padding: the save file stores these verbatim.
typedef struct {
  uint8_t slot;       // ItemSlot; SLOT_NONE = empty
  uint8_t rarity;     // Rarity
  uint8_t ilvl;
  uint8_t legend;     // LegendPower
  uint8_t base;       // base-name index
  uint8_t name_seed;  // picks the generated name for magic/rare items
  uint8_t aff_type[ITEM_MAX_AFFIX];
  uint8_t aff_val[ITEM_MAX_AFFIX];
} Item;

#define EQUIP_SLOTS 3   // weapon, armor, charm (index = slot - 1)
#define BAG_SLOTS 12

// Everything gear and level contribute, flattened for the combat code.
typedef struct {
  int dmg_min, dmg_max;
  int hp_max;
  int armor;            // damage taken *= 60 / (60 + armor)
  int crit_pct;
  int aspd_pct;
  int move_pct;
  int ember_on_hit;
  int life_on_hit;
  int burn_pct;
  int dodge_cd_pct;
  bool legend[LEG_COUNT];
} Stats;

static inline bool item_empty(const Item *it) { return it->slot == SLOT_NONE; }

// Starting gear for a new character.
Item item_starter(ItemSlot slot);

// Roll a random item. `rarity_floor` forces at least that rarity; `luck`
// (0-100) shifts the odds toward better tiers. slot = SLOT_NONE picks one.
Item item_roll(Rng *rng, int ilvl, ItemSlot slot, Rarity rarity_floor, int luck);

// Build a specific legendary.
Item item_legendary(Rng *rng, LegendPower power, int ilvl);

int item_weapon_min(const Item *it);
int item_weapon_max(const Item *it);
int item_armor_base(const Item *it);

void stats_compute(Stats *out, const Item equip[EQUIP_SLOTS], int level);

// Rough power rating, used for auto-equip and "better/worse" hints in the UI.
int item_score(const Item *it);

// Text for the UI. Buffers are always NUL-terminated.
void item_name(const Item *it, char *buf, size_t size);
void item_affix_text(const Item *it, int index, char *buf, size_t size);
const char *item_legend_text(const Item *it);
const char *item_slot_name(ItemSlot slot);
const char *item_rarity_name(Rarity rarity);

bool item_valid(const Item *it);

#endif
