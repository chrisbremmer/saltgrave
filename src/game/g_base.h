// Shared base types for the game-logic layer.
//
// Everything under src/game is plain C with no console dependencies, so the
// same code runs in the ROM and in the host-side test suite.
#ifndef G_BASE_H
#define G_BASE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>
#include <math.h>

#define TICK_HZ 30
#define TICK_DT (1.0f / TICK_HZ)
#define SEC(s) ((int)((s) * TICK_HZ + 0.5f))

#define COUNT_OF(a) ((int)(sizeof(a) / sizeof((a)[0])))

// ---- 2D vectors on the ground plane (x = east, z = south) -----------------

typedef struct { float x, z; } V2;

static inline V2 v2(float x, float z) { return (V2){x, z}; }
static inline V2 v2_add(V2 a, V2 b) { return (V2){a.x + b.x, a.z + b.z}; }
static inline V2 v2_sub(V2 a, V2 b) { return (V2){a.x - b.x, a.z - b.z}; }
static inline V2 v2_scale(V2 a, float s) { return (V2){a.x * s, a.z * s}; }
static inline float v2_dot(V2 a, V2 b) { return a.x * b.x + a.z * b.z; }
static inline float v2_cross(V2 a, V2 b) { return a.x * b.z - a.z * b.x; }
static inline float v2_len2(V2 a) { return a.x * a.x + a.z * a.z; }
static inline float v2_len(V2 a) { return sqrtf(v2_len2(a)); }
static inline float v2_dist(V2 a, V2 b) { return v2_len(v2_sub(a, b)); }
static inline float v2_dist2(V2 a, V2 b) { return v2_len2(v2_sub(a, b)); }
static inline V2 v2_perp(V2 a) { return (V2){-a.z, a.x}; }
static inline V2 v2_lerp(V2 a, V2 b, float t) {
  return (V2){a.x + (b.x - a.x) * t, a.z + (b.z - a.z) * t};
}
// Normalize; returns `fallback` for a (near) zero vector.
static inline V2 v2_norm_or(V2 a, V2 fallback) {
  float l2 = v2_len2(a);
  if (l2 < 1e-8f) return fallback;
  float inv = 1.0f / sqrtf(l2);
  return (V2){a.x * inv, a.z * inv};
}
static inline V2 v2_rot(V2 a, float c, float s) {
  return (V2){a.x * c - a.z * s, a.x * s + a.z * c};
}

static inline float clampf(float v, float lo, float hi) {
  return v < lo ? lo : (v > hi ? hi : v);
}
static inline int clampi(int v, int lo, int hi) {
  return v < lo ? lo : (v > hi ? hi : v);
}
static inline int maxi(int a, int b) { return a > b ? a : b; }
static inline int mini(int a, int b) { return a < b ? a : b; }

// ---- Deterministic RNG (PCG32) --------------------------------------------

typedef struct { uint64_t state, inc; } Rng;

static inline uint32_t rng_u32(Rng *r) {
  uint64_t old = r->state;
  r->state = old * 6364136223846793005ULL + (r->inc | 1u);
  uint32_t xorshifted = (uint32_t)(((old >> 18u) ^ old) >> 27u);
  uint32_t rot = (uint32_t)(old >> 59u);
  return (xorshifted >> rot) | (xorshifted << ((-rot) & 31));
}
static inline void rng_seed(Rng *r, uint64_t seed, uint64_t seq) {
  r->state = 0u;
  r->inc = (seq << 1u) | 1u;
  rng_u32(r);
  r->state += seed;
  rng_u32(r);
}
// Inclusive integer range. hi < lo returns lo.
static inline int rng_range(Rng *r, int lo, int hi) {
  if (hi <= lo) return lo;
  return lo + (int)(rng_u32(r) % (uint32_t)(hi - lo + 1));
}
static inline float rng_f01(Rng *r) {
  return (float)(rng_u32(r) >> 8) * (1.0f / 16777216.0f);
}
static inline float rng_frange(Rng *r, float lo, float hi) {
  return lo + (hi - lo) * rng_f01(r);
}
static inline bool rng_chance(Rng *r, int percent) {
  return (int)(rng_u32(r) % 100u) < percent;
}

#endif
