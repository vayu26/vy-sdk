/* vy_guest_music.h — looping background music over the synth IR.
 *
 * A tiny step-sequenced player. A song is a grid of steps (melody Hz +
 * optional bass Hz + duration); music_tick() — called once per frame —
 * enqueues upcoming steps onto the dedicated music voices a short lead ahead
 * of the synth clock, and loops at the end. The ring IS the timeline (see
 * vy_synth_ir.h), so cost is O(notes enqueued), not per-sample, on any
 * executor.
 *
 *   #include "guests/include/vy_guest_music.h"
 *   void guest_entry(void){ ...register...; sfx_init(); music_play(&MUSIC_CALM); }
 *   ... once per frame:        music_tick();
 *   ... on game over / pause:  music_stop();   (music_play() to resume)
 *
 * Latency contract: the player keeps a small lead (VY_MUSIC_LEAD_MS) of
 * future-stamped notes queued. Because the host drains the ring in timestamp
 * order, a "now" sfx_play() shares the ring and can apply up to that lead
 * late. That is inaudible for the calm games music suits — but DO NOT put
 * music in twitch games (shooters, fast racers) that need frame-tight sfx.
 *
 * Voices VY_MUSIC_MEL_VOICE / VY_MUSIC_BASS_VOICE are reserved for music; the
 * sfx one-shot pool (0..3) and jingle voice (7) stay free for sfx_play().
 */
#ifndef VY_GUEST_MUSIC_H
#define VY_GUEST_MUSIC_H

#include "guests/include/vy_guest_sfx.h"

#ifndef VY_MUSIC_LEAD_MS
#define VY_MUSIC_LEAD_MS 90u   /* note queue-ahead == worst-case sfx_play lag */
#endif

typedef struct {
  uint16_t mel;     /* melody note Hz (0 = rest this step) */
  uint16_t bass;    /* bass note Hz   (0 = no bass note this step) */
  uint16_t dur_ms;  /* step length, ms (clamped to >= 1) */
} vy_song_step_t;

typedef struct {
  const vy_song_step_t* steps;
  uint16_t count;
  uint8_t  mel_wave;   /* TRI / SINE for soothing */
  uint8_t  bass_wave;
  uint8_t  mel_vol;    /* keep low — it's a background bed (~70) */
  uint8_t  bass_vol;
} vy_song_t;

static struct {
  const vy_song_t* song;
  uint32_t when;    /* synth-clock time of the NEXT step to enqueue */
  uint16_t i;       /* step cursor */
  uint8_t  on;
} __vy_mus;

/* Start (or restart) a song from its first step. No-op if audio is off. */
static inline void music_play(const vy_song_t* s) {
  if (!__vy_sfx_rate || !s || !s->count) return;
  __vy_mus.song = s;
  __vy_mus.i    = 0;
  __vy_mus.when = vy_ga_now() + __vy_sfx_rate / 100u;  /* ~10 ms start lead */
  __vy_mus.on   = 1;
}

/* Stop the bed. Releases the live notes; up to VY_MUSIC_LEAD_MS of already
 * queued notes may still tail off (a gentle fade, not a hard cut). */
static inline void music_stop(void) {
  if (!__vy_mus.on) return;
  __vy_mus.on = 0;
  vy_ga_voice_off(VY_MUSIC_MEL_VOICE,  vy_ga_now());
  vy_ga_voice_off(VY_MUSIC_BASS_VOICE, vy_ga_now());
}

static inline int music_playing(void) { return __vy_mus.on; }

/* Enqueue every step now within the lead window; loops at the song end. Call
 * once per frame while music is active (cheap — usually 0..1 steps per call). */
static inline void music_tick(void) {
  if (!__vy_mus.on) return;
  const vy_song_t* s = __vy_mus.song;
  uint32_t horizon = vy_ga_now() + (uint32_t)VY_MUSIC_LEAD_MS * __vy_sfx_rate / 1000u;
  for (int guard = 0; guard < 64; guard++) {          /* bound per-tick work */
    if ((int32_t)(__vy_mus.when - horizon) > 0) break; /* nothing due yet (wrap-safe) */
    const vy_song_step_t* st = &s->steps[__vy_mus.i];
    uint16_t dur = st->dur_ms ? st->dur_ms : 1;
    if (st->mel) {
      vy_synth_voice_params_t p = {
        .freq_hz = st->mel, .wave = s->mel_wave, .duty = 128, .vol = s->mel_vol,
        .sustain = 170, .attack_ms = 18, .decay_ms = 40, .release_ms = 70,
        .dur_ms = dur, .pan = 128,
      };
      vy_ga_voice_on(VY_MUSIC_MEL_VOICE, &p, __vy_mus.when);
    }
    if (st->bass) {
      vy_synth_voice_params_t b = {
        .freq_hz = st->bass, .wave = s->bass_wave, .duty = 128, .vol = s->bass_vol,
        .sustain = 200, .attack_ms = 12, .decay_ms = 40, .release_ms = 90,
        .dur_ms = dur, .pan = 128,
      };
      vy_ga_voice_on(VY_MUSIC_BASS_VOICE, &b, __vy_mus.when);
    }
    __vy_mus.when += (uint32_t)dur * __vy_sfx_rate / 1000u;
    if (++__vy_mus.i >= s->count) __vy_mus.i = 0;       /* loop */
  }
}

/* ── Stock soothing songs (C-major pentatonic over a I–vi–IV–V bed) ───────
 * Pentatonic melodies can't clash, so these stay pleasant on endless loop.
 * Hz: C4 262 D4 294 E4 330 G4 392 A4 440 C5 523 D5 587 E5 659 G5 784 A5 880
 *     C6 1046 ; bass C3 131 A3 220 F3 175 G3 196 */

/* MUSIC_CALM — a gentle floating melody, ~6 s loop. General calm bed. */
static const vy_song_step_t __song_calm[] = {
  { 523, 131, 380 }, { 659, 0, 380 }, { 784, 0, 380 }, { 880, 0, 380 },
  { 784, 220, 380 }, { 659, 0, 380 }, { 523, 0, 380 }, { 587, 0, 380 },
  { 659, 175, 380 }, { 784, 0, 380 }, { 880, 0, 380 }, { 784, 0, 380 },
  { 659, 196, 380 }, { 587, 0, 380 }, { 523, 0, 380 }, {   0, 0, 380 },
};
static const vy_song_t MUSIC_CALM = {
  __song_calm, (uint16_t)(sizeof __song_calm / sizeof __song_calm[0]),
  VY_SYNTH_WAVE_TRI, VY_SYNTH_WAVE_SINE, 72, 56,
};

/* MUSIC_AMBIENT — sparse, dreamy, long notes, ~9.6 s loop. For slow games. */
static const vy_song_step_t __song_ambient[] = {
  { 523, 131, 600 }, {   0, 0, 600 }, { 392, 0, 600 }, {   0, 0, 600 },
  { 440, 220, 600 }, {   0, 0, 600 }, { 659, 0, 600 }, {   0, 0, 600 },
  { 587, 175, 600 }, {   0, 0, 600 }, { 523, 0, 600 }, {   0, 0, 600 },
  { 392, 196, 600 }, {   0, 0, 600 }, { 440, 0, 600 }, {   0, 0, 600 },
};
static const vy_song_t MUSIC_AMBIENT = {
  __song_ambient, (uint16_t)(sizeof __song_ambient / sizeof __song_ambient[0]),
  VY_SYNTH_WAVE_SINE, VY_SYNTH_WAVE_SINE, 70, 54,
};

/* MUSIC_PLAYFUL — a bouncier pentatonic skip, ~3.8 s loop. For light games. */
static const vy_song_step_t __song_playful[] = {
  { 523, 131, 240 }, { 659, 0, 240 }, { 587, 0, 240 }, { 784, 0, 240 },
  { 659, 220, 240 }, { 880, 0, 240 }, { 784, 0, 240 }, { 659, 0, 240 },
  { 587, 175, 240 }, { 784, 0, 240 }, { 659, 0, 240 }, { 523, 0, 240 },
  { 587, 196, 240 }, { 659, 0, 240 }, { 784, 0, 240 }, { 880, 0, 240 },
};
static const vy_song_t MUSIC_PLAYFUL = {
  __song_playful, (uint16_t)(sizeof __song_playful / sizeof __song_playful[0]),
  VY_SYNTH_WAVE_TRI, VY_SYNTH_WAVE_SINE, 74, 56,
};

#endif /* VY_GUEST_MUSIC_H */
