/* vk_html.h -- HTML read as it streams in, into a text with links (guests/kit/vk_rtext.h). No libc: the same code
 * runs in an app and in its host test (tests/essentials/ess_html_test.c).
 *
 *   static eh_t h; eh_begin(&h, &doc, EH_WIKI);     // the profile: what is kept
 *   eh_feed(&h, bytes, n) ... as they come; eh_end(&h);
 *
 * Kept: paragraphs, headings, lists (nested), a glossary's terms and definitions (<dt>, <dd>), quotes, preformatted
 * text, line breaks, bold and italic, links (their href as written: the app resolves and judges them). Never kept:
 * script, style, noscript, template, svg, the head's text (its <title> and the page's description are noted:
 * eh.title, eh.desc, eh.image). Entities are decoded; a page in windows-1252 or ISO-8859-1 (said by eh.charset before
 * the first byte -- the HTTP header's -- or by its <meta charset>) is turned into UTF-8.
 *
 * Profiles:
 *   EH_WIKI    a Wikipedia article's HTML (action=parse): tables (the infobox), navigation boxes, references,
 *              edit links, hatnotes, figures and maintenance boxes left out; a red link (class "new") plain text; a
 *              link to a place in the page ("#id") kept, but to a note ("#cite_..."); a term's and a heading's id
 *              kept as an anchor (rt_anchor); the article ends at its "References" (or "Notes", "External links",
 *              "See also", "Further reading", "Sources", "Bibliography", "Citations") heading.
 *   EH_READER  any page, for its article: navigation, headers, footers, asides, forms and the parts named as
 *              such (comments, sharing, related, newsletter, ...) left out; then eh_reader_pick() keeps the blocks
 *              of the container with the most paragraph text (its own, half its children's, a quarter of its
 *              grandchildren's; text mostly links counts for nothing; <article>, <main> and names like "content",
 *              "article", "story", "post" count more) -- or, where the page carries its article as JSON-LD
 *              (articleBody), that text.
 *   EH_FEED    a feed item's HTML: everything but the never-kept.
 *   EH_WS      a Wikisource page's HTML (action=parse): as EH_WIKI's, but the work's header and licence, page
 *              numbers, the edit links and what is not for export left out, and no heading ends it (a chapter has no
 *              "References"); its links as an article's (the work's other pages among them).
 *   EH_HN      a Hacker News thread's page (news.ycombinator.com/item?id=...): the story's line (its points, who
 *              posted it, when, how many comments: RT_NOTE), its own text if it has one, then each comment in the
 *              page's order -- its head (who, when: RT_CH) and its paragraphs (RT_CB), their depth the comment's in
 *              the thread (the page's indent, 8 at most) -- with its links and italics; nothing else of the page
 *              (the votes, the forms, the reply links). eh.hn_comments: how many were read; eh.hn_more: the next
 *              page's address where the thread goes on ("" at its end); eh.title: the page's. */
#ifndef VK_HTML_H
#define VK_HTML_H

#include <stdint.h>
#include "vk_rtext.h"

enum { EH_WIKI = 1, EH_READER, EH_FEED, EH_WS, EH_HN };
#define EH_TAG_MAX  1024
#define EH_CONT_MAX 768
#define EH_STACK    96

typedef struct {
  rt_doc_t* doc;
  uint8_t   profile;
  char      charset[16];        /* "windows-1252" / "iso-8859-1": bytes >= 0x80 are that; else UTF-8 */
  /* noted */
  char      title[160];         /* <title>, else og:title                          */
  char      desc[400];          /* og:description, else <meta name=description>    */
  char      image[300];         /* og:image                                        */
  char      date[40];           /* article:published_time / datePublished          */
  uint8_t   stopped;            /* EH_WIKI: the article's end reached              */
  /* the tokenizer */
  uint8_t   st, cp1252, in_title, in_head;
  char      tag[EH_TAG_MAX]; uint16_t tn;
  char      ent[12];  uint8_t en;
  char      raw[12];  uint8_t raw_n, raw_k;     /* inside <script>/<style>: its end tag, matched so far */
  uint8_t   ld;                                 /* the raw element is JSON-LD: kept in ld[]           */
  char      out[256]; uint16_t on;              /* text waiting for the doc                            */
  uint8_t   u8_need;                            /* (a UTF-8 sequence split between feeds)              */
  /* structure */
  char      skip_tag[12]; uint16_t skip_n;      /* inside an element left out: its name, same-name depth */
  uint8_t   list, in_a, flags, in_li_p;
  uint8_t   head_kind; uint32_t head_blk;       /* EH_WIKI: a heading's block, to judge its text        */
  /* EH_READER: containers */
  struct { uint16_t parent; int16_t bonus; int32_t score; } cont[EH_CONT_MAX];
  uint16_t  ncont;
  uint16_t  stack[EH_STACK]; char stack_tag[EH_STACK][8]; uint8_t sp;
  char*     ldbuf; uint32_t ld_cap, ld_n;       /* JSON-LD kept (the caller's buffer; 0: none kept)     */
  /* EH_HN */
  uint8_t   hn_keep;                            /* text goes to the doc: 1 a comment's, 2 the story's own       */
  uint8_t   hn_cap;                             /* text is noted: 1 who, 2 when, 3 the points, 4 the comments   */
  uint8_t   hn_depth, hn_div;                   /* the comment's depth; <div>s open in the kept text            */
  uint8_t   hn_story;                           /* the story's line: 1 being read, 2 written                    */
  uint16_t  hn_comments;                        /* comments read                                                */
  char      hn_user[32], hn_age[32], hn_score[24], hn_ncom[24];
  char      hn_more[120];                       /* the next page of the thread ("": none)                       */
} eh_t;

/* ── small helpers ── */
static inline char eh__low(char c) { return c >= 'A' && c <= 'Z' ? (char)(c + 32) : c; }
static int eh__eq(const char* a, const char* b) { while (*a && *b) if (*a++ != *b++) return 0; return *a == *b; }
static int eh__ieqn(const char* a, const char* b, uint32_t n) { for (uint32_t i = 0; i < n; i++) if (eh__low(a[i]) != eh__low(b[i])) return 0; return 1; }
static void eh__cpy(char* d, uint32_t cap, const char* s, uint32_t n) {
  uint32_t i = 0;
  for (; i < n && s[i] && i + 1 < cap; i++) d[i] = s[i];
  d[i] = 0;
}
static int eh__put_u8(char* o, uint32_t cp) {
  if (cp < 0x80) { o[0] = (char)cp; return 1; }
  if (cp < 0x800) { o[0] = (char)(0xC0 | (cp >> 6)); o[1] = (char)(0x80 | (cp & 0x3F)); return 2; }
  if (cp < 0x10000) { o[0] = (char)(0xE0 | (cp >> 12)); o[1] = (char)(0x80 | ((cp >> 6) & 0x3F)); o[2] = (char)(0x80 | (cp & 0x3F)); return 3; }
  o[0] = (char)(0xF0 | (cp >> 18)); o[1] = (char)(0x80 | ((cp >> 12) & 0x3F)); o[2] = (char)(0x80 | ((cp >> 6) & 0x3F)); o[3] = (char)(0x80 | (cp & 0x3F));
  return 4;
}
static const uint16_t eh__w1252[32] = {   /* 0x80..0x9F */
  0x20AC, 0x81, 0x201A, 0x192, 0x201E, 0x2026, 0x2020, 0x2021, 0x2C6, 0x2030, 0x160, 0x2039, 0x152, 0x8D, 0x17D, 0x8F,
  0x90, 0x2018, 0x2019, 0x201C, 0x201D, 0x2022, 0x2013, 0x2014, 0x2DC, 0x2122, 0x161, 0x203A, 0x153, 0x9D, 0x17E, 0x178 };
/* An entity's name (no & or ;) to UTF-8 in o: its length, 0 when unknown. */
static int eh_entity(const char* nm, char* o) {
  if (nm[0] == '#') {
    uint32_t cp = 0;
    if (nm[1] == 'x' || nm[1] == 'X') { for (const char* p = nm + 2; *p; p++) { const char c = eh__low(*p); if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'))) return 0; cp = cp * 16u + (uint32_t)(c >= 'a' ? c - 'a' + 10 : c - '0'); if (cp > 0x10FFFF) return 0; } }
    else for (const char* p = nm + 1; *p; p++) { if (*p < '0' || *p > '9') return 0; cp = cp * 10u + (uint32_t)(*p - '0'); if (cp > 0x10FFFF) return 0; }
    if (cp == 0) return 0;
    if (cp >= 0x80 && cp < 0xA0) cp = eh__w1252[cp - 0x80];
    if (cp == 0xA0) cp = ' ';
    return eh__put_u8(o, cp);
  }
  static const struct { const char* n; uint16_t cp; } k[] = {
    { "amp", '&' }, { "lt", '<' }, { "gt", '>' }, { "quot", '"' }, { "apos", '\'' }, { "nbsp", ' ' },
    { "hellip", 0x2026 }, { "mdash", 0x2014 }, { "ndash", 0x2013 }, { "rsquo", 0x2019 }, { "lsquo", 0x2018 },
    { "rdquo", 0x201D }, { "ldquo", 0x201C }, { "copy", 0xA9 }, { "reg", 0xAE }, { "trade", 0x2122 }, { "euro", 0x20AC },
    { "pound", 0xA3 }, { "deg", 0xB0 }, { "middot", 0xB7 }, { "bull", 0x2022 }, { "times", 0xD7 }, { "minus", 0x2212 },
    { "laquo", 0xAB }, { "raquo", 0xBB }, { "eacute", 0xE9 }, { "egrave", 0xE8 }, { "aacute", 0xE1 }, { "agrave", 0xE0 },
    { "iacute", 0xED }, { "oacute", 0xF3 }, { "uacute", 0xFA }, { "ntilde", 0xF1 }, { "ouml", 0xF6 }, { "uuml", 0xFC },
    { "auml", 0xE4 }, { "szlig", 0xDF }, { "ccedil", 0xE7 }, { "thinsp", 0x2009 }, { "ensp", 0x2002 }, { "emsp", 0x2003 },
    { "zwj", 0x200D }, { "zwnj", 0x200C }, { "shy", 0xAD }, { "sect", 0xA7 }, { "para", 0xB6 }, { "frac12", 0xBD },
  };
  for (unsigned i = 0; i < sizeof k / sizeof k[0]; i++) if (eh__eq(k[i].n, nm)) { if (k[i].cp == 0xAD) return 0; return eh__put_u8(o, k[i].cp); }
  return -1;
}

/* ── text out ── */
static void eh__flush(eh_t* h) {
  if (!h->on) return;
  if (h->in_title) {
    uint32_t l = 0; while (h->title[l]) l++;
    for (uint16_t i = 0; i < h->on && l + 1 < sizeof h->title; i++) h->title[l++] = h->out[i] == '\n' ? ' ' : h->out[i];
    h->title[l] = 0;
  } else if (h->profile == EH_HN && !h->hn_keep) {   /* a thread's page: nothing but the comments' text is kept; who and when are noted */
    char* to = h->hn_cap == 1 ? h->hn_user : h->hn_cap == 2 ? h->hn_age : h->hn_cap == 3 ? h->hn_score : h->hn_cap == 4 ? h->hn_ncom : 0;
    const uint32_t cap = h->hn_cap == 1 || h->hn_cap == 2 ? sizeof h->hn_user : sizeof h->hn_score;
    if (to && !h->skip_n && !h->in_head) {
      uint32_t l = 0; while (to[l]) l++;
      for (uint16_t i = 0; i < h->on && l + 1 < cap; i++) {
        const char c = h->out[i] == '\n' || h->out[i] == '\t' || h->out[i] == '\r' ? ' ' : h->out[i];
        if (c == ' ' && (!l || to[l - 1] == ' ')) continue;
        to[l++] = c;
      }
      to[l] = 0;
    }
  } else if (!h->skip_n && !h->in_head && !h->stopped) rt_put(h->doc, h->out, h->on);
  h->on = 0;
}
static void eh__emit(eh_t* h, const char* s, uint32_t n) {
  for (uint32_t i = 0; i < n; i++) { if (h->on + 1 >= sizeof h->out) eh__flush(h); h->out[h->on++] = s[i]; }
}
static void eh__text_byte(eh_t* h, uint8_t c) {
  if (c >= 0x80 && h->cp1252) {
    char u[4];
    const uint32_t cp = c < 0xA0 ? eh__w1252[c - 0x80] : (c == 0xA0 ? ' ' : c);
    eh__emit(h, u, (uint32_t)eh__put_u8(u, cp));
    return;
  }
  char b = (char)c;
  eh__emit(h, &b, 1);
}

/* ── attributes ── */
/* The value of attribute `name` in the tag text t[0..n) (after the name): into v (cap), 1 if present. */
static int eh__attr(const char* t, uint32_t n, const char* name, char* v, uint32_t cap) {
  uint32_t nl = 0; while (name[nl]) nl++;
  uint32_t i = 0;
  while (i < n && t[i] != ' ' && t[i] != '\t' && t[i] != '\n' && t[i] != '\r' && t[i] != '/') i++;   /* past the tag's name */
  while (i < n) {
    while (i < n && (t[i] == ' ' || t[i] == '\t' || t[i] == '\n' || t[i] == '\r' || t[i] == '/')) i++;
    const uint32_t a0 = i;
    while (i < n && t[i] != '=' && t[i] != ' ' && t[i] != '\t' && t[i] != '\n' && t[i] != '\r' && t[i] != '>' && t[i] != '/') i++;
    const uint32_t a1 = i;
    while (i < n && (t[i] == ' ' || t[i] == '\t' || t[i] == '\n' || t[i] == '\r')) i++;
    uint32_t v0 = i, v1 = i;
    if (i < n && t[i] == '=') {
      i++;
      while (i < n && (t[i] == ' ' || t[i] == '\t' || t[i] == '\n' || t[i] == '\r')) i++;
      if (i < n && (t[i] == '"' || t[i] == '\'')) { const char q = t[i++]; v0 = i; while (i < n && t[i] != q) i++; v1 = i; if (i < n) i++; }
      else { v0 = i; while (i < n && t[i] != ' ' && t[i] != '\t' && t[i] != '\n' && t[i] != '\r' && t[i] != '>') i++; v1 = i; }
    }
    if (a1 - a0 == nl && eh__ieqn(t + a0, name, nl)) {
      /* the value, its entities decoded (an href's &amp;) */
      uint32_t o = 0;
      for (uint32_t k = v0; k < v1 && o + 5 < cap; ) {
        if (t[k] == '&') {
          char nm[12]; uint32_t j = k + 1, q = 0;
          while (j < v1 && q < 11 && t[j] != ';') nm[q++] = t[j++];
          nm[q] = 0;
          char u[4]; int m;
          if (j < v1 && t[j] == ';' && (m = eh_entity(nm, u)) > 0) { for (int z = 0; z < m; z++) v[o++] = u[z]; k = j + 1; continue; }
        }
        v[o++] = t[k++];
      }
      v[o] = 0;
      return 1;
    }
    if (a1 == a0) i++;
  }
  if (cap) v[0] = 0;
  return 0;
}
/* Does a class/id list hold one of the words (each word whole, split at spaces, '-' and '_')? */
static int eh__has_word(const char* s, const char* const* words, int nw) {
  for (uint32_t i = 0; s[i]; ) {
    while (s[i] == ' ' || s[i] == '-' || s[i] == '_') i++;
    const uint32_t w0 = i;
    while (s[i] && s[i] != ' ' && s[i] != '-' && s[i] != '_') i++;
    const uint32_t wl = i - w0;
    for (int k = 0; k < nw && wl; k++) {
      uint32_t kl = 0; while (words[k][kl]) kl++;
      if (kl == wl && eh__ieqn(s + w0, words[k], kl)) return 1;
    }
  }
  return 0;
}
/* ... one of the classes, whole (Wikipedia's "infobox", "mw-editsection": split at spaces only) */
static int eh__has_class(const char* s, const char* const* names, int nn) {
  for (uint32_t i = 0; s[i]; ) {
    while (s[i] == ' ') i++;
    const uint32_t w0 = i;
    while (s[i] && s[i] != ' ') i++;
    const uint32_t wl = i - w0;
    for (int k = 0; k < nn && wl; k++) {
      uint32_t kl = 0; while (names[k][kl]) kl++;
      if (kl == wl && eh__ieqn(s + w0, names[k], kl)) return 1;
    }
  }
  return 0;
}

/* ── elements ── */
static int eh__void(const char* t) {
  static const char* const v[] = { "br", "img", "hr", "meta", "link", "input", "wbr", "source", "area", "col", "embed", "param", "track", "base" };
  for (unsigned i = 0; i < sizeof v / sizeof v[0]; i++) if (eh__eq(t, v[i])) return 1;
  return 0;
}
static uint16_t eh__cur(const eh_t* h) { return h->sp ? h->stack[h->sp - 1] : 0; }
static void eh__push(eh_t* h, const char* name, int16_t bonus) {
  if (h->profile != EH_READER || h->sp >= EH_STACK) return;
  uint16_t id = 0;
  if (h->ncont < EH_CONT_MAX) { id = h->ncont++; h->cont[id].parent = eh__cur(h); h->cont[id].bonus = bonus; h->cont[id].score = 0; }
  else id = eh__cur(h);
  h->stack[h->sp] = id;
  eh__cpy(h->stack_tag[h->sp], sizeof h->stack_tag[0], name, 8);
  h->sp++;
  h->doc->tag = id;
}
static void eh__pop(eh_t* h, const char* name) {
  if (h->profile != EH_READER) return;
  for (int k = (int)h->sp - 1; k >= 0; k--) if (eh__eq(h->stack_tag[k], name)) { h->sp = (uint8_t)k; break; }
  h->doc->tag = eh__cur(h);
}
static void eh__block(eh_t* h, uint8_t kind) {
  eh__flush(h);
  if (h->skip_n || h->in_head || h->stopped) return;
  rt_block(h->doc, kind, (uint8_t)(h->list ? h->list - 1 : 0));
}
static void eh__soft(eh_t* h) {   /* a block ends here (the next text starts a paragraph) */
  eh__flush(h);
  if (h->skip_n || h->in_head || h->stopped) return;
  if (h->doc->open) rt_close(h->doc);
}

static const char* const k_wiki_skip_class[] = {
  "infobox", "navbox", "vertical-navbox", "reflist", "references", "reference", "mw-references-wrap", "mw-editsection",
  "hatnote", "thumb", "metadata", "noprint", "mw-empty-elt", "toc", "shortdescription", "sistersitebox", "side-box",
  "ambox", "mbox-small", "navigation-not-searchable", "mw-cite-backlink", "gallery", "mw-kartographer-container",
  "sidebar", "mw-indicators", "printfooter", "catlinks", "portalbox", "noexcerpt", "box-More_citations_needed",
  "mw-jump-link", "mw-heading-editsection", "rt-commentedText", "plainlinks", "authority-control", "succession-box" };
static const char* const k_ws_skip_class[] = {
  "ws-noexport", "noprint", "pagenum", "wst-header", "licenseContainer", "licensetpl", "mw-editsection", "reference",
  "mw-empty-elt", "catlinks", "printfooter", "wst-pagebreak", "mw-file-element", "ambox", "navbox", "metadata" };
static const char* const k_wiki_end[] = { "References", "Notes", "External links", "See also", "Further reading",
  "Sources", "Bibliography", "Citations", "Footnotes", "Notes and references", "References and notes" };
static const char* const k_reader_skip_tag[] = { "nav", "header", "footer", "aside", "form", "button", "select",
  "iframe", "dialog", "figure", "menu", "label", "textarea", "object", "video", "audio", "canvas", "picture" };
static const char* const k_reader_skip_word[] = { "nav", "navbar", "navigation", "menu", "footer", "sidebar",
  "comments", "comment", "share", "sharing", "social", "related", "promo", "newsletter", "subscribe", "subscription",
  "ad", "ads", "advert", "advertisement", "sponsored", "cookie", "cookies", "consent", "breadcrumb", "breadcrumbs",
  "popup", "modal", "masthead", "banner", "byline-share", "recommended", "trending", "outbrain", "taboola", "paywall",
  "skip", "hidden", "visually", "sr" };
static const char* const k_reader_good_word[] = { "article", "content", "story", "post", "entry", "body", "text", "main", "prose" };

static void eh__skip(eh_t* h, const char* name) { eh__flush(h); eh__cpy(h->skip_tag, sizeof h->skip_tag, name, 12); h->skip_n = 1; }

/* ── EH_HN: a Hacker News thread ── */
static void eh__hn_part(rt_doc_t* d, const char* s, int* k) {
  uint32_t l = 0; while (s[l]) l++;
  while (l && s[l - 1] == ' ') l--;
  if (!l) return;
  if ((*k)++) rt_put(d, " \xC2\xB7 ", 4);
  rt_put(d, s, l);
}
/* The story's line, once: its points, who posted it, when, how many comments -- what of them the page had. */
static void eh__hn_story(eh_t* h) {
  if (h->hn_story == 2) return;
  h->hn_story = 2; h->hn_cap = 0;
  if (h->hn_score[0] || h->hn_user[0] || h->hn_age[0] || h->hn_ncom[0]) {
    int k = 0;
    rt_block(h->doc, RT_NOTE, 0);
    eh__hn_part(h->doc, h->hn_score, &k); eh__hn_part(h->doc, h->hn_user, &k); eh__hn_part(h->doc, h->hn_age, &k); eh__hn_part(h->doc, h->hn_ncom, &k);
    rt_close(h->doc);
  }
  h->hn_user[0] = h->hn_age[0] = 0;
}
/* 1: the tag is dealt with here; 0: as any page's (a link, italics, a line break in a comment's text). */
static int eh__hn_open(eh_t* h, const char* name, const char* t, uint32_t n, int self_close) {
  char v[320];
  rt_doc_t* d = h->doc;
  if (h->hn_keep) {
    const uint8_t kind = h->hn_keep == 2 ? RT_P : RT_CB;
    if (eh__eq(name, "p")) { eh__flush(h); rt_block(d, kind, h->hn_depth); return 1; }
    if (eh__eq(name, "pre")) { eh__flush(h); rt_block(d, RT_PRE, 0); return 1; }
    if (eh__eq(name, "div")) { eh__flush(h); if (!self_close && h->hn_div < 250) h->hn_div++; rt_block(d, kind, h->hn_depth); return 1; }
    return !(eh__eq(name, "a") || eh__eq(name, "i") || eh__eq(name, "em") || eh__eq(name, "b") || eh__eq(name, "strong") || eh__eq(name, "cite") || eh__eq(name, "br"));
  }
  const int hc = eh__attr(t, n, "class", v, sizeof v);
  if (eh__eq(name, "tr")) {
    if (hc && eh__has_class(v, (const char* const[]){ "comtr" }, 1)) { eh__flush(h); eh__hn_story(h); h->hn_user[0] = h->hn_age[0] = 0; h->hn_depth = 0; h->hn_cap = 0; }
  } else if (eh__eq(name, "td")) {
    if (hc && eh__has_class(v, (const char* const[]){ "ind" }, 1) && eh__attr(t, n, "indent", v, sizeof v)) {
      uint32_t x = 0; for (const char* q = v; *q >= '0' && *q <= '9' && x < 100; q++) x = x * 10u + (uint32_t)(*q - '0');
      h->hn_depth = (uint8_t)(x > 8 ? 8 : x);
    }
  } else if (eh__eq(name, "span")) {
    eh__flush(h);
    if (hc && eh__has_class(v, (const char* const[]){ "age" }, 1)) { h->hn_cap = 2; h->hn_age[0] = 0; }
    else if (hc && eh__has_class(v, (const char* const[]){ "score" }, 1)) { h->hn_cap = 3; h->hn_score[0] = 0; }
    else if (hc && eh__has_class(v, (const char* const[]){ "subline" }, 1) && !h->hn_story) h->hn_story = 1;
  } else if (eh__eq(name, "a")) {
    eh__flush(h);
    const int more = hc && eh__has_class(v, (const char* const[]){ "morelink" }, 1);
    if (eh__attr(t, n, "href", v, sizeof v)) {
      if (more) eh__cpy(h->hn_more, sizeof h->hn_more, v, sizeof h->hn_more);
      else if (eh__ieqn(v, "user?id=", 8)) { if (!h->hn_user[0] && h->hn_cap != 2) h->hn_cap = 1; }
      else if (h->hn_story == 1 && h->hn_cap != 2 && eh__ieqn(v, "item?id=", 8)) { h->hn_cap = 4; h->hn_ncom[0] = 0; }
    }
  } else if (eh__eq(name, "table")) {
    if (hc && eh__has_class(v, (const char* const[]){ "comment-tree" }, 1)) { eh__flush(h); eh__hn_story(h); }
  } else if (eh__eq(name, "div") && hc && !self_close) {
    if (eh__has_class(v, (const char* const[]){ "toptext" }, 1)) {   /* the story's own text (an "Ask HN"'s) */
      eh__flush(h); eh__hn_story(h);
      h->hn_keep = 2; h->hn_div = 1; h->hn_depth = 0; h->flags = 0; rt_flags(d, 0);
      rt_block(d, RT_P, 0);
    } else if (eh__has_class(v, (const char* const[]){ "commtext" }, 1)) {   /* a comment: its head, then its text */
      eh__flush(h); eh__hn_story(h);
      h->hn_cap = 0;
      int k = 0;
      rt_block(d, RT_CH, h->hn_depth);
      eh__hn_part(d, h->hn_user[0] ? h->hn_user : "[deleted]", &k); eh__hn_part(d, h->hn_age, &k);
      h->hn_keep = 1; h->hn_div = 1; h->flags = 0; rt_flags(d, 0);
      rt_block(d, RT_CB, h->hn_depth);
      if (h->hn_comments < 0xFFFF) h->hn_comments++;
    }
  }
  return 1;
}
static int eh__hn_close(eh_t* h, const char* name) {
  if (h->hn_keep) {
    if (eh__eq(name, "div")) {
      eh__flush(h);
      if (h->hn_div) h->hn_div--;
      if (!h->hn_div) { rt_close(h->doc); h->doc->link = 0; h->hn_keep = 0; h->in_a = 0; h->flags = 0; rt_flags(h->doc, 0); }
      return 1;
    }
    if (eh__eq(name, "pre")) { eh__flush(h); rt_block(h->doc, h->hn_keep == 2 ? RT_P : RT_CB, h->hn_depth); return 1; }
    return !(eh__eq(name, "a") || eh__eq(name, "i") || eh__eq(name, "em") || eh__eq(name, "b") || eh__eq(name, "strong") || eh__eq(name, "cite"));
  }
  if (eh__eq(name, "a")) { if (h->hn_cap == 1 || h->hn_cap == 4) { eh__flush(h); h->hn_cap = 0; } }
  else if (eh__eq(name, "span")) { if (h->hn_cap == 2 || h->hn_cap == 3) { eh__flush(h); h->hn_cap = 0; } }
  return 1;
}

static void eh__open(eh_t* h, const char* name, const char* t, uint32_t n, int self_close) {
  char v[320];
  if (h->skip_n) { if (eh__eq(name, h->skip_tag) && !self_close) h->skip_n++; return; }
  if (eh__eq(name, "script") || eh__eq(name, "style")) {
    eh__flush(h);
    h->ld = 0;
    if (eh__eq(name, "script") && eh__attr(t, n, "type", v, sizeof v) && eh__ieqn(v, "application/ld+json", 19)) h->ld = 1;
    if (!self_close) { h->st = 3; h->raw_k = 0; eh__cpy(h->raw, sizeof h->raw, eh__eq(name, "script") ? "</script" : "</style", 12); h->raw_n = (uint8_t)(eh__eq(name, "script") ? 8 : 7); }
    return;
  }
  if (eh__eq(name, "noscript") || eh__eq(name, "template") || eh__eq(name, "svg") || eh__eq(name, "math")) { if (!self_close) eh__skip(h, name); return; }
  if (eh__eq(name, "head")) { h->in_head = 1; return; }
  if (eh__eq(name, "body")) { h->in_head = 0; eh__push(h, "body", 0); return; }
  if (eh__eq(name, "title")) { if (h->in_head || !h->title[0]) { eh__flush(h); h->title[0] = 0; h->in_title = 1; } return; }
  if (eh__eq(name, "meta")) {
    char k[64];
    if (eh__attr(t, n, "charset", v, sizeof v)) {
      if (!h->charset[0]) { eh__cpy(h->charset, sizeof h->charset, v, 16); h->cp1252 = eh__ieqn(v, "windows-1252", 12) || eh__ieqn(v, "iso-8859-1", 10) || eh__ieqn(v, "latin1", 6); }
    } else if (eh__attr(t, n, "http-equiv", k, sizeof k) && eh__ieqn(k, "content-type", 12) && eh__attr(t, n, "content", v, sizeof v)) {
      for (uint32_t i = 0; v[i]; i++) if (eh__ieqn(v + i, "charset=", 8) && !h->charset[0]) {
        eh__cpy(h->charset, sizeof h->charset, v + i + 8, 16);
        h->cp1252 = eh__ieqn(h->charset, "windows-1252", 12) || eh__ieqn(h->charset, "iso-8859-1", 10);
        break;
      }
    } else if ((eh__attr(t, n, "property", k, sizeof k) || eh__attr(t, n, "name", k, sizeof k)) && eh__attr(t, n, "content", v, sizeof v)) {
      if (eh__eq(k, "og:description") || (eh__eq(k, "description") && !h->desc[0])) eh__cpy(h->desc, sizeof h->desc, v, sizeof h->desc);
      else if (eh__eq(k, "og:title") && !h->title[0]) eh__cpy(h->title, sizeof h->title, v, sizeof h->title);
      else if (eh__eq(k, "og:image") && !h->image[0]) eh__cpy(h->image, sizeof h->image, v, sizeof h->image);
      else if (eh__eq(k, "article:published_time") && !h->date[0]) eh__cpy(h->date, sizeof h->date, v, sizeof h->date);
    }
    return;
  }
  if (h->in_head || h->stopped) return;
  if (h->profile == EH_HN && eh__hn_open(h, name, t, n, self_close)) return;
  /* left out by profile */
  if (h->profile == EH_WS) {
    if (eh__eq(name, "figure") || eh__eq(name, "sup")) { if (!self_close) eh__skip(h, name); return; }   /* (a sup: a footnote's mark) */
    if (eh__attr(t, n, "class", v, sizeof v) && eh__has_class(v, k_ws_skip_class, (int)(sizeof k_ws_skip_class / sizeof k_ws_skip_class[0]))) { if (!self_close && !eh__void(name)) eh__skip(h, name); return; }
  } else if (h->profile == EH_WIKI) {
    if (eh__eq(name, "table") || eh__eq(name, "figure") ||
        (eh__eq(name, "sup") && eh__attr(t, n, "class", v, sizeof v) && eh__has_class(v, (const char* const[]){ "reference", "noprint" }, 2))) { if (!self_close) eh__skip(h, name); return; }
    if (eh__attr(t, n, "class", v, sizeof v) && eh__has_class(v, k_wiki_skip_class, (int)(sizeof k_wiki_skip_class / sizeof k_wiki_skip_class[0]))) { if (!self_close && !eh__void(name)) eh__skip(h, name); return; }
    if (eh__attr(t, n, "role", v, sizeof v) && (eh__eq(v, "note") || eh__eq(v, "navigation"))) { if (!self_close && !eh__void(name)) eh__skip(h, name); return; }
  } else if (h->profile == EH_READER) {
    for (unsigned i = 0; i < sizeof k_reader_skip_tag / sizeof k_reader_skip_tag[0]; i++) if (eh__eq(name, k_reader_skip_tag[i])) { if (!self_close) eh__skip(h, name); return; }
    char cls[200], id[100];
    const int hc = eh__attr(t, n, "class", cls, sizeof cls), hi = eh__attr(t, n, "id", id, sizeof id);
    const int nw = (int)(sizeof k_reader_skip_word / sizeof k_reader_skip_word[0]);
    if (!eh__void(name) && !self_close && !eh__eq(name, "html") && !eh__eq(name, "article") && !eh__eq(name, "main") &&
        ((hc && eh__has_word(cls, k_reader_skip_word, nw)) || (hi && eh__has_word(id, k_reader_skip_word, nw)) ||
         (eh__attr(t, n, "hidden", v, sizeof v)) || (eh__attr(t, n, "aria-hidden", v, sizeof v) && eh__eq(v, "true")) ||
         (eh__attr(t, n, "role", v, sizeof v) && (eh__eq(v, "navigation") || eh__eq(v, "banner") || eh__eq(v, "complementary") || eh__eq(v, "contentinfo"))))) {
      eh__skip(h, name); return;
    }
    if (eh__eq(name, "article") || eh__eq(name, "main") || eh__eq(name, "section") || eh__eq(name, "div") || eh__eq(name, "td")) {
      eh__soft(h);
      const int ng = (int)(sizeof k_reader_good_word / sizeof k_reader_good_word[0]);
      int16_t bonus = eh__eq(name, "article") ? 50 : eh__eq(name, "main") ? 25 : 0;
      if ((hc && eh__has_word(cls, k_reader_good_word, ng)) || (hi && eh__has_word(id, k_reader_good_word, ng))) bonus = (int16_t)(bonus + 25);
      if (!self_close) eh__push(h, name, bonus);
      return;
    }
  } else {
    if (eh__eq(name, "img") || eh__eq(name, "iframe") || eh__eq(name, "object")) return;
  }
  /* structure */
  if (eh__eq(name, "p")) { eh__block(h, RT_P); return; }
  if (eh__eq(name, "dt") || eh__eq(name, "dd")) {
    eh__block(h, name[1] == 't' ? RT_DT : RT_DD);
    if (h->profile == EH_WIKI && name[1] == 't' && eh__attr(t, n, "id", v, sizeof v)) { uint32_t l = 0; while (v[l]) l++; rt_anchor(h->doc, v, l); }
    return;
  }
  if (name[0] == 'h' && name[1] >= '1' && name[1] <= '6' && !name[2]) {
    const uint8_t k = name[1] <= '2' ? RT_H2 : name[1] == '3' ? RT_H3 : RT_H4;
    eh__block(h, k);
    h->head_kind = k; h->head_blk = h->doc->bn;
    if (h->profile == EH_WIKI && eh__attr(t, n, "id", v, sizeof v)) { uint32_t l = 0; while (v[l]) l++; rt_anchor(h->doc, v, l); }
    return;
  }
  if (eh__eq(name, "ul") || eh__eq(name, "ol") || eh__eq(name, "dl")) { eh__soft(h); if (h->list < 6) h->list++; return; }
  if (eh__eq(name, "li")) { eh__block(h, RT_LI); return; }
  if (eh__eq(name, "blockquote")) { eh__block(h, RT_QUOTE); return; }
  if (eh__eq(name, "pre")) { eh__block(h, RT_PRE); return; }
  if (eh__eq(name, "figcaption")) { eh__block(h, RT_NOTE); return; }
  if (eh__eq(name, "br")) { eh__flush(h); if (!h->skip_n && !h->in_head && !h->stopped) rt_br(h->doc); return; }
  if (eh__eq(name, "div") || eh__eq(name, "section") || eh__eq(name, "article") || eh__eq(name, "main") || eh__eq(name, "tr") ||
      eh__eq(name, "table") || eh__eq(name, "hr") || eh__eq(name, "center")) { eh__soft(h); return; }
  if (eh__eq(name, "td") || eh__eq(name, "th")) { eh__emit(h, " ", 1); return; }
  if (eh__eq(name, "b") || eh__eq(name, "strong")) { eh__flush(h); h->flags |= RT_F_B; rt_flags(h->doc, h->flags); return; }
  if (eh__eq(name, "i") || eh__eq(name, "em") || eh__eq(name, "cite")) { eh__flush(h); h->flags |= RT_F_I; rt_flags(h->doc, h->flags); return; }
  if (eh__eq(name, "a")) {
    eh__flush(h);
    h->in_a = 1;
    if (!eh__attr(t, n, "href", v, sizeof v) || !v[0]) return;
    /* a place in the page: kept in an article (a glossary's "see ..." to another of its entries), not its notes' */
    if (v[0] == '#' && (h->profile != EH_WIKI || !v[1] || eh__ieqn(v, "#cite_", 6))) return;
    if (h->profile == EH_WIKI || h->profile == EH_WS) {
      char c[120];
      if (eh__attr(t, n, "class", c, sizeof c) && eh__has_class(c, (const char* const[]){ "new", "mw-selflink" }, 2)) return;
      if (v[0] == '.' && v[1] == '/') { char w[330] = "/wiki/"; eh__cpy(w + 6, sizeof w - 6, v + 2, sizeof w - 6); eh__cpy(v, sizeof v, w, sizeof v); }   /* (Parsoid's ./Title) */
      if (h->profile == EH_WS) {   /* only a work's page is a link here: another site's, or one of the site's own (Talk:, Special:, Author: ..: a
                                    * colon before the title's first '/') stays text */
        if (!eh__ieqn(v, "/wiki/", 6)) return;
        for (const char* q = v + 6; *q && *q != '/'; q++) if (*q == ':' || (q[0] == '%' && q[1] == '3' && (q[2] == 'A' || q[2] == 'a'))) return;
      }
    }
    if (eh__ieqn(v, "javascript:", 11) || eh__ieqn(v, "mailto:", 7)) return;
    uint32_t l = 0; while (v[l]) l++;
    rt_link(h->doc, v, l);
    return;
  }
}
static void eh__close(eh_t* h, const char* name) {
  if (h->skip_n) {
    if (eh__eq(name, h->skip_tag) && !--h->skip_n) h->skip_tag[0] = 0;
    return;
  }
  if (eh__eq(name, "head")) { eh__flush(h); h->in_head = 0; return; }
  if (eh__eq(name, "title")) { eh__flush(h); h->in_title = 0; return; }
  if (h->in_head || h->stopped) return;
  if (h->profile == EH_HN && eh__hn_close(h, name)) return;
  if (eh__eq(name, "a")) { eh__flush(h); h->in_a = 0; rt_link_end(h->doc); return; }
  if (eh__eq(name, "b") || eh__eq(name, "strong")) { eh__flush(h); h->flags &= (uint8_t)~RT_F_B; rt_flags(h->doc, h->flags); return; }
  if (eh__eq(name, "i") || eh__eq(name, "em") || eh__eq(name, "cite")) { eh__flush(h); h->flags &= (uint8_t)~RT_F_I; rt_flags(h->doc, h->flags); return; }
  if (eh__eq(name, "ul") || eh__eq(name, "ol") || eh__eq(name, "dl")) { eh__soft(h); if (h->list) h->list--; return; }
  if (name[0] == 'h' && name[1] >= '1' && name[1] <= '6' && !name[2]) {
    eh__flush(h);
    rt_doc_t* d = h->doc;
    if (h->profile == EH_WIKI && h->head_kind == RT_H2 && d->open && d->bn == h->head_blk) {
      const rt_blk_t* b = &d->blk[d->bn];
      const uint32_t len = d->tn - b->off;
      for (unsigned k = 0; k < sizeof k_wiki_end / sizeof k_wiki_end[0]; k++) {
        uint32_t kl = 0; while (k_wiki_end[k][kl]) kl++;
        if (len == kl && eh__ieqn(d->text + b->off, k_wiki_end[k], kl)) { d->tn = b->off; d->rn = b->run0; d->open = 0; h->stopped = 1; return; }
      }
    }
    h->head_kind = 0;
    eh__soft(h);
    return;
  }
  if (eh__eq(name, "p") || eh__eq(name, "li") || eh__eq(name, "blockquote") || eh__eq(name, "pre") || eh__eq(name, "dd") ||
      eh__eq(name, "dt") || eh__eq(name, "figcaption") || eh__eq(name, "tr") || eh__eq(name, "table") || eh__eq(name, "center")) { eh__soft(h); return; }
  if (eh__eq(name, "div") || eh__eq(name, "section") || eh__eq(name, "article") || eh__eq(name, "main") || eh__eq(name, "td") || eh__eq(name, "body")) {
    eh__soft(h);
    eh__pop(h, name);
  }
}
/* A whole tag in h->tag: its name, opened or closed. */
static void eh__tag(eh_t* h) {
  const char* t = h->tag;
  uint32_t n = h->tn, i = 0;
  int closing = 0;
  if (n && t[0] == '/') { closing = 1; i = 1; }
  char name[12]; uint32_t k = 0;
  while (i < n && k < 11 && ((t[i] >= 'a' && t[i] <= 'z') || (t[i] >= 'A' && t[i] <= 'Z') || (t[i] >= '0' && t[i] <= '9') || t[i] == '-' || t[i] == ':')) name[k++] = eh__low(t[i++]);
  name[k] = 0;
  if (!k) return;
  const int self_close = n && t[n - 1] == '/';
  if (closing) eh__close(h, name);
  else { eh__open(h, name, t + (closing ? 1 : 0), n, self_close || eh__void(name)); }
}

/* ── the stream ── */
static void eh_begin(eh_t* h, rt_doc_t* doc, uint8_t profile) {
  char cs[16]; eh__cpy(cs, sizeof cs, h->charset, 16);   /* (said before: kept) */
  char* ld = h->ldbuf; const uint32_t ldc = h->ld_cap;
  __builtin_memset(h, 0, sizeof *h);
  h->ldbuf = ld; h->ld_cap = ldc;
  eh__cpy(h->charset, sizeof h->charset, cs, 16);
  h->cp1252 = eh__ieqn(cs, "windows-1252", 12) || eh__ieqn(cs, "iso-8859-1", 10) || eh__ieqn(cs, "latin1", 6);
  h->doc = doc; h->profile = profile;
  h->ncont = 1; h->cont[0].parent = 0; h->cont[0].bonus = 0; h->cont[0].score = 0;   /* 0: the page */
  doc->tag = 0;
}
/* JSON-LD kept for eh_reader_pick: the caller's buffer (before eh_begin; kept across it). */
static inline void eh_keep_ld(eh_t* h, char* buf, uint32_t cap) { h->ldbuf = buf; h->ld_cap = cap; h->ld_n = 0; }

static void eh_feed(eh_t* h, const uint8_t* p, uint32_t n) {
  for (uint32_t i = 0; i < n; i++) {
    const uint8_t c = p[i];
    switch (h->st) {
      case 0:   /* text */
        if (c == '<') { eh__flush(h); h->st = 1; h->tn = 0; continue; }
        if (c == '&') { h->st = 4; h->en = 0; continue; }
        eh__text_byte(h, c);
        continue;
      case 1:   /* a tag */
        if (h->tn == 0 && c == '!') { h->st = 5; h->tn = 0; continue; }
        if (h->tn == 0 && (c == '?')) { h->st = 6; continue; }
        if (c == '>') { h->st = 0; eh__tag(h); continue; }
        if (h->tn < EH_TAG_MAX - 1) h->tag[h->tn++] = (char)c;
        continue;
      case 3: { /* inside script / style: until its end tag */
        if (h->raw_k < h->raw_n && eh__low((char)c) == h->raw[h->raw_k]) {
          h->raw_k++;
          continue;
        }
        if (h->raw_k == h->raw_n && (c == '>' || c == ' ' || c == '\t' || c == '\n')) {
          if (c == '>') { h->st = 0; h->ld = 0; if (h->ldbuf && h->ld_n < h->ld_cap) h->ldbuf[h->ld_n++] = '\n'; }
          else h->st = 7;   /* (to its '>') */
          continue;
        }
        if (h->ld && h->ldbuf) for (uint8_t k = 0; k < h->raw_k && h->ld_n < h->ld_cap; k++) h->ldbuf[h->ld_n++] = h->raw[k];
        h->raw_k = 0;
        if (eh__low((char)c) == h->raw[0]) { h->raw_k = 1; continue; }
        if (h->ld && h->ldbuf && h->ld_n < h->ld_cap) h->ldbuf[h->ld_n++] = (char)c;
        continue;
      }
      case 7: if (c == '>') { h->st = 0; h->ld = 0; } continue;
      case 4: { /* an entity */
        if (c == ';' || h->en >= 10 || !((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '#')) {
          h->ent[h->en] = 0;
          char u[4];
          const int m = c == ';' ? eh_entity(h->ent, u) : -1;
          h->st = 0;
          if (m > 0) eh__emit(h, u, (uint32_t)m);
          else if (m < 0) { eh__emit(h, "&", 1); eh__emit(h, h->ent, h->en); if (c != ';') { i--; } else eh__emit(h, ";", 1); }
          continue;
        }
        h->ent[h->en++] = (char)c;
        continue;
      }
      case 5:   /* <! : a comment (<!--), else a doctype or the like, to its '>' */
        if (h->tn == 0 && c == '-') { h->tn = 1; continue; }
        if (h->tn == 1 && c == '-') { h->st = 8; h->tn = 0; continue; }
        h->st = c == '>' ? 0 : 6;
        continue;
      case 6: if (c == '>') h->st = 0; continue;   /* <!DOCTYPE ...>, <? ... > */
      case 8:   /* a comment: until --> */
        if (c == '-') { if (h->tn < 2) h->tn++; continue; }
        if (c == '>' && h->tn >= 2) { h->st = 0; continue; }
        h->tn = 0;
        continue;
      default: h->st = 0; continue;
    }
  }
}
static void eh_end(eh_t* h) {
  if (h->st == 4) { h->ent[h->en] = 0; eh__emit(h, "&", 1); eh__emit(h, h->ent, h->en); h->st = 0; }
  eh__flush(h);
  rt_end(h->doc);
}

/* ── EH_READER: the article ── */
/* A JSON string's value at q (its opening quote) decoded into the doc as paragraphs (its \n's): 1 if it was text. */
static uint32_t eh__json_text(rt_doc_t* d, const char* q, const char* e) {
  if (q >= e || *q != '"') return 0;
  uint32_t n = 0;
  rt_block(d, RT_P, 0);
  for (q++; q < e && *q != '"'; q++) {
    char u[4]; int m = 0;
    if (*q == '\\' && q + 1 < e) {
      q++;
      switch (*q) {
        case 'n': rt_block(d, RT_P, 0); continue;
        case 'r': continue;
        case 't': u[0] = ' '; m = 1; break;
        case 'u': {
          uint32_t cp = 0;
          for (int k = 0; k < 4 && q + 1 < e; k++) { const char c = eh__low(*++q); cp = cp * 16u + (uint32_t)(c >= 'a' ? c - 'a' + 10 : c - '0'); }
          if (cp >= 0xD800 && cp < 0xDC00 && q + 6 < e && q[1] == '\\' && q[2] == 'u') {
            uint32_t lo = 0; q += 2;
            for (int k = 0; k < 4; k++) { const char c = eh__low(*++q); lo = lo * 16u + (uint32_t)(c >= 'a' ? c - 'a' + 10 : c - '0'); }
            cp = 0x10000u + ((cp - 0xD800u) << 10) + (lo - 0xDC00u);
          }
          m = eh__put_u8(u, cp);
          break;
        }
        default: u[0] = *q; m = 1; break;
      }
    } else { u[0] = *q; m = 1; }
    rt_put(d, u, (uint32_t)m);
    n += (uint32_t)m;
  }
  rt_end(d);
  return n;
}
/* The article into out: JSON-LD's articleBody where the page has one long enough, else the blocks of the container
 * with the most paragraph text. The bytes of text kept (0: none found: the caller shows eh.desc). */
static uint32_t eh_reader_pick(eh_t* h, rt_doc_t* out) {
  const rt_doc_t* d = h->doc;
  rt_clear(out);
  /* JSON-LD */
  if (h->ldbuf && h->ld_n > 20) {
    const char* s = h->ldbuf; const char* e = s + h->ld_n;
    for (const char* q = s; q + 14 < e; q++) {
      if (q[0] != '"' || !eh__ieqn(q, "\"articleBody\"", 13)) continue;
      const char* v = q + 13;
      while (v < e && (*v == ' ' || *v == ':' || *v == '\n' || *v == '\t' || *v == '\r')) v++;
      if (v < e && *v == '"') {
        const uint32_t got = eh__json_text(out, v, e);
        if (got >= 300) return got;
        rt_clear(out);
      }
    }
  }
  /* the scores */
  for (uint16_t i = 0; i < h->ncont; i++) h->cont[i].score = 0;
  for (uint32_t b = 0; b < d->bn; b++) {
    const rt_blk_t* k = &d->blk[b];
    if (k->kind == RT_H2 || k->kind == RT_H3 || k->kind == RT_H4 || k->len < 25) continue;
    uint32_t linked = 0;
    for (uint16_t r = 0; r < k->nrun; r++) if (d->run[k->run0 + r].link) linked += d->run[k->run0 + r].len;
    if (linked * 2 > k->len) continue;
    int32_t s = (int32_t)(k->len - linked) + (k->kind == RT_P ? 20 : 0);
    uint16_t c = (uint16_t)(k->tag < h->ncont ? k->tag : 0);
    for (int up = 0; up < 3; up++) {
      h->cont[c].score += up == 0 ? s : up == 1 ? s / 2 : s / 4;
      if (!c) break;
      c = h->cont[c].parent;
    }
  }
  uint16_t best = 0; int32_t bs = -1;
  for (uint16_t i = 0; i < h->ncont; i++) {
    const int32_t s = h->cont[i].score + h->cont[i].score * h->cont[i].bonus / 100;
    if (s > bs) { bs = s; best = i; }
  }
  /* the blocks inside it, copied */
  uint32_t kept = 0;
  for (uint32_t b = 0; b < d->bn && !out->full; b++) {
    const rt_blk_t* k = &d->blk[b];
    uint16_t c = (uint16_t)(k->tag < h->ncont ? k->tag : 0);
    int in = 0;
    for (int up = 0; up < EH_STACK; up++) { if (c == best) { in = 1; break; } if (!c) break; c = h->cont[c].parent; }
    if (!in) continue;
    rt_block(out, k->kind, k->depth);
    for (uint16_t r = 0; r < k->nrun; r++) {
      const rt_run_t* run = &d->run[k->run0 + r];
      if (run->link) { const char* hr = rt_href(d, run->link); uint32_t l = 0; while (hr[l]) l++; rt_link(out, hr, l); }
      rt_flags(out, run->flags);
      rt_put(out, d->text + run->off, run->len);
      rt_link_end(out); rt_flags(out, 0);
    }
    rt_close(out);
    kept += k->len;
  }
  return kept;
}

#endif /* VK_HTML_H */
