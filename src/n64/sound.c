// Sound effects and music through the SDK mixer.
//
// Short effects are decoded into RAM once at boot and played on a rotating set
// of channels with a little random pitch, so a flurry of hits never sounds
// like one sample on repeat. The few long stingers, and the music, stream from
// the cartridge instead, which keeps about 150 KB of samples out of RAM.
#include <libdragon.h>
#include "sound.h"

#define MIX_HZ 22050
#define CHANNELS 16
#define MUSIC_CH 0                 // a stereo track would also take channel 1
#define SFX_CH_FIRST 2
#define SFX_CH_COUNT (CHANNELS - SFX_CH_FIRST)
#define MUSIC_VOLUME 0.36f
#define MUSIC_FADE 0.06f           // volume change per frame while cross-fading
#define HEAR_RANGE 24.0f           // metres at which an effect is at its quietest
#define PITCH_HEADROOM 1.15f       // effect channels may play this much above the mix rate

typedef struct {
  const char *name;
  float volume;      // kept low enough that several stacked effects cannot clip
  float pitch_var;   // +/- fraction of random pitch; must stay under PITCH_HEADROOM - 1
  uint8_t min_gap;   // frames before the same effect may start again
  bool stream;       // long one-off: read from the cartridge as it plays
} SfxDef;

static const SfxDef SFX[SFX_COUNT] = {
  [SFX_SWING]       = {"swing",       0.34f, 0.07f, 2},
  [SFX_SWING_HEAVY] = {"swing_heavy", 0.42f, 0.04f, 2},
  [SFX_HIT]         = {"hit",         0.40f, 0.09f, 2},
  [SFX_CRIT]        = {"crit",        0.48f, 0.05f, 2},
  [SFX_KILL]        = {"kill",        0.42f, 0.08f, 3},
  [SFX_HURT]        = {"hurt",        0.52f, 0.04f, 4},
  [SFX_DODGE]       = {"dodge",       0.36f, 0.05f, 2},
  [SFX_SWEEP]       = {"sweep",       0.55f, 0.02f, 4},
  [SFX_LANCE]       = {"lance",       0.44f, 0.04f, 2},
  [SFX_WAVE]        = {"wave",        0.46f, 0.03f, 3},
  [SFX_PARRY]       = {"parry",       0.44f, 0.06f, 2},
  [SFX_SPIT]        = {"spit",        0.30f, 0.10f, 3},
  [SFX_WARN]        = {"warn",        0.26f, 0.06f, 5},
  [SFX_SLAM]        = {"slam",        0.55f, 0.05f, 3},
  [SFX_CHARGE]      = {"charge",      0.42f, 0.05f, 4},
  [SFX_WALLHIT]     = {"wallhit",     0.50f, 0.05f, 3},
  [SFX_PICKUP]      = {"pickup",      0.40f, 0.03f, 2},
  [SFX_ORB]         = {"orb",         0.30f, 0.08f, 2},
  [SFX_LEGEND]      = {"legend",      0.60f, 0.00f, 10, true},
  [SFX_DROP_RARE]   = {"drop_rare",   0.46f, 0.02f, 6},
  [SFX_POTION]      = {"potion",      0.44f, 0.02f, 4},
  [SFX_LEVELUP]     = {"levelup",     0.58f, 0.00f, 10, true},
  [SFX_CLEAR]       = {"clear",       0.50f, 0.00f, 10, true},
  [SFX_GATE]        = {"gate",        0.46f, 0.03f, 6},
  [SFX_CHEST]       = {"chest",       0.50f, 0.00f, 6, true},
  [SFX_ROAR]        = {"roar",        0.60f, 0.03f, 10, true},
  [SFX_PHASE]       = {"phase",       0.60f, 0.00f, 10},
  [SFX_VICTORY]     = {"victory",     0.60f, 0.00f, 30, true},
  [SFX_DEATH]       = {"death",       0.60f, 0.00f, 30, true},
  [SFX_UI_MOVE]     = {"ui_move",     0.30f, 0.00f, 1},
  [SFX_UI_OK]       = {"ui_ok",       0.36f, 0.00f, 1},
  [SFX_DENIED]      = {"denied",      0.34f, 0.00f, 6},
  [SFX_BURN]        = {"burn",        0.22f, 0.12f, 8},
};

static wav64_t *sfx_wav[SFX_COUNT];
static uint8_t sfx_wait[SFX_COUNT];      // frames until the effect may play again
static wav64_t *music_wav[MUSIC_PRIOR + 1];
static MusicTrack music_now, music_want;
static float music_gain;
static int next_ch;
static uint32_t rand_state = 0x5A17C0DEu;

static float rand_unit(void)             // -1 .. 1
{
  rand_state = rand_state * 1664525u + 1013904223u;
  return (float)(rand_state >> 8) * (2.0f / 16777216.0f) - 1.0f;
}

void sound_init(void)
{
  audio_init(MIX_HZ, AUDIO_DEFAULT_LATENCY);
  mixer_init(CHANNELS);
  // The mixer refuses to play a channel faster than its limit, which defaults
  // to the mix rate: leave room for effects pitched slightly up.
  for (int c = SFX_CH_FIRST; c < CHANNELS; c++)
    mixer_ch_set_limits(c, 0, MIX_HZ * PITCH_HEADROOM, 0);

  char path[40];
  for (int i = 0; i < SFX_COUNT; i++) {
    snprintf(path, sizeof(path), "rom:/sfx_%s.wav64", SFX[i].name);
    sfx_wav[i] = wav64_load(path, &(wav64_loadparms_t){
      .streaming_mode = SFX[i].stream ? WAV64_STREAMING_FULL : WAV64_STREAMING_NONE});
  }
  music_wav[MUSIC_CRYPT] = wav64_load("rom:/mus_crypt.wav64", NULL);
  music_wav[MUSIC_PRIOR] = wav64_load("rom:/mus_prior.wav64", NULL);
  wav64_set_loop(music_wav[MUSIC_CRYPT], true);
  wav64_set_loop(music_wav[MUSIC_PRIOR], true);
}

// Start an effect on the next channel. `pan` is -1 (left) .. 1 (right).
static void play(SfxId id, float gain, float pan)
{
  if (sfx_wait[id] > 0) return;
  sfx_wait[id] = SFX[id].min_gap;

  // Prefer a silent channel; otherwise take over the oldest one in rotation.
  int ch = SFX_CH_FIRST + next_ch;
  for (int i = 0; i < SFX_CH_COUNT; i++) {
    int c = SFX_CH_FIRST + (next_ch + i) % SFX_CH_COUNT;
    if (!mixer_ch_playing(c)) { ch = c; break; }
  }
  next_ch = (ch - SFX_CH_FIRST + 1) % SFX_CH_COUNT;

  wav64_t *wav = sfx_wav[id];
  if (SFX[id].stream) {
    // A streamed sample has one read position, so it can only sound once at a time.
    for (int c = SFX_CH_FIRST; c < CHANNELS; c++)
      if (mixer_ch_playing_waveform(c) == &wav->wave) mixer_ch_stop(c);
  }
  float vol = SFX[id].volume * gain;
  wav64_play(wav, ch);
  mixer_ch_set_vol(ch, vol * (1.0f - 0.5f * pan), vol * (1.0f + 0.5f * pan));
  if (SFX[id].pitch_var > 0.0f)
    mixer_ch_set_freq(ch, wav->wave.frequency * (1.0f + SFX[id].pitch_var * rand_unit()));
}

void sound_play(SfxId id) { play(id, 1.0f, 0.0f); }

// Play an effect where it happened: quieter with distance from the hero and
// panned by its position across the screen.
static void play_at(const World *w, SfxId id, V2 pos)
{
  V2 d = v2_sub(pos, w->player.pos);
  float across = (d.x - d.z) * 0.70711f;        // metres toward screen-right
  float gain = clampf(1.0f - v2_len(d) / HEAR_RANGE, 0.35f, 1.0f);
  play(id, gain, clampf(across / 9.0f, -0.7f, 0.7f));
}

void sound_event(const World *w, const Event *e)
{
  switch (e->type) {
    case EV_SWING: play_at(w, e->a == 2 ? SFX_SWING_HEAVY : SFX_SWING, e->pos); break;
    case EV_HIT: play_at(w, e->a ? SFX_CRIT : SFX_HIT, e->pos); break;
    case EV_BURN: play_at(w, SFX_BURN, e->pos); break;
    case EV_ENEMY_DIE: play_at(w, SFX_KILL, e->pos); break;
    case EV_TELEGRAPH:
      if (e->a != ATK_MELEE || e->b == EN_BOSS) play_at(w, SFX_WARN, e->pos);
      break;
    case EV_ENEMY_ATTACK:
      if (e->a == ATK_SHOT || e->a == ATK_VOLLEY) play_at(w, SFX_SPIT, e->pos);
      else if (e->a == ATK_CHARGE) play_at(w, SFX_CHARGE, e->pos);
      else if (e->a == ATK_SUMMON) play_at(w, SFX_ROAR, e->pos);
      else play_at(w, SFX_SWING_HEAVY, e->pos);
      break;
    case EV_WALL_SLAM: play_at(w, SFX_WALLHIT, e->pos); break;
    case EV_PLAYER_HURT: play(SFX_HURT, 1.0f, 0.0f); break;
    case EV_PLAYER_DIE: play(SFX_DEATH, 1.0f, 0.0f); break;
    case EV_DODGE: play(SFX_DODGE, 1.0f, 0.0f); break;
    case EV_SWEEP: play(SFX_SWEEP, 1.0f, 0.0f); break;
    case EV_LANCE: play(SFX_LANCE, 1.0f, 0.0f); break;
    case EV_WAVE: play(SFX_WAVE, 1.0f, 0.0f); break;
    case EV_PARRY: play_at(w, SFX_PARRY, e->pos); break;
    case EV_SLAM: play_at(w, SFX_SLAM, e->pos); break;
    case EV_DENIED:
    case EV_BAG_FULL: play(SFX_DENIED, 1.0f, 0.0f); break;
    case EV_POTION: play(SFX_POTION, 1.0f, 0.0f); break;
    case EV_PICKUP:
      play(e->a == DROP_ORB ? SFX_ORB : SFX_PICKUP, 1.0f, 0.0f);
      break;
    case EV_DROP:
      if (e->a == DROP_ITEM && e->b == RARITY_LEGENDARY) play_at(w, SFX_LEGEND, e->pos);
      else if (e->a == DROP_ITEM && e->b == RARITY_RARE) play_at(w, SFX_DROP_RARE, e->pos);
      break;
    case EV_LEVEL_UP: play(SFX_LEVELUP, 1.0f, 0.0f); break;
    case EV_ROOM_ENTER:
      play(SFX_GATE, 1.0f, 0.0f);
      if (e->b == ROOM_BOSS) play(SFX_ROAR, 1.0f, 0.0f);
      break;
    case EV_ROOM_CLEAR: play(SFX_CLEAR, 1.0f, 0.0f); break;
    case EV_CHEST_OPEN: play_at(w, SFX_CHEST, e->pos); break;
    case EV_BOSS_PHASE: play(SFX_PHASE, 1.0f, 0.0f); break;
    case EV_BOSS_DIE: play(SFX_ROAR, 1.0f, 0.0f); break;
    case EV_EXIT_OPEN: play_at(w, SFX_GATE, e->pos); break;
    case EV_VICTORY: play(SFX_VICTORY, 1.0f, 0.0f); break;
    default: break;
  }
}

void sound_music(MusicTrack track) { music_want = track; }

void sound_frame(void)
{
  for (int i = 0; i < SFX_COUNT; i++)
    if (sfx_wait[i] > 0) sfx_wait[i]--;

  // Fade the current track out, swap, then fade the new one in.
  if (music_now != music_want) {
    music_gain -= MUSIC_FADE;
    if (music_gain <= 0.0f) {
      music_gain = 0.0f;
      if (music_now != MUSIC_NONE) mixer_ch_stop(MUSIC_CH);
      music_now = music_want;
      if (music_now != MUSIC_NONE) wav64_play(music_wav[music_now], MUSIC_CH);
    }
  } else if (music_gain < 1.0f) {
    music_gain = fminf(1.0f, music_gain + MUSIC_FADE);
  }
  if (music_now != MUSIC_NONE)
    mixer_ch_set_vol(MUSIC_CH, MUSIC_VOLUME * music_gain, MUSIC_VOLUME * music_gain);

  mixer_try_play();
}

void sound_pump(void) { mixer_try_play(); }
