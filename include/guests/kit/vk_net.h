/* vk_net.h -- one HTTP(S) GET at a time, its answer kept whole (a weather forecast, a table of rates: a few KB),
 * over guests/include/vy_guest_http.h. The app declares VY_CAP_NET.
 *
 *   vk_get(url)              start (a request still in flight is dropped first); 0, or -1 (a bad address)
 *   vk_get_event()           from event_handler, on every event (the name lookup's answer and the socket's)
 *   vk_get_tick()            on frames and timers (moves it on, times it out: on the client's own clock, the
 *                             system's -- a frame's now_ms counts from the shell's start, another clock)
 *   vk_net.state             VK_NET_BUSY .. VK_NET_DONE (status 200: body / n) or VK_NET_FAILED (why: err, status)
 *   vk_get_taken()           the answer read: back to idle
 *
 * A host test hands the app an answer with no network (vk_get_inject: as if it had arrived, for the request in
 * flight or the next); the address asked for is kept in vk_net.url for it to check. */
#ifndef VK_NET_H
#define VK_NET_H

#include "guests/include/vy_guest_http.h"

#ifndef VK_NET_BODY
#define VK_NET_BODY 16384u
#endif
enum { VK_NET_IDLE = 0, VK_NET_BUSY, VK_NET_DONE, VK_NET_FAILED };
enum { VK_NET_E_NONE = 0, VK_NET_E_HTTP, VK_NET_E_BIG, VK_NET_E_NET };

#define VK_NET_TLS_CRX 32768u   /* (a TLS record is up to 16 KB and its overhead: as Books) */
#define VK_NET_TLS_CTX 4096u
#define VK_NET_TLS_AUX 16384u
static uint8_t   vk__net_rx[8192] __attribute__((aligned(4)));
static uint8_t   vk__net_tx[1024] __attribute__((aligned(4)));
static uint8_t   vk__net_tls[VK_NET_TLS_CRX + VK_NET_TLS_CTX + VK_NET_TLS_AUX] __attribute__((aligned(4)));
static struct {
  vy_http_t h;
  uint8_t   state, err;
  int       status;
  uint32_t  n;
  uint32_t  started;            /* requests begun (for a test) */
  char      url[VY_HTTP_PATH_MAX + VY_HTTP_HOST_MAX + 16];
  char      body[VK_NET_BODY];
} vk_net;

static void vk__net_body(vy_http_t* h, const uint8_t* d, uint32_t len) {
  (void)h;
  if (vk_net.n + len > VK_NET_BODY) { vk_net.err = VK_NET_E_BIG; len = VK_NET_BODY - vk_net.n; }
  __builtin_memcpy(vk_net.body + vk_net.n, d, len);
  vk_net.n += len;
}
static int vk_get(const char* url) {
  if (vk_net.h.state != VY_HTTP_IDLE) vy_http_close(&vk_net.h);
  uint32_t i = 0;
  for (; url[i] && i + 1 < sizeof vk_net.url; i++) vk_net.url[i] = url[i];
  vk_net.url[i] = 0;
  vy_http_t* h = &vk_net.h;
  h->rx = vk__net_rx; h->rx_size = sizeof vk__net_rx;
  h->tx = vk__net_tx; h->tx_size = sizeof vk__net_tx;
  h->tls_buf = vk__net_tls; h->tls_crx = VK_NET_TLS_CRX; h->tls_ctx = VK_NET_TLS_CTX; h->tls_aux = VK_NET_TLS_AUX;
  h->on_header = 0; h->on_body = vk__net_body; h->on_fill = 0;
  h->hold = 0; h->headers_only = 0; h->keep_alive = 0;
  vk_net.n = 0; vk_net.err = VK_NET_E_NONE; vk_net.status = 0;
  vk_net.state = VK_NET_BUSY;
  vk_net.started++;
  if (!vy_http_get(h, url, "Accept: application/json\r\n")) { vk_net.state = VK_NET_FAILED; vk_net.err = VK_NET_E_NET; return -1; }
  return 0;
}
static void vk__net_settle(void) {
  if (vk_net.state != VK_NET_BUSY) return;
  if (vk_net.h.state == VY_HTTP_DONE) {
    vk_net.status = vk_net.h.status;
    vk_net.state = vk_net.status == 200 && vk_net.err == VK_NET_E_NONE ? VK_NET_DONE : VK_NET_FAILED;
    if (vk_net.status != 200 && !vk_net.err) vk_net.err = VK_NET_E_HTTP;
    vy_http_close(&vk_net.h);
  } else if (vk_net.h.state == VY_HTTP_FAILED) {
    vk_net.state = VK_NET_FAILED; vk_net.err = VK_NET_E_NET;
    vy_http_close(&vk_net.h);
  }
}
static inline void vk_get_event(void) { if (vk_net.h.state != VY_HTTP_IDLE) vy_http_event(&vk_net.h); vk__net_settle(); }
static inline void vk_get_tick(void) { if (vk_net.h.state != VY_HTTP_IDLE) vy_http_tick(&vk_net.h, vy_http_now()); vk__net_settle(); }
static inline void vk_get_taken(void) { vk_net.state = VK_NET_IDLE; }
/* A host test: the answer (status 200: the body; else a failure with that status; 0: the network failed). */
static void vk_get_inject(const char* body, uint32_t n, int status) {
  if (vk_net.h.state != VY_HTTP_IDLE) vy_http_close(&vk_net.h);
  if (n > VK_NET_BODY) n = VK_NET_BODY;
  __builtin_memcpy(vk_net.body, body, n);
  vk_net.n = n;
  vk_net.status = status;
  vk_net.err = status == 200 ? VK_NET_E_NONE : status ? VK_NET_E_HTTP : VK_NET_E_NET;
  vk_net.state = status == 200 ? VK_NET_DONE : VK_NET_FAILED;
}

/* A text into a URL's query: letters, digits and -._~ as they are, the rest %XX (UTF-8 bytes). */
static uint32_t vk_url_put(char* out, uint32_t at, uint32_t cap, const char* s) {
  static const char hx[] = "0123456789ABCDEF";
  for (; *s && at + 4 < cap; s++) {
    const uint8_t c = (uint8_t)*s;
    if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '-' || c == '.' || c == '_' || c == '~') out[at++] = (char)c;
    else { out[at++] = '%'; out[at++] = hx[c >> 4]; out[at++] = hx[c & 15]; }
  }
  out[at] = 0;
  return at;
}

#endif
