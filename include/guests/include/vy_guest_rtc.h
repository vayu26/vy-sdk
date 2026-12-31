/* vy_guest_rtc.h -- WebRTC calls from an app (the RTC syscalls, os_syscall.h): no syscall in steady state.
 *
 *   #define VY_APP_CAPS (VY_CAP_BASELINE | VY_CAP_NET | VY_CAP_AUDIO | VY_CAP_MIC)   // before vy_guest.h
 *   static vy_rtc_shm_t shm;                                // all static (BSS): the host writes them between turns
 *   static uint8_t tx[16 * 256], rx[32 * 256];              // slot rings: 16 / 32 slots of 256 bytes
 *   static char desc[4096];                                 // the local description goes here
 *   static vy_rtc_t c;
 *   vy_rtc_open(&c, &shm, tx, 16, rx, 32, 256, desc, sizeof desc, VY_RTC_CODEC_PCMU | VY_RTC_CODEC_PCMA,
 *               "stun:stun.l.google.com:19302");
 *   vy_rtc_offer(&c);                 // ... VY_EV_RTC_DESC: send desc[0 .. shm.desc_len) to the peer ...
 *   vy_rtc_remote(&c, answer, n);     // the peer's answer (or: vy_rtc_remote(offer) then vy_rtc_answer)
 *   ... VY_EV_RTC_STATE CONNECTED: shm.codec / shm.send_pt / shm.clock say what was agreed ...
 *   vy_rtc_send(&c, ts, marker, frame, n);           // an encoded frame out (each 20 ms)
 *   while ((n = vy_rtc_recv(&c, &hdr, buf, sizeof buf)) >= 0) ...   // frames in (on VY_EV_RTC_MEDIA, or each frame)
 *   vy_rtc_close(&c);
 *
 * The kernel keeps ICE, DTLS, the SRTP keys, the RTP header and RTCP; the codec, the jitter buffer and playout are the
 * app's. Signaling is the app's too (any channel); vy_rtc_sig_* seal and open its messages with a key derived from a
 * secret both ends share, kept in the kernel: a public relay then carries only ciphertext.
 * Results: VY_RTC_OK / a handle, or VY_RTC_E_* (NOSYS: a system built without calls -- run without them). The
 * vy_rtc_* calls that make syscalls clobber the shared syscall buffer: copy an event's payload out first. */
#ifndef VY_GUEST_RTC_H
#define VY_GUEST_RTC_H

#include "guests/include/vy_guest.h"
#include "sys/syscall/os_syscall.h"

typedef struct {
  vy_rtc_shm_t* shm;
  uint8_t*      tx;
  uint8_t*      rx;
  uint16_t      tx_slots, rx_slots, slot_bytes;
  int32_t       h;
} vy_rtc_t;

static inline os_syscall_t* vy_rtc__sc(uint16_t op) {
  os_syscall_t* sc = (os_syscall_t*)vy_syscall_buf();
  __builtin_memset(sc, 0, sizeof *sc);
  sc->hdr.group_id = VY_SYSCALL_GROUP_RTC;
  sc->hdr.oper_id = op;
  return sc;
}
static inline uint32_t vy_rtc__len(const char* s) { uint32_t n = 0; while (s && s[n]) n++; return n; }

/* A connection on the app's rings (static; slot_bytes = 16 + the largest frame, a multiple of 4). ice: the servers,
 * "stun:host[:port]" and/or "turn:user:pass@host[:port]" (',' between), or NULL; flags: VY_RTC_F_* (RELAY_ONLY needs a
 * "turn:" server). The handle (> 0, also kept in c->h) or a VY_RTC_E_*. */
static inline int32_t vy_rtc_open_ex(vy_rtc_t* c, vy_rtc_shm_t* shm, void* tx, uint16_t tx_slots, void* rx,
                                     uint16_t rx_slots, uint16_t slot_bytes, char* desc, uint32_t desc_cap,
                                     uint8_t codecs, const char* ice, uint8_t flags) {
  os_syscall_t* sc = vy_rtc__sc(VY_SC_RTC_OPEN);
  sc_rtc_open_t* r = (sc_rtc_open_t*)sc->arg_buff;
  __builtin_memset(r, 0, sizeof *r);                 /* the syscall buffer is shared: no stale bytes in the request */
  r->flags = flags;
  r->shm_off = (uint32_t)(uintptr_t)shm;
  r->txt_off = (uint32_t)(uintptr_t)desc;
  r->txt_cap = desc_cap;
  r->tx_off = (uint32_t)(uintptr_t)tx;
  r->rx_off = (uint32_t)(uintptr_t)rx;
  r->tx_slots = tx_slots; r->rx_slots = rx_slots; r->slot_bytes = slot_bytes;
  r->codecs = codecs;
  r->ice_off = (uint32_t)(uintptr_t)ice;
  r->ice_len = vy_rtc__len(ice);
  r->result = VY_RTC_E_NOSYS;
  vy_syscall();
  c->shm = shm; c->tx = (uint8_t*)tx; c->rx = (uint8_t*)rx;
  c->tx_slots = tx_slots; c->rx_slots = rx_slots; c->slot_bytes = slot_bytes;
  c->h = r->result > 0 ? r->result : 0;
  return r->result;
}
static inline int32_t vy_rtc_open(vy_rtc_t* c, vy_rtc_shm_t* shm, void* tx, uint16_t tx_slots, void* rx,
                                  uint16_t rx_slots, uint16_t slot_bytes, char* desc, uint32_t desc_cap,
                                  uint8_t codecs, const char* ice) {
  return vy_rtc_open_ex(c, shm, tx, tx_slots, rx, rx_slots, slot_bytes, desc, desc_cap, codecs, ice, 0);
}

static inline int32_t vy_rtc__op(vy_rtc_t* c, uint16_t op, const char* txt, uint32_t len) {
  os_syscall_t* sc = vy_rtc__sc(op);
  sc_rtc_op_t* r = (sc_rtc_op_t*)sc->arg_buff;
  r->handle = c->h;
  r->txt_off = (uint32_t)(uintptr_t)txt;
  r->txt_len = len;
  r->result = VY_RTC_E_NOSYS;
  vy_syscall();
  return r->result;
}
/* Gather candidates, then write our offer into desc (VY_EV_RTC_DESC). */
static inline int32_t vy_rtc_offer(vy_rtc_t* c) { return vy_rtc__op(c, VY_SC_RTC_OFFER, 0, 0); }
/* After vy_rtc_remote took the peer's offer: gather, then write our answer into desc (VY_EV_RTC_DESC). */
static inline int32_t vy_rtc_answer(vy_rtc_t* c) { return vy_rtc__op(c, VY_SC_RTC_ANSWER, 0, 0); }
/* The peer's description (offer or answer). VY_RTC_E_REFUSED: nothing in it this side can take. */
static inline int32_t vy_rtc_remote(vy_rtc_t* c, const char* sdp, uint32_t len) { return vy_rtc__op(c, VY_SC_RTC_REMOTE, sdp, len); }
static inline int32_t vy_rtc_close(vy_rtc_t* c) { const int32_t r = vy_rtc__op(c, VY_SC_RTC_CLOSE, 0, 0); c->h = 0; return r; }

/* One encoded frame out, stamped ts (the codec's clock); marker: the first of a talk spurt. 0, or -1 (the ring is
 * full: the host has not caught up -- the frame is dropped). No syscall. */
static inline int vy_rtc_send(vy_rtc_t* c, uint32_t ts, int marker, const void* pay, uint32_t len) {
  vy_rtc_shm_t* s = c->shm;
  const uint32_t wr = s->tx_wr;
  if (wr - s->tx_rd >= c->tx_slots || len > (uint32_t)c->slot_bytes - sizeof(vy_rtc_slot_t)) return -1;
  uint8_t* sl = c->tx + (wr % c->tx_slots) * c->slot_bytes;
  vy_rtc_slot_t h;
  __builtin_memset(&h, 0, sizeof h);
  h.len = (uint16_t)len; h.marker = marker ? 1u : 0u; h.ts = ts;
  __builtin_memcpy(sl, &h, sizeof h);
  __builtin_memcpy(sl + sizeof h, pay, len);
  s->tx_wr = wr + 1u;
  return 0;
}
/* The next received frame: its header into *hdr, its payload into pay (cap bytes); returns the payload's length, or
 * -1 when the ring is empty. No syscall. */
static inline int vy_rtc_recv(vy_rtc_t* c, vy_rtc_slot_t* hdr, void* pay, uint32_t cap) {
  vy_rtc_shm_t* s = c->shm;
  const uint32_t rd = s->rx_rd;
  if (rd == s->rx_wr) return -1;
  const uint8_t* sl = c->rx + (rd % c->rx_slots) * c->slot_bytes;
  __builtin_memcpy(hdr, sl, sizeof *hdr);
  uint32_t n = hdr->len;
  if (n > (uint32_t)c->slot_bytes - sizeof(vy_rtc_slot_t)) n = 0;
  if (n > cap) n = cap;
  __builtin_memcpy(pay, sl + sizeof *hdr, n);
  s->rx_rd = rd + 1u;
  return (int)n;
}

static inline int32_t vy_rtc__sig(uint16_t op, const void* in, uint32_t in_len, void* out, uint32_t out_cap, uint32_t* out_len) {
  os_syscall_t* sc = vy_rtc__sc(op);
  sc_rtc_sig_t* r = (sc_rtc_sig_t*)sc->arg_buff;
  r->in_off = (uint32_t)(uintptr_t)in; r->in_len = in_len;
  r->out_off = (uint32_t)(uintptr_t)out; r->out_cap = out_cap;
  r->result = VY_RTC_E_NOSYS;
  vy_syscall();
  if (out_len) *out_len = r->out_len;
  return r->result;
}
/* The signaling key from a secret both ends share (the kernel keeps it); topic: "vycall-" + 32 hex, NUL-ended (40). */
static inline int32_t vy_rtc_sig_key(const char* secret, uint32_t len, char topic[40]) {
  return vy_rtc__sig(VY_SC_RTC_SIG_KEY, secret, len, topic, 40, 0);
}
/* in -> out = 12-byte nonce | ciphertext | 16-byte tag (len + 28 bytes). */
static inline int32_t vy_rtc_sig_seal(const void* in, uint32_t len, void* out, uint32_t cap, uint32_t* out_len) {
  return vy_rtc__sig(VY_SC_RTC_SIG_SEAL, in, len, out, cap, out_len);
}
/* Sealed -> the message; VY_RTC_E_AUTH: not sealed with this key, or altered (nothing written). */
static inline int32_t vy_rtc_sig_open(const void* in, uint32_t len, void* out, uint32_t cap, uint32_t* out_len) {
  return vy_rtc__sig(VY_SC_RTC_SIG_OPEN, in, len, out, cap, out_len);
}

#endif /* VY_GUEST_RTC_H */
