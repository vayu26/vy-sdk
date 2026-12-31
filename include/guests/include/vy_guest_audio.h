/* Guest-side audio SDK — zero-syscall steady state.
 *
 * Usage:
 *   static uint8_t ring[8192];                       // static! see below
 *   uint32_t rate = vy_ga_init(48000, 1, ring, sizeof ring);
 *   ...per frame: synth `vy_ga_writable()` bytes at `rate`, vy_ga_write()...
 *
 * Contract:
 *  - Ring and mailbox MUST be statically allocated (BSS): the host fill
 *    callback reads them directly from guest linear memory; memory.grow is
 *    not supported for audio storage — never memory.grow in an audio guest
 *    (wasm3's memory relocates on grow and would race the host fill).
 *  - Synthesize at the RETURNED rate, not the requested one — the platform
 *    may round (browser AudioContext) or divide (I2S clock) differently.
 *  - PCM is s16; mono (channels=1) is expanded to stereo by the host.
 *  - Writing nothing is fine: the host plays silence and counts
 *    __vy_ga_shm.underruns (a diagnostic, not an error).
 *  - Ordering caveat: wr is published with a plain volatile store. Through
 *    lean-AOT transpilation this may not be a true release barrier; the
 *    worst case is a one-block click on a racing fill — never unsafe.
 *  - vy_ga_* calls that issue syscalls (init/ctrl/unregister) clobber the
 *    shared syscall buffer — copy anything you need out of an in-flight
 *    event payload first.
 */
#ifndef VY_GUEST_AUDIO_H
#define VY_GUEST_AUDIO_H

#include "guests/include/vy_guest.h"
#include "sys/syscall/os_syscall.h"

static vy_audio_shm_t __vy_ga_shm;
static struct {
  uint8_t* ring;
  uint32_t size;
  uint32_t mask;
  uint8_t  channels;
  uint8_t  active;
} __vy_ga;

/* Register this guest as the audio source. Returns actual_rate, 0 on
 * failure. ring_bytes must be a power of two in [256, 1<<20]. flags:
 * VY_AUDIO_REGF_* -- VY_AUDIO_REGF_SLEEP for a stream fed from events (a
 * timer, the network, VY_EV_AUDIO_LOW) that plays on while the display sleeps
 * and frame ticks stop; VY_AUDIO_REGF_LOW_EV to be sent VY_EV_AUDIO_LOW when
 * the ring falls under vy_ga_set_low_mark's bytes. */
static inline uint32_t vy_ga_init_ex(uint32_t rate, uint8_t channels,
                                     void* ring, uint32_t ring_bytes, uint8_t flags);
static inline uint32_t vy_ga_init(uint32_t rate, uint8_t channels,
                                  void* ring, uint32_t ring_bytes) {
  return vy_ga_init_ex(rate, channels, ring, ring_bytes, 0);
}
static inline uint32_t vy_ga_init_ex(uint32_t rate, uint8_t channels,
                                     void* ring, uint32_t ring_bytes, uint8_t flags) {
  os_syscall_t* sc = (os_syscall_t*)vy_syscall_buf();
  sc->hdr.group_id = VY_SYSCALL_GROUP_AUDIO;
  sc->hdr.oper_id  = VY_SC_AUDIO_REGISTER;
  sc_audio_register_t* req = (sc_audio_register_t*)sc->arg_buff;
  req->sample_rate = rate;
  req->ring_off    = (uint32_t)(uintptr_t)ring;
  req->ring_bytes  = ring_bytes;
  req->shm_off     = (uint32_t)(uintptr_t)&__vy_ga_shm;
  req->channels    = channels;
  req->mode        = VY_AUDIO_MODE_PCM; /* explicit: arg_buff bytes are reused */
  req->flags       = flags;
  req->_pad        = 0;
  req->result      = -1;
  vy_syscall();
  if (req->result != 0) return 0;
  __vy_ga.ring     = (uint8_t*)ring;
  __vy_ga.size     = ring_bytes;
  __vy_ga.mask     = ring_bytes - 1;
  __vy_ga.channels = channels;
  __vy_ga.active   = 1;
  return req->actual_rate;
}

/* The mark for VY_EV_AUDIO_LOW (a stream registered with VY_AUDIO_REGF_LOW_EV):
 * the event comes once each time the unplayed bytes fall under `bytes`; top the
 * ring up in the event handler. 0: no event. Set it after vy_ga_init_ex (the
 * host clears the mailbox at registration). */
static inline void vy_ga_set_low_mark(uint32_t bytes) { __vy_ga_shm.low_mark = bytes; }

/* Bytes currently writable without overwriting unplayed samples. */
static inline uint32_t vy_ga_writable(void) {
  if (!__vy_ga.active) return 0;
  return __vy_ga.size - (__vy_ga_shm.wr - __vy_ga_shm.rd);
}

/* Non-blocking write; returns bytes accepted (whole frames only). */
static inline uint32_t vy_ga_write(const void* pcm, uint32_t bytes) {
  if (!__vy_ga.active) return 0;
  uint32_t frame = (uint32_t)__vy_ga.channels * 2u;
  uint32_t wr    = __vy_ga_shm.wr;
  uint32_t space = __vy_ga.size - (wr - __vy_ga_shm.rd);
  uint32_t n     = bytes < space ? bytes : space;
  n -= n % frame;
  if (!n) return 0;
  uint32_t off   = wr & __vy_ga.mask;
  uint32_t first = __vy_ga.size - off;
  if (first > n) first = n;
  const uint8_t* src = (const uint8_t*)pcm;
  for (uint32_t i = 0; i < first; i++) __vy_ga.ring[off + i] = src[i];
  for (uint32_t i = first; i < n; i++) __vy_ga.ring[i - first] = src[i];
  __vy_ga_shm.wr = wr + n; /* publish AFTER the PCM stores (volatile) */
  return n;
}

/* Volume 0..100 (75 = hardware 0 dB) and mute. Rare control-plane call. */
static inline void vy_ga_ctrl(uint8_t volume, uint8_t mute) {
  if (!__vy_ga.active) return;
  os_syscall_t* sc = (os_syscall_t*)vy_syscall_buf();
  sc->hdr.group_id = VY_SYSCALL_GROUP_AUDIO;
  sc->hdr.oper_id  = VY_SC_AUDIO_CTRL;
  sc_audio_ctrl_t* req = (sc_audio_ctrl_t*)sc->arg_buff;
  req->volume = volume;
  req->mute   = mute;
  vy_syscall();
}

static inline void vy_ga_unregister(void) {
  if (!__vy_ga.active) return;
  os_syscall_t* sc = (os_syscall_t*)vy_syscall_buf();
  sc->hdr.group_id = VY_SYSCALL_GROUP_AUDIO;
  sc->hdr.oper_id  = VY_SC_AUDIO_UNREGISTER;
  vy_syscall();
  __vy_ga.active = 0;
}

/* Tiny square-wave synth for sfx/demos: writes n mono s16 samples.
 * `phase` is a caller-owned Q16 phase accumulator. */
static inline void vy_ga_synth_square(int16_t* dst, uint32_t n, uint32_t* phase,
                                      uint32_t freq_hz, uint32_t rate_hz,
                                      int16_t amp) {
  uint32_t step = rate_hz ? (uint32_t)(((uint64_t)freq_hz << 16) / rate_hz) : 0;
  uint32_t ph = *phase;
  for (uint32_t i = 0; i < n; i++) {
    dst[i] = (ph & 0x8000u) ? amp : (int16_t)-amp;
    ph += step;
  }
  *phase = ph;
}

/* ── Synth-IR mode (VY_AUDIO_MODE_SYNTH) ──────────────────────────────────
 *
 * The host runs the synthesizer; the guest enqueues timestamped commands
 * (kernel/peri/vy_synth_ir.h) — O(events) guest cost, any executor. The
 * ring is the timeline: ops are consumed when due, future ops stay queued,
 * so schedule depth == ring depth. Rules: enqueue in non-decreasing `when`
 * (on the play_pos sample clock; <= 2^31 samples ahead); ring/shm static. */

#include "kernel/peri/vy_synth_ir.h"

static uint32_t __vy_ga_swr; /* synth-mode producer cursor (bytes) */

/* Register the ring as a synth-IR timeline. Writes the VSIR preamble,
 * registers with mode=SYNTH, primes the cursor past the preamble. Returns
 * actual_rate (the sample clock rate) or 0 on failure. ring must be static,
 * 4-byte aligned, power-of-two bytes (1024+ recommended). */
static inline uint32_t vy_ga_init_synth_ex(void* ring, uint32_t ring_bytes, uint8_t flags);
static inline uint32_t vy_ga_init_synth(void* ring, uint32_t ring_bytes) {
  return vy_ga_init_synth_ex(ring, ring_bytes, 0);
}
/* The same with VY_AUDIO_REGF_* flags: VY_AUDIO_REGF_SLEEP for a timeline the app keeps scheduling from a timer
 * (BASIC.timer_sub), not from frame ticks -- without it the stream is paused while the display sleeps. */
static inline uint32_t vy_ga_init_synth_ex(void* ring, uint32_t ring_bytes, uint8_t flags) {
  vy_synth_stream_hdr_t* sh = (vy_synth_stream_hdr_t*)ring;
  sh->magic   = VY_SYNTH_IR_MAGIC;
  sh->version = VY_SYNTH_IR_VERSION;
  sh->flags   = 0;

  os_syscall_t* sc = (os_syscall_t*)vy_syscall_buf();
  sc->hdr.group_id = VY_SYSCALL_GROUP_AUDIO;
  sc->hdr.oper_id  = VY_SC_AUDIO_REGISTER;
  sc_audio_register_t* req = (sc_audio_register_t*)sc->arg_buff;
  req->sample_rate = 48000;
  req->ring_off    = (uint32_t)(uintptr_t)ring;
  req->ring_bytes  = ring_bytes;
  req->shm_off     = (uint32_t)(uintptr_t)&__vy_ga_shm;
  req->channels    = 2;
  req->mode        = VY_AUDIO_MODE_SYNTH;
  req->flags       = flags;
  req->_pad        = 0;
  req->result      = -1;
  vy_syscall();
  if (req->result != 0) return 0;

  __vy_ga.ring     = (uint8_t*)ring;
  __vy_ga.size     = ring_bytes;
  __vy_ga.mask     = ring_bytes - 1;
  __vy_ga.channels = 2;
  __vy_ga.active   = 1;
  __vy_ga_swr      = sizeof(vy_synth_stream_hdr_t);
  __vy_ga_shm.wr   = __vy_ga_swr; /* host consumer starts at 8 too */
  return req->actual_rate;
}

/* Current host synth sample clock (block granularity, ~10-43 ms). */
static inline uint32_t vy_ga_now(void) {
  return __vy_ga_shm.play_pos;
}

/* Copy one op into the timeline with wrap-PAD framing (mirror of the host
 * rule: ops never straddle the wrap). Returns len, or 0 if the ring lacks
 * space — retry next frame; nothing was written. */
static inline uint32_t vy_ga_emit(const void* op, uint32_t len) {
  if (!__vy_ga.active) return 0;
  uint32_t wr     = __vy_ga_swr;
  uint32_t space  = __vy_ga.size - (wr - __vy_ga_shm.rd);
  uint32_t contig = __vy_ga.size - (wr & __vy_ga.mask);
  uint32_t need   = (contig < len) ? contig + len : len;
  if (need > space) return 0;
  if (contig < len) {
    vy_synth_op_hdr_t pad;
    pad.length_words = 1;
    pad.opcode = VY_SYNTH_OP_PAD;
    pad.flags = 0;
    uint8_t* d = __vy_ga.ring + (wr & __vy_ga.mask);
    const uint8_t* s = (const uint8_t*)&pad;
    for (uint32_t i = 0; i < 4; i++) d[i] = s[i];
    wr += contig; /* consumer skips the whole span on PAD */
  }
  {
    uint8_t* d = __vy_ga.ring + (wr & __vy_ga.mask);
    const uint8_t* s = (const uint8_t*)op;
    for (uint32_t i = 0; i < len; i++) d[i] = s[i];
  }
  __vy_ga_swr    = wr + len;
  __vy_ga_shm.wr = __vy_ga_swr; /* publish AFTER the op bytes (volatile) */
  return len;
}

static inline uint32_t vy_ga_voice_on(uint8_t voice,
                                      const vy_synth_voice_params_t* p,
                                      uint32_t when) {
  vy_synth_op_voice_on_t op;
  op.hdr.length_words = sizeof(op) / 4;
  op.hdr.opcode = VY_SYNTH_OP_VOICE_ON;
  op.hdr.flags = voice;
  op.t = when;
  op.p = *p;
  return vy_ga_emit(&op, sizeof op);
}

static inline uint32_t vy_ga_voice_set(uint8_t voice, uint16_t mask,
                                       uint16_t freq_hz, uint8_t vol,
                                       uint8_t duty, uint32_t when) {
  vy_synth_op_voice_set_t op;
  op.hdr.length_words = sizeof(op) / 4;
  op.hdr.opcode = VY_SYNTH_OP_VOICE_SET;
  op.hdr.flags = voice;
  op.t = when;
  op.mask = mask;
  op.freq_hz = freq_hz;
  op.vol = vol;
  op.duty = duty;
  op._pad = 0;
  return vy_ga_emit(&op, sizeof op);
}

static inline uint32_t vy_ga_voice_off(uint8_t voice, uint32_t when) {
  vy_synth_op_voice_off_t op;
  op.hdr.length_words = sizeof(op) / 4;
  op.hdr.opcode = VY_SYNTH_OP_VOICE_OFF;
  op.hdr.flags = voice;
  op.t = when;
  return vy_ga_emit(&op, sizeof op);
}

/* Trigger a PCM one-shot from the blob's v7 asset directory (ids from the
 * generated VY_ASSET_* header; files via the cmake ASSETS arg).  The
 * sample is raw mono s16le at rate_hz; the host streams it from flash —
 * the guest ships ZERO sample bytes in linear memory.  flags:
 * VY_SYNTH_SMPF_LOOP.  Stop early with vy_ga_voice_off (click-free
 * release).  Returns op len, 0 = ring full (retry next frame). */
static inline uint32_t vy_ga_sample_play(uint8_t voice, uint32_t asset_id,
                                         uint16_t rate_hz, uint8_t vol,
                                         uint8_t flags, uint32_t when) {
  vy_synth_op_sample_play_t op;
  op.hdr.length_words = sizeof(op) / 4;
  op.hdr.opcode = VY_SYNTH_OP_SAMPLE_PLAY;
  op.hdr.flags  = voice;
  op.t        = when;
  op.asset_id = asset_id;
  op.rate_hz  = rate_hz;
  op.vol      = vol;
  op.flags    = flags;
  return vy_ga_emit(&op, sizeof op);
}

static inline uint32_t vy_ga_wave_load(uint8_t slot,
                                       const int8_t samples[VY_SYNTH_WAVE_LEN]) {
  vy_synth_op_wave_load_t op;
  op.hdr.length_words = sizeof(op) / 4;
  op.hdr.opcode = VY_SYNTH_OP_WAVE_LOAD;
  op.hdr.flags = slot;
  op.t = 0; /* timbre loads apply immediately */
  for (uint32_t i = 0; i < VY_SYNTH_WAVE_LEN; i++) op.samples[i] = samples[i];
  return vy_ga_emit(&op, sizeof op);
}

#endif /* VY_GUEST_AUDIO_H */
