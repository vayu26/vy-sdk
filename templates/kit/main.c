/* @NAME@ -- a counter: what it shows is a tree of nodes built once; an event changes the nodes it concerns. */
#define VK_NODES  24                   /* the most nodes there are at once, and how many of them carry text */
#define VK_TEXTS  12
#define VK_ACCENT 0xFFFF9F0Au          /* the app's own colour */
#include "vy/kit.h"
#include "vy/store.h"

static vyr_handle_t s_page, s_value;
static vyr_button_t s_less, s_more, s_zero;
static struct { int32_t n; } g;        /* what is kept between runs */

/* ── what it shows ── */
static void show(void) {
  static char text[16];
  snprintf(text, sizeof text, "%d", (int)g.n);
  vyr_set_text(s_value, text, 0, vk_env.vh < 240 ? 40 : 64);
}

/* ── what it does ── */
static int keep(void) { return vy_store_put("count", &g, sizeof g); }
static void step(void* by) {
  g.n = by ? g.n + (int32_t)(intptr_t)by : 0;
  show();
  vk_save();                           /* now, or as soon as the store takes it */
}

static void button(vyr_button_t* b, vyr_handle_t parent, const char* text, int by, int style) {
  vyr_button_init(b, parent, text, &vk_theme);
  b->s_default = b->s_hover = (uint16_t)style;
  b->s_pressed = (uint16_t)(style + 1);
  b->on_click = step;
  b->ud = (void*)(intptr_t)by;
  vyr_set_style(b->root, b->s_default);
}
/* A button of a size: at least VK_TAP_MIN high, what a finger needs. */
static void place(vyr_button_t* b, int w) {
  vyr_set_layout(b->root, VYR_LAYOUT(.align = VYR_ALIGN_CENTER, .justify = VYR_JUSTIFY_CENTER, .width = (int16_t)w,
                                     .height = vk_env.vh < 240 ? 36 : 48));
}

static void build(void) {
  s_page = vk_root_panel(vk_root_layout());                       /* inside what the glass shows whole */
  s_value = vyr_label(s_page, "0", VK_ST_TEXT, 64);
  vyr_handle_t row = vyr_panel(s_page, VK_ST_BG, VYR_LAYOUT(.flex_dir = VYR_ROW, .gap = 12));
  button(&s_less, row, "-1", -1, VK_ST_KEY);
  button(&s_more, row, "+1", 1, VK_ST_ACCENT);
  button(&s_zero, s_page, "Start again", 0, VK_ST_KEY2);
}

/* The glass has another size or shape, or the look changed. */
static void relayout(void) {
  vyr_layout_t l = vk_root_layout();
  l.flex_dir = VYR_COL; l.justify = VYR_JUSTIFY_CENTER; l.align = VYR_ALIGN_CENTER; l.gap = vk_env.vh < 240 ? 8 : 16;
  vyr_set_layout(s_page, l);
  int w = vk_env.vw - vk_env.safe_l - vk_env.safe_r - 32;         /* dp: the same size to the eye on every display */
  if (w > 280) w = 280;
  place(&s_less, (w - 12) / 2);
  place(&s_more, (w - 12) / 2);
  place(&s_zero, w);
  show();
}

void guest_entry(void) {
  vk_start(VY_GUI_REGF_WANT_FULL_SHAPE);
  vk_save_init(keep);
  if (vy_store_get("count", &g, sizeof g) != (int32_t)sizeof g) g.n = 0;
  build();
  vk_measure_on();
  relayout();
}

void event_handler(void) {
  ev_gui_frame_tick_t t;
  switch (vk_event(&t)) {
    case VK_EV_FRAME:  vk_input(&t); break;                       /* a touch goes to the button under it */
    case VK_EV_RESIZE: relayout(); break;
    default: break;
  }
}
