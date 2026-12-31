/* vk_ui.h -- parts several Essentials apps are made of, over the vyr widgets, in the suite's look (vk_app.h,
 * included first): tabs along the bottom, a sheet over the whole app, a number pad, a row with a switch.
 * Everything is sized in dp by the app (its relayout), which knows the glass. */
#ifndef VK_UI_H
#define VK_UI_H

/* ── a label whose text changes: set only when it differs (each set is a measure and a repaint) ─────────────────── */
typedef struct { vyr_handle_t h; uint8_t size; char buf[71]; } vk_lbl_t;
static void vk_lbl_make(vk_lbl_t* l, vyr_handle_t parent, uint16_t style, uint8_t size) {
  l->buf[0] = 0; l->size = size;
  l->h = vyr_label(parent, l->buf, style, size);
}
static void vk_lbl_set(vk_lbl_t* l, const char* s) {
  if (!strcmp(l->buf, s)) return;
  int i = 0;
  for (; s[i] && i < (int)sizeof l->buf - 1; i++) l->buf[i] = s[i];
  l->buf[i] = 0;
  vyr_set_text(l->h, l->buf, 0, l->size);
}
static void vk_lbl_size(vk_lbl_t* l, uint8_t size) { if (l->size != size) { l->size = size; vyr_set_text(l->h, l->buf, 0, size); } }

/* ── tabs along the bottom: an icon over a word ─────────────────────────────────────────────────────────────────── */
#define VK_TABS_MAX 5
typedef struct {
  vyr_handle_t root;
  vyr_button_t tab[VK_TABS_MAX];
  vyr_handle_t word[VK_TABS_MAX];
  uint8_t      n, sel;
  void       (*on_change)(void* ud, int index);
  void*        ud;
} vk_tabs_t;

static void vk_tabs_select(vk_tabs_t* t, int index) {
  if (index < 0 || index >= t->n) return;
  t->sel = (uint8_t)index;
  for (int i = 0; i < t->n; i++) {
    const uint16_t st = (uint16_t)(i == index ? VK_ST_ACCENT_TEXT : VK_ST_DIM);
    vyr_set_style(t->tab[i].label, st);
    vyr_set_style(t->word[i], st);
  }
}
static void vk__tab_click(void* ud) {
  vk_tabs_t* t = (vk_tabs_t*)(((uintptr_t)ud) & ~(uintptr_t)7u);
  const int i = (int)(((uintptr_t)ud) & 7u);
  if (i == t->sel) return;
  vk_tabs_select(t, i);
  if (t->on_change) t->on_change(t->ud, i);
}
/* icons: a symbol of the shell's face each (UTF-8); words: what stands under it. The struct must be 8-aligned
 * (a static one is): its address carries the tab's index to the click. */
static void vk_tabs_init(vk_tabs_t* t, vyr_handle_t parent, const char* const* icons, const char* const* words, int n, int sel) {
  t->n = (uint8_t)(n > VK_TABS_MAX ? VK_TABS_MAX : n);
  t->on_change = 0; t->ud = 0;
  t->root = vyr_panel(parent, VK_ST_BAR, VYR_LAYOUT(.flex_dir = VYR_ROW, .align = VYR_ALIGN_STRETCH));
  for (int i = 0; i < t->n; i++) {
    vk_button(&t->tab[i], t->root, icons[i], VK_ST_BAR, VK_ST_BAR_P, VK_ST_DIM, 16);
    t->word[i] = vyr_label(t->tab[i].root, words[i], VK_ST_DIM, 10);
    t->tab[i].on_click = vk__tab_click;
    t->tab[i].ud = (void*)((uintptr_t)t | (uintptr_t)i);
  }
  vk_tabs_select(t, sel);
}
/* The bar `h` dp tall, across the whole width with its tabs inside what the glass shows whole; the words shown
 * where it is tall enough for them. */
static void vk_tabs_size(vk_tabs_t* t, int h) {
  const int words = h >= 44;
  int16_t l = (int16_t)vk_env.safe_l, r = (int16_t)vk_env.safe_r;
  if (vk_env.rim && vk_tabs_inset() < vk_env.safe_b) {   /* on the bottom arc (vk_root_layout_tabs): as wide as the glass is at the tabs' signs */
    int16_t x, w;
    const int bottom = vk_env.vh - vk_tabs_inset();
    vk_rim_span(bottom - h, bottom - h / 2 + 8 < bottom ? bottom - h / 2 + 8 : bottom, 6, &x, &w);
    l = x; r = (int16_t)(vk_env.vw - x - w);
  }
  vyr_set_layout(t->root, VYR_LAYOUT(.flex_dir = VYR_ROW, .align = VYR_ALIGN_STRETCH, .height = (int16_t)h, .padding = { l, r, 0, 0 }));
  for (int i = 0; i < t->n; i++) {
    vyr_set_layout(t->tab[i].root, VYR_LAYOUT(.flex_grow = 1, .flex_basis = 0, .flex_dir = VYR_COL, .align = VYR_ALIGN_CENTER,
                                              .justify = VYR_JUSTIFY_CENTER, .gap = 2));
    vyr_set_hidden(t->word[i], !words);
  }
}

/* ── a sheet: a panel over the whole app, which takes every touch while it is up ────────────────────────────────── */
typedef struct {
  vyr_widget_t base;      /* FIRST */
  vyr_handle_t root;
  bool         open;
} vk_sheet_t;

static bool vk__sheet_input(void* wp, const vyr_input_event_t* e) { (void)wp; return e->phase != VYR_PTR_WHEEL; }
/* Under the app's root (vk_root_panel), filling it; hidden until shown. The caller lays its inside out
 * (vk_sheet_layout) and fills it. */
static vyr_handle_t vk_sheet_init(vk_sheet_t* s) {
  s->base.on_input = vk__sheet_input;
  s->open = false;
  s->root = vyr_create();
  vyr_set_layout(s->root, VYR_LAYOUT(.flex_grow = 1, .flex_dir = VYR_COL, .align = VYR_ALIGN_STRETCH));
  vyr_set_style(s->root, VK_ST_BG);
  vyr_set_floating(s->root, true);
  vyr_insert_child_back(vk_root, s->root);
  vyr_set_user(s->root, s);
  vyr_set_hidden(s->root, true);
  return s->root;
}
/* Its inside: a column with this margin (plus the glass's insets) and gap. */
static void vk_sheet_layout(vk_sheet_t* s, int margin, int gap) {
  vyr_set_layout(s->root, VYR_LAYOUT(.flex_grow = 1, .flex_dir = VYR_COL, .align = VYR_ALIGN_STRETCH, .gap = (int16_t)gap,
                                     .padding = { (int16_t)(vk_env.safe_l + margin), (int16_t)(vk_env.safe_r + margin),
                                                  (int16_t)(vk_env.safe_t + margin), (int16_t)(vk_env.safe_b + margin) }));
}
/* ... for a sheet that holds a list: the whole width (the list reaches both sides: vk_scroll_pad; what else is
 * in it keeps its own sides, VK_SIDES), the margin above and below. */
static void vk_sheet_layout_wide(vk_sheet_t* s, int margin, int gap) {
  vyr_set_layout(s->root, VYR_LAYOUT(.flex_grow = 1, .flex_dir = VYR_COL, .align = VYR_ALIGN_STRETCH, .gap = (int16_t)gap,
                                     .padding = { 0, 0, (int16_t)(vk_env.safe_t + margin), (int16_t)(vk_env.safe_b + margin) }));
}
/* ... for a sheet that ends in its list: as wide, and no margin below -- the list runs to the sheet's bottom edge and
 * keeps that margin inside it, under its last row (vk_scroll_pad_end), so its rows are not cut off above a strip
 * of plain ground. */
static void vk_sheet_layout_list(vk_sheet_t* s, int margin, int gap) {
  vyr_set_layout(s->root, VYR_LAYOUT(.flex_grow = 1, .flex_dir = VYR_COL, .align = VYR_ALIGN_STRETCH, .gap = (int16_t)gap,
                                     .padding = { 0, 0, (int16_t)(vk_env.safe_t + margin), 0 }));
}
static void vk_sheet_show(vk_sheet_t* s, bool on) {
  if (s->open == on) return;
  s->open = on;
  vyr_set_hidden(s->root, !on);
  if (on) vyr_move_to_front(s->root);
}

/* ── a number pad: 1 2 3 / 4 5 6 / 7 8 9 / (the caller's key) 0 (backspace) ─────────────────────────────────────── */
#define VK_PAD_BACK  10
#define VK_PAD_EXTRA 11
typedef struct {
  vyr_handle_t root, row[4];
  vyr_button_t key[12];        /* 0..9 the digits, VK_PAD_BACK, VK_PAD_EXTRA */
  void       (*on_key)(void* ud, int key);
  void*        ud;
} vk_pad_t;

static void vk__pad_click(void* ud) {
  vk_pad_t* p = (vk_pad_t*)(((uintptr_t)ud) & ~(uintptr_t)15u);
  if (p->on_key) p->on_key(p->ud, (int)(((uintptr_t)ud) & 15u));
}
/* extra: the label of the key left of 0 ("" for none: the key is there and does nothing). The struct must be
 * 16-aligned (VK_PAD_ALIGN on its definition). */
#define VK_PAD_ALIGN __attribute__((aligned(16)))
static void vk_pad_init(vk_pad_t* p, vyr_handle_t parent, const char* extra) {
  static const char* const k_digit[10] = { "0", "1", "2", "3", "4", "5", "6", "7", "8", "9" };
  static const uint8_t k_at[4][3] = { { 1, 2, 3 }, { 4, 5, 6 }, { 7, 8, 9 }, { VK_PAD_EXTRA, 0, VK_PAD_BACK } };
  p->on_key = 0; p->ud = 0;
  p->root = vyr_panel(parent, VYR_STYLE_NONE, VYR_LAYOUT(.flex_dir = VYR_COL, .align = VYR_ALIGN_STRETCH));
  for (int r = 0; r < 4; r++) {
    p->row[r] = vyr_panel(p->root, VYR_STYLE_NONE, VYR_LAYOUT(.flex_dir = VYR_ROW, .align = VYR_ALIGN_STRETCH));
    for (int c = 0; c < 3; c++) {
      const int k = k_at[r][c];
      if (k <= 9) vk_button(&p->key[k], p->row[r], k_digit[k], VK_ST_KEY, VK_ST_KEY_P, VK_ST_TEXT, 20);
      else if (k == VK_PAD_BACK) vk_button(&p->key[k], p->row[r], "\xEF\x95\x9A", VK_ST_KEY2, VK_ST_KEY2_P, VK_ST_TEXT, 18);
      else vk_button(&p->key[k], p->row[r], extra ? extra : "", VK_ST_KEY2, VK_ST_KEY2_P, VK_ST_TEXT, 15);
      p->key[k].on_click = vk__pad_click;
      p->key[k].ud = (void*)((uintptr_t)p | (uintptr_t)k);
    }
  }
}
/* Its keys `key_h` dp tall with `gap` between them; their digits sized to match. */
static void vk_pad_size(vk_pad_t* p, int key_h, int gap) {
  const uint8_t font = (uint8_t)(key_h * 42 / 100 < 13 ? 13 : key_h * 42 / 100 > 24 ? 24 : key_h * 42 / 100);
  vyr_set_layout(p->root, VYR_LAYOUT(.flex_dir = VYR_COL, .align = VYR_ALIGN_STRETCH, .gap = (int16_t)gap));
  for (int r = 0; r < 4; r++)
    vyr_set_layout(p->row[r], VYR_LAYOUT(.flex_dir = VYR_ROW, .align = VYR_ALIGN_STRETCH, .gap = (int16_t)gap, .height = (int16_t)key_h));
  for (int k = 0; k < 12; k++) {
    vyr_set_layout(p->key[k].root, VYR_LAYOUT(.flex_grow = 1, .flex_basis = 0, .flex_dir = VYR_ROW, .align = VYR_ALIGN_CENTER,
                                              .justify = VYR_JUSTIFY_CENTER));
    if (k <= 9) {
      static const char* const k_digit[10] = { "0", "1", "2", "3", "4", "5", "6", "7", "8", "9" };
      vyr_set_text(p->key[k].label, k_digit[k], 0, font);
    }
  }
}

/* ── a tumbler (a column to flick through) in the look ──────────────────────────────────────────────────────────── */
/* `count` labels (borrowed), `visible` rows (odd) of `item_h` dp showing, the chosen one in the middle between two
 * hairlines; its text `font` dp. vyr_tumbler_set(t, i, false) moves it; t->on_change tells of a flick. */
static void vk_tumbler(vyr_tumbler_t* t, vyr_handle_t parent, int width, const char* const* labels, int count, int sel,
                        int item_h, int visible, uint8_t font) {
  vyr_tumbler_init(t, parent, (int16_t)width, labels, count, sel, (int16_t)item_h, (int16_t)visible, VK_ST_TEXT, VK_ST_FAINT, &vk_theme);
  for (int i = 0; i < t->count; i++) vyr_set_text(t->item[i], labels[i], 0, font);
}

/* ── a switch in the look, alone (no label, no ground of its own): for the right end of a row ───────────────────── */
static void vk_switch(vyr_switch_t* s, vyr_handle_t parent, bool on) {
  vyr_theme_t th = vk_theme;
  th.card_bg = VYR_STYLE_NONE;
  vyr_switch_init(s, parent, "", on, &th);
}
static void vk_switch_set(vyr_switch_t* s, bool on) {
  if (s->on == on) return;
  s->on = on;
  vyr__switch_apply(s);
}

#endif /* VK_UI_H */
