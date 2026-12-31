/* vy_guest_mic.h -- the microphone from an app (the MIC syscalls, os_syscall.h): no syscall in steady state.
 *
 *   #define VY_APP_CAPS (VY_CAP_BASELINE | VY_CAP_MIC)   // before vy_guest.h: the shell asks the user first
 *   static uint8_t ring[8192];                         // static (BSS): the host writes it at each frame edge
 *   uint32_t rate = 0;
 *   int32_t r = vy_mic_open(16000, ring, sizeof ring, &rate);
 *   ...each frame: int16_t pcm[256]; uint32_t n = vy_mic_read(pcm, sizeof pcm);   // bytes of s16 mono at rate
 *   vy_mic_close();                                     // given back (also when the app closes)
 *
 * Results: VY_MIC_OK; VY_MIC_E_PERM (the user declined the microphone: work without it), VY_MIC_E_NODEV (no
 * microphone on this device), VY_MIC_E_BUSY (in use: the shell's tester, or another app), VY_MIC_E_ARG (a bad rate
 * or ring). Contract:
 *  - the ring and the mailbox must be static: the host writes them from the main loop between the app's turns;
 *    never memory.grow in a capturing app;
 *  - mono s16 at the RETURNED rate (the hardware may divide it differently from the one asked);
 *  - the capture runs only while the app is in front with the display awake: in the background it pauses
 *    (vy_mic_state() PAUSED, nothing written) and resumes by itself; each gap steps vy_mic_gen();
 *  - read at least the frame's worth each frame: a full ring drops what the microphone hears next (vy_mic_overruns);
 *  - the permission revoked on the app's page: STOPPED, nothing more is written (vy_mic_open again to ask). */
#ifndef VY_GUEST_MIC_H
#define VY_GUEST_MIC_H

#include "guests/include/vy_guest.h"
#include "sys/syscall/os_syscall.h"

static vy_mic_shm_t __vy_gm_shm;
static struct {
  uint8_t* ring;
  uint32_t size;
  uint8_t  active;
} __vy_gm;

static inline os_syscall_t* vy_mic__sc(uint16_t op) {
  os_syscall_t* sc = (os_syscall_t*)vy_syscall_buf();
  __builtin_memset(sc, 0, sizeof *sc);
  sc->hdr.group_id = VY_SYSCALL_GROUP_MIC;
  sc->hdr.oper_id = op;
  return sc;
}

/* Open the microphone at rate (8000..48000) into ring (static, a power of two of 256..65536 bytes); *actual (may be
 * NULL): the frames a second it will hold; flags: VY_MIC_F_* (VY_MIC_F_AEC: echo cancellation where the system has
 * it -- vy_mic_aec() says whether it runs). VY_MIC_OK or a VY_MIC_E_*. */
static inline int32_t vy_mic_open_ex(uint32_t rate, void* ring, uint32_t ring_bytes, uint32_t* actual, uint8_t flags) {
  os_syscall_t* sc = vy_mic__sc(VY_SC_MIC_OPEN);
  sc_mic_open_t* r = (sc_mic_open_t*)sc->arg_buff;
  r->flags = flags;
  r->sample_rate = rate;
  r->ring_off = (uint32_t)(uintptr_t)ring;
  r->ring_bytes = ring_bytes;
  r->shm_off = (uint32_t)(uintptr_t)&__vy_gm_shm;
  r->channels = 1;
  r->result = VY_MIC_E_NODEV;
  vy_syscall();
  if (actual) *actual = r->result == VY_MIC_OK ? r->actual_rate : 0u;
  if (r->result != VY_MIC_OK) return r->result;
  __vy_gm.ring = (uint8_t*)ring;
  __vy_gm.size = ring_bytes;
  __vy_gm.active = 1;
  return VY_MIC_OK;
}
static inline int32_t vy_mic_open(uint32_t rate, void* ring, uint32_t ring_bytes, uint32_t* actual) {
  return vy_mic_open_ex(rate, ring, ring_bytes, actual, 0);
}

/* Bytes waiting (whole s16 frames). */
static inline uint32_t vy_mic_readable(void) {
  if (!__vy_gm.active) return 0;
  const uint32_t n = __vy_gm_shm.wr - __vy_gm_shm.rd;
  return n > __vy_gm.size ? __vy_gm.size : n;
}

/* Up to bytes of s16 mono into pcm; returns the bytes copied (even). */
static inline uint32_t vy_mic_read(void* pcm, uint32_t bytes) {
  uint32_t n = vy_mic_readable();
  if (n > bytes) n = bytes;
  n &= ~1u;
  if (!n) return 0;
  const uint32_t mask = __vy_gm.size - 1u, rd = __vy_gm_shm.rd;
  uint8_t* d = (uint8_t*)pcm;
  for (uint32_t i = 0; i < n; i++) d[i] = __vy_gm.ring[(rd + i) & mask];
  __vy_gm_shm.rd = rd + n;   /* after the copy (volatile) */
  return n;
}

static inline uint32_t vy_mic_state(void)    { return __vy_gm_shm.state; }        /* VY_MIC_ST_*, 0 not open */
static inline uint32_t vy_mic_gen(void)      { return __vy_gm_shm.gen; }          /* steps at every gap       */
static inline uint32_t vy_mic_overruns(void) { return __vy_gm_shm.overruns; }     /* frames dropped (ring full) */
static inline uint16_t vy_mic_peak(void)     { return __vy_gm_shm.peak; }         /* the last frame's level   */
static inline uint16_t vy_mic_rms(void)      { return __vy_gm_shm.rms; }
static inline uint32_t vy_mic_aec(void)      { return __vy_gm_shm.aec; }          /* 1: echo cancellation runs */

/* Give the microphone back. VY_MIC_OK (also when nothing was open). */
static inline int32_t vy_mic_close(void) {
  os_syscall_t* sc = vy_mic__sc(VY_SC_MIC_CLOSE);
  vy_syscall();
  __vy_gm.active = 0;
  return ((const sc_mic_close_t*)sc->arg_buff)->result;
}

#endif
