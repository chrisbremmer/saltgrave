// Sound effects and music. (Named "sound" rather than "audio" so the header
// cannot be confused with the SDK's own audio.h.)
#ifndef SOUND_H
#define SOUND_H

#include "game/world.h"

typedef enum {
  SFX_SWING = 0, SFX_SWING_HEAVY, SFX_HIT, SFX_CRIT, SFX_KILL, SFX_HURT,
  SFX_DODGE, SFX_SWEEP, SFX_LANCE, SFX_WAVE, SFX_PARRY, SFX_SPIT, SFX_WARN,
  SFX_SLAM, SFX_CHARGE, SFX_WALLHIT, SFX_PICKUP, SFX_ORB, SFX_LEGEND,
  SFX_DROP_RARE, SFX_POTION, SFX_LEVELUP, SFX_CLEAR, SFX_GATE, SFX_CHEST,
  SFX_ROAR, SFX_PHASE, SFX_VICTORY, SFX_DEATH, SFX_UI_MOVE, SFX_UI_OK,
  SFX_DENIED, SFX_BURN,
  SFX_COUNT
} SfxId;

typedef enum { MUSIC_NONE = 0, MUSIC_CRYPT, MUSIC_PRIOR } MusicTrack;

void sound_init(void);                               // after dfs_init
void sound_play(SfxId id);                           // centred, for menus
void sound_event(const World *w, const Event *e);    // positional, from the simulation
void sound_music(MusicTrack track);                  // cross-fades to the track
void sound_frame(void);                              // once per displayed frame
// Keep audio buffers filled during a long blocking load. Call often (under
// 100 ms apart), and never while an rspq block is being recorded.
void sound_pump(void);

#endif
