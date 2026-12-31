/* vk_wrap.h -- a text cut into the lines a width holds (a note's editor: guests/kit/vk_textarea.h), with no library:
 * paragraphs end at '\n'; a line breaks after the last space that fits, a word longer than the line where it must
 * (at a character); the text's widths come from the caller (the shell's font through a syscall, a fixed width in a
 * host test). After an edit the lines are cut again from the line it touched, and no further than where the old
 * breaks line up again (shifted by what the edit added or took).
 *
 *   vk_wrap_t w = { starts, cap };            // starts: the byte each line begins at
 *   vk_wrap_all(&w, text, len, width, measure, ud);
 *   vk_wrap_edit(&w, text, len, width, measure, ud, at, removed, added);
 *
 * No libc: the same code runs in an app and in its host test (tests/essentials/ess_wrap_test.c). */
#ifndef VK_WRAP_H
#define VK_WRAP_H

/* vk_wrap_edit keeps the old breaks after an edit aside: as many as the caller's line table holds are all there can
 * be (#define VK_WRAP_TAIL before this header; more breaks than it holds: the text is cut again whole). */
#ifndef VK_WRAP_TAIL
#define VK_WRAP_TAIL 4096
#endif

#include <stdint.h>

typedef int16_t (*vk_measure_fn)(const char* s, uint32_t len, void* ud);
typedef struct {
  uint32_t* start;     /* line i begins at start[i]; the text's lines: n (at least one, the empty text's) */
  uint32_t  cap, n;
  uint8_t   full;      /* more lines than cap: the last ones not kept (the text shown is cut there) */
} vk_wrap_t;

static inline uint32_t vk__u8_next(const char* s, uint32_t i, uint32_t len) {
  if (i >= len) return len;
  i++;
  while (i < len && ((uint8_t)s[i] & 0xC0u) == 0x80u) i++;
  return i;
}
/* Where the line that begins at `s` ends (the next one's start): a paragraph's end ('\n', taken with the line), the
 * last space that fits (taken with the line), else as many characters as fit (one at least). */
static uint32_t vk_wrap_line(const char* t, uint32_t len, uint32_t s, int16_t width, vk_measure_fn measure, void* ud) {
  uint32_t para = s;
  while (para < len && t[para] != '\n') para++;
  /* the whole paragraph's rest fits: the line is all of it */
  if (measure(t + s, para - s, ud) <= width) return para < len ? para + 1u : para;
  /* else word by word: the last space after which the line still fits */
  uint32_t last_space = 0, i = s;
  int any = 0;
  while (i < para) {
    uint32_t e = i;
    while (e < para && t[e] != ' ') e++;   /* the word [i, e) */
    if (measure(t + s, e - s, ud) > width) break;
    any = 1;
    last_space = e < para ? e + 1u : e;
    i = e < para ? e + 1u : e;
  }
  if (any && last_space > s) return last_space;
  /* a word longer than the line: as many characters as fit, one at least */
  uint32_t lo = vk__u8_next(t, s, len), best = lo;
  uint32_t c = lo;
  while (c < para) {
    const uint32_t nx = vk__u8_next(t, c, para);
    if (measure(t + s, nx - s, ud) > width) break;
    best = nx; c = nx;
  }
  return best;
}
/* All of it cut into lines. */
static void vk_wrap_all(vk_wrap_t* w, const char* t, uint32_t len, int16_t width, vk_measure_fn measure, void* ud) {
  w->n = 0; w->full = 0;
  uint32_t s = 0;
  for (;;) {
    if (w->n >= w->cap) { w->full = 1; return; }
    w->start[w->n++] = s;
    if (s >= len) return;
    const uint32_t e = vk_wrap_line(t, len, s, width, measure, ud);
    if (e >= len && !(e > 0 && t[e - 1] == '\n')) return;   /* (the last line; a '\n' at the end begins an empty one) */
    s = e;
  }
}
/* The line the byte `at` is on. */
static uint32_t vk_wrap_line_of(const vk_wrap_t* w, uint32_t at) {
  uint32_t lo = 0, hi = w->n;
  while (hi - lo > 1u) { const uint32_t m = (lo + hi) / 2u; if (w->start[m] <= at) lo = m; else hi = m; }
  return lo;
}
/* After an edit at byte `at` (`removed` bytes went, `added` came): the lines cut again from the one before the edit's
 * (a word may now fit on it), until a new break falls where an old one did, moved by the edit. */
static void vk_wrap_edit(vk_wrap_t* w, const char* t, uint32_t len, int16_t width, vk_measure_fn measure, void* ud,
                          uint32_t at, uint32_t removed, uint32_t added) {
  if (!w->n || w->full) { vk_wrap_all(w, t, len, width, measure, ud); return; }
  const uint32_t old_n = w->n;
  uint32_t li = vk_wrap_line_of(w, at);
  if (li) li--;
  const int64_t delta = (int64_t)added - (int64_t)removed;
  /* the old breaks after the edit, moved by it: where the new cutting may stop */
  static uint32_t tail[VK_WRAP_TAIL];
  uint32_t ntail = 0, first_tail = old_n;
  for (uint32_t k = li + 1u; k < old_n; k++) if (w->start[k] >= at + removed) { first_tail = k; break; }
  for (uint32_t k = first_tail; k < old_n && ntail < sizeof tail / sizeof tail[0]; k++) tail[ntail++] = (uint32_t)((int64_t)w->start[k] + delta);
  if (first_tail < old_n && ntail < old_n - first_tail) { vk_wrap_all(w, t, len, width, measure, ud); return; }   /* (too many to keep aside) */
  uint32_t n = li, s = w->start[li], ti = 0;
  for (;;) {
    if (n >= w->cap) { w->full = 1; w->n = n; return; }
    w->start[n++] = s;
    if (s >= len) break;
    /* a break where an old one (moved) is, past the edit: the rest is as it was */
    if (s >= at + added) {
      while (ti < ntail && tail[ti] < s) ti++;
      if (ti < ntail && tail[ti] == s) {
        for (uint32_t k = ti + 1u; k < ntail; k++) { if (n >= w->cap) { w->full = 1; break; } w->start[n++] = tail[k]; }
        w->n = n;
        return;
      }
    }
    const uint32_t e = vk_wrap_line(t, len, s, width, measure, ud);
    if (e >= len && !(e > 0 && t[e - 1] == '\n')) break;
    s = e;
  }
  w->n = n;
}

#endif
