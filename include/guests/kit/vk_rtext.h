/* vk_rtext.h -- a text with links: blocks (paragraphs, headings, list items, quotes, preformatted lines) of runs
 * (text with its flags and its link), built as a page streams in (guests/kit/vk_html.h fills it), then cut into the
 * lines a width holds -- the article view (guests/kit/vk_rview.h) shows those lines a window at a time and maps a tap to
 * the link under it. No libc: the same code runs in an app and in its host test (tests/essentials/ess_html_test.c).
 *
 *   rt_doc_t d; rt_init(&d, arena, sizeof arena);    // the arena holds the text, the runs, the blocks, the links
 *   rt_block(&d, RT_P, 0); rt_put(&d, "Hello ", 6); rt_link(&d, "/wiki/World", 11); rt_put(&d, "world", 5);
 *   rt_link_end(&d); rt_close(&d);
 *   n = rt_layout(&d, lines, cap, width, measure, ud, 0, &more);   // lines of what fits `width` (dp)
 *
 * Whitespace is folded as HTML folds it (runs of spaces, tabs and line ends one space; none at a block's ends), but
 * in RT_PRE; rt_br forces a line end inside a block. A block that ends empty is dropped. When the arena is full the
 * rest is not kept (d.full): the text so far stands, its last block closed. Measures come from the caller (the
 * shell's font through a syscall in an app; a fixed width in a test), per block kind (its font). */
#ifndef VK_RTEXT_H
#define VK_RTEXT_H

#include <stdint.h>

/* RT_NOTE: small print; RT_DT / RT_DD: a term and its definition (a glossary's entries); RT_CH / RT_CB: a comment's
 * head (who wrote it, when: small print) and a paragraph of it, in a thread of comments -- their depth is the
 * comment's in the thread (an answer one deeper than what it answers), and the view sets them in by it */
enum { RT_P = 0, RT_H2, RT_H3, RT_H4, RT_LI, RT_QUOTE, RT_PRE, RT_NOTE, RT_DT, RT_DD, RT_CH, RT_CB, RT_KINDS };
enum { RT_F_B = 1u, RT_F_I = 2u };

typedef struct { uint32_t off, len; uint16_t link; uint8_t flags, _p; } rt_run_t;     /* link: 0 none, i+1: link i */
typedef struct { uint32_t off, len, run0; uint16_t nrun; uint8_t kind, depth; uint32_t tag; } rt_blk_t;   /* tag: the builder's (a container) */

typedef struct {
  char*     text;  uint32_t tcap, tn;
  rt_run_t* run;   uint32_t rcap, rn;
  rt_blk_t* blk;   uint32_t bcap, bn;
  char*     href;  uint32_t hcap, hn;        /* the links' targets, NUL-terminated, one after another */
  uint32_t* hoff;  uint32_t lcap, ln;        /* link i's target at href + hoff[i]                     */
  uint8_t   full;                            /* something was not kept                                */
  /* building */
  uint8_t   open, kind, depth, flags, sp;    /* a block is open; its kind; the flags in force; a space is due */
  uint16_t  link;                            /* the link in force (0: none)                           */
  uint32_t  tag;                             /* the tag new blocks take                               */
} rt_doc_t;

/* The arena split: text 64%, runs 16%, blocks 8%, link targets 10%, their offsets 2%. */
static void rt_clear(rt_doc_t* d) {
  d->tn = d->rn = d->bn = d->hn = d->ln = 0;
  d->full = 0; d->open = 0; d->flags = 0; d->sp = 0; d->link = 0; d->tag = 0; d->kind = RT_P; d->depth = 0;
}
static void rt_init(rt_doc_t* d, void* arena, uint32_t bytes) {
  uint8_t* p = (uint8_t*)arena;
  uint32_t a = bytes & ~7u;
  const uint32_t t = a * 64u / 100u & ~7u, r = a * 16u / 100u & ~7u, b = a * 8u / 100u & ~7u, h = a * 10u / 100u & ~7u;
  const uint32_t o = a - t - r - b - h;
  d->text = (char*)p;                        d->tcap = t;
  d->run  = (rt_run_t*)(void*)(p + t);       d->rcap = r / (uint32_t)sizeof(rt_run_t);
  d->blk  = (rt_blk_t*)(void*)(p + t + r);   d->bcap = b / (uint32_t)sizeof(rt_blk_t);
  d->href = (char*)(p + t + r + b);          d->hcap = h;
  d->hoff = (uint32_t*)(void*)(p + t + r + b + h); d->lcap = o / 4u;
  rt_clear(d);
}

/* The open block closed: its trailing space taken off; dropped if it holds nothing. */
static void rt_close(rt_doc_t* d) {
  if (!d->open) return;
  rt_blk_t* b = &d->blk[d->bn];
  while (d->tn > b->off && d->text[d->tn - 1] == ' ' && b->kind != RT_PRE) {   /* (a trailing space: off its run) */
    d->tn--;
    if (b->nrun) { rt_run_t* r = &d->run[b->run0 + b->nrun - 1]; if (r->len) r->len--; if (!r->len) { b->nrun--; d->rn--; } }
  }
  b->len = d->tn - b->off;
  d->open = 0; d->sp = 0;
  if (b->len) d->bn++;
  else d->rn = b->run0;                      /* (its empty runs back) */
}
/* A new block of `kind` (the open one closed first); depth: a list's nesting. */
static void rt_block(rt_doc_t* d, uint8_t kind, uint8_t depth) {
  rt_close(d);
  if (d->full || d->bn + 1 >= d->bcap) { d->full = 1; return; }
  rt_blk_t* b = &d->blk[d->bn];
  b->off = d->tn; b->len = 0; b->run0 = d->rn; b->nrun = 0; b->kind = kind; b->depth = depth; b->tag = d->tag;
  d->open = 1; d->kind = kind; d->depth = depth; d->sp = 0;
}
static inline void rt_flags(rt_doc_t* d, uint8_t flags) { d->flags = flags; }

static int rt__byte(rt_doc_t* d, char c) {
  if (d->tn + 1 >= d->tcap) { d->full = 1; return 0; }
  rt_blk_t* b = &d->blk[d->bn];
  rt_run_t* r = b->nrun ? &d->run[b->run0 + b->nrun - 1] : 0;
  if (!r || r->link != d->link || r->flags != d->flags || r->off + r->len != d->tn) {
    if (d->rn + 1 >= d->rcap) { d->full = 1; return 0; }
    r = &d->run[d->rn++];
    r->off = d->tn; r->len = 0; r->link = d->link; r->flags = d->flags; r->_p = 0;
    b->nrun++;
  }
  d->text[d->tn++] = c;
  r->len++;
  return 1;
}
/* Text into the open block (one opened, RT_P, if none is), its whitespace folded (but in RT_PRE). */
static void rt_put(rt_doc_t* d, const char* s, uint32_t n) {
  if (d->full) return;
  if (!d->open) { rt_block(d, RT_P, 0); if (!d->open) return; }
  const int pre = d->kind == RT_PRE;
  for (uint32_t i = 0; i < n; i++) {
    char c = s[i];
    if (!pre && (c == ' ' || c == '\t' || c == '\r' || c == '\n')) { if (d->tn > d->blk[d->bn].off && d->text[d->tn - 1] != '\n') d->sp = 1; continue; }
    if (pre && c == '\r') continue;
    if (d->sp) {                                  /* the space folded: inside a link when both sides are, else outside */
      d->sp = 0;
      const uint16_t lk = d->link; const uint8_t fl = d->flags;
      rt_blk_t* b = &d->blk[d->bn];
      if (b->nrun) { const rt_run_t* r = &d->run[b->run0 + b->nrun - 1]; d->link = r->link == lk ? lk : 0; d->flags = r->flags; }
      const int ok = rt__byte(d, ' ');
      d->link = lk; d->flags = fl;
      if (!ok) return;
    }
    if (!rt__byte(d, c)) return;
  }
}
/* A line end inside the open block. */
static void rt_br(rt_doc_t* d) {
  if (d->full || !d->open || d->tn == d->blk[d->bn].off) return;
  d->sp = 0;
  while (d->tn > d->blk[d->bn].off && d->text[d->tn - 1] == ' ' && d->kind != RT_PRE) {   /* (no space before it) */
    rt_blk_t* b = &d->blk[d->bn];
    d->tn--;
    if (b->nrun) { rt_run_t* r = &d->run[b->run0 + b->nrun - 1]; if (r->len) r->len--; if (!r->len) { b->nrun--; d->rn--; } }
  }
  rt__byte(d, '\n');
}
/* A link begins (its target kept; the text put until rt_link_end is its text). 0 if not kept. */
static uint16_t rt_link(rt_doc_t* d, const char* href, uint32_t n) {
  if (d->full || d->ln >= d->lcap || d->ln >= 0xFFFEu || d->hn + n + 1 > d->hcap) { d->link = 0; return 0; }
  d->hoff[d->ln] = d->hn;
  for (uint32_t i = 0; i < n; i++) d->href[d->hn++] = href[i];
  d->href[d->hn++] = 0;
  d->link = (uint16_t)(++d->ln);
  return d->link;
}
static inline void rt_link_end(rt_doc_t* d) { d->link = 0; }
/* Link i+1's target (link as in a run). */
static inline const char* rt_href(const rt_doc_t* d, uint16_t link) { return link && link <= d->ln ? d->href + d->hoff[link - 1] : ""; }
/* An anchor: the open block is where "#id" goes (an in-page link's target). Kept as a link no run points at, its
 * number in the block's tag -- a builder that uses the tag for itself (vk_html's EH_READER: its containers) does not
 * set anchors. */
static void rt_anchor(rt_doc_t* d, const char* id, uint32_t n) {
  if (!d->open || !n || d->full || d->ln >= d->lcap || d->ln >= 0xFFFEu || d->hn + n + 2 > d->hcap) return;
  d->hoff[d->ln] = d->hn;
  d->href[d->hn++] = '#';
  for (uint32_t i = 0; i < n; i++) d->href[d->hn++] = id[i];
  d->href[d->hn++] = 0;
  d->blk[d->bn].tag = ++d->ln;
}
/* The block anchor "#id" names (id without its '#'): its index, -1 when the doc has none. */
static int32_t rt_anchor_find(const rt_doc_t* d, const char* id) {
  for (uint32_t b = 0; b < d->bn; b++) {
    const uint32_t t = d->blk[b].tag;
    if (!t || t > d->ln) continue;
    const char* h = d->href + d->hoff[t - 1];
    if (h[0] != '#') continue;
    uint32_t i = 0;
    while (id[i] && h[1 + i] == id[i]) i++;
    if (!id[i] && !h[1 + i]) return (int32_t)b;
  }
  return -1;
}
/* A block's lines start this far in (dp): a list item, a quote and a definition by their depth, a term by its
 * list's (a glossary in a glossary). */
static inline int rt_indent(const rt_blk_t* b, int step) {
  if (b->kind == RT_CH || b->kind == RT_CB) return (step * 5 / 8) * b->depth;   /* (a thread goes deep: a smaller step a level) */
  return b->kind == RT_LI || b->kind == RT_QUOTE || b->kind == RT_DD ? step * (b->depth + 1) : b->kind == RT_DT ? step * b->depth : 0;
}
/* The doc's end: the open block closed. */
static inline void rt_end(rt_doc_t* d) { rt_close(d); d->link = 0; d->flags = 0; }

/* ── lines ── */
typedef struct {
  uint32_t blk;          /* its block                                            */
  uint32_t off, end;     /* its bytes [off, end) of the doc's text (no trailing space or line end) */
  int16_t  w;            /* its width, measured                                  */
  uint8_t  first, last;  /* the block's first line, last line                    */
} rt_line_t;
/* The width of s[0..n) in a block of `kind` (dp). */
typedef int (*rt_measure_fn)(void* ud, const char* s, uint32_t n, uint8_t kind);

static inline uint32_t rt__u8next(const char* s, uint32_t i, uint32_t end) {
  if (i >= end) return end;
  const uint8_t c = (uint8_t)s[i];
  uint32_t k = c < 0x80 ? 1u : c < 0xE0 ? 2u : c < 0xF0 ? 3u : 4u;
  i += k;
  return i > end ? end : i;
}
/* The lines of blocks [from_blk, ..) that fit `width` dp (a list item's lines indent: width less indent(depth),
 * the caller's), into lines[cap]: how many; *next_blk the first block not laid out (the doc's bn when all were).
 * Greedy: a line breaks after the last space that fits; a word longer than a line breaks where it must. */
static uint32_t rt_layout(const rt_doc_t* d, rt_line_t* lines, uint32_t cap, int width, int li_indent,
                          rt_measure_fn measure, void* ud, uint32_t from_blk, uint32_t* next_blk) {
  uint32_t n = 0, bi = from_blk;
  const int sp_w = measure(ud, " ", 1, RT_P);
  for (; bi < d->bn; bi++) {
    const rt_blk_t* b = &d->blk[bi];
    const int avail = width - rt_indent(b, li_indent) > 8 ? width - rt_indent(b, li_indent) : 8;
    const char* t = d->text;
    const uint32_t end = b->off + b->len;
    uint32_t at = b->off;
    const uint32_t n0 = n;
    while (at < end) {
      if (n >= cap) { if (next_blk) *next_blk = bi; return n0 ? n0 : n; }   /* (whole blocks only, when one fits) */
      uint32_t ls = at, le = at, best = 0;
      int lw = 0, best_w = 0;
      for (;;) {
        /* the next word [ws, we) */
        uint32_t ws = le;
        while (ws < end && t[ws] == ' ') ws++;
        if (ws >= end || t[ws] == '\n') { best = ws; best_w = lw; le = ws; break; }
        uint32_t we = ws;
        while (we < end && t[we] != ' ' && t[we] != '\n') we++;
        const int add = (ws > ls ? sp_w : 0) + measure(ud, t + ws, we - ws, b->kind);
        if (lw + add <= avail || le == ls) {
          if (lw + add > avail && le == ls) {            /* a word longer than the line: cut where it must */
            uint32_t k = ws, ok = ws; int kw = 0;
            while (k < we) {
              const uint32_t k2 = rt__u8next(t, k, we);
              const int w2 = measure(ud, t + ws, k2 - ws, b->kind);
              if (w2 > avail && ok > ws) break;
              ok = k2; kw = w2; k = k2;
              if (w2 > avail) break;
            }
            best = ok; best_w = kw; le = ok;
            break;
          }
          lw += add; le = we; best = we; best_w = lw;
          continue;
        }
        break;
      }
      rt_line_t* L = &lines[n++];
      L->blk = bi; L->off = ls; L->end = best; L->w = (int16_t)best_w; L->first = ls == b->off; L->last = 0;
      at = best;
      while (at < end && t[at] == ' ') at++;
      if (at < end && t[at] == '\n') at++;
      if (at >= end) L->last = 1;
      if (best == ls && at == ls) at = rt__u8next(t, at, end);   /* (never stuck) */
    }
    if (n > n0) lines[n - 1].last = 1;
  }
  if (next_blk) *next_blk = bi;
  return n;
}

/* The pieces of a line: [off, end) cut where its runs change, each with its link and flags, into out[cap]: how many
 * (the last takes the rest when there are more runs than cap, its link dropped). */
typedef struct { uint32_t off, len; uint16_t link; uint8_t flags; } rt_piece_t;
static uint32_t rt_pieces(const rt_doc_t* d, const rt_line_t* L, rt_piece_t* out, uint32_t cap) {
  const rt_blk_t* b = &d->blk[L->blk];
  uint32_t n = 0;
  for (uint32_t k = 0; k < b->nrun && cap; k++) {
    const rt_run_t* r = &d->run[b->run0 + k];
    const uint32_t s = r->off > L->off ? r->off : L->off, e = r->off + r->len < L->end ? r->off + r->len : L->end;
    if (s >= e) continue;
    if (n && out[n - 1].link == r->link && out[n - 1].flags == r->flags && out[n - 1].off + out[n - 1].len == s) { out[n - 1].len += e - s; continue; }
    if (n == cap) { out[n - 1].len = e - out[n - 1].off; out[n - 1].link = 0; continue; }
    out[n].off = s; out[n].len = e - s; out[n].link = r->link; out[n].flags = r->flags;
    n++;
  }
  return n;
}

/* ── a doc on the card: "RTD1", the caller's head (head_n bytes), the counts, the arrays ── */
#define RT_FILE_MAGIC 0x31445452u   /* "RTD1" */
static uint32_t rt__w(uint8_t* b, uint32_t at, uint32_t cap, const void* p, uint32_t n) {
  if (at > cap || n > cap - at) return cap + 1u;
  for (uint32_t i = 0; i < n; i++) b[at + i] = ((const uint8_t*)p)[i];
  return at + n;
}
static uint32_t rt__r(const uint8_t* b, uint32_t at, uint32_t all, void* p, uint32_t n) {
  if (at > all || n > all - at) return all + 1u;
  for (uint32_t i = 0; i < n; i++) ((uint8_t*)p)[i] = b[at + i];
  return at + n;
}
/* The doc (and head) into b: its bytes, 0 when it did not fit. */
static uint32_t rt_save(uint8_t* b, uint32_t cap, const rt_doc_t* d, const void* head, uint32_t head_n) {
  const uint32_t magic = RT_FILE_MAGIC, cnt[6] = { head_n, d->tn, d->rn, d->bn, d->hn, d->ln };
  uint32_t at = rt__w(b, 0, cap, &magic, 4);
  at = rt__w(b, at, cap, cnt, sizeof cnt);
  at = rt__w(b, at, cap, head, head_n);
  at = rt__w(b, at, cap, d->text, d->tn);
  at = rt__w(b, at, cap, d->run, d->rn * (uint32_t)sizeof(rt_run_t));
  at = rt__w(b, at, cap, d->blk, d->bn * (uint32_t)sizeof(rt_blk_t));
  at = rt__w(b, at, cap, d->href, d->hn);
  at = rt__w(b, at, cap, d->hoff, d->ln * 4u);
  return at > cap ? 0 : at;
}
/* ... read back (d's arena set up; head: head_n bytes, as saved): 1, or 0 (not one, too large, or not consistent). */
static int rt_load(const uint8_t* b, uint32_t n, rt_doc_t* d, void* head, uint32_t head_n) {
  uint32_t magic = 0, cnt[6];
  uint32_t at = rt__r(b, 0, n, &magic, 4);
  at = rt__r(b, at, n, cnt, sizeof cnt);
  if (at > n || magic != RT_FILE_MAGIC || cnt[0] != head_n || cnt[1] > d->tcap || cnt[2] > d->rcap || cnt[3] > d->bcap || cnt[4] > d->hcap || cnt[5] > d->lcap) return 0;
  rt_clear(d);
  at = rt__r(b, at, n, head, head_n);
  at = rt__r(b, at, n, d->text, cnt[1]);
  at = rt__r(b, at, n, d->run, cnt[2] * (uint32_t)sizeof(rt_run_t));
  at = rt__r(b, at, n, d->blk, cnt[3] * (uint32_t)sizeof(rt_blk_t));
  at = rt__r(b, at, n, d->href, cnt[4]);
  at = rt__r(b, at, n, d->hoff, cnt[5] * 4u);
  if (at > n) return 0;
  d->tn = cnt[1]; d->rn = cnt[2]; d->bn = cnt[3]; d->hn = cnt[4]; d->ln = cnt[5];
  int ok = !d->hn || d->href[d->hn - 1] == 0;
  for (uint32_t i = 0; ok && i < d->bn; i++) {
    const rt_blk_t* k = &d->blk[i];
    ok = k->off <= d->tn && k->len <= d->tn - k->off && k->run0 <= d->rn && k->nrun <= d->rn - k->run0 && k->kind < RT_KINDS;
  }
  for (uint32_t i = 0; ok && i < d->rn; i++) ok = d->run[i].off <= d->tn && d->run[i].len <= d->tn - d->run[i].off && d->run[i].link <= d->ln;
  for (uint32_t i = 0; ok && i < d->ln; i++) ok = d->hoff[i] < d->hn;
  if (!ok) rt_clear(d);
  return ok;
}

#endif /* VK_RTEXT_H */
