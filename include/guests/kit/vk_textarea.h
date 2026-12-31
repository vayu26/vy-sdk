/* vk_textarea.h -- a text of many lines to read and type in (a note), over the vyr toolkit and the shell's font:
 * paragraphs cut into the lines the area's width holds (vk_wrap.h, again from the line an edit touched), the lines
 * in a recycler (a long text costs its lines in view, not all of them), a caret placed by a tap, moved by the arrow
 * keys (up and down keep their column), the keyboard's text typed at it, Enter a new paragraph, Backspace; the view
 * kept on the caret. vk_app.h before it.
 *
 *   static vk_ta_t ta;                                  // static: its address is the recycler's and the keys'
 *   vk_ta_init(&ta, parent, buf, cap, 15);              // buf: the text (UTF-8), cap bytes with its NUL
 *   vk_ta_set(&ta, text);  vk_ta_layout(&ta, w, h);    // the text; the area's size (dp)
 *   frame: vk_ta_pointer(&ta, tick);  if (ta.focused) vyr_key(...)   // a tap places the caret and takes the keys
 *   ta.on_change(ta.ud) after every edit; ta.focused: whether the keyboard should be up. */
#ifndef VK_TEXTAREA_H
#define VK_TEXTAREA_H

#define VK_TA_LINES 1200
#ifndef VK_WRAP_TAIL
#define VK_WRAP_TAIL VK_TA_LINES   /* (vk_wrap_edit's breaks kept aside: never more than the lines there are) */
#endif
#include "vk_wrap.h"

#ifndef VK_TA_SLOTS
#define VK_TA_SLOTS 26
#endif
#define VK_TA_LINE_BYTES 320

typedef struct {
  char*    buf; uint32_t cap, len, caret;
  uint8_t  size;
  int16_t  width, line_h, pad;
  vk_wrap_t wrap;
  uint32_t starts[VK_TA_LINES];
  vyr_recycler_t rec;
  vyr_handle_t slot[VK_TA_SLOTS];
  int          bound[VK_TA_SLOTS];
  vyr_handle_t lbl[VK_TA_SLOTS], cur[VK_TA_SLOTS];
  char         lbuf[VK_TA_SLOTS][VK_TA_LINE_BYTES];
  uint8_t  focused, down, moved, leaving;
  int16_t  down_x, down_y, scroll0;
  int32_t  want_x;               /* the column (dp) up and down keep (-1: the caret's own) */
  uint32_t edits;
  void   (*on_change)(void* ud);
  void*    ud;
} vk_ta_t;

static int16_t vk__ta_measure(const char* s, uint32_t len, void* ud) {
  const vk_ta_t* ta = (const vk_ta_t*)ud;
  if (!len) return 0;
  int16_t w = 0;
  vk__measure(0, s, (uint16_t)(len > 0xFFFFu ? 0xFFFFu : len), ta->size, &w, 0);
  return w;
}
static inline uint32_t vk__ta_line_end(const vk_ta_t* ta, uint32_t i) { return i + 1u < ta->wrap.n ? ta->wrap.start[i + 1u] : ta->len; }
/* the line's text as shown: its ending '\n' off */
static uint32_t vk__ta_shown_end(const vk_ta_t* ta, uint32_t i) {
  uint32_t e = vk__ta_line_end(ta, i);
  if (e > ta->wrap.start[i] && ta->buf[e - 1] == '\n') e--;
  return e;
}
static void vk__ta_caret_show(vk_ta_t* ta, int si, uint32_t line) {
  const uint32_t s = ta->wrap.start[line], e = vk__ta_shown_end(ta, line);
  const int on = ta->focused && ta->caret >= s && ta->caret <= e && vk_wrap_line_of(&ta->wrap, ta->caret) == line;
  vyr_set_hidden(ta->cur[si], !on);
  if (on) {   /* (floating: placed from the slot's origin, its middle on the boundary) */
    const int16_t x = (int16_t)(vk__ta_measure(ta->buf + s, ta->caret - s, ta) - 1);
    vyr_set_offset(ta->cur[si], x > 0 ? x : 0, 2);
  }
}
static void vk__ta_build(vyr_recycler_t* r, vyr_handle_t slot, int si, void* ud) {
  vk_ta_t* ta = (vk_ta_t*)ud;
  (void)r;
  vyr_set_layout(slot, VYR_LAYOUT(.flex_dir = VYR_ROW, .align = VYR_ALIGN_CENTER));
  ta->lbuf[si][0] = 0;
  ta->lbl[si] = vyr_label(slot, ta->lbuf[si], VK_ST_TEXT, ta->size);
  ta->cur[si] = vyr_panel(slot, VK_ST_CURSOR, VYR_LAYOUT(.width = 2, .height = (int16_t)(ta->line_h - 4), .offset_y = 2));
  vyr_set_floating(ta->cur[si], true);
  vyr_set_hidden(ta->cur[si], true);
}
static void vk__ta_bind(vyr_recycler_t* r, vyr_handle_t slot, int si, int index, void* ud) {
  vk_ta_t* ta = (vk_ta_t*)ud;
  (void)r; (void)slot;
  if ((uint32_t)index >= ta->wrap.n) return;
  const uint32_t s = ta->wrap.start[index], e = vk__ta_shown_end(ta, (uint32_t)index);
  uint32_t n = e - s;
  if (n >= VK_TA_LINE_BYTES) n = VK_TA_LINE_BYTES - 1u;
  __builtin_memcpy(ta->lbuf[si], ta->buf + s, n);
  ta->lbuf[si][n] = 0;
  vyr_set_text(ta->lbl[si], ta->lbuf[si], 0, ta->size);
  vk__ta_caret_show(ta, si, (uint32_t)index);
}
static void vk__ta_rebind(vk_ta_t* ta) {
  ta->rec.total = (int)ta->wrap.n;
  /* -2: bound to nothing that exists (so every slot is bound again), yet not -1 (so a slot past the end is hidden) */
  for (int si = 0; si < VK_TA_SLOTS; si++) if (ta->bound[si] != -1) ta->bound[si] = -2;
  vyr_recycler_refresh(&ta->rec);
}
/* The view moved to the caret's line, if it is out of it. */
static void vk_ta_reveal(vk_ta_t* ta) {
  const int32_t line = (int32_t)vk_wrap_line_of(&ta->wrap, ta->caret);
  const int32_t y = line * ta->rec.stride, top = -ta->rec.scroll, view = ta->rec.vmain - 2 * ta->pad;
  if (view <= ta->rec.stride) return;
  if (y < top) vyr_recycler_to(&ta->rec, (int16_t)-y);
  else if (y + ta->rec.stride > top + view) vyr_recycler_to(&ta->rec, (int16_t)-(y + ta->rec.stride - view));
}
static void vk__ta_rewrap_all(vk_ta_t* ta) {
  vk_wrap_all(&ta->wrap, ta->buf, ta->len, ta->width, vk__ta_measure, ta);
  vk__ta_rebind(ta);
}
/* An edit at `at` (removed bytes went, added came): lines cut again from there, the view on the caret. */
static void vk__ta_edited(vk_ta_t* ta, uint32_t at, uint32_t removed, uint32_t added) {
  vk_wrap_edit(&ta->wrap, ta->buf, ta->len, ta->width, vk__ta_measure, ta, at, removed, added);
  ta->edits++;
  ta->want_x = -1;
  vk__ta_rebind(ta);
  vk_ta_reveal(ta);
  if (ta->on_change) ta->on_change(ta->ud);
}
/* Text in at the caret: control characters dropped but '\n'; as much as fits, cut at a character. */
static int vk_ta_insert(vk_ta_t* ta, const char* text) {
  uint32_t n = 0, room = ta->cap - 1u - ta->len;
  const uint8_t* p = (const uint8_t*)text;
  /* what goes in: whole characters, no controls but '\n' */
  static char in[512];
  while (*p && n < sizeof in) {
    const uint8_t b = *p;
    const uint32_t cl = b < 0x80u ? 1u : (b & 0xE0u) == 0xC0u ? 2u : (b & 0xF0u) == 0xE0u ? 3u : (b & 0xF8u) == 0xF0u ? 4u : 0u;
    if (!cl) { p++; continue; }
    uint32_t k = 1;
    while (k < cl && (p[k] & 0xC0u) == 0x80u) k++;
    if (k < cl) { p += k; continue; }
    if (cl == 1 && (b < 0x20u || b == 0x7Fu) && b != '\n') { p++; continue; }
    if (n + cl > room || n + cl > sizeof in) break;
    for (uint32_t i = 0; i < cl; i++) in[n + i] = (char)p[i];
    n += cl; p += cl;
  }
  if (!n) return 0;
  __builtin_memmove(ta->buf + ta->caret + n, ta->buf + ta->caret, ta->len - ta->caret);
  __builtin_memcpy(ta->buf + ta->caret, in, n);
  ta->len += n; ta->buf[ta->len] = 0;
  const uint32_t at = ta->caret;
  ta->caret += n;
  vk__ta_edited(ta, at, 0, n);
  return 1;
}
static void vk_ta_backspace(vk_ta_t* ta) {
  if (!ta->caret) return;
  uint32_t from = ta->caret - 1u;
  while (from > 0 && ((uint8_t)ta->buf[from] & 0xC0u) == 0x80u) from--;
  const uint32_t n = ta->caret - from;
  __builtin_memmove(ta->buf + from, ta->buf + ta->caret, ta->len - ta->caret);
  ta->len -= n; ta->buf[ta->len] = 0;
  ta->caret = from;
  vk__ta_edited(ta, from, n, 0);
}
/* The character boundary of line `line` nearest the column x (dp): walked a character at a time (a line is short). */
static uint32_t vk__ta_at_x(vk_ta_t* ta, uint32_t line, int32_t x) {
  const uint32_t s = ta->wrap.start[line], e = vk__ta_shown_end(ta, line);
  uint32_t c = s;
  int32_t cx = 0;
  while (c < e) {
    const uint32_t nx = vk__u8_next(ta->buf, c, e);
    const int32_t nxx = vk__ta_measure(ta->buf + s, nx - s, ta);
    if (nxx > x) return (x - cx <= nxx - x) ? c : nx;
    c = nx; cx = nxx;
  }
  return e;
}
static void vk__ta_caret_moved(vk_ta_t* ta) {
  for (int si = 0; si < VK_TA_SLOTS; si++) if (ta->bound[si] >= 0) vk__ta_caret_show(ta, si, (uint32_t)ta->bound[si]);
  vk_ta_reveal(ta);
}
static void vk_ta_move(vk_ta_t* ta, uint32_t code) {
  const uint32_t line = vk_wrap_line_of(&ta->wrap, ta->caret);
  if (code == VYR_KEY_LEFT) { if (ta->caret) { ta->caret--; while (ta->caret && ((uint8_t)ta->buf[ta->caret] & 0xC0u) == 0x80u) ta->caret--; } ta->want_x = -1; }
  else if (code == VYR_KEY_RIGHT) { ta->caret = vk__u8_next(ta->buf, ta->caret, ta->len); ta->want_x = -1; }
  else if (code == VYR_KEY_UP || code == VYR_KEY_DOWN) {
    if (ta->want_x < 0) ta->want_x = vk__ta_measure(ta->buf + ta->wrap.start[line], ta->caret - ta->wrap.start[line], ta);
    if (code == VYR_KEY_UP && line > 0) ta->caret = vk__ta_at_x(ta, line - 1u, ta->want_x);
    else if (code == VYR_KEY_DOWN && line + 1u < ta->wrap.n) ta->caret = vk__ta_at_x(ta, line + 1u, ta->want_x);
  }
  vk__ta_caret_moved(ta);
}
static bool vk__ta_key(void* wp, uint32_t code, const char* text);
static void vk__ta_blur(void* wp) {
  vk_ta_t* ta = (vk_ta_t*)wp;
  /* a press on the area itself (a scroll, a tap) keeps the keys: only a press elsewhere, or the app, takes them away
   * (the toolkit blurs on every press it did not capture: the area's press reaches it before -- vk_ta_pointer is
   * called ahead of the frame's input) */
  if (ta->down && !ta->leaving) { vyr_set_key_focus(ta, vk__ta_key, vk__ta_blur); return; }
  ta->focused = 0;
  vk__ta_caret_moved(ta);
}
static bool vk__ta_key(void* wp, uint32_t code, const char* text) {
  vk_ta_t* ta = (vk_ta_t*)wp;
  if (code == VYR_KEY_SYNC) return ta->focused != 0;
  if (code == VYR_KEY_ENTER) { vk_ta_insert(ta, "\n"); return true; }
  if (code == VYR_KEY_BACKSPACE) { vk_ta_backspace(ta); return true; }
  if (code == VYR_KEY_LEFT || code == VYR_KEY_RIGHT || code == VYR_KEY_UP || code == VYR_KEY_DOWN) { vk_ta_move(ta, code); return true; }
  return text && text[0] ? (vk_ta_insert(ta, text), true) : false;   /* (a letter: its text, whatever its code) */
}
static void vk_ta_focus(vk_ta_t* ta) {
  ta->focused = 1;
  vyr_set_key_focus(ta, vk__ta_key, vk__ta_blur);
  vk__ta_caret_moved(ta);
}
static void vk_ta_blur(vk_ta_t* ta) {
  if (!ta->focused) return;
  ta->leaving = 1;
  vyr_set_key_focus(0, 0, 0);
  if (ta->focused) vk__ta_blur(ta);
  ta->leaving = 0;
}
/* A frame's pointer, called BEFORE the frame's input goes to the tree (vk_input): a tap (down and up without a drag)
 * on a line places the caret there and takes the keys; a press on the area keeps them. */
static void vk_ta_pointer(vk_ta_t* ta, const ev_gui_frame_tick_t* t) {
  const vyr_node_t* rn = vyr_resolve(ta->rec.root);
  if (!rn || rn->flags.hidden) { ta->down = 0; return; }
  const int inside = t->pointer_x >= rn->x && t->pointer_x < rn->x + rn->w && t->pointer_y >= rn->y && t->pointer_y < rn->y + rn->h;
  if (t->pointer_down && !ta->down) {
    if (!inside) return;
    ta->down = 1; ta->moved = 0; ta->down_x = t->pointer_x; ta->down_y = t->pointer_y; ta->scroll0 = ta->rec.scroll;
    return;
  }
  if (t->pointer_down && ta->down) {
    const int dx = t->pointer_x - ta->down_x, dy = t->pointer_y - ta->down_y;
    if (dx * dx + dy * dy > 64 || ta->rec.scroll != ta->scroll0) ta->moved = 1;
    return;
  }
  if (!t->pointer_down && ta->down) {
    ta->down = 0;
    if (ta->moved || ta->rec.scroll != ta->scroll0) return;
    /* the line under the tap, and the character nearest it */
    int32_t rel = ta->down_y - rn->y - ta->rec.scroll - ta->rec.pad_main;
    if (rel < 0) rel = 0;
    uint32_t line = ta->rec.stride > 0 ? (uint32_t)(rel / ta->rec.stride) : 0u;
    if (line >= ta->wrap.n) line = ta->wrap.n ? ta->wrap.n - 1u : 0u;
    const int32_t x = ta->down_x - rn->x - ta->rec.pad_cross;
    ta->caret = vk__ta_at_x(ta, line, x);
    ta->want_x = -1;
    vk_ta_focus(ta);
  }
}
/* The area's text replaced (the caret at its end, the view at its start). */
static void vk_ta_set(vk_ta_t* ta, const char* text) {
  uint32_t n = 0;
  while (text[n] && n + 1u < ta->cap) n++;
  __builtin_memcpy(ta->buf, text, n);
  ta->buf[n] = 0; ta->len = n; ta->caret = 0;
  ta->want_x = -1;
  vk__ta_rewrap_all(ta);
  vyr_recycler_restore(&ta->rec, 0);
  vyr_recycler_refresh(&ta->rec);
}
/* Its size (dp): the lines cut again for the width. */
static void vk_ta_layout(vk_ta_t* ta, int16_t w, int16_t pad) {
  ta->pad = pad;
  /* (a twentieth kept spare: text drawn at a glass's fractional scale comes out a little wider than measured) */
  const int16_t width = (int16_t)((w - 2 * pad - 6) * 95 / 100);
  vyr_recycler_set_pad(&ta->rec, pad, pad);
  if (width != ta->width) { ta->width = width > 20 ? width : 20; vk__ta_rewrap_all(ta); }
  else vk__ta_rebind(ta);
}
static void vk_ta_init(vk_ta_t* ta, vyr_handle_t parent, char* buf, uint32_t cap, uint8_t size) {
  ta->buf = buf; ta->cap = cap; ta->len = 0; ta->caret = 0; ta->size = size; ta->width = 200;
  ta->wrap.start = ta->starts; ta->wrap.cap = VK_TA_LINES; ta->wrap.n = 0;
  buf[0] = 0;
  for (int si = 0; si < VK_TA_SLOTS; si++) ta->bound[si] = -1;
  int16_t lh = 0;
  vk__measure(0, "Ag", 2, size, 0, &lh);
  ta->line_h = (int16_t)((lh > 8 ? lh : (int16_t)(size + size / 3)) + 4);
  /* (made with a height, then stretched: the height sizes its window of slots) */
  vyr_recycler_init(&ta->rec, parent, -1, 2000, false, 0, ta->line_h, 0, vk__ta_build, vk__ta_bind, ta, &vk_theme, ta->slot, ta->bound, VK_TA_SLOTS);
  vyr_set_style(ta->rec.root, VYR_STYLE_NONE);
  vyr_set_layout(ta->rec.root, VYR_LAYOUT(.flex_grow = 1, .flex_basis = 0, .flex_dir = VYR_COL, .align = VYR_ALIGN_STRETCH));
  ta->want_x = -1;
  vk_wrap_all(&ta->wrap, buf, 0, ta->width, vk__ta_measure, ta);
}
/* The caret's line and column (for a test). */
static inline uint32_t vk_ta_caret_line(const vk_ta_t* ta) { return vk_wrap_line_of(&ta->wrap, ta->caret); }

#endif
