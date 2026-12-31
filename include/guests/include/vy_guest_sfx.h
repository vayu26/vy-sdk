/* vy_guest_sfx.h — drop-in 8-bit SFX palette over the synth IR (VSIR).
 *
 * One include + sfx_init() in guest_entry, then sfx_play(&SFX_*) on game
 * events. Built on vy_guest_audio.h's SYNTH-mode timeline: each effect is a
 * one-shot VOICE_ON (sfxr-shaped envelope, auto note-off via dur_ms) fired at
 * the current synth clock, round-robined across voices so effects overlap.
 *
 *     #include "guests/include/vy_guest_sfx.h"
 *     void guest_entry(void){ ...register GUI...; sfx_init(); }
 *     ... on a brick hit:  sfx_play(&SFX_HIT);
 *     ... on a clear:      sfx_win();
 *
 * The ring is static BSS (the host fill path reads it directly from guest
 * linear memory — see vy_guest_audio.h; never memory.grow an audio guest). If
 * sfx_init() fails (no audio backend on this target), every call is a silent
 * no-op, so guests can wire SFX unconditionally.
 *
 * Cost is O(events): a few ops enqueued per trigger, the host does the DSP —
 * affordable from any executor, AOT or interpreter.
 */
#ifndef VY_GUEST_SFX_H
#define VY_GUEST_SFX_H

#include "guests/include/vy_guest_audio.h"

#ifndef VY_SFX_RING_BYTES
#define VY_SFX_RING_BYTES 4096u   /* power of two; headroom for music + sfx ops */
#endif
/* Voice map (8 voices total). One-shot SFX round-robin through the low pool;
 * background music (vy_guest_music.h) and the engine drone get dedicated
 * voices so an sfx burst can't steal them; jingles sit on the top voice. */
#define VY_SFX_VOICES        4u   /* one-shot round-robin pool: voices 0..3 */
#define VY_MUSIC_MEL_VOICE   4u   /* background-music melody */
#define VY_MUSIC_BASS_VOICE  5u   /* background-music bass */
#define VY_ENGINE_VOICE      6u   /* sustained engine drone (racing) */
#define VY_SFX_JINGLE_VOICE  7u   /* win/gameover jingles */

static uint8_t  __vy_sfx_ring[VY_SFX_RING_BYTES] __attribute__((aligned(4)));
static uint32_t __vy_sfx_rate;    /* host sample rate; 0 == audio off / no-op */
static uint8_t  __vy_sfx_voice;   /* round-robin cursor */

/* Register the SFX timeline. Call once in guest_entry. Idempotent; returns 1
 * when audio is live (0 = no backend → all SFX become silent no-ops). */
static inline int sfx_init(void) {
  if (__vy_sfx_rate) return 1;
  __vy_sfx_rate = vy_ga_init_synth(__vy_sfx_ring, sizeof __vy_sfx_ring);
  return __vy_sfx_rate != 0;
}

/* Fire a one-shot effect NOW on the next round-robin voice (effects overlap). */
static inline void sfx_play(const vy_synth_voice_params_t* p) {
  if (!__vy_sfx_rate) return;
  uint8_t v = __vy_sfx_voice;
  __vy_sfx_voice = (uint8_t)((v + 1u) % VY_SFX_VOICES);
  vy_ga_voice_on(v, p, vy_ga_now());
}

/* Fire a melodic line: `n` note frequencies (Hz), one every `step_ms`, on the
 * dedicated jingle voice. Used by sfx_win()/sfx_gameover() below; call directly
 * for custom jingles. */
static inline void sfx_jingle(const uint16_t* notes, uint8_t n, uint16_t step_ms,
                              uint8_t wave, uint8_t vol) {
  if (!__vy_sfx_rate || !n) return;
  uint32_t step = (uint32_t)step_ms * __vy_sfx_rate / 1000u;
  uint32_t t0   = vy_ga_now();
  for (uint8_t i = 0; i < n; i++) {
    vy_synth_voice_params_t p = {
      .freq_hz = notes[i], .wave = wave, .duty = 128, .vol = vol, .sustain = 150,
      .attack_ms = 2, .decay_ms = 30, .release_ms = 50,
      .dur_ms = (uint16_t)(step_ms + 40u), .pan = 128,
    };
    vy_ga_voice_on(VY_SFX_JINGLE_VOICE, &p, t0 + (uint32_t)i * step);
  }
}

/* ── The palette (sfxr-shaped one-shots) ──────────────────────────────────
 * freq→slide is a pitch glide; NOISE is the GB-style LFSR (percussion). vol is
 * kept ~150/255 headroom so overlapping effects don't clip. */

/* UI: a crisp tick and a softer step/move. */
static const vy_synth_voice_params_t SFX_BLIP = {
  .freq_hz = 660, .wave = VY_SYNTH_WAVE_SQUARE, .duty = 128, .vol = 110,
  .sustain = 90, .attack_ms = 1, .decay_ms = 18, .release_ms = 18,
  .dur_ms = 45, .pan = 128,
};
static const vy_synth_voice_params_t SFX_MOVE = {
  .freq_hz = 300, .wave = VY_SYNTH_WAVE_SQUARE, .duty = 64, .vol = 95,
  .sustain = 80, .attack_ms = 1, .decay_ms = 14, .release_ms = 14,
  .dur_ms = 38, .pan = 128,
};

/* Jump: a quick rising square glide. */
static const vy_synth_voice_params_t SFX_JUMP = {
  .freq_hz = 392, .wave = VY_SYNTH_WAVE_SQUARE, .duty = 128, .vol = 150,
  .sustain = 120, .attack_ms = 2, .decay_ms = 30, .release_ms = 40,
  .dur_ms = 130, .slide_hz = 784, .slide_ms = 90, .pan = 128,
};

/* Coin / pickup: bright B5→E6 glide ding. */
static const vy_synth_voice_params_t SFX_COIN = {
  .freq_hz = 988, .wave = VY_SYNTH_WAVE_SQUARE, .duty = 128, .vol = 150,
  .sustain = 170, .attack_ms = 1, .decay_ms = 40, .release_ms = 60,
  .dur_ms = 120, .slide_hz = 1318, .slide_ms = 45, .pan = 128,
};

/* Bounce: snappy mid square (ball off wall/paddle). */
static const vy_synth_voice_params_t SFX_BOUNCE = {
  .freq_hz = 520, .wave = VY_SYNTH_WAVE_SQUARE, .duty = 200, .vol = 130,
  .sustain = 100, .attack_ms = 1, .decay_ms = 24, .release_ms = 22,
  .dur_ms = 65, .pan = 128,
};

/* Hit: short noisy impact with a downward chirp (brick break, collision). */
static const vy_synth_voice_params_t SFX_HIT = {
  .freq_hz = 440, .wave = VY_SYNTH_WAVE_NOISE, .vol = 160, .sustain = 80,
  .attack_ms = 1, .decay_ms = 45, .release_ms = 30,
  .dur_ms = 110, .slide_hz = 120, .slide_ms = 100, .pan = 128,
};

/* Hurt: a falling square (took damage / lost a life). */
static const vy_synth_voice_params_t SFX_HURT = {
  .freq_hz = 300, .wave = VY_SYNTH_WAVE_SQUARE, .duty = 64, .vol = 150,
  .sustain = 90, .attack_ms = 1, .decay_ms = 50, .release_ms = 70,
  .dur_ms = 180, .slide_hz = 110, .slide_ms = 150, .pan = 128,
};

/* Explosion: a noise boom with a long downward tail. */
static const vy_synth_voice_params_t SFX_EXPLODE = {
  .freq_hz = 220, .wave = VY_SYNTH_WAVE_NOISE, .vol = 200, .sustain = 60,
  .attack_ms = 1, .decay_ms = 120, .release_ms = 130,
  .dur_ms = 400, .slide_hz = 60, .slide_ms = 380, .pan = 128,
};

/* Laser / shoot: a fast downward saw zap. */
static const vy_synth_voice_params_t SFX_LASER = {
  .freq_hz = 1200, .wave = VY_SYNTH_WAVE_SAW, .duty = 128, .vol = 140,
  .sustain = 100, .attack_ms = 1, .decay_ms = 28, .release_ms = 28,
  .dur_ms = 110, .slide_hz = 240, .slide_ms = 100, .pan = 128,
};

/* Power-up: a rising saw with a little vibrato shimmer. */
static const vy_synth_voice_params_t SFX_POWERUP = {
  .freq_hz = 330, .wave = VY_SYNTH_WAVE_SAW, .duty = 128, .vol = 150,
  .sustain = 180, .vib_depth = 8, .vib_speed_hz = 7,
  .attack_ms = 2, .decay_ms = 60, .release_ms = 80,
  .dur_ms = 300, .slide_hz = 1320, .slide_ms = 260, .pan = 128,
};

/* Score / point: a clean triangle ding (E6). */
static const vy_synth_voice_params_t SFX_SCORE = {
  .freq_hz = 1318, .wave = VY_SYNTH_WAVE_TRI, .duty = 128, .vol = 150,
  .sustain = 170, .attack_ms = 2, .decay_ms = 40, .release_ms = 90,
  .dur_ms = 160, .pan = 128,
};

/* ── Soothing variants (sine/triangle, gentle envelopes) ──────────────────
 * Softer than the chiptune one-shots above — for calm/casual games. Prefer
 * these over SFX_BLIP/COIN/HIT/HURT where the game wants a relaxed feel. */

/* Gentle UI tick / soft select. */
static const vy_synth_voice_params_t SFX_SOFT = {
  .freq_hz = 620, .wave = VY_SYNTH_WAVE_SINE, .vol = 85, .sustain = 110,
  .attack_ms = 4, .decay_ms = 30, .release_ms = 40, .dur_ms = 70, .pan = 128,
};
/* Warm bell — pickups, gentle scores. */
static const vy_synth_voice_params_t SFX_CHIME = {
  .freq_hz = 1046, .wave = VY_SYNTH_WAVE_TRI, .vol = 120, .sustain = 150,
  .attack_ms = 3, .decay_ms = 70, .release_ms = 160, .dur_ms = 220, .pan = 128,
};
/* Pleasant rising blend — a merge / combine. */
static const vy_synth_voice_params_t SFX_MERGE = {
  .freq_hz = 523, .wave = VY_SYNTH_WAVE_TRI, .vol = 120, .sustain = 160,
  .attack_ms = 3, .decay_ms = 60, .release_ms = 120, .dur_ms = 190,
  .slide_hz = 784, .slide_ms = 90, .pan = 128,
};
/* Soft low impact — a casual thud without the noise grit of SFX_HIT. */
static const vy_synth_voice_params_t SFX_THUD = {
  .freq_hz = 174, .wave = VY_SYNTH_WAVE_TRI, .vol = 135, .sustain = 90,
  .attack_ms = 1, .decay_ms = 70, .release_ms = 80, .dur_ms = 150,
  .slide_hz = 120, .slide_ms = 120, .pan = 128,
};
/* Gentle "aww" — a soft loss for casual games. */
static const vy_synth_voice_params_t SFX_SOFT_HURT = {
  .freq_hz = 392, .wave = VY_SYNTH_WAVE_TRI, .vol = 120, .sustain = 120,
  .attack_ms = 2, .decay_ms = 80, .release_ms = 120, .dur_ms = 240,
  .slide_hz = 262, .slide_ms = 200, .pan = 128,
};
/* Tyre skid / brake screech — a short noise sweep down (racing). Fire on a
 * hard-brake input edge, not every braking frame. */
static const vy_synth_voice_params_t SFX_SKID = {
  .freq_hz = 520, .wave = VY_SYNTH_WAVE_NOISE, .vol = 120, .sustain = 130,
  .attack_ms = 4, .decay_ms = 60, .release_ms = 60, .dur_ms = 220,
  .slide_hz = 180, .slide_ms = 200, .pan = 128,
};

/* Stock jingles: a rising fanfare and a sad descent. */
static inline void sfx_win(void) {
  static const uint16_t up[4] = { 523, 659, 784, 1046 };   /* C5 E5 G5 C6 */
  sfx_jingle(up, 4, 90, VY_SYNTH_WAVE_SQUARE, 150);
}
static inline void sfx_gameover(void) {
  static const uint16_t down[4] = { 523, 415, 330, 262 };  /* C5 G#4 E4 C4 */
  sfx_jingle(down, 4, 150, VY_SYNTH_WAVE_TRI, 150);
}
/* Gentle rising chime — a soothing alternative to sfx_win() for calm games. */
static inline void sfx_chime_up(void) {
  static const uint16_t up[3] = { 659, 880, 1319 };  /* E5 A5 E6 */
  sfx_jingle(up, 3, 120, VY_SYNTH_WAVE_TRI, 120);
}

/* ── Engine drone (racing) ────────────────────────────────────────────────
 * A sustained, gated saw voice on VY_ENGINE_VOICE whose pitch + volume track
 * the car. engine_start() once when the car comes alive, then engine_update()
 * as speed changes: accel raises the pitch, braking lowers it. Pair a hard
 * brake with sfx_play(&SFX_SKID). engine_stop() on crash/idle/over. Each
 * update is ONE cheap VOICE_SET op — but gate it on a real change so you don't
 * enqueue an identical set every frame.
 *
 *   engine_start(70);                                  // idle Hz
 *   uint16_t hz = 70 + (uint16_t)(speed01 * 230.0f);   // 70..300 Hz
 *   engine_update(hz, (uint8_t)(40 + speed01 * 50));   // a touch louder fast
 */
static inline void engine_start(uint16_t idle_hz) {
  if (!__vy_sfx_rate) return;
  vy_synth_voice_params_t p = {
    .freq_hz = idle_hz, .wave = VY_SYNTH_WAVE_SAW, .duty = 128, .vol = 70,
    .sustain = 255, .vib_depth = 10, .vib_speed_hz = 24,
    .attack_ms = 80, .decay_ms = 0, .release_ms = 160, .dur_ms = 0, .pan = 128,
  };
  vy_ga_voice_on(VY_ENGINE_VOICE, &p, vy_ga_now());
}
static inline void engine_update(uint16_t hz, uint8_t vol) {
  if (!__vy_sfx_rate) return;
  vy_ga_voice_set(VY_ENGINE_VOICE, VY_SYNTH_SETF_FREQ | VY_SYNTH_SETF_VOL,
                  hz, vol, 0, vy_ga_now());
}
static inline void engine_stop(void) {
  if (!__vy_sfx_rate) return;
  vy_ga_voice_off(VY_ENGINE_VOICE, vy_ga_now());
}

#endif /* VY_GUEST_SFX_H */
