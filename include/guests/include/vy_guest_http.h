/* vy_guest_http.h — a small HTTP/1.1 client for guests, on the socket SDK
 * (vy_guest_net.h): http:// over a TCP socket, https:// over the kernel's TLS
 * (SNI sent, no certificate check). One request at a time per vy_http_t.
 *
 * Event-driven, never blocking:
 *   vy_http_get / vy_http_post   start a request (a name lookup first);
 *   vy_http_event(h)             call from event_handler on EVERY event: it takes
 *                                the lookup's answer, then moves the request on
 *                                (connect, send, the status line and headers,
 *                                the body). Several requests at once: copy a
 *                                VY_EV_NET_RESOLVED payload out first and hand it
 *                                to each with vy_http_resolved, then vy_http_pump
 *                                each (a request's syscalls reuse the buffer the
 *                                event came in);
 *   vy_http_tick(h, now_ms)      call on each frame tick: times out a stalled
 *                                request (VY_HTTP_TIMEOUT_MS without progress).
 * A WebSocket (or other Upgrade): pass its headers, "Connection: Upgrade" among
 * them, in `extra`; a 101 answer goes to the BODY state, the stream after it
 * reaching on_body (or counted, as any body) until the server closes, and the
 * caller writes its own frames to h->sock.
 * Headers reach on_header (name lower-cased); body bytes reach on_body as they
 * arrive, chunked encoding decoded; Content-Length, the last chunk or the
 * server's close ends the body (state VY_HTTP_DONE). Redirects (301, 302, 303,
 * 307, 308) are followed up to four times, http -> https included when a TLS
 * buffer was given.
 *
 * A consumer that falls behind sets h->hold: the body waits in the socket
 * ring, the TCP window closes and the server waits (a stream player whose
 * buffer is full); clearing it resumes.
 *
 * Two fast paths for bulk transfers (a speed test):
 *   - on_body NULL on a plain-TCP response without chunking: the bytes are
 *     counted (body_n) and dropped from the ring without being copied;
 *   - a POST with on_fill NULL: the body's up_len bytes are whatever the send
 *     ring holds (no byte is written; only the producer index advances).
 *
 * Keep-alive (opt-in, h->keep_alive = 1): a response whose end is known
 * (Content-Length, chunked, or no body) from a server that did not say
 * "Connection: close" leaves the connection open in state DONE; the next
 * request on the same vy_http_t to the same host, port and scheme goes out on
 * it with no lookup, connect or TLS handshake (a map's tiles over HTTPS). A
 * server that had dropped the idle connection costs one fresh connect,
 * transparently (no lookup again). vy_http_close drops a kept connection.
 *
 * Buffers are the caller's and must be static (BSS): the TCP rings (powers of
 * two, 256..32768 bytes) and, for https, one TLS buffer [ctxt_rx | ctxt_tx |
 * rx_aux] (vy_gn_tls_open_ex). Times come from the monotonic clock syscall.
 */
#ifndef VY_GUEST_HTTP_H
#define VY_GUEST_HTTP_H

#include "guests/include/vy_guest_net.h"

#ifndef VY_HTTP_TIMEOUT_MS
#define VY_HTTP_TIMEOUT_MS 10000u
#endif
/* A request sent on a kept connection that has had no byte back this long: the connection is taken for gone -- a
 * NAT, the server or the link dropped it while it was idle and said nothing -- and the request goes again on a fresh
 * one (vy_http__lost), rather than waiting out VY_HTTP_TIMEOUT_MS and failing. */
#ifndef VY_HTTP_REUSE_WAIT_MS
#define VY_HTTP_REUSE_WAIT_MS 5000u
#endif
#ifndef VY_HTTP_HOST_MAX
#define VY_HTTP_HOST_MAX  80
#endif
#ifndef VY_HTTP_PATH_MAX
#define VY_HTTP_PATH_MAX  512
#endif
#ifndef VY_HTTP_EXTRA_MAX
#define VY_HTTP_EXTRA_MAX 320
#endif
#ifndef VY_HTTP_REQ_MAX        /* a whole request's head */
#define VY_HTTP_REQ_MAX   896
#endif

enum { VY_HTTP_IDLE = 0, VY_HTTP_RESOLVING, VY_HTTP_CONNECTING, VY_HTTP_SENDING, VY_HTTP_HEADERS,
       VY_HTTP_BODY, VY_HTTP_DONE, VY_HTTP_FAILED };
/* why a request failed (vy_http_t.err) */
enum { VY_HTTP_E_NONE = 0, VY_HTTP_E_URL, VY_HTTP_E_DNS, VY_HTTP_E_SOCKET, VY_HTTP_E_CONNECT,
       VY_HTTP_E_CLOSED, VY_HTTP_E_TIMEOUT, VY_HTTP_E_PROTOCOL, VY_HTTP_E_REDIRECTS, VY_HTTP_E_NOTLS };

typedef struct vy_http_s vy_http_t;
typedef void     (*vy_http_header_fn)(vy_http_t* h, const char* name, const char* value);
typedef void     (*vy_http_body_fn)(vy_http_t* h, const uint8_t* data, uint32_t len);
typedef uint32_t (*vy_http_fill_fn)(vy_http_t* h, uint8_t* dst, uint32_t max);

struct vy_http_s {
  /* the caller's: buffers, callbacks */
  uint8_t* rx; uint32_t rx_size;                    /* plain TCP rx ring (pow2) */
  uint8_t* tx; uint32_t tx_size;                    /* plain TCP tx ring (pow2) */
  uint8_t* tls_buf; uint32_t tls_crx, tls_ctx, tls_aux;   /* https (NULL: none)  */
  vy_http_header_fn on_header;
  vy_http_body_fn   on_body;
  vy_http_fill_fn   on_fill;
  void*             user;
  /* the request */
  char     method[8];
  char     host[VY_HTTP_HOST_MAX];
  char     path[VY_HTTP_PATH_MAX];
  char     extra[VY_HTTP_EXTRA_MAX];               /* extra header lines, each ending "\r\n" */
  uint16_t port;
  uint8_t  tls;
  uint32_t up_len;                                 /* POST body bytes */
  uint8_t  hold;                                   /* set: body bytes wait in the socket (its window
                                                      closes, the server waits) -- a full consumer */
  uint8_t  headers_only;                           /* set: DONE once the headers are in; a body, if
                                                      any, goes with the connection (a probe of a big
                                                      file whose server refuses HEAD) */
  uint8_t  keep_alive;                             /* set: reuse the connection (see the top) */
  uint8_t  kept;                                   /* DONE with the connection still open */
  uint8_t  reused;                                 /* this request went out on a kept connection */
  uint8_t  srv_close;                              /* the server said Connection: close (or is HTTP/1.0) */
  /* where it is */
  uint8_t  state, redirects;
  int32_t  err;
  int      status;                                 /* the response's status code */
  int32_t  clen;                                   /* Content-Length (-1: none)  */
  uint32_t body_n, up_sent;
  uint32_t t_start, t_connecting, t_connected, t_first_byte, t_done, t_progress;   /* monotonic ms */
  vy_gn_tcp_sock_t sock;
  uint32_t tag;
  uint8_t  addr[16];
  char     req[VY_HTTP_REQ_MAX]; uint32_t req_len, req_sent;
  char     line[VY_HTTP_PATH_MAX + 32]; uint16_t line_len; uint8_t line_no;   /* a Location line fits */
  uint8_t  chunked, ck;                            /* chunked decoder state */
  uint32_t ck_left;
  char     location[VY_HTTP_PATH_MAX];
  uint8_t  scratch[1024];
  uint8_t  see_redirects;                          /* set: a redirect ends the request (DONE, its status, h->location):
                                                      an app that follows it itself, with its own cookies */
};

static uint32_t vy_http__tags;

/* ── small string helpers (no libc) ─────────────────────────────────────── */
static inline uint32_t vy_http__len(const char* s) { uint32_t n = 0; while (s && s[n]) n++; return n; }
static inline char vy_http__lower(char c) { return (c >= 'A' && c <= 'Z') ? (char)(c + 32) : c; }
static inline int vy_http__ieq(const char* a, const char* b) {
  while (*a && *b) { if (vy_http__lower(*a) != vy_http__lower(*b)) return 0; a++; b++; }
  return *a == *b;
}
static inline int vy_http__contains_ci(const char* hay, const char* needle) {
  const uint32_t n = vy_http__len(needle);
  for (const char* p = hay; *p; p++) {
    uint32_t i = 0;
    while (i < n && p[i] && vy_http__lower(p[i]) == vy_http__lower(needle[i])) i++;
    if (i == n) return 1;
  }
  return 0;
}
static inline void vy_http__copy(char* d, uint32_t cap, const char* s, uint32_t n) {
  if (n >= cap) n = cap - 1;
  for (uint32_t i = 0; i < n; i++) d[i] = s[i];
  d[n] = 0;
}
static inline uint32_t vy_http__put(char* d, uint32_t at, uint32_t cap, const char* s) {
  while (*s && at + 1 < cap) d[at++] = *s++;
  d[at] = 0;
  return at;
}
static inline uint32_t vy_http__put_u(char* d, uint32_t at, uint32_t cap, uint32_t v) {
  char t[11]; int k = 0;
  do { t[k++] = (char)('0' + v % 10u); v /= 10u; } while (v && k < 10);
  while (k && at + 1 < cap) d[at++] = t[--k];
  d[at] = 0;
  return at;
}
static inline uint32_t vy_http_now(void) {
  os_syscall_t* sc = (os_syscall_t*)vy_syscall_buf();
  sc->hdr.group_id = VY_SYSCALL_GROUP_BASIC;
  sc->hdr.oper_id  = VY_SC_BASIC_TIME_NOW;
  vy_syscall();
  return (uint32_t)((sc_time_t*)sc->arg_buff)->time_ms;
}

/* ── the URL ─────────────────────────────────────────────────────────────── */
/* "http[s]://host[:port][/path]" into the request; 0 = not a URL we take. */
static inline int vy_http__parse_url(vy_http_t* h, const char* url) {
  uint32_t i = 0;
  if (url[0] == 'h' && url[1] == 't' && url[2] == 't' && url[3] == 'p') {
    i = 4;
    h->tls = url[i] == 's';
    if (h->tls) i++;
    if (url[i] != ':' || url[i + 1] != '/' || url[i + 2] != '/') return 0;
    i += 3;
  } else {
    return 0;
  }
  const uint32_t h0 = i;
  while (url[i] && url[i] != '/' && url[i] != ':' && url[i] != '?') i++;
  if (i == h0 || i - h0 >= VY_HTTP_HOST_MAX) return 0;
  vy_http__copy(h->host, VY_HTTP_HOST_MAX, url + h0, i - h0);
  h->port = h->tls ? 443 : 80;
  if (url[i] == ':') {
    uint32_t p = 0; i++;
    while (url[i] >= '0' && url[i] <= '9') { p = p * 10u + (uint32_t)(url[i] - '0'); i++; }
    if (!p || p > 65535u) return 0;
    h->port = (uint16_t)p;
  }
  if (!url[i]) { h->path[0] = '/'; h->path[1] = 0; }
  else if (url[i] == '?') { h->path[0] = '/'; vy_http__copy(h->path + 1, VY_HTTP_PATH_MAX - 1, url + i, vy_http__len(url + i)); }
  else vy_http__copy(h->path, VY_HTTP_PATH_MAX, url + i, vy_http__len(url + i));
  return 1;
}

static inline void vy_http__fail(vy_http_t* h, int32_t err) {
  if (h->sock.handle > 0) vy_gn_tcp_close(&h->sock);
  h->state = VY_HTTP_FAILED;
  h->err = err;
  h->t_done = vy_http_now();
}
static inline void vy_http__done(vy_http_t* h) {
  h->kept = 0;
  if (h->sock.handle > 0) {
    const int nobody = h->method[0] == 'H' || h->status == 204 || h->status == 304;
    const int framed = nobody || h->chunked || (h->clen >= 0 && (!h->headers_only || h->clen == 0));
    const uint32_t left = h->sock.desc ? (h->sock.shm.desc_wr - h->sock.shm.desc_rd) : (h->sock.shm.rx_wr - h->sock.shm.rx_rd);
    if (h->keep_alive && framed && !h->srv_close && !left && h->sock.shm.state == VY_NET_ST_CONNECTED) h->kept = 1;
    else { vy_gn_tcp_close(&h->sock); h->sock.handle = -1; }
  }
  h->state = VY_HTTP_DONE;
  h->t_done = vy_http_now();
}

/* The request head, for the URL in h. */
static inline void vy_http__build(vy_http_t* h) {
  uint32_t n = 0, cap = sizeof h->req;
  n = vy_http__put(h->req, n, cap, h->method);
  n = vy_http__put(h->req, n, cap, " ");
  n = vy_http__put(h->req, n, cap, h->path);
  n = vy_http__put(h->req, n, cap, " HTTP/1.1\r\nHost: ");
  n = vy_http__put(h->req, n, cap, h->host);
  if (h->port != (h->tls ? 443 : 80)) { n = vy_http__put(h->req, n, cap, ":"); n = vy_http__put_u(h->req, n, cap, h->port); }
  n = vy_http__put(h->req, n, cap, "\r\nUser-Agent: VayuOS/1.0\r\nAccept: */*\r\n");
  if (!vy_http__contains_ci(h->extra, "connection:"))   /* the caller's own (a WebSocket's Upgrade) wins */
    n = vy_http__put(h->req, n, cap, h->keep_alive ? "Connection: keep-alive\r\n" : "Connection: close\r\n");
  if (h->method[0] == 'P') {
    if (!vy_http__contains_ci(h->extra, "content-type:"))   /* the caller's own (a JSON body) wins */
      n = vy_http__put(h->req, n, cap, "Content-Type: application/octet-stream\r\n");
    n = vy_http__put(h->req, n, cap, "Content-Length: ");
    n = vy_http__put_u(h->req, n, cap, h->up_len);
    n = vy_http__put(h->req, n, cap, "\r\n");
  }
  n = vy_http__put(h->req, n, cap, h->extra);
  n = vy_http__put(h->req, n, cap, "\r\n");
  h->req_len = n;
}

/* The per-response state, cleared for a new request. */
static inline void vy_http__reset(vy_http_t* h) {
  h->status = 0; h->clen = -1; h->body_n = 0; h->up_sent = 0;
  h->req_sent = 0; h->line_len = 0; h->line_no = 0; h->chunked = 0; h->ck = 0; h->ck_left = 0;
  h->location[0] = 0; h->srv_close = 0;
  h->t_connected = h->t_first_byte = h->t_done = 0;
  h->t_progress = vy_http_now();
}
/* Start (or restart, for a redirect) the request for the URL in h. */
static inline void vy_http__start(vy_http_t* h) {
  if (h->sock.handle > 0) vy_gn_tcp_close(&h->sock);
  h->sock.handle = -1;
  h->kept = 0; h->reused = 0;
  vy_http__reset(h);
  if (h->tls && !h->tls_buf) { vy_http__fail(h, VY_HTTP_E_NOTLS); return; }
  vy_http__build(h);
  h->state = VY_HTTP_RESOLVING;
  h->tag = ++vy_http__tags;   /* unique across this guest's requests */
  const int r = vy_gn_resolve(h->host, vy_http__len(h->host), VY_NET_AF_INET, h->tag, h->addr);
  if (r < 0) { vy_http__fail(h, VY_HTTP_E_DNS); return; }
  if (r == 1) h->state = VY_HTTP_CONNECTING | 0x80;   /* a literal: connect at the next event or tick */
}

static inline void vy_http__connect(vy_http_t* h);
static inline int vy_http__begin(vy_http_t* h, const char* method, const char* url, const char* extra, uint32_t up_len) {
  /* a kept connection: to the same host, port and scheme it carries this request */
  const int was_kept = h->kept && h->state == VY_HTTP_DONE && h->sock.handle > 0;
  char old_host[VY_HTTP_HOST_MAX]; const uint16_t old_port = h->port; const uint8_t old_tls = h->tls;
  vy_http__copy(old_host, sizeof old_host, h->host, vy_http__len(h->host));
  if (!was_kept && h->sock.handle > 0) { vy_gn_tcp_close(&h->sock); h->sock.handle = -1; }
  vy_http__copy(h->method, sizeof h->method, method, vy_http__len(method));
  vy_http__copy(h->extra, sizeof h->extra, extra ? extra : "", vy_http__len(extra));
  h->up_len = up_len;
  h->redirects = 0;
  h->err = VY_HTTP_E_NONE;
  h->t_start = vy_http_now();
  if (!vy_http__parse_url(h, url)) { vy_http__fail(h, VY_HTTP_E_URL); return 0; }
  const int same = old_port == h->port && old_tls == h->tls && vy_http__ieq(old_host, h->host) && h->keep_alive;
  const uint32_t unread = was_kept ? (h->sock.desc ? (h->sock.shm.desc_wr - h->sock.shm.desc_rd) : (h->sock.shm.rx_wr - h->sock.shm.rx_rd)) : 0;
  if (was_kept && same && h->sock.shm.state == VY_NET_ST_CONNECTED && !unread) {   /* (unread: an idle-timeout 408, say) */
    vy_http__reset(h);
    vy_http__build(h);
    h->kept = 0; h->reused = 1;
    h->t_connecting = h->t_connected = h->t_start;
    h->state = VY_HTTP_SENDING;
    return 1;
  }
  if (was_kept) { vy_gn_tcp_close(&h->sock); h->sock.handle = -1; }
  h->kept = 0; h->reused = 0;
  if (was_kept && same) {   /* the same server, its idle connection gone: connect again, no lookup */
    vy_http__reset(h);
    vy_http__build(h);
    vy_http__connect(h);
    return h->state != VY_HTTP_FAILED;
  }
  vy_http__start(h);
  return h->state != VY_HTTP_FAILED;
}
/* extra: header lines each ending "\r\n" (NULL: none). Returns 0 if refused at once. */
static inline int vy_http_get(vy_http_t* h, const char* url, const char* extra) {
  return vy_http__begin(h, "GET", url, extra, 0);
}
static inline int vy_http_post(vy_http_t* h, const char* url, const char* extra, uint32_t up_len) {
  return vy_http__begin(h, "POST", url, extra, up_len);
}
/* The headers only (DONE once they are in): a cheap request to a big file. */
static inline int vy_http_head(vy_http_t* h, const char* url, const char* extra) {
  return vy_http__begin(h, "HEAD", url, extra, 0);
}
/* Drop the request (its socket closed, a kept connection too); the state goes IDLE. */
static inline void vy_http_close(vy_http_t* h) {
  if (h->sock.handle > 0) vy_gn_tcp_close(&h->sock);
  h->sock.handle = -1;
  h->kept = 0; h->reused = 0;
  h->state = VY_HTTP_IDLE;
}
static inline int vy_http_busy(const vy_http_t* h) {
  return h->state != VY_HTTP_IDLE && h->state != VY_HTTP_DONE && h->state != VY_HTTP_FAILED;
}

/* The address is known: open the socket and connect. */
static inline void vy_http__connect(vy_http_t* h) {
  int32_t r;
  if (h->tls) {
    vy_gn_tls_cfg_t cfg = { h->host, 0, VY_GN_TLS_VERIFY_NONE };
    r = vy_gn_tls_open_ex(&h->sock, VY_NET_AF_INET, h->tls_buf, h->tls_crx, h->tls_ctx, h->tls_aux, &cfg);
  } else {
    r = vy_gn_tcp_open(&h->sock, VY_NET_AF_INET, h->rx, h->rx_size, h->tx, h->tx_size);
  }
  if (r <= 0) { vy_http__fail(h, VY_HTTP_E_SOCKET); return; }
  h->t_connecting = vy_http_now();
  if (vy_gn_tcp_connect(&h->sock, VY_NET_AF_INET, h->addr, h->port) < 0) { vy_http__fail(h, VY_HTTP_E_CONNECT); return; }
  h->state = VY_HTTP_CONNECTING;
  h->t_progress = h->t_connecting;
}

/* The connection went before any answer: on a kept connection that is the
 * server having dropped it while idle -- one fresh connect (the request is
 * resent from the start); otherwise the request fails. */
static inline void vy_http__lost(vy_http_t* h, int32_t err) {
  if (h->reused && !h->t_first_byte && h->line_no == 0) {
    h->reused = 0;
    if (h->sock.handle > 0) vy_gn_tcp_close(&h->sock);
    h->sock.handle = -1;
    vy_http__reset(h);
    vy_http__connect(h);
    return;
  }
  vy_http__fail(h, err);
}

/* A header line (no CR/LF). */
static inline void vy_http__header(vy_http_t* h, char* line, uint32_t n) {
  if (h->line_no++ == 0) {   /* "HTTP/1.1 200 OK" */
    uint32_t i = 0;
    while (i < n && line[i] != ' ') i++;
    int st = 0;
    for (int k = 0; k < 3 && i + 1 + (uint32_t)k < n; k++) {
      const char c = line[i + 1 + (uint32_t)k];
      if (c < '0' || c > '9') { st = 0; break; }
      st = st * 10 + (c - '0');
    }
    if (n < 12 || line[0] != 'H') st = 0;
    if (!st && line[0] == 'I' && line[1] == 'C' && line[2] == 'Y') st = 200;   /* SHOUTcast's "ICY 200 OK" */
    if (n >= 8 && line[5] == '1' && line[6] == '.' && line[7] == '0') h->srv_close = 1;   /* HTTP/1.0: closes unless told */
    h->status = st;
    if (!st) vy_http__fail(h, VY_HTTP_E_PROTOCOL);
    return;
  }
  uint32_t c = 0;
  while (c < n && line[c] != ':') c++;
  if (c == n) return;
  line[c] = 0;
  for (uint32_t i = 0; i < c; i++) line[i] = vy_http__lower(line[i]);
  char* v = line + c + 1;
  while (*v == ' ' || *v == '\t') v++;
  if (vy_http__ieq(line, "content-length")) {
    int32_t l = 0;
    for (const char* p = v; *p >= '0' && *p <= '9'; p++) l = l * 10 + (*p - '0');
    h->clen = l;
  } else if (vy_http__ieq(line, "transfer-encoding")) {
    if (vy_http__contains_ci(v, "chunked")) h->chunked = 1;
  } else if (vy_http__ieq(line, "location")) {
    vy_http__copy(h->location, VY_HTTP_PATH_MAX, v, vy_http__len(v));
  } else if (vy_http__ieq(line, "connection")) {
    if (vy_http__contains_ci(v, "close")) h->srv_close = 1;
    else if (vy_http__contains_ci(v, "keep-alive")) h->srv_close = 0;
  }
  if (h->on_header) h->on_header(h, line, v);
}

/* The headers are over: a redirect, or the body starts. */
static inline void vy_http__headers_done(vy_http_t* h) {
  const int s = h->status;
  if ((s == 301 || s == 302 || s == 303 || s == 307 || s == 308) && h->location[0]) {
    if (h->see_redirects) { vy_http__done(h); return; }
    if (++h->redirects > 4) { vy_http__fail(h, VY_HTTP_E_REDIRECTS); return; }
    char loc[VY_HTTP_PATH_MAX];
    vy_http__copy(loc, sizeof loc, h->location, vy_http__len(h->location));
    if (loc[0] == '/') vy_http__copy(h->path, VY_HTTP_PATH_MAX, loc, vy_http__len(loc));
    else if (!vy_http__parse_url(h, loc)) { vy_http__fail(h, VY_HTTP_E_URL); return; }
    if (s == 303) { vy_http__copy(h->method, sizeof h->method, "GET", 3); h->up_len = 0; }
    vy_http__start(h);
    return;
  }
  if (h->method[0] == 'H' || h->headers_only || s == 204 || s == 304) { vy_http__done(h); return; }   /* no body (wanted) */
  h->state = VY_HTTP_BODY;
  if (h->clen == 0 && !h->chunked) vy_http__done(h);
}

static inline void vy_http__deliver(vy_http_t* h, const uint8_t* d, uint32_t n) {
  if (!n) return;
  h->body_n += n;
  if (h->on_body) h->on_body(h, d, n);
}

/* Received bytes through the parser. */
static inline void vy_http__feed(vy_http_t* h, const uint8_t* d, uint32_t n) {
  uint32_t i = 0;
  while (i < n && (h->state == VY_HTTP_HEADERS || h->state == VY_HTTP_BODY)) {
    if (h->state == VY_HTTP_HEADERS) {
      const char c = (char)d[i++];
      if (c == '\n') {
        h->line[h->line_len] = 0;
        if (h->line_len == 0 && h->line_no > 0) { vy_http__headers_done(h); continue; }
        vy_http__header(h, h->line, h->line_len);
        h->line_len = 0;
      } else if (c != '\r' && h->line_len + 1 < sizeof h->line) {
        h->line[h->line_len++] = c;
      }
      continue;
    }
    /* the body */
    if (!h->chunked) {
      uint32_t take = n - i;
      if (h->clen >= 0 && (uint32_t)h->clen - h->body_n < take) take = (uint32_t)h->clen - h->body_n;
      vy_http__deliver(h, d + i, take);
      i += take;
      if (h->clen >= 0 && h->body_n >= (uint32_t)h->clen) { vy_http__done(h); return; }
      continue;
    }
    switch (h->ck) {
      case 0: {   /* the size line, in hex (an extension after ';' ignored) */
        const char c = (char)d[i++];
        if (c == '\n') {
          if (h->line_len == 0) break;               /* the CRLF after a chunk's data */
          h->line_len = 0;
          if (h->ck_left == 0) h->ck = 2; else h->ck = 1;
        } else if (c == ';') {
          h->line_len = 0xFFFF;                      /* the rest of the line is an extension */
        } else if (c != '\r' && h->line_len != 0xFFFF) {
          int v = (c >= '0' && c <= '9') ? c - '0' : (c >= 'a' && c <= 'f') ? c - 'a' + 10 : (c >= 'A' && c <= 'F') ? c - 'A' + 10 : -1;
          if (v < 0) { vy_http__fail(h, VY_HTTP_E_PROTOCOL); return; }
          h->ck_left = (h->line_len ? h->ck_left << 4 : 0u) | (uint32_t)v;
          h->line_len = 1;
        }
        break;
      }
      case 1: {   /* data */
        uint32_t take = n - i;
        if (take > h->ck_left) take = h->ck_left;
        vy_http__deliver(h, d + i, take);
        i += take; h->ck_left -= take;
        if (!h->ck_left) { h->ck = 0; h->line_len = 0; }
        break;
      }
      default: {  /* after the last chunk: trailer lines until an empty one */
        const char c = (char)d[i++];
        if (c == '\n') { if (h->line_len == 0) { vy_http__done(h); return; } h->line_len = 0; }
        else if (c != '\r') h->line_len = 1;
        break;
      }
    }
  }
}

/* The socket's side of things: connected? room to send? bytes to read? closed? */
static inline void vy_http__pump(vy_http_t* h) {
  if (h->state == (VY_HTTP_CONNECTING | 0x80)) vy_http__connect(h);   /* a literal address */
  if (h->sock.handle <= 0) return;
  const uint32_t st = h->sock.shm.state;
  if (h->state == VY_HTTP_CONNECTING) {
    if (st == VY_NET_ST_CONNECTED) {
      h->state = VY_HTTP_SENDING;
      h->t_connected = h->t_progress = vy_http_now();
    } else if (st == VY_NET_ST_ERROR || st == VY_NET_ST_CLOSED) {
      vy_http__fail(h, VY_HTTP_E_CONNECT);
      return;
    } else {
      return;
    }
  }
  if (h->state == VY_HTTP_SENDING && (st == VY_NET_ST_CLOSED || st == VY_NET_ST_ERROR || (h->reused && st == VY_NET_ST_CLOSING))) {
    vy_http__lost(h, VY_HTTP_E_CLOSED);   /* the peer gave up before taking the request */
    return;
  }
  if (h->state == VY_HTTP_SENDING) {
    while (h->req_sent < h->req_len) {
      const uint32_t k = vy_gn_tcp_send(&h->sock, h->req + h->req_sent, h->req_len - h->req_sent);
      if (!k) break;
      h->req_sent += k;
      h->t_progress = vy_http_now();
    }
    if (h->req_sent == h->req_len) {
      while (h->up_sent < h->up_len) {
        uint32_t want = h->up_len - h->up_sent, k;
        if (!h->on_fill && !h->sock.desc) {   /* the filler is whatever the ring holds */
          const uint32_t room = h->sock.tx_size - (h->sock.shm.tx_wr - h->sock.shm.tx_rd);
          k = want < room ? want : room;
          h->sock.shm.tx_wr += k;
        } else {
          if (want > sizeof h->scratch) want = sizeof h->scratch;
          const uint32_t made = h->on_fill ? h->on_fill(h, h->scratch, want) : want;
          k = made ? vy_gn_tcp_send(&h->sock, h->scratch, made) : 0;
        }
        if (!k) break;
        h->up_sent += k;
        h->t_progress = vy_http_now();
      }
      if (h->up_sent >= h->up_len) h->state = VY_HTTP_HEADERS;
    }
  }
  if (h->state == VY_HTTP_HEADERS || h->state == VY_HTTP_BODY) {
    for (int guard = 0; guard < 64; guard++) {
      if (h->state == VY_HTTP_BODY && h->hold) { h->t_progress = vy_http_now(); break; }   /* held, not stalled */
      if (h->state == VY_HTTP_BODY && !h->on_body && !h->chunked && !h->sock.desc) {
        /* counted and dropped in place */
        const uint32_t wr = h->sock.shm.rx_wr, rd = h->sock.shm.rx_rd;
        uint32_t avail = wr - rd;
        if (h->clen >= 0 && avail > (uint32_t)h->clen - h->body_n) avail = (uint32_t)h->clen - h->body_n;
        if (!avail) break;
        h->sock.shm.rx_rd = rd + avail;
        h->body_n += avail;
        h->t_progress = vy_http_now();
        if (h->clen >= 0 && h->body_n >= (uint32_t)h->clen) { vy_http__done(h); return; }
        continue;
      }
      const uint32_t k = vy_gn_tcp_recv(&h->sock, h->scratch, sizeof h->scratch);
      if (!k) break;
      if (!h->t_first_byte) h->t_first_byte = vy_http_now();
      h->t_progress = vy_http_now();
      vy_http__feed(h, h->scratch, k);
      if (h->state != VY_HTTP_HEADERS && h->state != VY_HTTP_BODY) return;
    }
    if (st == VY_NET_ST_CLOSING || st == VY_NET_ST_CLOSED || st == VY_NET_ST_ERROR) {
      const uint32_t left = h->sock.desc ? (h->sock.shm.desc_wr - h->sock.shm.desc_rd) : (h->sock.shm.rx_wr - h->sock.shm.rx_rd);
      if (!left) {
        if (h->state == VY_HTTP_BODY && h->clen < 0 && !h->chunked) vy_http__done(h);   /* the close ends it */
        else if (h->state == VY_HTTP_BODY && st != VY_NET_ST_ERROR && h->clen >= 0 && h->body_n >= (uint32_t)h->clen) vy_http__done(h);
        else vy_http__lost(h, VY_HTTP_E_CLOSED);
      }
    }
  }
}

/* A lookup's answer (a copy of the VY_EV_NET_RESOLVED payload): connects the
 * request it belongs to (its tag), ignored by the others. */
static inline void vy_http_resolved(vy_http_t* h, const ev_net_resolved_t* ev) {
  if (h->state != VY_HTTP_RESOLVING || ev->tag != h->tag) return;
  if (ev->err || ev->family != VY_NET_AF_INET) { vy_http__fail(h, VY_HTTP_E_DNS); return; }
  for (int i = 0; i < 16; i++) h->addr[i] = ev->addr[i];
  vy_http__connect(h);
}
/* Socket readiness: move the request on. */
static inline void vy_http_pump(vy_http_t* h) {
  if (h->state == VY_HTTP_IDLE || h->state == VY_HTTP_DONE || h->state == VY_HTTP_FAILED || h->state == VY_HTTP_RESOLVING) return;
  vy_http__pump(h);
}
/* Every event through here, for a guest with one request at a time. */
static inline void vy_http_event(vy_http_t* h) {
  os_syscall_t* sc = (os_syscall_t*)vy_syscall_buf();
  if (sc->hdr.group_id == VY_SYSCALL_GROUP_NET && sc->hdr.oper_id == VY_EV_NET_RESOLVED) {
    const ev_net_resolved_t ev = *(const ev_net_resolved_t*)sc->arg_buff;
    vy_http_resolved(h, &ev);
    return;
  }
  vy_http_pump(h);
}

/* Each frame tick: progress that needs no event (a literal address, a send
 * that waited for room), and the stall timeout. */
static inline void vy_http_tick(vy_http_t* h, uint32_t now_ms) {
  if (h->state == VY_HTTP_IDLE || h->state == VY_HTTP_DONE || h->state == VY_HTTP_FAILED) return;
  if (h->state != VY_HTTP_RESOLVING) vy_http__pump(h);
  if (vy_http_busy(h) && h->reused && !h->t_first_byte && h->line_no == 0 &&
      (uint32_t)(now_ms - h->t_start) > VY_HTTP_REUSE_WAIT_MS && (int32_t)(now_ms - h->t_start) > 0) { vy_http__lost(h, VY_HTTP_E_TIMEOUT); return; }
  if (vy_http_busy(h) && (uint32_t)(now_ms - h->t_progress) > VY_HTTP_TIMEOUT_MS && (int32_t)(now_ms - h->t_progress) > 0)
    vy_http__fail(h, h->state == VY_HTTP_RESOLVING ? VY_HTTP_E_DNS             /* no answer for the name */
                   : (h->state & 0x7F) == VY_HTTP_CONNECTING ? VY_HTTP_E_CONNECT /* none from the address */
                   : VY_HTTP_E_TIMEOUT);                                       /* it went quiet */
}

#endif /* VY_GUEST_HTTP_H */
