/* Guest-side socket SDK — zero-syscall steady state for data.
 *
 * Ownership contract: the rx/tx datagram-slot rings and the vy_net_shm_t live
 * in the GUEST's own (static BSS) memory. The host resolves these offsets and
 * moves bytes between them and the wire; the guest never hands the host a copy.
 * Control ops (open/bind/connect/close) are syscalls; send/recv are pure ring
 * operations (no syscall). Readiness arrives as a VY_EV_NET_EVENT in the
 * guest's event_handler — the guest then drains its rx ring.
 *
 * Rules (mirror the audio SDK):
 *  - Rings + shm MUST be static (BSS): never memory.grow after open.
 *  - Guest owns shm.tx_wr (producer) + shm.rx_rd (consumer); the host owns
 *    shm.tx_rd + shm.rx_wr (read them to size writes / find new data).
 *  - vy_gn_* control calls clobber the shared syscall buffer.
 *
 * UDP uses datagram-slot rings; TCP uses byte rings (vy_gn_tcp_*).
 */
#ifndef VY_GUEST_NET_H
#define VY_GUEST_NET_H

#include "guests/include/vy_guest.h"
#include "sys/syscall/os_syscall.h"

/* Optional TLS/DTLS peer-verification config. The kernel applies it before the handshake;
 * keys + the verification itself stay kernel-side. verify_mode: 0 none, 1 PIN (SPKI
 * SHA-256), 2 FINGERPRINT (cert SHA-256, e.g. a WebRTC a=fingerprint). fp -> 32 expected
 * hash bytes (when mode != 0). sni -> server hostname (TLS only; sent in the ClientHello
 * and, when mode != 0, matched against the cert). DTLS authenticates by fingerprint only. */
#define VY_GN_TLS_VERIFY_NONE        0
#define VY_GN_TLS_VERIFY_PIN         1
#define VY_GN_TLS_VERIFY_FINGERPRINT 2
typedef struct {
  const char*    sni;          /* NULL = none (TLS only) */
  const uint8_t* fp;           /* 32 bytes; NULL = none  */
  uint8_t        verify_mode;  /* VY_GN_TLS_VERIFY_*      */
} vy_gn_tls_cfg_t;

static inline uint16_t vy_gn__strlen16(const char* s){
  uint32_t n = 0; while(s && s[n] && n < 0xFFFFu) n++; return (uint16_t)n;
}
static inline void vy_gn__apply_tls_cfg(sc_net_open_t* req, const vy_gn_tls_cfg_t* cfg){
  req->verify_mode = 0; req->sni_off = 0; req->sni_len = 0; req->fp_off = 0;
  if(!cfg) return;
  req->verify_mode = cfg->verify_mode;
  req->fp_off      = (uint32_t)(uintptr_t)cfg->fp;
  if(cfg->sni){ req->sni_off = (uint32_t)(uintptr_t)cfg->sni; req->sni_len = vy_gn__strlen16(cfg->sni); }
}

typedef struct {
  vy_net_shm_t          shm;        /* control block (host reads/writes) */
  vy_net_dgram_slot_t*  rx;         /* UDP rx ring (host produces); NULL for DTLS    */
  vy_net_dgram_slot_t*  tx;         /* UDP tx ring (guest produces); NULL for DTLS   */
  uint32_t              rx_slots;
  uint32_t              tx_slots;
  /* tx-slot plaintext placement: UDP writes at offset 0 (payload = the datagram); DTLS writes at
   * VY_NET_DTLS_TXOFF so the kernel seals the record framing in place around it (zero-copy). */
  uint16_t              tx_off, tx_max;
  /* DTLS: ONE plaintext buffer (dbuf/dsize) carved into compact app rings; dcarve is recomputed at
   * open with the SAME vy_net_dtls_carve() the kernel uses (no published reply). rx/tx above unused. */
  uint8_t*              dbuf;
  uint32_t              dsize;
  vy_net_dtls_carve_t   dcarve;
  int32_t               handle;     /* <=0 until open succeeds */
} vy_gn_sock_t;

/* Open a UDP socket bound to the given rings (static arrays in guest memory).
 * Returns the handle (>0) or <=0 on failure. */
static inline int32_t vy_gn_udp_open(vy_gn_sock_t* s, uint8_t family,
                                     vy_net_dgram_slot_t* rx, uint32_t rx_slots,
                                     vy_net_dgram_slot_t* tx, uint32_t tx_slots){
  s->rx = rx; s->tx = tx; s->rx_slots = rx_slots; s->tx_slots = tx_slots;
  s->tx_off = 0; s->tx_max = VY_NET_DGRAM_MAX;          /* plain UDP: payload IS the datagram */
  s->handle = -1;
  os_syscall_t* sc = (os_syscall_t*)vy_syscall_buf();
  sc->hdr.group_id = VY_SYSCALL_GROUP_NET;
  sc->hdr.oper_id  = VY_SC_NET_OPEN;
  sc_net_open_t* req = (sc_net_open_t*)sc->arg_buff;
  __builtin_memset(req, 0, sizeof *req);   /* the buffer is shared: a field left from another call (tls_mode) must not leak in */
  req->proto    = VY_NET_SOCK_UDP;
  req->family   = family;
  req->rx_off   = (uint32_t)(uintptr_t)rx;  req->rx_slots = rx_slots;
  req->tx_off   = (uint32_t)(uintptr_t)tx;  req->tx_slots = tx_slots;
  req->shm_off  = (uint32_t)(uintptr_t)&s->shm;
  req->handle   = -1;
  vy_syscall();
  s->handle = req->handle;
  return s->handle;
}

static inline int vy_gn_bind(vy_gn_sock_t* s, uint8_t family,
                             const uint8_t addr[16], uint16_t port){
  os_syscall_t* sc = (os_syscall_t*)vy_syscall_buf();
  sc->hdr.group_id = VY_SYSCALL_GROUP_NET;
  sc->hdr.oper_id  = VY_SC_NET_BIND;
  sc_net_addr_t* req = (sc_net_addr_t*)sc->arg_buff;
  req->handle = s->handle; req->family = family; req->port = port;
  for(int i = 0; i < 16; i++) req->addr[i] = addr ? addr[i] : 0;
  req->result = -1;
  vy_syscall();
  return req->result;
}

/* Queue a datagram (zero-syscall): write the next tx slot + publish tx_wr.
 * Returns bytes queued, or 0 if the ring is full. The host pump sends it. */
static inline int vy_gn_sendto(vy_gn_sock_t* s, const void* data, uint16_t len,
                               uint8_t family, const uint8_t addr[16], uint16_t port){
  if(s->handle <= 0 || !s->tx) return 0;                     /* no tx ring → syscall-send socket: use vy_gn_*_send */
  uint16_t cap = s->tx_max ? s->tx_max : VY_NET_DGRAM_MAX;   /* DTLS leaves room for in-place framing */
  if(len > cap) len = cap;
  uint32_t wr = s->shm.tx_wr;
  if(wr - s->shm.tx_rd >= s->tx_slots) return 0;       /* full */
  vy_net_dgram_slot_t* slot = &s->tx[wr % s->tx_slots];
  slot->len = len; slot->family = family; slot->port = port;
  for(int i = 0; i < 16; i++) slot->addr[i] = addr ? addr[i] : 0;
  const uint8_t* p = (const uint8_t*)data;
  for(uint16_t i = 0; i < len; i++) slot->payload[s->tx_off + i] = p[i];   /* tx_off=0 UDP, =TXOFF DTLS */
  s->shm.tx_wr = wr + 1;                                 /* publish AFTER payload */
  return len;
}

/* Send ONE datagram via a direct syscall instead of the tx ring — for sockets opened tx-less
 * (tx=NULL, tx_slots=0). The kernel reads the payload by offset, seals (DTLS) or frames (UDP)
 * it, and puts it on the wire synchronously; returns bytes sent, or <0. This trades the tx
 * ring's guest BSS for one host call per datagram — a fit for low-rate / RAM-tight / bursty
 * senders (no ring-full backpressure). High-rate steady senders should keep the ring
 * (vy_gn_sendto) to stay zero-copy. There is no syscall-send for TLS: TCP retains bytes for
 * retransmit, so its tx ring is mandatory regardless. */
static inline int vy_gn__net_send(vy_gn_sock_t* s, const void* data, uint16_t len,
                                  uint8_t family, const uint8_t addr[16], uint16_t port){
  if(s->handle <= 0) return -1;
  os_syscall_t* sc = (os_syscall_t*)vy_syscall_buf();
  sc->hdr.group_id = VY_SYSCALL_GROUP_NET;
  sc->hdr.oper_id  = VY_SC_NET_SEND;
  sc_net_send_t* req = (sc_net_send_t*)sc->arg_buff;
  req->handle   = s->handle;
  req->data_off = (uint32_t)(uintptr_t)data;
  req->len      = len;
  req->family   = family;
  req->port     = port;
  for(int i = 0; i < 16; i++) req->addr[i] = addr ? addr[i] : 0;
  req->result   = -1;
  vy_syscall();
  return req->result;
}
/* Plain UDP: send a datagram to addr/port (mirrors vy_gn_sendto, but via syscall — no tx ring). */
static inline int vy_gn_udp_send(vy_gn_sock_t* s, const void* data, uint16_t len,
                                 uint8_t family, const uint8_t addr[16], uint16_t port){
  return vy_gn__net_send(s, data, len, family, addr, port);
}

/* Dequeue one received datagram (zero-syscall). Returns payload bytes copied,
 * or 0 if none pending. Optional out-params receive the peer addr/port. */
static inline int vy_gn_recvfrom(vy_gn_sock_t* s, void* out, uint16_t max,
                                 uint8_t* family, uint8_t addr[16], uint16_t* port){
  uint32_t rd = s->shm.rx_rd;
  if(rd == s->shm.rx_wr) return 0;                       /* empty */
  vy_net_dgram_slot_t* slot = &s->rx[rd % s->rx_slots];
  uint16_t n = slot->len; if(n > max) n = max;
  uint8_t* o = (uint8_t*)out;
  for(uint16_t i = 0; i < n; i++) o[i] = slot->payload[i];
  if(family) *family = slot->family;
  if(addr) for(int i = 0; i < 16; i++) addr[i] = slot->addr[i];
  if(port) *port = slot->port;
  s->shm.rx_rd = rd + 1;                                 /* publish consumer */
  return n;
}

static inline int vy_gn_close(vy_gn_sock_t* s){
  if(s->handle <= 0) return 0;
  os_syscall_t* sc = (os_syscall_t*)vy_syscall_buf();
  sc->hdr.group_id = VY_SYSCALL_GROUP_NET;
  sc->hdr.oper_id  = VY_SC_NET_CLOSE;
  sc_net_close_t* req = (sc_net_close_t*)sc->arg_buff;
  req->handle = s->handle; req->result = -1;
  vy_syscall();
  s->handle = -1;
  return req->result;
}

/* ── DTLS over UDP: transparent secure datagrams ──────────────────────────────
 * Like a UDP socket (vy_gn_sock_t + the dgram slot rings), but the kernel runs DTLS
 * 1.3 transparently: the guest reads/writes PLAINTEXT datagrams through the slots; keys
 * + handshake stay kernel-only. Connect to a peer (triggers the handshake; CONNECTED
 * arrives as an event), then sendto/recvfrom plaintext (the addr is the connected peer). */
/* ONE plaintext buffer of `size` bytes — the kernel carves the handshake scratch + the compact app
 * rings from it (no separate slot rings, no dedicated scratch). rx_rec / tx_rec are the app record
 * sizes and are INDEPENDENT: rx_rec>0 ⇒ a compact rx ring (recv via vy_gn_dtls_recv); rx_rec==0 ⇒
 * the guest can't receive in-band (kernel sink/poll only). tx_rec>0 ⇒ a compact tx ring (zero-copy
 * vy_gn_dtls_send); tx_rec==0 ⇒ tx-less (vy_gn_dtls_send falls back to one syscall per datagram).
 * `size` must be >= the carve floor (vy_net_dtls_carve returns 0 → open fails). Keys stay kernel-only. */
static inline int32_t vy_gn_dtls_open_ex(vy_gn_sock_t* s, uint8_t family, uint8_t* buf, uint32_t size,
                                         uint16_t rx_rec, uint16_t tx_rec, const vy_gn_tls_cfg_t* cfg){
  s->rx = 0; s->tx = 0; s->rx_slots = 0; s->tx_slots = 0;
  s->dbuf = buf; s->dsize = size; s->handle = -1;
  if(!vy_net_dtls_carve(size, rx_rec, tx_rec, &s->dcarve)) return -1;   /* recompute the kernel's carve */
  os_syscall_t* sc = (os_syscall_t*)vy_syscall_buf();
  sc->hdr.group_id = VY_SYSCALL_GROUP_NET;
  sc->hdr.oper_id  = VY_SC_NET_OPEN;
  sc_net_open_t* req = (sc_net_open_t*)sc->arg_buff;
  __builtin_memset(req, 0, sizeof *req);   /* the buffer is shared: a field left from another call (tls_mode) must not leak in */
  req->proto     = VY_NET_SOCK_UDP;
  req->family    = family;
  req->dtls_mode = 1;
  req->rx_off   = (uint32_t)(uintptr_t)buf;  req->rx_slots = size;   /* one buffer: base + size(bytes) */
  req->tx_off   = 0;                          req->tx_slots = 0;
  req->shm_off  = (uint32_t)(uintptr_t)&s->shm;
  req->ctxt_rx_slots = rx_rec; req->ctxt_tx_slots = tx_rec;          /* app record sizes */
  vy_gn__apply_tls_cfg(req, cfg);   /* DTLS uses verify_mode + fp; sni is ignored */
  req->handle   = -1;
  vy_syscall();
  s->handle = req->handle;
  return s->handle;
}
/* cfg-less convenience (no peer verification — dev default). */
static inline int32_t vy_gn_dtls_open(vy_gn_sock_t* s, uint8_t family, uint8_t* buf, uint32_t size,
                                      uint16_t rx_rec, uint16_t tx_rec){
  return vy_gn_dtls_open_ex(s, family, buf, size, rx_rec, tx_rec, 0);
}
/* Receive one decrypted app record from the compact rx ring (zero-syscall). Returns bytes copied,
 * or 0 if none pending. */
static inline int vy_gn_dtls_recv(vy_gn_sock_t* s, void* out, uint16_t max){
  if(s->handle <= 0 || !s->dcarve.rx_count) return 0;
  uint32_t rd = s->shm.rx_rd;
  if(rd == s->shm.rx_wr) return 0;                       /* empty */
  uint8_t* rec = s->dbuf + s->dcarve.rx_off + (rd % s->dcarve.rx_count) * s->dcarve.rx_stride;
  uint16_t n = (uint16_t)(rec[0] | (rec[1] << 8)); if(n > max) n = max;
  uint8_t* o = (uint8_t*)out; const uint8_t* p = rec + 2;
  for(uint16_t i = 0; i < n; i++) o[i] = p[i];
  s->shm.rx_rd = rd + 1;                                 /* publish consumer */
  return n;
}

/* Connect a DTLS socket to a peer (kicks off the handshake; CONNECTED via an event). */
static inline int vy_gn_dtls_connect(vy_gn_sock_t* s, uint8_t family,
                                     const uint8_t addr[16], uint16_t port){
  if(s->handle <= 0) return -1;
  os_syscall_t* sc = (os_syscall_t*)vy_syscall_buf();
  sc->hdr.group_id = VY_SYSCALL_GROUP_NET;
  sc->hdr.oper_id  = VY_SC_NET_CONNECT;
  sc_net_addr_t* req = (sc_net_addr_t*)sc->arg_buff;
  req->handle = s->handle; req->family = family; req->port = port;
  for(int i = 0; i < 16; i++) req->addr[i] = addr ? addr[i] : 0;
  req->result = -1;
  vy_syscall();
  return req->result;
}

/* DTLS: send plaintext to the connected peer. With a tx ring (tx_rec>0) this is zero-copy — write
 * the next compact tx record (plaintext past the reserved framing) + publish tx_wr; the kernel seals
 * in place + sends. Returns bytes queued, or 0 if the ring is full. tx-less (tx_rec==0) falls back to
 * one NET.send syscall per datagram. */
static inline int vy_gn_dtls_send(vy_gn_sock_t* s, const void* data, uint16_t len){
  if(s->handle <= 0) return -1;
  if(!s->dcarve.tx_count) return vy_gn__net_send(s, data, len, 0, 0, 0);   /* tx-less */
  uint16_t cap = (uint16_t)(s->dcarve.tx_stride - 2u - VY_NET_DTLS_TXOFF - 17u);
  if(len > cap) len = cap;
  uint32_t wr = s->shm.tx_wr;
  if(wr - s->shm.tx_rd >= s->dcarve.tx_count) return 0;   /* full */
  uint8_t* rec = s->dbuf + s->dcarve.fl_off + (wr % s->dcarve.tx_count) * s->dcarve.tx_stride;
  rec[0] = (uint8_t)len; rec[1] = (uint8_t)(len >> 8);
  uint8_t* p = rec + 2 + VY_NET_DTLS_TXOFF; const uint8_t* d = (const uint8_t*)data;
  for(uint16_t i = 0; i < len; i++) p[i] = d[i];
  s->shm.tx_wr = wr + 1;                                  /* publish AFTER plaintext */
  return len;
}

/* ── TCP: byte rings (the host engine drives them; readiness via events) ──── */

typedef struct {
  vy_net_shm_t shm;                       /* control block (host reads/writes) */
  uint8_t*     rx;  uint32_t rx_size, rx_mask;   /* host produces (in-order)    */
  uint8_t*     tx;  uint32_t tx_size, tx_mask;   /* guest produces (stream)     */
  /* TLS only: app rx is read IN PLACE from ctxt_rx (= rx above) via a {off,len} span ring; desc
   * is NULL for plain TCP (byte-ring recv). desc_consumed = partial-read offset in the current
   * span when a recv() doesn't drain a whole record. */
  vy_net_rxdesc_t* desc;  uint32_t desc_slots, desc_consumed;
  /* TLS in-place tx: the guest seals records straight into ctxt_tx (= tx above). tls_base_ct is
   * the ciphertext sealed edge it frames from (resynced to shm.tx_rd when the host seals); tls_burst
   * is the plaintext it has framed since that base (the current unsealed run). */
  uint32_t     tls_base_ct, tls_burst;
  int32_t      handle;                    /* <=0 until open succeeds            */
} vy_gn_tcp_sock_t;

/* A ring size MUST be an exact power of two (the host + guest both index it by `& (size-1)`).
 * The caller owns that contract: a non-pow2 ring size is an API failure, not a silent round-down
 * (rounding down once masked a buffer that was a few bytes shy of HS_MAX+LEAF and failed the
 * handshake with no diagnostic). */
static inline int vy_gn__is_pow2(uint32_t v){ return v && !(v & (v - 1u)); }

/* Open a TCP socket bound to two byte rings (static guest arrays). rx_size/tx_size MUST be exact
 * powers of two — a non-pow2 size fails the open (returns <=0) rather than being rounded. */
static inline int32_t vy_gn_tcp_open(vy_gn_tcp_sock_t* s, uint8_t family,
                                     uint8_t* rx, uint32_t rx_size,
                                     uint8_t* tx, uint32_t tx_size){
  if(!vy_gn__is_pow2(rx_size) || !vy_gn__is_pow2(tx_size)){ s->handle = -1; return -1; }
  s->rx = rx; s->tx = tx;
  s->rx_size = rx_size; s->rx_mask = rx_size - 1u;
  s->tx_size = tx_size; s->tx_mask = tx_size - 1u;
  s->desc = 0;                             /* plain TCP: byte-ring recv */
  s->handle = -1;
  os_syscall_t* sc = (os_syscall_t*)vy_syscall_buf();
  sc->hdr.group_id = VY_SYSCALL_GROUP_NET;
  sc->hdr.oper_id  = VY_SC_NET_OPEN;
  sc_net_open_t* req = (sc_net_open_t*)sc->arg_buff;
  __builtin_memset(req, 0, sizeof *req);   /* the buffer is shared: a field left from another call (tls_mode) must not leak in */
  req->proto   = VY_NET_SOCK_TCP;
  req->family  = family;
  req->rx_off  = (uint32_t)(uintptr_t)rx;  req->rx_slots = s->rx_size;
  req->tx_off  = (uint32_t)(uintptr_t)tx;  req->tx_slots = s->tx_size;
  req->shm_off = (uint32_t)(uintptr_t)&s->shm;
  req->handle  = -1;
  vy_syscall();
  s->handle = req->handle;
  return s->handle;
}

/* ── TLS in-place tx: the guest seals records straight into ctxt_tx ────────────
 * There is NO plaintext tx ring — the guest writes PLAINTEXT record bodies directly into the
 * inner-TCP ciphertext tx ring (ctxt_tx), leaving the version prefix before each body (5 for 1.3,
 * 13 for 1.2 = header [+ explicit nonce]) and the tail after (1.3: inner-type + tag = 17; 1.2:
 * tag = 16). The kernel seals each record IN PLACE at the loop edge (guest suspended → encrypted
 * before any byte ships). Writes COALESCE + fill: a record grows to the max body, then the next
 * opens, continuing until the ring's free space is exhausted (then the write returns short —
 * backpressure). N small writes share one header+tag. The kernel publishes (negotiated version,
 * max record body) in shm.tx_cfg at CONNECTED; the placement base is shm.tx_rd (ciphertext sealed
 * edge) and flow control is vs shm.tx_acked. Framing constants mirror vy_tls.c (vy_tls_tx_seal). */
#define VY_GN_TLS_OVERHEAD_13  22u    /* 5 hdr + 1 inner-type + 16 tag */
#define VY_GN_TLS_OVERHEAD_12  29u    /* 5 hdr + 8 explicit-nonce + 16 tag */
#define VY_GN_TLS_PREFIX_13     5u    /* body offset within the record (1.3) */
#define VY_GN_TLS_PREFIX_12    13u    /* body offset within the record (1.2) */
#define VY_GN_TLS_CFG_TLS12    0x80000000u           /* shm.tx_cfg: negotiated TLS 1.2 */
#define VY_GN_TLS_CFG_MAXBODY(c)  ((c) & 0xFFFFu)    /* shm.tx_cfg: max record body */
static inline uint32_t vy_gn_tls_record_size(uint32_t body, int tls12){
  return body + (tls12 ? VY_GN_TLS_OVERHEAD_12 : VY_GN_TLS_OVERHEAD_13);
}

/* Open a transparent TLS 1.3 client over ONE guest buffer carved by the kernel into
 * [ctxt_rx | ctxt_tx | rx_aux] (each pow2-floored): the inner-TCP CIPHERTEXT rings (wire) + a
 * handshake-reassembly / rx-descriptor scratch. The guest reads plaintext IN PLACE from ctxt_rx
 * (vy_gn_tcp_recv → descriptors) and writes plaintext IN PLACE into ctxt_tx (vy_gn_tcp_send →
 * vy_gn_tls_write); keys + handshake + the wrapped TCP stay kernel-only. `rx_aux` must hold a TLS
 * record AND the handshake reassembly (>= VY_TLS_HS_MAX+VY_TLS_LEAF_MAX, i.e. 16384 floored), and
 * ctxt_tx must hold at least one max record. The buffer must be >= crx + ctx + rx_aux. cfg
 * pins/verifies the peer + sends SNI (NULL = dev default). The CONNECTED event fires post-handshake. */
static inline int32_t vy_gn_tls_open_ex(vy_gn_tcp_sock_t* s, uint8_t family, uint8_t* buf,
                                        uint32_t ctxt_rx_cap, uint32_t ctxt_tx_cap,
                                        uint32_t rx_aux_cap, const vy_gn_tls_cfg_t* cfg){
  if(!vy_gn__is_pow2(ctxt_rx_cap) || !vy_gn__is_pow2(ctxt_tx_cap)){ s->handle = -1; return -1; }  /* rings MUST be pow2 */
  uint32_t crx = ctxt_rx_cap, ctx = ctxt_tx_cap;
  uint32_t aux = rx_aux_cap;                                        /* rx_aux is flat (hs/leaf) + modulo desc — no pow2 needed */
  s->rx = buf;            s->rx_size = crx; s->rx_mask = crx - 1u;   /* app rx read IN PLACE from ctxt_rx */
  s->desc = (vy_net_rxdesc_t*)(buf + crx + ctx);                    /* descriptor ring overlays rx_aux */
  s->desc_slots = VY_NET_TLS_DESC_SLOTS; s->desc_consumed = 0;
  s->tx = buf + crx;      s->tx_size = ctx; s->tx_mask = ctx - 1u;  /* ctxt_tx — in-place seal target */
  s->tls_base_ct = 0; s->tls_burst = 0;
  s->handle = -1;
  os_syscall_t* sc = (os_syscall_t*)vy_syscall_buf();
  sc->hdr.group_id = VY_SYSCALL_GROUP_NET;
  sc->hdr.oper_id  = VY_SC_NET_OPEN;
  sc_net_open_t* req = (sc_net_open_t*)sc->arg_buff;
  __builtin_memset(req, 0, sizeof *req);   /* the buffer is shared: a field left from another call (tls_mode) must not leak in */
  req->proto    = VY_NET_SOCK_TCP;
  req->family   = family;
  req->tls_mode = 1;
  req->rx_off  = (uint32_t)(uintptr_t)buf;  req->rx_slots = aux;  /* whole-buffer base + rx_aux cap */
  req->tx_off  = (uint32_t)(uintptr_t)buf;  req->tx_slots = 0;    /* no ptxt_tx — tx is in-place in ctxt_tx */
  req->shm_off = (uint32_t)(uintptr_t)&s->shm;
  req->ctxt_rx_off = 0; req->ctxt_rx_slots = crx;   /* ctxt caps; the kernel derives the offsets */
  req->ctxt_tx_off = 0; req->ctxt_tx_slots = ctx;
  vy_gn__apply_tls_cfg(req, cfg);
  req->handle  = -1;
  vy_syscall();
  s->handle = req->handle;
  return s->handle;
}
/* cfg-less convenience: no peer verification (dev default). */
static inline int32_t vy_gn_tls_open(vy_gn_tcp_sock_t* s, uint8_t family, uint8_t* buf,
                                     uint32_t ctxt_rx_cap, uint32_t ctxt_tx_cap, uint32_t rx_aux_cap){
  return vy_gn_tls_open_ex(s, family, buf, ctxt_rx_cap, ctxt_tx_cap, rx_aux_cap, 0);
}

/* In-place coalescing TLS write — see the framing block above. Appends `len` plaintext bytes as
 * TLS record bodies straight into ctxt_tx (filling the open record to the max body, then opening
 * the next, up to the ring free space); the kernel seals every framed record at the loop edge.
 * Returns plaintext bytes accepted (< len under ring backpressure; 0 if not yet CONNECTED). No
 * syscall. The per-byte loop keeps it simple; bursts are bounded by the ring. */
static inline uint32_t vy_gn_tls_write(vy_gn_tcp_sock_t* s, const void* data, uint32_t len){
  if(s->handle <= 0 || !s->desc) return 0;                          /* TLS sockets only (desc != NULL) */
  uint32_t cfg = s->shm.tx_cfg;
  if(cfg == 0) return 0;                                            /* not CONNECTED yet (cfg set then) */
  uint32_t tls12  = cfg & VY_GN_TLS_CFG_TLS12;
  uint32_t prefix = tls12 ? VY_GN_TLS_PREFIX_12 : VY_GN_TLS_PREFIX_13;
  uint32_t tail   = tls12 ? 16u : 17u;                              /* 1.2: tag; 1.3: inner-type + tag */
  uint32_t over   = prefix + tail;
  uint32_t mb     = VY_GN_TLS_CFG_MAXBODY(cfg);
  if(mb == 0) return 0;
  uint32_t full   = over + mb;                                      /* a full record's ciphertext size */

  uint32_t sealed = s->shm.tx_rd;                                   /* ciphertext sealed edge (placement base) */
  uint32_t acked  = s->shm.tx_acked;                                /* ciphertext acked edge (flow control) */
  if(sealed != s->tls_base_ct){ s->tls_base_ct = sealed; s->tls_burst = 0; }   /* resync after a host seal */

  const uint8_t* p = (const uint8_t*)data;
  uint32_t acc = 0;
  while(acc < len){
    uint32_t q    = s->tls_burst;                                  /* plaintext index within this burst */
    uint32_t recs = q / mb;                                        /* full records already framed */
    uint32_t in   = q % mb;                                        /* offset within the current record body */
    uint32_t end  = recs * full + prefix + in + 1u + tail;         /* ciphertext end incl this record's tail */
    if(s->tls_base_ct + end - acked > s->tx_size) break;           /* would lap the ring → backpressure */
    s->tx[(s->tls_base_ct + recs * full + prefix + in) & s->tx_mask] = p[acc];
    s->tls_burst = q + 1; acc++;
  }
  s->shm.tx_wr += acc;                                             /* publish plaintext produced (free-running) */
  return acc;
}

/* Start a connect (control syscall). The result is just acceptance of the
 * request; the actual CONNECTED / ERROR edge arrives as a VY_EV_NET_EVENT. */
static inline int vy_gn_tcp_connect(vy_gn_tcp_sock_t* s, uint8_t family,
                                    const uint8_t addr[16], uint16_t port){
  if(s->handle <= 0) return -1;
  os_syscall_t* sc = (os_syscall_t*)vy_syscall_buf();
  sc->hdr.group_id = VY_SYSCALL_GROUP_NET;
  sc->hdr.oper_id  = VY_SC_NET_CONNECT;
  sc_net_addr_t* req = (sc_net_addr_t*)sc->arg_buff;
  req->handle = s->handle; req->family = family; req->port = port;
  for(int i = 0; i < 16; i++) req->addr[i] = addr ? addr[i] : 0;
  req->result = -1;
  vy_syscall();
  return req->result;
}

/* Append bytes to the tx byte ring (zero-syscall); the host pump streams them.
 * Returns bytes queued (may be < len if the ring is near full — the unsent tail
 * is the caller's to retry). For a TLS socket this transparently routes to the
 * in-place record write (vy_gn_tls_write) — same plaintext-in/ciphertext-on-wire contract. */
static inline uint32_t vy_gn_tcp_send(vy_gn_tcp_sock_t* s, const void* data, uint32_t len){
  if(s->handle <= 0) return 0;
  if(s->desc) return vy_gn_tls_write(s, data, len);   /* TLS: seal in place into ctxt_tx */
  uint32_t wr = s->shm.tx_wr, rd = s->shm.tx_rd;
  uint32_t freeb = s->tx_size - (wr - rd);
  if(len > freeb) len = freeb;
  const uint8_t* p = (const uint8_t*)data;
  for(uint32_t i = 0; i < len; i++) s->tx[(wr + i) & s->tx_mask] = p[i];
  s->shm.tx_wr = wr + len;                          /* publish AFTER payload */
  return len;
}

/* TLS in-place recv: walk the plaintext-span descriptor ring, copying spans straight out of
 * ctxt_rx (decrypted IN PLACE by the host — zero copy on the wire side). A span larger than `max`
 * is drained across calls via desc_consumed. Advancing desc_rd lets the host free ctxt_rx +
 * reopen the receive window. Spans may wrap the ctxt_rx ring (rx_mask handles it). */
static inline uint32_t vy_gn_tls_recv(vy_gn_tcp_sock_t* s, void* out, uint32_t max){
  uint32_t total = 0; uint8_t* o = (uint8_t*)out;
  uint32_t rd = s->shm.desc_rd, wr = s->shm.desc_wr;
  while(total < max && rd != wr){
    vy_net_rxdesc_t d = s->desc[rd % s->desc_slots];
    uint32_t avail = d.len - s->desc_consumed;            /* unread bytes left in this span */
    uint32_t want  = max - total;
    uint32_t n = (want < avail) ? want : avail;
    uint32_t base = d.off + s->desc_consumed;             /* start within the ctxt_rx ring */
    for(uint32_t i = 0; i < n; i++) o[total + i] = s->rx[(base + i) & s->rx_mask];
    total += n; s->desc_consumed += n;
    if(s->desc_consumed >= d.len){ s->desc_consumed = 0; rd++; }   /* span exhausted -> next descriptor */
  }
  s->shm.desc_rd = rd;                                    /* publish consumer (frees ctxt_rx) */
  return total;
}

/* Drain up to `max` received bytes (zero-syscall). For a transparent TLS socket the rx side is
 * the plaintext-span descriptor ring (read in place from ctxt_rx); for plain TCP it's the rx byte
 * ring. Advancing the consumer reopens the host's receive window. */
static inline uint32_t vy_gn_tcp_recv(vy_gn_tcp_sock_t* s, void* out, uint32_t max){
  if(s->desc) return vy_gn_tls_recv(s, out, max);
  uint32_t rd = s->shm.rx_rd, wr = s->shm.rx_wr;
  uint32_t avail = wr - rd;
  uint32_t n = (max < avail) ? max : avail;
  uint8_t* o = (uint8_t*)out;
  for(uint32_t i = 0; i < n; i++) o[i] = s->rx[(rd + i) & s->rx_mask];
  s->shm.rx_rd = rd + n;                             /* publish consumer */
  return n;
}

static inline int vy_gn_tcp_close(vy_gn_tcp_sock_t* s){
  if(s->handle <= 0) return 0;
  os_syscall_t* sc = (os_syscall_t*)vy_syscall_buf();
  sc->hdr.group_id = VY_SYSCALL_GROUP_NET;
  sc->hdr.oper_id  = VY_SC_NET_CLOSE;
  sc_net_close_t* req = (sc_net_close_t*)sc->arg_buff;
  req->handle = s->handle; req->result = -1;
  vy_syscall();
  s->handle = -1;
  return req->result;
}

/* ── name lookups ──────────────────────────────────────────────────────────
 * vy_gn_resolve starts a lookup; the answer arrives in event_handler as
 * (VY_SYSCALL_GROUP_NET, VY_EV_NET_RESOLVED) with an ev_net_resolved_t whose tag
 * is the one given here. A dotted-quad literal is answered at once: returns 1
 * and fills `addr` (no event). Returns 0 when the lookup started, <0 refused. */
static inline int vy_gn_parse_ipv4(const char* s, uint32_t n, uint8_t out[4]){
  uint32_t v = 0, parts = 0, digits = 0;
  for(uint32_t i = 0; i <= n; i++){
    const char c = i < n ? s[i] : '.';
    if(c >= '0' && c <= '9'){ v = v * 10u + (uint32_t)(c - '0'); if(++digits > 3 || v > 255u) return 0; }
    else if(c == '.'){ if(!digits || parts >= 4) return 0; out[parts++] = (uint8_t)v; v = 0; digits = 0; }
    else return 0;
  }
  return parts == 4;
}
static inline int vy_gn_resolve(const char* name, uint32_t len, uint8_t family, uint32_t tag, uint8_t addr[16]){
  if(addr){ for(int i = 0; i < 16; i++) addr[i] = 0; }
  if(addr && family != VY_NET_AF_INET6 && vy_gn_parse_ipv4(name, len, addr)) return 1;
  os_syscall_t* sc = (os_syscall_t*)vy_syscall_buf();
  sc->hdr.group_id = VY_SYSCALL_GROUP_NET;
  sc->hdr.oper_id  = VY_SC_NET_RESOLVE;
  sc_net_resolve_t* req = (sc_net_resolve_t*)sc->arg_buff;
  req->name_off = (uint32_t)(uintptr_t)name;
  req->name_len = (uint16_t)len;
  req->family   = family;
  req->_pad     = 0;
  req->tag      = tag;
  req->result   = -1;
  vy_syscall();
  return req->result;
}

#endif /* VY_GUEST_NET_H */
