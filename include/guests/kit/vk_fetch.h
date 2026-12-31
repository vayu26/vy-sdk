/* vk_fetch.h -- HTTP(S) GETs whose answers are read as they arrive (a feed, a page, an article, a station's
 * stream), queued on a channel, over guests/include/vy_guest_http.h (vk_app.h first). vk_net.h stays for an answer
 * kept whole (a forecast, a table of rates).
 *
 *   static vk_fetch_t ch;                         // a channel: one request at a time, the rest wait their turn
 *   vk_fetch_init(&ch, rx, sizeof rx);            // its socket ring (static, a power of two)
 *   vk_job_t j = { .on_head = .., .on_body = .., .on_done = .., .user = .. };
 *   vk_fetch_go(&ch, "https://...", &j, 0);       // queued (VK_FETCH_FIRST: before the others); 0, or -1
 *   event_handler: vk_fetch_event() on every event; frames and timers: vk_fetch_tick()
 *
 * on_head when the status and headers are in (ch->status, ch->clen, ch->ctype); on_body with each piece; on_done
 * once, with VK_FETCH_OK (a 2xx answer read to its end) or why not. vk_fetch_stop(&ch, user) drops a request and
 * those queued for that user (no on_done for them); vk_fetch_abort(&ch) from a callback ends the request in hand.
 *
 * The shell gives an app one TLS connection: channels share one TLS buffer, a request over https waits for it (a
 * kept connection lets it go when another channel asks), and a socket refused for the quota is tried again shortly.
 * Redirects are the client's (four, http -> https included). A request that had no answer at all (it went quiet,
 * or the connection went) is asked once more on a fresh connection; one the server turned away for now (429 Too Many
 * Requests, 503) is asked again after its Retry-After (2 s if it says none, 10 s at most), twice at most -- the app
 * sees neither, only the answer, or why there was none. vk_fetch_plain set (a test, through the app's
 * record): https:// asked as http:// -- the posix network simulator answers the real names, without TLS. */
#ifndef VK_FETCH_H
#define VK_FETCH_H

#include "guests/include/vy_guest_http.h"

#ifndef VK_FETCH_Q
#define VK_FETCH_Q 8
#endif
#define VK_FETCH_URL   (VY_HTTP_HOST_MAX + VY_HTTP_PATH_MAX + 16)
#define VK_FETCH_CHANS 4
#define VK_FETCH_RETRY_MS 300u
#define VK_FETCH_RETRIES  10
#define VK_FETCH_FIRST 1u        /* go: before what waits */
#define VK_FETCH_AGAIN 2         /* a request asked again at most this often (no answer, or turned away for now) */
#define VK_FETCH_AGAIN_MS 800u   /* ... after no answer */

enum { VK_FETCH_OK = 0, VK_FETCH_E_HTTP, VK_FETCH_E_NET, VK_FETCH_E_URL };

typedef struct vk_fetch_s vk_fetch_t;
typedef struct {
  void (*on_head)(vk_fetch_t* ch, void* user);
  void (*on_body)(vk_fetch_t* ch, void* user, const uint8_t* d, uint32_t n);
  void (*on_done)(vk_fetch_t* ch, void* user, int result);
  void*       user;
  const char* extra;          /* header lines, each "\r\n"-ended (borrowed until the request starts; NULL: none) */
  uint32_t    tag;            /* the caller's */
} vk_job_t;

typedef struct {
  vk_job_t job;
  char      url[VK_FETCH_URL];
  char      extra[VY_HTTP_EXTRA_MAX];
  uint8_t   again;            /* times it was asked again                            */
} vk__fq_t;

struct vk_fetch_s {
  vy_http_t h;
  uint8_t   tx[1024] __attribute__((aligned(4)));
  /* the request in hand */
  vk__fq_t cur;
  uint8_t   busy;             /* a request in hand                                   */
  uint8_t   headed;           /* on_head said                                        */
  uint8_t   aborted;
  uint8_t   tries;            /* quota refusals in a row (or a wait before the next) */
  uint8_t   refused;          /* the answer in hand is a "not now" (429, 503): kept from the app */
  uint32_t  retry_after;      /* its Retry-After (ms; 0: none said)                  */
  uint32_t  t_retry;          /* to try again at (ms)                                */
  int       status;
  int32_t   clen;             /* Content-Length (-1: none)                           */
  uint32_t  got;              /* body bytes so far                                   */
  char      ctype[48];        /* Content-Type, lower case, up to ';'                 */
  char      charset[16];      /* its charset= (lower case), "" when not said         */
  int32_t   metaint;          /* icy-metaint (0: none)                               */
  char      icy_name[64];
  void    (*on_header)(vk_fetch_t* ch, const char* name, const char* value);   /* every header, if set */
  /* what waits */
  vk__fq_t q[VK_FETCH_Q];
  uint8_t   qh, qn;
  uint32_t  started;          /* requests begun (a test reads it)                    */
};

#define VK_FETCH_TLS_CRX 32768u
#define VK_FETCH_TLS_CTX 4096u
#define VK_FETCH_TLS_AUX 16384u
static uint8_t      vk__ftls[VK_FETCH_TLS_CRX + VK_FETCH_TLS_CTX + VK_FETCH_TLS_AUX] __attribute__((aligned(4)));
static vk_fetch_t* vk__ftls_owner;   /* the channel whose connection holds the TLS buffer */
static vk_fetch_t* vk__fch[VK_FETCH_CHANS];
static uint8_t      vk__fch_n;
static uint8_t      vk_fetch_plain;   /* https asked as http (a test) */

static inline uint32_t vk__fnow(void) { return vy_http_now(); }
static void vk__fcopy(char* d, uint32_t cap, const char* s) {
  uint32_t i = 0;
  if (s) for (; s[i] && i + 1 < cap; i++) d[i] = s[i];
  d[i] = 0;
}
static inline char vk__flow(char c) { return c >= 'A' && c <= 'Z' ? (char)(c + 32) : c; }

static void vk__fheader(vy_http_t* h, const char* name, const char* value) {
  vk_fetch_t* ch = (vk_fetch_t*)h->user;
  if (!__builtin_strcmp(name, "content-type")) {
    uint32_t i = 0;
    while (value[i] && value[i] != ';' && i + 1 < sizeof ch->ctype) { ch->ctype[i] = vk__flow(value[i]); i++; }
    while (i && ch->ctype[i - 1] == ' ') i--;
    ch->ctype[i] = 0;
    const char* cs = value;
    for (; *cs; cs++) {
      if (vk__flow(cs[0]) == 'c' && vk__flow(cs[1]) == 'h' && vk__flow(cs[2]) == 'a' && vk__flow(cs[3]) == 'r' &&
          vk__flow(cs[4]) == 's' && vk__flow(cs[5]) == 'e' && vk__flow(cs[6]) == 't' && cs[7] == '=') {
        cs += 8;
        if (*cs == '"') cs++;
        uint32_t k = 0;
        while (cs[k] && cs[k] != '"' && cs[k] != ';' && cs[k] != ' ' && k + 1 < sizeof ch->charset) { ch->charset[k] = vk__flow(cs[k]); k++; }
        ch->charset[k] = 0;
        break;
      }
    }
  } else if (!__builtin_strcmp(name, "retry-after")) {   /* (seconds; a date is taken as none) */
    uint32_t s = 0; const char* p = value;
    for (; *p >= '0' && *p <= '9' && s < 100000u; p++) s = s * 10u + (uint32_t)(*p - '0');
    ch->retry_after = p != value && !*p ? s * 1000u : 0u;
  } else if (!__builtin_strcmp(name, "icy-metaint")) {
    int32_t v = 0;
    for (const char* p = value; *p >= '0' && *p <= '9' && v < 1000000; p++) v = v * 10 + (*p - '0');
    ch->metaint = v;
  } else if (!__builtin_strcmp(name, "icy-name")) {
    vk__fcopy(ch->icy_name, sizeof ch->icy_name, value);
  }
  if (ch->on_header) ch->on_header(ch, name, value);
}
static void vk__fhead(vk_fetch_t* ch) {
  if (ch->headed || ch->aborted) return;
  ch->headed = 1;
  ch->status = ch->h.status;
  if ((ch->status == 429 || ch->status == 503) && ch->cur.again < VK_FETCH_AGAIN) { ch->refused = 1; return; }   /* (asked again: vk__fsettle) */
  ch->clen = ch->h.clen;
  if (ch->cur.job.on_head) ch->cur.job.on_head(ch, ch->cur.job.user);
}
static void vk__fbody(vy_http_t* h, const uint8_t* d, uint32_t n) {
  vk_fetch_t* ch = (vk_fetch_t*)h->user;
  if (ch->aborted) return;
  vk__fhead(ch);
  if (ch->aborted || ch->refused) return;
  ch->got += n;
  if (ch->cur.job.on_body) ch->cur.job.on_body(ch, ch->cur.job.user, d, n);
}

static void vk__ftls_free(vk_fetch_t* ch) { if (vk__ftls_owner == ch) vk__ftls_owner = 0; }
/* The request in hand ended: told (unless dropped), the connection let go unless kept. */
static void vk__fend(vk_fetch_t* ch, int result, bool tell) {
  const vk_job_t job = ch->cur.job;
  ch->busy = 0;
  if (!(ch->h.state == VY_HTTP_DONE && ch->h.kept)) { vy_http_close(&ch->h); vk__ftls_free(ch); }
  if (tell && job.on_done) job.on_done(ch, job.user, result);
}
/* The request in hand back at the head of the queue, to go again after wait_ms on a fresh connection; false when the
 * queue has no room (it fails as it is). */
static bool vk__fagain(vk_fetch_t* ch, uint32_t wait_ms) {
  if (ch->qn >= VK_FETCH_Q) return false;
  ch->cur.again++;
  vy_http_close(&ch->h); vk__ftls_free(ch);
  ch->busy = 0; ch->refused = 0;
  ch->qh = (uint8_t)((ch->qh + VK_FETCH_Q - 1) % VK_FETCH_Q);
  ch->q[ch->qh] = ch->cur;
  ch->qn++;
  if (!ch->tries) ch->tries = 1;   /* (vk__fall waits for t_retry) */
  ch->t_retry = vk__fnow() + wait_ms;
  return true;
}
static int vk__fis_tls(const char* url) {
  return url[0] == 'h' && url[1] == 't' && url[2] == 't' && url[3] == 'p' && url[4] == 's' && url[5] == ':';
}
/* The next request, if any and if it can go now. */
static void vk__fstart(vk_fetch_t* ch) {
  if (ch->busy) return;
  if (!ch->qn) return;
  vk__fq_t* q = &ch->q[ch->qh];
  if (vk__fis_tls(q->url) && vk__ftls_owner && vk__ftls_owner != ch) {
    vk_fetch_t* o = vk__ftls_owner;
    if (o->busy) return;                      /* another channel's request has it: wait */
    vy_http_close(&o->h);                     /* ... only its kept connection: let it go */
    vk__ftls_owner = 0;
  }
  ch->cur = *q;
  ch->qh = (uint8_t)((ch->qh + 1) % VK_FETCH_Q);
  ch->qn--;
  ch->busy = 1; ch->headed = 0; ch->aborted = 0; ch->refused = 0; ch->retry_after = 0;
  ch->status = 0; ch->clen = -1; ch->got = 0; ch->ctype[0] = 0; ch->charset[0] = 0; ch->metaint = 0; ch->icy_name[0] = 0;
  ch->started++;
  vy_http_t* h = &ch->h;
  h->on_header = vk__fheader; h->on_body = vk__fbody; h->on_fill = 0; h->user = ch;
  h->hold = 0; h->headers_only = 0;
  const int tls = vk__fis_tls(ch->cur.url);
  if (tls) vk__ftls_owner = ch;
  else if (vk__ftls_owner == ch) vk__ftls_owner = 0;   /* (a kept TLS connection goes with this request) */
  if (!vy_http_get(h, ch->cur.url, ch->cur.extra[0] ? ch->cur.extra : 0)) {
    const int e = h->err;
    if (e == VY_HTTP_E_SOCKET && ch->tries < VK_FETCH_RETRIES) {   /* the TLS quota (the last socket not yet gone) */
      ch->tries++;
      ch->t_retry = vk__fnow() + VK_FETCH_RETRY_MS;
      ch->busy = 0;
      ch->qh = (uint8_t)((ch->qh + VK_FETCH_Q - 1) % VK_FETCH_Q);   /* back at the head */
      ch->q[ch->qh] = ch->cur;
      ch->qn++;
      vy_http_close(h); vk__ftls_free(ch);
      return;
    }
    ch->tries = 0;
    vk__fend(ch, e == VY_HTTP_E_URL ? VK_FETCH_E_URL : VK_FETCH_E_NET, true);
    return;
  }
  ch->tries = 0;
}
static void vk__fsettle(vk_fetch_t* ch) {
  if (!ch->busy) return;
  if (ch->aborted) { vk__fend(ch, VK_FETCH_E_NET, false); return; }
  vy_http_t* h = &ch->h;
  if (h->state >= VY_HTTP_BODY && h->state != VY_HTTP_FAILED) vk__fhead(ch);
  if (ch->aborted) { vk__fend(ch, VK_FETCH_E_NET, false); return; }
  if (ch->refused && (h->state == VY_HTTP_DONE || h->state == VY_HTTP_FAILED)) {   /* turned away for now: again, later */
    const uint32_t w = ch->retry_after ? (ch->retry_after < 10000u ? ch->retry_after : 10000u) : 2000u;
    if (vk__fagain(ch, w)) return;
    ch->refused = 0;
    if (ch->cur.job.on_head) ch->cur.job.on_head(ch, ch->cur.job.user);   /* (no room to wait: told as it is) */
    vk__fend(ch, VK_FETCH_E_HTTP, true);
    return;
  }
  if (h->state == VY_HTTP_DONE) {
    vk__fhead(ch);
    vk__fend(ch, ch->status >= 200 && ch->status < 300 ? VK_FETCH_OK : VK_FETCH_E_HTTP, true);
  } else if (h->state == VY_HTTP_FAILED) {
    if (h->err == VY_HTTP_E_SOCKET && ch->tries < VK_FETCH_RETRIES && !ch->headed) {   /* refused for the quota late */
      ch->tries++;
      ch->t_retry = vk__fnow() + VK_FETCH_RETRY_MS;
      vy_http_close(h); vk__ftls_free(ch);
      ch->busy = 0;
      ch->qh = (uint8_t)((ch->qh + VK_FETCH_Q - 1) % VK_FETCH_Q);
      ch->q[ch->qh] = ch->cur;
      ch->qn++;
      return;
    }
    if (!ch->headed && (h->err == VY_HTTP_E_TIMEOUT || h->err == VY_HTTP_E_CLOSED) && ch->cur.again < 1 && vk__fagain(ch, VK_FETCH_AGAIN_MS)) return;   /* no answer: once more */
    vk__fend(ch, VK_FETCH_E_NET, true);
  }
}

/* A channel: its socket ring (static, a power of two, 256..32768). */
static void vk_fetch_init(vk_fetch_t* ch, uint8_t* rx, uint32_t rx_size) {
  __builtin_memset(ch, 0, sizeof *ch);
  vy_http_t* h = &ch->h;
  h->rx = rx; h->rx_size = rx_size;
  h->tx = ch->tx; h->tx_size = sizeof ch->tx;
  h->tls_buf = vk__ftls; h->tls_crx = VK_FETCH_TLS_CRX; h->tls_ctx = VK_FETCH_TLS_CTX; h->tls_aux = VK_FETCH_TLS_AUX;
  h->sock.handle = -1;
  if (vk__fch_n < VK_FETCH_CHANS) vk__fch[vk__fch_n++] = ch;
}
/* Keep the connection for the next request to the same server (an API's answers one after another). */
static inline void vk_fetch_keep(vk_fetch_t* ch, bool on) { ch->h.keep_alive = on ? 1 : 0; }

/* Queue a GET. 0, or -1 (the queue full, the address too long). */
static int vk_fetch_go(vk_fetch_t* ch, const char* url, const vk_job_t* job, unsigned flags) {
  if (ch->qn >= VK_FETCH_Q) return -1;
  vk__fq_t* q;
  if (flags & VK_FETCH_FIRST) { ch->qh = (uint8_t)((ch->qh + VK_FETCH_Q - 1) % VK_FETCH_Q); q = &ch->q[ch->qh]; }
  else q = &ch->q[(ch->qh + ch->qn) % VK_FETCH_Q];
  const char* u = url;
  uint32_t at = 0;
  if (vk_fetch_plain && vk__fis_tls(url)) { vk__fcopy(q->url, sizeof q->url, "http"); at = 4; u = url + 5; }
  uint32_t i = 0;
  for (; u[i] && at + 1 < sizeof q->url; i++) q->url[at++] = u[i];
  q->url[at] = 0;
  if (u[i]) { if (flags & VK_FETCH_FIRST) ch->qh = (uint8_t)((ch->qh + 1) % VK_FETCH_Q); return -1; }
  q->job = *job;
  q->again = 0;
  vk__fcopy(q->extra, sizeof q->extra, job->extra);
  q->job.extra = 0;
  ch->qn++;
  vk__fstart(ch);
  return 0;
}
/* Drop the request in hand if it is user's (user NULL: whatever it is) and those waiting for user (NULL: all). */
static void vk_fetch_stop(vk_fetch_t* ch, void* user) {
  uint8_t n = 0;   /* those kept, closed up in the ring where they are (in their order; nothing set aside) */
  for (uint8_t k = 0; k < ch->qn; k++) {
    const uint8_t from = (uint8_t)((ch->qh + k) % VK_FETCH_Q), to = (uint8_t)((ch->qh + n) % VK_FETCH_Q);
    if (!user || ch->q[from].job.user == user) continue;
    if (from != to) ch->q[to] = ch->q[from];
    n++;
  }
  ch->qn = n;
  if (ch->busy && (!user || ch->cur.job.user == user)) {
    ch->busy = 0;
    vy_http_close(&ch->h); vk__ftls_free(ch);
  }
}
/* From a callback: end the request in hand (no on_done); the next one starts. */
static inline void vk_fetch_abort(vk_fetch_t* ch) { ch->aborted = 1; }
static inline bool vk_fetch_busy(const vk_fetch_t* ch) { return ch->busy || ch->qn; }
/* The share read, for a loader: got of clen (0 when the length is not known). */
static inline uint32_t vk_fetch_total(const vk_fetch_t* ch) { return ch->clen > 0 ? (uint32_t)ch->clen : 0u; }

static void vk__fall(void) {
  for (int i = 0; i < vk__fch_n; i++) {
    vk_fetch_t* ch = vk__fch[i];
    vk__fsettle(ch);
    if (!ch->busy && ch->qn && (!ch->tries || (int32_t)(vk__fnow() - ch->t_retry) >= 0)) vk__fstart(ch);
  }
}
/* From event_handler, on every event: a lookup's answer to whichever channel asked, every socket moved on. The event
 * is left in the buffer as it came: every call made here reuses the buffer, and the app reads its own event after
 * this one -- a frame tick looked at after a wait's clock was read was no frame tick (the app took no frame, no tap,
 * its loader stood still, for as long as a request waited to be asked again: a 429's Retry-After, 10 s). */
static void vk_fetch_event(void) {
  os_syscall_t* sc = (os_syscall_t*)vy_syscall_buf();
  const os_syscall_t in = *sc;
  if (in.hdr.group_id == VY_SYSCALL_GROUP_NET && in.hdr.oper_id == VY_EV_NET_RESOLVED) {
    const ev_net_resolved_t ev = *(const ev_net_resolved_t*)in.arg_buff;
    for (int i = 0; i < vk__fch_n; i++) if (vk__fch[i]->busy) vy_http_resolved(&vk__fch[i]->h, &ev);
  } else if (in.hdr.group_id == VY_SYSCALL_GROUP_NET) {
    for (int i = 0; i < vk__fch_n; i++) if (vk__fch[i]->busy) vy_http_pump(&vk__fch[i]->h);
  }
  vk__fall();
  *sc = in;
}
/* Frames and timers: stalled requests timed out, refused ones tried again, waiting ones started. */
static void vk_fetch_tick(void) {
  const uint32_t now = vk__fnow();
  for (int i = 0; i < vk__fch_n; i++) if (vk__fch[i]->busy) vy_http_tick(&vk__fch[i]->h, now);
  vk__fall();
}
/* Any channel with something in hand or waiting (a loader's "a wait is on"). */
static bool vk_fetch_any(void) {
  for (int i = 0; i < vk__fch_n; i++) if (vk_fetch_busy(vk__fch[i])) return true;
  return false;
}

#endif /* VK_FETCH_H */
