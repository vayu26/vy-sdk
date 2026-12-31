/* vk_rview.h -- a text with links (guests/kit/vk_rtext.h) read in a scroll view, a window of lines at a time (vk_app.h
 * and vk_ui.h first). The scroll view's content: a head the app fills (a picture, a title), a spacer for the lines
 * above the window, the window's rows (a row a line: its pieces as labels pointing into the doc's text, links in the
 * link style), a spacer for the lines below -- so an article of thousands of lines costs VK_RV_ROWS rows of nodes,
 * the view's drag, fling and thumb are vyr's own, and lines can be of any height (headings, paragraph spacing).
 *
 *   static vk_rview_t rv;
 *   vyr_handle_t head = vk_rview_init(&rv, parent, on_link, ud);   // head: the app's nodes above the text
 *   vk_rview_doc(&rv, &doc);          // the doc shown (laid out again: a new doc, or one that grew)
 *   vk_rview_width(&rv, w);           // the text's width (dp) -- relayout on a new glass or display size
 *   in VK_EV_FRAME: vk_rview_frame(&rv);   // the window follows the scroll
 *   on_link(ud, link): a tap on a link (rt_href(doc, link) its target)
 *
 * Fonts by block kind (vk_rview_fonts). Widths come from the shell's font, a character at a time for ASCII (each
 * measured once a size) and a word at a time for the rest, a few dp of slack a line for the scaled glasses. The
 * content's height is held under 30000 dp (vyr's scroll is 16-bit): the lines after that are not shown
 * (rv.cut). Keys: vk_rview_key -- Up / Down a line's step, PgUp / PgDn a page, Tab / Shift-Tab the
 * next / previous link on the screen, Enter the link chosen.
 *
 *   vk_rview_mark(&rv, blk, off, len);   // the lines over bytes [off, off+len) of block blk on a tinted ground (a
 *                                          // sentence read aloud); blk ~0: none
 *   li = vk_rview_line_at(&rv, blk, off); y = vk_rview_line_y(&rv, li);   // where a byte of the text is laid out */
#ifndef VK_RVIEW_H
#define VK_RVIEW_H

#include "vk_rtext.h"

#ifndef VK_RV_ROWS
#define VK_RV_ROWS 40
#endif
/* The line table. The view's content is held under VK_RV_MAX_H dp and a line is its font and 6 dp at least: with
 * the smallest font the apps give (12) that is 30000 / 18 = 1666 lines before the cut -- the table holds those (a
 * smaller font still: the table full is the same cut). */
#ifndef VK_RV_LINES
#define VK_RV_LINES 1700
#endif
#define VK_RV_PIECES 6
#define VK_RV_MAX_H  30000

typedef struct vk_rview_s vk_rview_t;
typedef struct {
  vyr_widget_t base;               /* FIRST: a tap on its links */
  vk_rview_t* v;
  vyr_handle_t root, bullet;
  vyr_handle_t lbl[VK_RV_PIECES];
  uint16_t     link[VK_RV_PIECES];
  int32_t      line;               /* the line it shows (-1: none) */
  uint8_t      np, down;           /* pieces; the piece pressed + 1 */
  uint8_t      marked;             /* on the mark's ground */
} vk_rv_row_t;

struct vk_rview_s {
  vyr_scroll_t sv;
  vyr_handle_t content, head, top, bot;
  vk_rv_row_t row[VK_RV_ROWS];
  const rt_doc_t* doc;
  rt_line_t    line[VK_RV_LINES];
  uint16_t     y[VK_RV_LINES + 1];   /* each line's top in the text (dp, under VK_RV_MAX_H and a line); y[nl] its height.
                                       * A line's height: vk_rview_line_h */
  uint32_t     nl, blk_done;          /* lines; blocks laid out                         */
  int          width;                 /* the text's width (dp)                          */
  int32_t      win0;                  /* the first line in the window (-1: none bound)  */
  int16_t      head_h, scroll_seen;
  uint8_t      font[RT_KINDS];
  uint8_t      cut;                   /* lines not shown (past VK_RV_MAX_H or VK_RV_LINES) */
  uint8_t      dirty;                 /* the window to bind again                       */
  int32_t      focus;                 /* the link chosen by keys: its row * 8 + piece (-1: none) */
  uint32_t     mark_blk, mark_a, mark_b;   /* the mark: its block, the doc's bytes [a, b) */
  uint8_t      mark_on;
  uint16_t     mark_style;                  /* its ground (VK_ST_TINT unless the app has its own) */
  void       (*on_link)(void* ud, uint16_t link);
  void*        ud;
  int16_t      adv[4][96];            /* ASCII advances, per font slot (0: not yet)     */
  uint8_t      adv_font[4];
};

/* Line li's height (dp): the space above it included. */
static inline int16_t vk_rview_line_h(const vk_rview_t* v, uint32_t li) { return (int16_t)(v->y[li + 1] - v->y[li]); }

/* ── widths ── */
static int vk__rv_adv_slot(vk_rview_t* v, uint8_t f) {
  for (int i = 0; i < 4; i++) if (v->adv_font[i] == f) return i;
  for (int i = 0; i < 4; i++) if (!v->adv_font[i]) { v->adv_font[i] = f; return i; }
  return -1;
}
static int vk__rv_measure(void* ud, const char* s, uint32_t n, uint8_t kind) {
  vk_rview_t* v = (vk_rview_t*)ud;
  const uint8_t f = v->font[kind < RT_KINDS ? kind : 0];
  const int slot = vk__rv_adv_slot(v, f);
  int ascii = slot >= 0;
  for (uint32_t i = 0; i < n && ascii; i++) if ((uint8_t)s[i] < 32 || (uint8_t)s[i] > 126) ascii = 0;
  if (!ascii) { int16_t w = 0; vk__measure(0, s, (uint16_t)(n > 0xFFFF ? 0xFFFF : n), f, &w, 0); return w; }
  int w = 0;
  for (uint32_t i = 0; i < n; i++) {
    const int c = (uint8_t)s[i] - 32;
    if (!v->adv[slot][c]) { int16_t a = 0; vk__measure(0, s + i, 1, f, &a, 0); v->adv[slot][c] = (int16_t)(a > 0 ? a : 1); }
    w += v->adv[slot][c];
  }
  return w;
}

/* ── the rows ── */
static int16_t vk__rv_indent(const rt_blk_t* b) { return (int16_t)rt_indent(b, 16); }
static uint16_t vk__rv_style(uint8_t kind, uint16_t link) {
  if (link) return VK_ST_ACCENT_TEXT;
  return kind == RT_QUOTE || kind == RT_NOTE || kind == RT_CH ? VK_ST_DIM : VK_ST_TEXT;
}
/* line li under the mark */
static int vk__rv_marked(const vk_rview_t* v, int32_t li) {
  if (!v->mark_on || li < 0 || (uint32_t)li >= v->nl) return 0;
  const rt_line_t* L = &v->line[li];
  return L->blk == v->mark_blk && L->off < v->mark_b && L->end > v->mark_a;
}
static void vk__rv_ground(vk_rv_row_t* r, int marked) {
  if ((uint8_t)marked == r->marked) return;
  r->marked = (uint8_t)marked;
  vyr_set_style(r->root, marked ? r->v->mark_style : VYR_STYLE_NONE);
}
/* row i shows line li (-1: none) */
static void vk__rv_bind(vk_rview_t* v, int i, int32_t li) {
  vk_rv_row_t* r = &v->row[i];
  r->line = li; r->down = 0;
  if (li < 0 || (uint32_t)li >= v->nl) {
    vk__rv_ground(r, 0);
    vyr_set_hidden(r->root, true);
    r->np = 0;
    return;
  }
  vk__rv_ground(r, vk__rv_marked(v, li));
  const rt_line_t* L = &v->line[li];
  const rt_blk_t* b = &v->doc->blk[L->blk];
  rt_piece_t P[VK_RV_PIECES];
  const uint32_t np = rt_pieces(v->doc, L, P, VK_RV_PIECES);
  const uint8_t f = v->font[b->kind];
  const int16_t lh = vk_rview_line_h(v, (uint32_t)li);
  const int16_t top = (int16_t)(lh - (f + 6) < 0 ? 0 : lh - (f + 6));   /* (the spacing above, in the first line's height) */
  vyr_set_layout(r->root, VYR_LAYOUT(.flex_dir = VYR_ROW, .align = VYR_ALIGN_END, .height = lh,
                                     .padding = { vk__rv_indent(b), 0, top, 3 }));
  vyr_set_hidden(r->root, false);
  const int bullet = b->kind == RT_LI && L->first;
  vyr_set_hidden(r->bullet, !bullet);
  if (bullet) {
    vyr_set_text(r->bullet, b->depth ? "\xE2\x97\xA6" : "\xE2\x80\xA2", 0, f);
    vyr_set_offset(r->bullet, (int16_t)(vk__rv_indent(b) - 12), 0);   /* (from the row's own edge: in its indent, before the text -- not
                                                                       * outside the row, where nothing repaints it) */
  }
  for (uint32_t k = 0; k < VK_RV_PIECES; k++) {
    if (k < np) {
      vyr_set_text(r->lbl[k], v->doc->text + P[k].off, (uint16_t)P[k].len, f);
      vyr_set_style(r->lbl[k], vk__rv_style(b->kind, P[k].link));
      vyr_set_hidden(r->lbl[k], false);
      r->link[k] = P[k].link;
    } else {
      vyr_set_hidden(r->lbl[k], true);
      r->link[k] = 0;
    }
  }
  r->np = (uint8_t)np;
}
static bool vk__rv_row_input(void* wp, const vyr_input_event_t* e) {
  vk_rv_row_t* r = (vk_rv_row_t*)wp;
  int at = -1;
  for (int k = 0; k < r->np; k++) {
    int16_t b[4]; vk_box(r->lbl[k], b);
    if (r->link[k] && e->x >= b[0] - 4 && e->x < b[0] + b[2] + 4) { at = k; break; }
  }
  switch (e->phase) {
    case VYR_PTR_DOWN:
      if (at < 0) return false;
      r->down = (uint8_t)(at + 1);
      vyr_set_style(r->lbl[at], VK_ST_DIM);   /* pressed: dimmed */
      return true;
    case VYR_PTR_MOVE: return r->down != 0;
    case VYR_PTR_UP: {
      if (!r->down) return false;
      const int k = r->down - 1;
      r->down = 0;
      const rt_line_t* L = r->line >= 0 ? &r->v->line[r->line] : 0;
      if (k < r->np) vyr_set_style(r->lbl[k], vk__rv_style(L ? r->v->doc->blk[L->blk].kind : RT_P, r->link[k]));
      if (e->over && at == k && r->link[k] && r->v->on_link) r->v->on_link(r->v->ud, r->link[k]);
      return true;
    }
    default: return false;   /* the wheel: to the scroll view */
  }
}

/* ── setting up ── */
static vyr_handle_t vk_rview_init(vk_rview_t* v, vyr_handle_t parent, void (*on_link)(void*, uint16_t), void* ud) {
  __builtin_memset(v, 0, sizeof *v);
  v->on_link = on_link; v->ud = ud; v->win0 = -1; v->focus = -1; v->mark_style = VK_ST_TINT;
  v->font[RT_P] = 15; v->font[RT_H2] = 20; v->font[RT_H3] = 17; v->font[RT_H4] = 16;
  v->font[RT_LI] = 15; v->font[RT_QUOTE] = 15; v->font[RT_PRE] = 13; v->font[RT_NOTE] = 12;
  v->font[RT_DT] = 17; v->font[RT_DD] = 15; v->font[RT_CH] = 12; v->font[RT_CB] = 15;
  v->content = vyr_scroll_init(&v->sv, parent, -1, -1, &vk_theme);
  vyr_scroll_set_thumb_fn(&v->sv, vk__rim_bead, 0);   /* (a round glass: the bead on its edge; else the bar) */
  vyr_set_style(v->sv.root, VYR_STYLE_NONE);
  vyr_set_layout(v->sv.root, VYR_LAYOUT(.flex_grow = 1, .flex_basis = 0, .flex_dir = VYR_COL, .align = VYR_ALIGN_STRETCH));
  vyr_set_layout(v->content, VYR_LAYOUT(.flex_dir = VYR_COL, .align = VYR_ALIGN_STRETCH));
  v->head = vyr_panel(v->content, VYR_STYLE_NONE, VYR_LAYOUT(.flex_dir = VYR_COL, .align = VYR_ALIGN_STRETCH));
  v->top = vyr_panel(v->content, VYR_STYLE_NONE, VYR_LAYOUT(.height = 0));
  for (int i = 0; i < VK_RV_ROWS; i++) {
    vk_rv_row_t* r = &v->row[i];
    r->base.on_input = vk__rv_row_input;
    r->v = v; r->line = -1;
    r->root = vyr_panel(v->content, VYR_STYLE_NONE, VYR_LAYOUT(.flex_dir = VYR_ROW, .align = VYR_ALIGN_END));
    vyr_set_user(r->root, r);
    r->bullet = vyr_label(r->root, "", VK_ST_DIM, 15);
    vyr_set_floating(r->bullet, true);
    for (int k = 0; k < VK_RV_PIECES; k++) r->lbl[k] = vyr_label(r->root, "", VK_ST_TEXT, 15);
    vyr_set_hidden(r->root, true);
  }
  v->bot = vyr_panel(v->content, VYR_STYLE_NONE, VYR_LAYOUT(.height = 0));
  return v->head;
}
static void vk_rview_fonts(vk_rview_t* v, uint8_t body, uint8_t h2, uint8_t h3, uint8_t small) {
  v->font[RT_P] = v->font[RT_LI] = v->font[RT_QUOTE] = v->font[RT_DD] = v->font[RT_CB] = body; v->font[RT_H2] = h2; v->font[RT_H3] = h3;
  v->font[RT_H4] = (uint8_t)(body + 1); v->font[RT_PRE] = small; v->font[RT_NOTE] = v->font[RT_CH] = small;
  v->font[RT_DT] = (uint8_t)(body + 2);   /* a term: a size up, the space of a heading above, its definition close under */
  v->blk_done = 0; v->nl = 0; v->dirty = 1;
}
/* A line's height: its font's line, more above a block's first line (the space between blocks). */
static int16_t vk__rv_line_h(const vk_rview_t* v, const rt_line_t* L) {
  const rt_blk_t* b = &v->doc->blk[L->blk];
  const int f = v->font[b->kind];
  int h = f + 6 + (f >= 17 ? 2 : 0);
  if (L->first && L->blk) h += b->kind == RT_H2 ? 16 : b->kind == RT_H3 || b->kind == RT_H4 || b->kind == RT_DT ? 12 : b->kind == RT_LI || b->kind == RT_DD ? 2 :
                               b->kind == RT_CH ? 10 : b->kind == RT_CB ? (v->doc->blk[L->blk - 1].kind == RT_CH ? 0 : 6) : 8;   /* (a comment: its text close under its head) */
  return (int16_t)h;
}
/* Lay out what is new (all of it on a new width or doc): blocks closed since. */
static void vk__rv_layout(vk_rview_t* v) {
  if (!v->doc || v->width <= 0) return;
  if (v->blk_done > v->doc->bn) { v->blk_done = 0; v->nl = 0; }
  if (v->cut || v->blk_done >= v->doc->bn) return;
  uint32_t next = v->blk_done;
  const int w = v->width - 4 - v->width / 50;   /* (slack: widths summed a character at a time, the scaled glasses) */
  const uint32_t n = rt_layout(v->doc, v->line + v->nl, VK_RV_LINES - v->nl, w, 16, vk__rv_measure, v, v->blk_done, &next);
  for (uint32_t i = v->nl; i < v->nl + n; i++) {
    const int32_t y1 = (int32_t)v->y[i] + vk__rv_line_h(v, &v->line[i]);
    if (y1 > VK_RV_MAX_H) { v->nl = i; v->cut = 1; v->dirty = 1; return; }
    v->y[i + 1] = (uint16_t)y1;
  }
  v->nl += n;
  v->blk_done = next;
  if (next < v->doc->bn) v->cut = 1;      /* (the line table full) */
  v->dirty = 1;
}
static void vk_rview_doc(vk_rview_t* v, const rt_doc_t* doc) {
  if (doc != v->doc) { v->doc = doc; v->blk_done = 0; v->nl = 0; v->cut = 0; v->y[0] = 0; v->win0 = -1; v->focus = -1; v->mark_on = 0; }
  vk__rv_layout(v);
}
/* The doc changed under it (cleared, a new article): everything again, the view at the top. */
static void vk_rview_reset(vk_rview_t* v) {
  v->blk_done = 0; v->nl = 0; v->cut = 0; v->y[0] = 0; v->win0 = -1; v->focus = -1; v->dirty = 1; v->mark_on = 0;
  vyr_scroll_restore(&v->sv, 0);
  vk__rv_layout(v);
}
static void vk_rview_width(vk_rview_t* v, int width) {
  if (width == v->width) return;
  /* keep the first line seen */
  uint32_t anchor = v->nl && v->win0 >= 0 ? v->line[v->win0].off : 0;
  v->width = width; v->blk_done = 0; v->nl = 0; v->cut = 0; v->y[0] = 0; v->win0 = -1;
  vk__rv_layout(v);
  if (anchor) for (uint32_t i = 0; i < v->nl; i++) if (v->line[i].end > anchor) { vyr_scroll_restore(&v->sv, (int16_t)-(v->y[i] + v->head_h)); break; }
}
/* the first line whose bottom is below `top` (dp in the text) */
static uint32_t vk__rv_find(const vk_rview_t* v, int32_t top) {
  uint32_t lo = 0, hi = v->nl;
  while (lo < hi) { const uint32_t m = (lo + hi) / 2; if (v->y[m + 1] <= top) lo = m + 1; else hi = m; }
  return lo;
}
/* From every frame: the window bound where the view is. */
static void vk_rview_frame(vk_rview_t* v) {
  vk__rv_layout(v);
  int16_t hb[4]; vk_box(v->head, hb);
  if (hb[3] != v->head_h) { v->head_h = hb[3]; v->dirty = 1; }
  int16_t vb[4]; vk_box(v->sv.root, vb);
  const int32_t top = -v->sv.scroll - v->head_h, bottom = top + vb[3];
  const uint32_t a = vk__rv_find(v, top < 0 ? 0 : top), z = vk__rv_find(v, bottom < 0 ? 0 : bottom);
  const int fits = v->win0 >= 0 && (int32_t)a >= v->win0 && (int32_t)z < v->win0 + VK_RV_ROWS;
  if (fits && !v->dirty) return;
  int32_t w0 = (int32_t)a - VK_RV_ROWS / 4;
  if (w0 + VK_RV_ROWS > (int32_t)v->nl) w0 = (int32_t)v->nl - VK_RV_ROWS;
  if (w0 < 0) w0 = 0;
  if (fits && v->dirty) w0 = v->win0;
  v->dirty = 0;
  const int32_t w1 = w0 + VK_RV_ROWS < (int32_t)v->nl ? w0 + VK_RV_ROWS : (int32_t)v->nl;
  vyr_set_layout(v->top, VYR_LAYOUT(.height = (int16_t)v->y[w0]));
  vyr_set_layout(v->bot, VYR_LAYOUT(.height = (int16_t)(v->y[v->nl] - v->y[w1])));
  for (int i = 0; i < VK_RV_ROWS; i++) {
    const int32_t li = w0 + i < w1 ? w0 + i : -1;
    if (v->row[i].line != li || v->win0 != w0 || li >= 0) vk__rv_bind(v, i, li);
  }
  v->win0 = w0;
  v->focus = -1;
  vyr_scroll_refresh(&v->sv);
}
/* Keys: true when taken. */
static bool vk_rview_key(vk_rview_t* v, uint32_t key, bool shift) {
  int16_t vb[4]; vk_box(v->sv.root, vb);
  const int step = v->font[RT_P] + 6;
  switch (key) {
    case VY_KEY_UP:       vyr_scroll_to(&v->sv, (int16_t)(v->sv.scroll + step * 2)); return true;
    case VY_KEY_DOWN:     vyr_scroll_to(&v->sv, (int16_t)(v->sv.scroll - step * 2)); return true;
    case VY_KEY_PGUP:   vyr_scroll_to(&v->sv, (int16_t)(v->sv.scroll + vb[3] - step)); return true;
    case VY_KEY_PGDN: vyr_scroll_to(&v->sv, (int16_t)(v->sv.scroll - vb[3] + step)); return true;
    case VY_KEY_TAB: {    /* the next (previous) link on the screen */
      const int32_t top = -v->sv.scroll - v->head_h, bottom = top + vb[3];
      int32_t best = -1, cur = v->focus;
      for (int s = 0; s < VK_RV_ROWS * 8; s++) {
        const int32_t c = cur < 0 ? (shift ? VK_RV_ROWS * 8 - 1 - s : s) : (shift ? cur - 1 - s : cur + 1 + s);
        if (c < 0 || c >= VK_RV_ROWS * 8) break;
        const vk_rv_row_t* r = &v->row[c / 8];
        const int k = c % 8;
        if (r->line < 0 || k >= r->np || !r->link[k]) continue;
        if (v->y[r->line] < top || v->y[r->line + 1] > bottom) continue;
        best = c; break;
      }
      if (v->focus >= 0) { const vk_rv_row_t* r = &v->row[v->focus / 8]; if (r->line >= 0 && v->focus % 8 < r->np) vyr_set_style(r->lbl[v->focus % 8], VK_ST_ACCENT_TEXT); }
      v->focus = best;
      if (best >= 0) vyr_set_style(v->row[best / 8].lbl[best % 8], VK_ST_TINT);
      return true;
    }
    case VY_KEY_ENTER:
      if (v->focus >= 0) { const vk_rv_row_t* r = &v->row[v->focus / 8]; const int k = v->focus % 8; if (k < r->np && r->link[k] && v->on_link) v->on_link(v->ud, r->link[k]); return true; }
      return false;
    default: return false;
  }
}
/* The mark: the lines over bytes [off, off + len) of block blk (blk ~0: none) on a tinted ground -- the rows bound
 * now restyled where theirs changes, the rest as they are bound. */
static void vk_rview_mark(vk_rview_t* v, uint32_t blk, uint32_t off, uint32_t len) {
  if (blk == ~0u || !v->doc || blk >= v->doc->bn) v->mark_on = 0;
  else { const rt_blk_t* b = &v->doc->blk[blk]; v->mark_on = 1; v->mark_blk = blk; v->mark_a = b->off + off; v->mark_b = b->off + off + (len ? len : 1u); }
  for (int i = 0; i < VK_RV_ROWS; i++) vk__rv_ground(&v->row[i], v->row[i].line >= 0 && vk__rv_marked(v, v->row[i].line));
}
/* The line that holds byte off of block blk (the block's last line for a byte past its end; nl: not laid out). */
static uint32_t vk_rview_line_at(const vk_rview_t* v, uint32_t blk, uint32_t off) {
  if (!v->doc || blk >= v->doc->bn) return v->nl;
  const uint32_t a = v->doc->blk[blk].off + off;
  uint32_t last = v->nl;
  for (uint32_t i = 0; i < v->nl; i++) {
    if (v->line[i].blk < blk) continue;
    if (v->line[i].blk > blk) break;
    last = i;
    if (v->line[i].end >= a) return i;
  }
  return last;
}
/* Line li's top in the view's content (dp; the head above included). */
static inline int32_t vk_rview_line_y(const vk_rview_t* v, uint32_t li) { return (li < v->nl ? v->y[li] : v->y[v->nl]) + v->head_h; }
/* Where line li is on the screen (dp, the app's): for a test to tap a link. 0 when it is not bound. */
static int vk_rview_piece_box(const vk_rview_t* v, uint16_t link, int16_t out[4]) {
  for (int i = 0; i < VK_RV_ROWS; i++) {
    const vk_rv_row_t* r = &v->row[i];
    if (r->line < 0) continue;
    for (int k = 0; k < r->np; k++) if (r->link[k] == link) { vk_box(r->lbl[k], out); return 1; }
  }
  return 0;
}

#endif /* VK_RVIEW_H */
