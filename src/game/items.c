#include "items.h"
#include <stdio.h>

#define SM_W (1 << SLOT_WEAPON)
#define SM_A (1 << SLOT_ARMOR)
#define SM_C (1 << SLOT_CHARM)

typedef struct {
  const char *fmt;      // printf format taking the rolled value
  const char *prefix;   // name prefix for magic items
  uint8_t lo, hi;       // roll range at item level 1
  uint8_t per_level;    // added per item level above 1 (x0.5)
  uint8_t slots;        // bitmask of slots that can roll it
  uint8_t weight;       // score per point, for item_score
} AffixDef;

static const AffixDef AFFIX[AF_COUNT] = {
  [AF_NONE]   = {"", "", 0, 0, 0, 0, 0},
  [AF_DAMAGE] = {"+%d%% Damage",         "Cruel",      8, 18, 1, SM_W | SM_C, 6},
  [AF_ASPD]   = {"+%d%% Attack Speed",   "Quick",      6, 14, 0, SM_W | SM_C, 6},
  [AF_CRIT]   = {"+%d%% Crit Chance",    "Keen",       4, 10, 0, SM_W | SM_C, 7},
  [AF_LIFE]   = {"+%d Life",             "Stout",     10, 24, 6, SM_A | SM_C, 3},
  [AF_ARMOR]  = {"+%d Armor",            "Warded",     4, 10, 2, SM_A,        6},
  [AF_MOVE]   = {"+%d%% Move Speed",     "Fleet",      4, 10, 0, SM_A | SM_C, 5},
  [AF_EMBER]  = {"+%d Ember per Hit",    "Smoldering", 2,  5, 0, SM_W | SM_C, 12},
  [AF_LEECH]  = {"+%d Life per Hit",     "Thirsting",  1,  3, 0, SM_W | SM_C, 22},
  [AF_BURN]   = {"+%d%% Burn Damage",    "Searing",   20, 50, 0, SM_W | SM_C, 1},
  [AF_DODGE]  = {"-%d%% Dodge Cooldown", "Nimble",     8, 20, 0, SM_A | SM_C, 3},
};

static const char *const BASE_WEAPON[] = {
  "Billhook", "Grave Spade", "Tide Glaive", "Sexton Cleaver", "Brine Halberd"};
static const char *const BASE_ARMOR[] = {
  "Salt Habit", "Wader Hauberk", "Ossuary Plate", "Drowned Vestment"};
static const char *const BASE_CHARM[] = {
  "Knucklebone", "Votive Lamp", "Glass Rosary", "Tide Coin"};

static const char *const RARE_FIRST[] = {
  "Grim", "Hollow", "Brine", "Wrack", "Dirge", "Pale", "Ashen", "Sunken"};
static const char *const RARE_WEAPON[] = {"Bite", "Reaver", "Hook", "Edge"};
static const char *const RARE_ARMOR[] = {"Shroud", "Carapace", "Mantle", "Ward"};
static const char *const RARE_CHARM[] = {"Eye", "Whisper", "Knot", "Relic"};

static const char *const LEGEND_NAME[LEG_COUNT] = {
  "", "Pyre-Tongue", "Trident Sigil", "Emberwake Mantle"};
static const char *const LEGEND_TEXT[LEG_COUNT] = {
  "",
  "Third strike hurls a wave of fire",
  "Brand Lance splits in three",
  "Dodging leaves a burning wake"};
static const uint8_t LEGEND_SLOT[LEG_COUNT] = {
  SLOT_NONE, SLOT_WEAPON, SLOT_CHARM, SLOT_ARMOR};

static const int RARITY_DMG_PCT[RARITY_COUNT] = {0, 5, 10, 20};

static int base_count(ItemSlot slot)
{
  switch (slot) {
    case SLOT_WEAPON: return COUNT_OF(BASE_WEAPON);
    case SLOT_ARMOR:  return COUNT_OF(BASE_ARMOR);
    case SLOT_CHARM:  return COUNT_OF(BASE_CHARM);
    default:          return 1;
  }
}

static const char *base_name(const Item *it)
{
  int n = base_count((ItemSlot)it->slot);
  int i = it->base % n;
  switch (it->slot) {
    case SLOT_WEAPON: return BASE_WEAPON[i];
    case SLOT_ARMOR:  return BASE_ARMOR[i];
    case SLOT_CHARM:  return BASE_CHARM[i];
    default:          return "";
  }
}

static uint8_t base_for_level(ItemSlot slot, int ilvl)
{
  return (uint8_t)clampi((ilvl - 1) / 3, 0, base_count(slot) - 1);
}

Item item_starter(ItemSlot slot)
{
  Item it;
  memset(&it, 0, sizeof(it));
  it.slot = (uint8_t)slot;
  it.rarity = RARITY_COMMON;
  it.ilvl = 1;
  return it;
}

static void roll_affixes(Rng *rng, Item *it, int count)
{
  for (int n = 0; n < count && n < ITEM_MAX_AFFIX; n++) {
    // Pick an affix this slot allows and the item does not already have.
    for (int tries = 0; tries < 32; tries++) {
      int a = rng_range(rng, 1, AF_COUNT - 1);
      if (!(AFFIX[a].slots & (1 << it->slot))) continue;
      bool dup = false;
      for (int k = 0; k < n; k++) dup |= (it->aff_type[k] == a);
      if (dup) continue;
      int v = rng_range(rng, AFFIX[a].lo, AFFIX[a].hi) +
              (AFFIX[a].per_level * (it->ilvl - 1)) / 2;
      it->aff_type[n] = (uint8_t)a;
      it->aff_val[n] = (uint8_t)clampi(v, 1, 250);
      break;
    }
  }
}

Item item_roll(Rng *rng, int ilvl, ItemSlot slot, Rarity rarity_floor, int luck)
{
  Item it;
  memset(&it, 0, sizeof(it));
  if (slot == SLOT_NONE) slot = (ItemSlot)rng_range(rng, SLOT_WEAPON, SLOT_CHARM);
  it.slot = (uint8_t)slot;
  it.ilvl = (uint8_t)clampi(ilvl, 1, 60);
  it.base = base_for_level(slot, it.ilvl);
  it.name_seed = (uint8_t)rng_u32(rng);

  int roll = rng_range(rng, 0, 999);
  Rarity rarity = RARITY_COMMON;
  if (roll < 15 + luck * 2) rarity = RARITY_LEGENDARY;
  else if (roll < 140 + luck * 5) rarity = RARITY_RARE;
  else if (roll < 480 + luck * 4) rarity = RARITY_MAGIC;
  if (rarity < rarity_floor) rarity = rarity_floor;
  it.rarity = (uint8_t)rarity;

  switch (rarity) {
    case RARITY_MAGIC: roll_affixes(rng, &it, 1); break;
    case RARITY_RARE:  roll_affixes(rng, &it, rng_range(rng, 2, 3)); break;
    case RARITY_LEGENDARY:
      for (int p = 1; p < LEG_COUNT; p++)
        if (LEGEND_SLOT[p] == slot) it.legend = (uint8_t)p;
      roll_affixes(rng, &it, 2);
      break;
    default: break;
  }
  return it;
}

Item item_legendary(Rng *rng, LegendPower power, int ilvl)
{
  Item it;
  memset(&it, 0, sizeof(it));
  it.slot = LEGEND_SLOT[power];
  it.rarity = RARITY_LEGENDARY;
  it.ilvl = (uint8_t)clampi(ilvl, 1, 60);
  it.base = base_for_level((ItemSlot)it.slot, it.ilvl);
  it.legend = (uint8_t)power;
  it.name_seed = (uint8_t)rng_u32(rng);
  roll_affixes(rng, &it, 2);
  return it;
}

int item_weapon_min(const Item *it)
{
  if (it->slot != SLOT_WEAPON) return 0;
  return (9 + it->ilvl) * (100 + RARITY_DMG_PCT[it->rarity % RARITY_COUNT]) / 100;
}

int item_weapon_max(const Item *it)
{
  if (it->slot != SLOT_WEAPON) return 0;
  return (13 + 2 * it->ilvl) * (100 + RARITY_DMG_PCT[it->rarity % RARITY_COUNT]) / 100;
}

int item_armor_base(const Item *it)
{
  if (it->slot != SLOT_ARMOR) return 0;
  return 5 + it->ilvl + 2 * it->rarity;
}

void stats_compute(Stats *out, const Item equip[EQUIP_SLOTS], int level)
{
  memset(out, 0, sizeof(*out));
  int dmg_pct = 4 * (level - 1);
  out->hp_max = 100 + 10 * (level - 1);
  out->crit_pct = 5;
  int wmin = 4, wmax = 6;   // bare hands
  for (int s = 0; s < EQUIP_SLOTS; s++) {
    const Item *it = &equip[s];
    if (item_empty(it)) continue;
    if (it->slot == SLOT_WEAPON) { wmin = item_weapon_min(it); wmax = item_weapon_max(it); }
    out->armor += item_armor_base(it);
    if (it->legend < LEG_COUNT) out->legend[it->legend] = true;
    for (int k = 0; k < ITEM_MAX_AFFIX; k++) {
      int v = it->aff_val[k];
      switch (it->aff_type[k]) {
        case AF_DAMAGE: dmg_pct += v; break;
        case AF_ASPD:   out->aspd_pct += v; break;
        case AF_CRIT:   out->crit_pct += v; break;
        case AF_LIFE:   out->hp_max += v; break;
        case AF_ARMOR:  out->armor += v; break;
        case AF_MOVE:   out->move_pct += v; break;
        case AF_EMBER:  out->ember_on_hit += v; break;
        case AF_LEECH:  out->life_on_hit += v; break;
        case AF_BURN:   out->burn_pct += v; break;
        case AF_DODGE:  out->dodge_cd_pct += v; break;
        default: break;
      }
    }
  }
  out->legend[LEG_NONE] = false;
  out->dmg_min = wmin * (100 + dmg_pct) / 100;
  out->dmg_max = wmax * (100 + dmg_pct) / 100;
  // Caps keep stacked affixes from breaking the timing-based combat.
  out->aspd_pct = mini(out->aspd_pct, 60);
  out->move_pct = mini(out->move_pct, 40);
  out->crit_pct = mini(out->crit_pct, 60);
  out->dodge_cd_pct = mini(out->dodge_cd_pct, 50);
}

int item_score(const Item *it)
{
  if (item_empty(it)) return 0;
  int score = 0;
  if (it->slot == SLOT_WEAPON) score += (item_weapon_min(it) + item_weapon_max(it)) * 6;
  if (it->slot == SLOT_ARMOR) score += item_armor_base(it) * 8;
  for (int k = 0; k < ITEM_MAX_AFFIX; k++)
    if (it->aff_type[k] < AF_COUNT) score += AFFIX[it->aff_type[k]].weight * it->aff_val[k];
  if (it->legend) score += 250;
  return score;
}

void item_name(const Item *it, char *buf, size_t size)
{
  if (size == 0) return;
  buf[0] = 0;
  if (item_empty(it)) return;
  if (it->rarity == RARITY_LEGENDARY && it->legend && it->legend < LEG_COUNT) {
    snprintf(buf, size, "%s", LEGEND_NAME[it->legend]);
  } else if (it->rarity == RARITY_RARE) {
    const char *first = RARE_FIRST[it->name_seed % COUNT_OF(RARE_FIRST)];
    int n = (it->name_seed >> 3) % 4;
    const char *second = it->slot == SLOT_WEAPON ? RARE_WEAPON[n]
                       : it->slot == SLOT_ARMOR  ? RARE_ARMOR[n]
                                                 : RARE_CHARM[n];
    snprintf(buf, size, "%s %s", first, second);
  } else if (it->rarity == RARITY_MAGIC && it->aff_type[0] && it->aff_type[0] < AF_COUNT) {
    snprintf(buf, size, "%s %s", AFFIX[it->aff_type[0]].prefix, base_name(it));
  } else {
    snprintf(buf, size, "%s", base_name(it));
  }
}

void item_affix_text(const Item *it, int index, char *buf, size_t size)
{
  if (size == 0) return;
  buf[0] = 0;
  if (index < 0 || index >= ITEM_MAX_AFFIX) return;
  int a = it->aff_type[index];
  if (a <= AF_NONE || a >= AF_COUNT) return;
  snprintf(buf, size, AFFIX[a].fmt, (int)it->aff_val[index]);
}

const char *item_legend_text(const Item *it)
{
  return it->legend < LEG_COUNT ? LEGEND_TEXT[it->legend] : "";
}

const char *item_slot_name(ItemSlot slot)
{
  static const char *const names[SLOT_COUNT] = {"", "Weapon", "Armor", "Charm"};
  return slot < SLOT_COUNT ? names[slot] : "";
}

const char *item_rarity_name(Rarity rarity)
{
  static const char *const names[RARITY_COUNT] = {"Common", "Magic", "Rare", "Legendary"};
  return rarity < RARITY_COUNT ? names[rarity] : "";
}

bool item_valid(const Item *it)
{
  if (it->slot >= SLOT_COUNT || it->rarity >= RARITY_COUNT || it->legend >= LEG_COUNT)
    return false;
  if (it->slot == SLOT_NONE) return true;
  if (it->ilvl == 0 || it->ilvl > 60) return false;
  if (it->legend && LEGEND_SLOT[it->legend] != it->slot) return false;
  for (int k = 0; k < ITEM_MAX_AFFIX; k++)
    if (it->aff_type[k] >= AF_COUNT) return false;
  return true;
}
