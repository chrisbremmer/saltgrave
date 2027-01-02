#include "save.h"

#define SAVE_VERSION 1
static const uint8_t MAGIC[4] = {'S', 'G', 'R', 'V'};

// Byte layout of one slot (all multi-byte fields big-endian):
//   0  magic "SGRV"        4  version      5  flags     6  depth    7  level
//   8  xp u32             12  kills u32   16  deaths u16   18  victories u16
//  20  best_ticks u32     24  potions     25..27 reserved
//  28  equip[3] x 12      64  bag[12] x 12
// 208  seq u32           212  crc32 of bytes 0..211

void profile_new(Profile *p)
{
  memset(p, 0, sizeof(*p));
  p->level = 1;
  p->potions = 3;
  p->equip[SLOT_WEAPON - 1] = item_starter(SLOT_WEAPON);
  p->equip[SLOT_ARMOR - 1] = item_starter(SLOT_ARMOR);
}

void profile_for_depth(Profile *p, int depth, uint32_t seed)
{
  profile_new(p);
  if (depth <= 0) return;
  if (depth > DEPTH_CAP) depth = DEPTH_CAP;
  p->depth = (uint8_t)depth;
  p->level = (uint8_t)(1 + depth * 5 > PLAYER_LEVEL_CAP ? PLAYER_LEVEL_CAP : 1 + depth * 5);
  Rng r;
  rng_seed(&r, seed, 9);
  p->equip[0] = item_roll(&r, 2 * depth + 1, SLOT_WEAPON, RARITY_RARE, 0);
  p->equip[1] = item_roll(&r, 2 * depth + 1, SLOT_ARMOR, RARITY_RARE, 0);
  p->equip[2] = item_roll(&r, 2 * depth + 1, SLOT_CHARM, RARITY_RARE, 0);
}

bool profile_valid(const Profile *p)
{
  if (p->level < 1 || p->level > PLAYER_LEVEL_CAP) return false;
  if (p->depth > DEPTH_CAP || p->potions > PLAYER_POTIONS_MAX) return false;
  for (int i = 0; i < EQUIP_SLOTS; i++) {
    if (!item_valid(&p->equip[i])) return false;
    // An equipped item must sit in the slot it belongs to.
    if (!item_empty(&p->equip[i]) && p->equip[i].slot != i + 1) return false;
  }
  for (int i = 0; i < BAG_SLOTS; i++)
    if (!item_valid(&p->bag[i])) return false;
  return true;
}

uint32_t save_crc32(const uint8_t *data, size_t len)
{
  uint32_t crc = 0xFFFFFFFFu;
  for (size_t i = 0; i < len; i++) {
    crc ^= data[i];
    for (int b = 0; b < 8; b++)
      crc = (crc >> 1) ^ (0xEDB88320u & (0u - (crc & 1u)));
  }
  return ~crc;
}

static void put16(uint8_t *o, uint16_t v) { o[0] = (uint8_t)(v >> 8); o[1] = (uint8_t)v; }
static void put32(uint8_t *o, uint32_t v)
{
  o[0] = (uint8_t)(v >> 24); o[1] = (uint8_t)(v >> 16);
  o[2] = (uint8_t)(v >> 8);  o[3] = (uint8_t)v;
}
static uint16_t get16(const uint8_t *i) { return (uint16_t)((i[0] << 8) | i[1]); }
static uint32_t get32(const uint8_t *i)
{
  return ((uint32_t)i[0] << 24) | ((uint32_t)i[1] << 16) | ((uint32_t)i[2] << 8) | i[3];
}

static void put_item(uint8_t *o, const Item *it)
{
  o[0] = it->slot; o[1] = it->rarity; o[2] = it->ilvl; o[3] = it->legend;
  o[4] = it->base; o[5] = it->name_seed;
  for (int k = 0; k < ITEM_MAX_AFFIX; k++) {
    o[6 + k] = it->aff_type[k];
    o[9 + k] = it->aff_val[k];
  }
}

static void get_item(const uint8_t *i, Item *it)
{
  it->slot = i[0]; it->rarity = i[1]; it->ilvl = i[2]; it->legend = i[3];
  it->base = i[4]; it->name_seed = i[5];
  for (int k = 0; k < ITEM_MAX_AFFIX; k++) {
    it->aff_type[k] = i[6 + k];
    it->aff_val[k] = i[9 + k];
  }
}

void save_encode(const Profile *p, uint32_t seq, uint8_t out[SAVE_SLOT_SIZE])
{
  memset(out, 0, SAVE_SLOT_SIZE);
  memcpy(out, MAGIC, 4);
  out[4] = SAVE_VERSION;
  out[5] = p->flags;
  out[6] = p->depth;
  out[7] = p->level;
  put32(out + 8, p->xp);
  put32(out + 12, p->kills);
  put16(out + 16, p->deaths);
  put16(out + 18, p->victories);
  put32(out + 20, p->best_ticks);
  out[24] = p->potions;
  for (int i = 0; i < EQUIP_SLOTS; i++) put_item(out + 28 + 12 * i, &p->equip[i]);
  for (int i = 0; i < BAG_SLOTS; i++) put_item(out + 64 + 12 * i, &p->bag[i]);
  put32(out + 208, seq);
  put32(out + 212, save_crc32(out, 212));
}

bool save_decode(const uint8_t in[SAVE_SLOT_SIZE], Profile *out, uint32_t *seq)
{
  if (memcmp(in, MAGIC, 4) != 0 || in[4] != SAVE_VERSION) return false;
  if (get32(in + 212) != save_crc32(in, 212)) return false;
  Profile p;
  memset(&p, 0, sizeof(p));
  p.flags = in[5];
  p.depth = in[6];
  p.level = in[7];
  p.xp = get32(in + 8);
  p.kills = get32(in + 12);
  p.deaths = get16(in + 16);
  p.victories = get16(in + 18);
  p.best_ticks = get32(in + 20);
  p.potions = in[24];
  for (int i = 0; i < EQUIP_SLOTS; i++) get_item(in + 28 + 12 * i, &p.equip[i]);
  for (int i = 0; i < BAG_SLOTS; i++) get_item(in + 64 + 12 * i, &p.bag[i]);
  if (!profile_valid(&p)) return false;
  *out = p;
  if (seq) *seq = get32(in + 208);
  return true;
}

int save_pick(const uint8_t image[SAVE_IMAGE_SIZE], Profile *out, uint32_t *seq)
{
  int best = -1;
  uint32_t best_seq = 0;
  Profile best_profile;
  for (int s = 0; s < SAVE_SLOT_COUNT; s++) {
    Profile p;
    uint32_t q = 0;
    if (!save_decode(image + s * SAVE_SLOT_STRIDE, &p, &q)) continue;
    // Signed distance so the comparison survives the counter wrapping.
    if (best < 0 || (int32_t)(q - best_seq) > 0) {
      best = s; best_seq = q; best_profile = p;
    }
  }
  if (best >= 0) {
    *out = best_profile;
    if (seq) *seq = best_seq;
  }
  return best;
}
