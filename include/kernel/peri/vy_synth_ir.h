/* vy_synth_ir.h — guest → host audio synth command IR ("VSIR").
 *
 * The audio analogue of the draw IR (kernel/gui/draw_ir/vy_draw_ir.h):
 * guests emit compact, timestamped synthesizer commands into their audio
 * ring (AUDIO.register with mode = VY_AUDIO_MODE_SYNTH); the host runs a
 * chip-style synthesizer (kernel/peri/vy_synth.h) in the audio fill path.
 * Guest cost is O(events) — real-time audio is affordable from any
 * executor, including interpreters.
 *
 * Ring-as-timeline: the SPSC ring doubles as the pending-event queue. The
 * host consumes an op only once its timestamp `t` is due; future-stamped
 * ops stay queued (rd does not advance past them). Music = batch-enqueue a
 * pattern ahead; sfx = ops stamped 0/now. Schedule depth == ring depth.
 *
 * Wire rules (normative):
 *  1. The ring starts with vy_synth_stream_hdr_t (written by the guest
 *     BEFORE AUDIO.register; validated once at register, result -4 on
 *     mismatch; host starts its consumer index at 8).
 *  2. All ops are 4-byte multiples, never straddle the ring wrap: when the
 *     next op does not fit contiguously, the producer writes a single PAD
 *     header and skips to the wrap; the consumer skips the whole remaining
 *     contiguous span on PAD.
 *  3. Ops must be enqueued in non-decreasing `t` (single producer). An op
 *     with a past timestamp applies immediately; out-of-order ops apply
 *     late — never unsafe.
 *  4. `t` is a free-running u32 sample count on the host synth clock
 *     (mirror: vy_audio_shm_t.play_pos). All comparisons are wrap-safe
 *     signed diffs; do not schedule more than 2^31 samples (~12 h @48 kHz)
 *     ahead.
 *  5. `length_words` must exactly match the opcode's struct size. Any
 *     framing violation makes the host drop its consumer index to wr —
 *     a corrupt stream silences only its own guest.
 *
 * ABI: guest is wasm32, host is host64 — fixed-width fields only, sizes
 * static-asserted, layout identical on both sides. */
#pragma once

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define VY_SYNTH_IR_MAGIC    0x52495356u /* 'VSIR' little-endian */
#define VY_SYNTH_IR_VERSION  1u

#define VY_SYNTH_VOICES      8u
#define VY_SYNTH_WAVE_SLOTS  4u
#define VY_SYNTH_WAVE_LEN    32u

/* Stream preamble at ring[0..7]; never re-read after register. */
typedef struct {
  uint32_t magic;          /* VY_SYNTH_IR_MAGIC */
  uint16_t version;        /* VY_SYNTH_IR_VERSION */
  uint16_t flags;          /* reserved, 0 */
} vy_synth_stream_hdr_t;   /* 8 bytes */

typedef enum {
  VY_SYNTH_OP_INVALID   = 0, /* corrupt stream — host drops rd to wr */
  VY_SYNTH_OP_VOICE_ON  = 1,
  VY_SYNTH_OP_VOICE_SET = 2,
  VY_SYNTH_OP_VOICE_OFF = 3,
  VY_SYNTH_OP_WAVE_LOAD = 4,
  VY_SYNTH_OP_PAD       = 5, /* 4-byte header only; skip to ring wrap */
  VY_SYNTH_OP_SAMPLE_PLAY = 6, /* PCM one-shot from the blob's v7 asset dir */
} vy_synth_op_t;

/* Same shape as vy_draw_op_hdr_t. flags carries the voice index (0..7) for
 * VOICE_* ops and the wavetable slot (0..3) for WAVE_LOAD; the host clamps. */
typedef struct {
  uint16_t length_words;   /* total op bytes / 4, including this header */
  uint8_t  opcode;         /* vy_synth_op_t */
  uint8_t  flags;          /* voice / wavetable slot */
} vy_synth_op_hdr_t;       /* 4 bytes */

typedef enum {
  VY_SYNTH_WAVE_SQUARE = 0,
  VY_SYNTH_WAVE_TRI    = 1,
  VY_SYNTH_WAVE_SAW    = 2,
  VY_SYNTH_WAVE_SINE   = 3,
  VY_SYNTH_WAVE_NOISE  = 4,  /* GB-style 15-bit LFSR */
  VY_SYNTH_WAVE_TABLE  = 5,  /* 32-sample custom wavetable (duty = slot) */
} vy_synth_wave_t;

/* One sfx in one struct (sfxr-shaped). Units:
 *   freq_hz / slide_hz : Hz (host clamps 1..20000); slide_hz 0 = no slide
 *   vol                : 0..255 linear
 *   sustain            : sustain level as a fraction of vol, 0..255
 *   attack/decay/release/dur/slide _ms : milliseconds (u16)
 *   dur_ms             : one-shot auto note-off; 0 = gated (VOICE_OFF ends)
 *   duty               : square duty 0..255 == 0..100%; wavetable slot 0..3
 *                        when wave == VY_SYNTH_WAVE_TABLE
 *   vib_depth          : vibrato depth in 1/64 semitone units
 *   vib_speed_hz       : vibrato LFO rate in Hz
 *   pan                : reserved in v1 — write 128 (center) */
typedef struct {
  uint16_t freq_hz;
  uint8_t  wave;           /* vy_synth_wave_t */
  uint8_t  duty;
  uint8_t  vol;
  uint8_t  sustain;
  uint8_t  vib_depth;
  uint8_t  vib_speed_hz;
  uint16_t attack_ms;
  uint16_t decay_ms;
  uint16_t release_ms;
  uint16_t dur_ms;
  uint16_t slide_hz;
  uint16_t slide_ms;
  uint8_t  pan;
  uint8_t  _pad[3];
} vy_synth_voice_params_t; /* 24 bytes */

/* Every timeline op opens with {hdr, u32 t}; PAD (header-only) is the one
 * exception — it is pure framing and carries no time. */
typedef struct {
  vy_synth_op_hdr_t hdr;
  uint32_t t;
  vy_synth_voice_params_t p;
} vy_synth_op_voice_on_t;  /* 32 bytes = 8 words */

#define VY_SYNTH_SETF_FREQ 0x1u  /* also cancels an in-flight slide */
#define VY_SYNTH_SETF_VOL  0x2u
#define VY_SYNTH_SETF_DUTY 0x4u

typedef struct {
  vy_synth_op_hdr_t hdr;
  uint32_t t;
  uint16_t mask;           /* VY_SYNTH_SETF_* */
  uint16_t freq_hz;
  uint8_t  vol;
  uint8_t  duty;
  uint16_t _pad;
} vy_synth_op_voice_set_t; /* 16 bytes = 4 words */

typedef struct {
  vy_synth_op_hdr_t hdr;
  uint32_t t;              /* enter envelope release at t */
} vy_synth_op_voice_off_t; /* 8 bytes = 2 words */

typedef struct {
  vy_synth_op_hdr_t hdr;
  uint32_t t;
  int8_t   samples[VY_SYNTH_WAVE_LEN];
} vy_synth_op_wave_load_t; /* 40 bytes = 10 words */

#define VY_SYNTH_SMPF_LOOP 0x1u

/* Trigger PCM playback on a voice (hdr.flags = voice, like VOICE_*).
 * asset_id indexes the guest blob's v7 asset directory; the SAMPLE
 * FORMAT CONTRACT is raw mono s16le at rate_hz (the engine resamples by
 * Q16 step to the output rate).  The bytes stay blob-resident (flash on
 * device) — the host streams them through the synth's sample resolver;
 * the guest ships zero sample bytes in linear memory.  A bad id is
 * silence (directory bounds-check), never a read.  The voice ends at
 * the sample end (or loops with VY_SYNTH_SMPF_LOOP) and answers
 * VOICE_OFF with the standard release ramp (click-free stop). */
typedef struct {
  vy_synth_op_hdr_t hdr;
  uint32_t t;
  uint32_t asset_id;
  uint16_t rate_hz;        /* sample's native rate; clamped 1..out_rate*4 */
  uint8_t  vol;            /* 0..255 */
  uint8_t  flags;          /* VY_SYNTH_SMPF_* */
} vy_synth_op_sample_play_t; /* 16 bytes = 4 words */

_Static_assert(sizeof(vy_synth_stream_hdr_t)   == 8,  "VSIR preamble size");
_Static_assert(sizeof(vy_synth_op_hdr_t)       == 4,  "VSIR hdr size");
_Static_assert(sizeof(vy_synth_voice_params_t) == 24, "VSIR params size");
_Static_assert(sizeof(vy_synth_op_voice_on_t)  == 32, "VOICE_ON size");
_Static_assert(sizeof(vy_synth_op_voice_set_t) == 16, "VOICE_SET size");
_Static_assert(sizeof(vy_synth_op_voice_off_t) == 8,  "VOICE_OFF size");
_Static_assert(sizeof(vy_synth_op_wave_load_t) == 40, "WAVE_LOAD size");
_Static_assert(sizeof(vy_synth_op_sample_play_t) == 16, "SAMPLE_PLAY size");

#ifdef __cplusplus
}
#endif
