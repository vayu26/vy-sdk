#ifndef VYR_WIDGETS_H
#define VYR_WIDGETS_H

/* vyr_widgets.h — thin widget conventions over the core (guest half).
 *
 * Header-only: #included by the consumer TU, defines ONLY static/inline
 * symbols. A widget = a node (or small subtree) + a state struct whose FIRST
 * member is vyr_widget_t (an on_input fn). The widget's root node carries a
 * back-reference (vyr_set_user) so the pointer dispatcher can route events in
 * O(1). Widget setters go through vyr_set_* and therefore can never bypass
 * invalidation. Composed widgets need no custom draw code — the generic emit
 * renders them from style + text.
 *
 * Caller owns widget structs at stable addresses (user points at them).
 */

#include <gui/retained/vyr.h>
#ifndef VYR_FREESTANDING      /* guest unity build: mem* /strlen from libc_freestanding */
#include <string.h>
#endif
#ifndef VYR_NO_STDIO
#include <stdio.h>            /* snprintf for stepper / calendar formatting */
#endif

#ifndef VYR_MAX_CELLS
#define VYR_MAX_CELLS 12      /* max cells in radio / segmented / tabs / rating */
#endif

/* Lens (off unless the includer defines VYR_LENS 1): a scroll view's or a
 * list's rows take the width a shape allows at the rows they are on -- a round
 * display's chord -- and the owner places the scroll thumb (a bead on the rim).
 * See vyr_scroll_lens / vyr_recycler_lens below. Off: not a byte of it. */
#ifndef VYR_LENS
#define VYR_LENS 0
#endif
#if VYR_LENS
/* The width a row spanning context rows y0..y1 (inclusive) may have, centred
 * on the view. */
typedef int16_t (*vyr_lens_fn)(void* ud, int16_t y0, int16_t y1);
/* The thumb's box (context coordinates) for a view at (vx, vy) vw x vh whose
 * bar would be `len` long at `pos` along the view (0 .. view length - len). */
typedef void (*vyr_thumb_place_fn)(void* ud, int16_t vx, int16_t vy, int16_t vw, int16_t vh, int16_t pos, int16_t len,
                                   int16_t* x, int16_t* y, int16_t* w, int16_t* h);
#ifndef VYR_LENS_ROWS
#define VYR_LENS_ROWS 64   /* rows of one scroll view on show at once that the lens sizes, twice over: those of a frame come while the last one's go */
#endif
#endif

/* ── Theme: 16-bit style handles per widget state (1:1 with clv3_widget_theme_t,
 *    widened to uint16 to match vyr's 16-bit style handles). ──────────────── */
typedef struct {
  uint16_t btn_default, btn_hover, btn_pressed, btn_text;
  uint16_t chk_box, chk_hover, chk_pressed, chk_checked;
  uint16_t sw_off, sw_on, sw_hover, sw_pressed, sw_thumb;
  uint16_t sl_track, sl_hover, sl_pressed, sl_fill, sl_thumb;
  uint16_t rad_off, rad_hover, rad_on, rad_dot;
  uint16_t sel_box, sel_hover, sel_item, sel_item_hover;
  uint16_t text_dark, text_light;
  uint16_t card_bg, modal_card;
  uint16_t input_box, input_focus, input_hover;
  uint16_t input_placeholder, input_cursor;
  uint16_t scrollbar_thumb;
  uint16_t seg_bg, seg_active, badge_bg, badge_text, step_track, step_active;
  uint16_t rating_filled, rating_empty;
  uint16_t chip_bg, chip_close;
  uint16_t accordion_hdr;
  uint16_t tab_pill;
  uint16_t meter_on, meter_off;
  uint16_t scrollbar_hide_delay_ms;   /* ms a thumb stays after its view stops moving; 0 = always
                                       * (needs the host's clock: vyr_thumbs_tick) */
  uint8_t  font_size;
  uint8_t  small_font;
  int16_t  slider_pad;
  uint8_t  scrollbar_w;        /* scroll thumb thickness, px (0 = 5)                 */
  uint8_t  scrollbar_margin;   /* the gap between the thumb and the content, px (0 = 2) */
  uint8_t  scrollbar_min_div;  /* shortest thumb = the view's length / this (0 = 64 px) */
} vyr_theme_t;

/* Text-input state (mirrors clv3_text_input_state_t). */
typedef struct {
  char*    buffer;
  uint16_t cap;
  uint16_t len;
  uint16_t cursor;
  int16_t  scroll_x;
  uint16_t sel_anchor;
  uint16_t sel_head;
  uint16_t press_anchor;
  uint16_t press_hold_frames;
  bool     is_selecting;
} vyr_text_input_state_t;

/* Calendar state (mirrors clv3_calendar_state_t). */
typedef struct {
  uint16_t year;
  uint8_t  month;   /* 1-12 */
  uint8_t  day;     /* 1-31 */
} vyr_calendar_state_t;

/* ── Input event + widget base ──────────────────────────────────────────── */
typedef enum { VYR_PTR_MOVE, VYR_PTR_DOWN, VYR_PTR_UP, VYR_PTR_WHEEL } vyr_ptr_phase_t;
/* sx, sy: with sub-unit scroll (ctx v3 tail), the pointer's device pixel within
 * its unit (x, y); 0 in whole units. */
typedef struct { vyr_ptr_phase_t phase; int16_t x, y, dx, dy; bool over; uint8_t sx, sy; } vyr_input_event_t;

/* Sub-unit scroll (ctx v3 tail, a host drawing a guest in dp at a scale of 2 or
 * more): k device pixels per unit, and positions along an axis counted in them
 * ("steps"). With k = 1 a step is a unit and every path below is the whole-unit
 * one. */
static inline int32_t vyr__k(void) { return vyr_sub_steps(vyr_context()); }
static inline int32_t vyr__ev_steps(const vyr_input_event_t* e, bool horizontal, int32_t k) {
  const int32_t p = horizontal ? e->x : e->y;
  return k < 2 ? p : p * k + (horizontal ? e->sx : e->sy);
}
static inline int32_t vyr__floordiv(int32_t a, int32_t k) { return a >= 0 ? a / k : -((-a + k - 1) / k); }

/* on_input returns true if it CONSUMED the event. If false, the dispatcher
 * bubbles the event to the next ancestor widget (e.g. a wheel over a button
 * inside a scroll-view bubbles up and scrolls the list). */
typedef bool (*vyr_on_input_fn)(void* widget, const vyr_input_event_t* ev);
typedef struct { vyr_on_input_fn on_input; } vyr_widget_t;   /* must be the FIRST member */

/* Fling (momentum): a released scroll/recycler/tumbler keeps moving with
 * friction decay until it slows below a threshold or hits a limit. There is one
 * active fling at a time (the last-released list); vyr_scroll_animate() advances
 * it each frame. Set by a scroll widget's UP, cleared on the next grab. */
#define VYR_FLING_FACTOR   1.5f      /* release velocity multiplier (clay_lite parity) */
#define VYR_FLING_FRICTION 0.97f     /* per-frame decay */
#define VYR_FLING_STOP     0.5f      /* px/frame below which the fling stops */
static void* vyr__fling_w;
static float vyr__fling_vel, vyr__fling_acc;
static int32_t vyr__fling_k = 1;   /* steps per unit the fling counts in (a scroll view's sub-unit glide) */
/* The flung widget's handles resolve in ONE specific vyr context (the one active
 * when the drag happened). Captured here so vyr_scroll_animate() drives it under
 * the RIGHT context even when the caller left a different one active. Without it,
 * the host shell's per-frame tick (which sets no context before the fling) made
 * the fling resolve the recycler's root in whatever chrome context rendered last
 * → it shifted the wrong pool (navbar offsets drifted; the list never scrolled).
 * Guests are unaffected — they only ever have one context. */
static vyr_ctx_t* vyr__fling_ctx;
static inline void vyr__fling_start(void* w, float vel) { vyr__fling_w = w; vyr__fling_vel = vel; vyr__fling_acc = 0; vyr__fling_ctx = vyr_context(); vyr__fling_k = 1; }
/* A fling whose velocity is in steps (k per unit): a scroll view at sub-unit scroll. */
static inline void vyr__fling_start_k(void* w, float vel, int32_t k) { vyr__fling_start(w, vel); vyr__fling_k = k < 1 ? 1 : k; }
/* VY_GUI_FLING_LIFT_FIX (default 1; the same switch in vyr_widgets.h and
 * clay_lite_v3.c, set it for both with -DVY_GUI_FLING_LIFT_FIX=0/1): the
 * release-speed rules for touch controllers whose last reports before a lift
 * are thin -- found on the ST77922 (LCDWIKI ES3C35P), which skips a report
 * and under-reports the motion as the finger leaves the glass. 0 = the plain
 * estimate, every frame counted as it comes. */
#ifndef VY_GUI_FLING_LIFT_FIX
#define VY_GUI_FLING_LIFT_FIX 1
#endif
#if VY_GUI_FLING_LIFT_FIX
/* Drag velocity: consumed motion per frame, smoothed. A SINGLE frame without
 * motion is held back rather than counted: some touch controllers make a new
 * report only about once per display frame, so a frame now and then sees no
 * new report and the finger "stands still" for it -- the ST77922 (LCDWIKI
 * ES3C35P) skips exactly one report right before every lift, which halved
 * every fling. The held-back frame counts once a second still frame follows
 * (a finger that really stops), so a deliberate stop still kills the fling.
 * And a release whose last motion came straight after a held-back frame flings
 * at the speed from before that motion: on the ST77922 that last report is the
 * weak one of a finger leaving the glass (a 75-120 px/frame flick ending in
 * 23-45), and counting it cut those flings to 45-65% of their peak.
 * Last, the lift tail: when the drag held its speed and then the last one or
 * two motions before the release fell to 0.6 of it or less, the release
 * flings at the speed from before the fall. That is the same chip under-
 * reporting a finger that is leaving the glass (the last report a median 0.31
 * of the flick's peak over 77 logged flicks, the one before it 0.94); a
 * finger does not lose 40% of its speed within one frame and lift. A drag
 * that slows down over three frames or more, or whose speed was already
 * falling before, is NOT touched: it releases at the smoothed speed. */
static uint8_t vyr__vel_still;            /* still frames in a row, this drag */
static bool    vyr__vel_after_still;      /* the last motion followed one held-back frame */
static float   vyr__vel_before;           /* the velocity before that motion */
static int32_t vyr__vel_dref;             /* the last full-speed motion (0 = none) */
static float   vyr__vel_eref;             /* the velocity after it */
static bool    vyr__vel_steady;           /* it kept >= 0.8 of the motion before it */
static uint8_t vyr__vel_weak;             /* motions since, each <= 0.6 of it (0..2) */
static inline int32_t vyr__vel_abs(int32_t v) { return v < 0 ? -v : v; }
static inline float vyr__vel_step(float vel, int32_t moved) {
  if (moved == 0) {
    vyr__vel_after_still = false;
    if (++vyr__vel_still < 2) return vel;            /* one still frame: wait */
    if (vyr__vel_still == 2) vel *= 0.5f;            /* the held-back one counts now */
    vyr__vel_dref = 0; vyr__vel_weak = 0; vyr__vel_steady = false;   /* a real stop */
    return vel * 0.5f;
  }
  vyr__vel_after_still = (vyr__vel_still == 1);
  vyr__vel_before = vel;
  vyr__vel_still = 0;
  vel = vel * 0.5f + (float)moved * 0.5f;
  const int32_t ref = vyr__vel_dref;
  const bool same = (ref > 0 && moved > 0) || (ref < 0 && moved < 0);
  if (same && vyr__vel_weak < 2 && vyr__vel_abs(moved) * 10 <= vyr__vel_abs(ref) * 6) {
    vyr__vel_weak++;                                 /* the fall after a full-speed motion */
  } else {
    vyr__vel_steady = same && vyr__vel_weak == 0 && vyr__vel_abs(moved) * 10 >= vyr__vel_abs(ref) * 8;
    vyr__vel_dref = moved; vyr__vel_eref = vel; vyr__vel_weak = 0;
  }
  return vel;
}
/* The velocity a release flings with (see vyr__vel_step). */
static inline float vyr__vel_release(float vel) {
  float r = vyr__vel_after_still ? vyr__vel_before : vel;
  if (vyr__vel_weak && vyr__vel_steady && vyr__vel_eref * vel > 0 &&
      (vyr__vel_eref < 0 ? -vyr__vel_eref : vyr__vel_eref) > (r < 0 ? -r : r))
    r = vyr__vel_eref;
  return r;
}
static inline void vyr__vel_reset(void) {
  vyr__vel_still = 0; vyr__vel_after_still = false;
  vyr__vel_dref = 0; vyr__vel_weak = 0; vyr__vel_steady = false;
}
#else
/* Drag velocity: consumed motion per frame, smoothed; a release flings at it. */
static inline float vyr__vel_step(float vel, int32_t moved) { return vel * 0.5f + (float)moved * 0.5f; }
static inline float vyr__vel_release(float vel) { return vel; }
static inline void vyr__vel_reset(void) { }
#endif
static inline void vyr__fling_stop(void)  { vyr__fling_w = 0; vyr__fling_vel = 0; vyr__fling_acc = 0; vyr__fling_ctx = 0;
                                            vyr__vel_reset(); }
/* Scroll thumbs that hide when idle (theme scrollbar_hide_delay_ms > 0 and the
 * host calling vyr_thumbs_tick once per frame): a thumb shows while its view
 * moves -- drag, fling, wheel, a scroll by the program -- and hides once the
 * view has been still for the delay and no finger holds it (clv3's rule). It
 * starts hidden; a view put back where it was (vyr_scroll_restore /
 * vyr_recycler_restore: a rebuilt page) has not moved. Without the tick, or
 * with the delay 0, a thumb shows whenever the content overflows, as before.
 * An app with a delay calls vyr_thumbs_tick once before it builds its views
 * (any time base: only differences count; a view built before the clock runs
 * starts with its thumb up and is never hidden until it moves) and then every
 * frame with its clock -- a guest, the frame tick's now_ms.
 * The few thumbs awake at a time are kept here, each with the context its
 * handles resolve in. */
#define VYR_THUMBS_AWAKE 4
typedef struct {
  void*         w;        /* the scroll view or recycler; NULL = a free entry */
  vyr_ctx_t*    ctx;
  vyr_handle_t* thumb;
  bool*         idle;     /* the widget's sb_idle */
  const bool*   held;     /* the widget's dragging: a finger on the view */
  uint32_t      t;        /* when it last moved, host ms */
  uint16_t      delay;
} vyr__awake_t;
static vyr__awake_t vyr__awake[VYR_THUMBS_AWAKE];
static uint32_t     vyr__thumb_now;     /* the host's clock, ms */
static bool         vyr__thumb_clock;   /* a host ticks the clock */

static void vyr__thumb_sleep(vyr__awake_t* a) {   /* hide it now, under its own context */
  vyr_ctx_t* prev = vyr_context();
  if (a->ctx) vyr_use_context(a->ctx);
  *a->idle = true;
  vyr_set_hidden(*a->thumb, true);
  if (prev) vyr_use_context(prev);
  a->w = NULL;
}
static void vyr__thumb_forget_w(const void* w) {   /* a widget built again */
  for (int i = 0; i < VYR_THUMBS_AWAKE; i++) if (vyr__awake[i].w == w) vyr__awake[i].w = NULL;
}
/* The view moved: its thumb shows (the caller places it) until `delay` ms after
 * the last movement. */
static void vyr__thumb_wake(void* w, vyr_handle_t* thumb, bool* idle, const bool* held, uint16_t delay) {
  if (!delay || !vyr__thumb_clock) return;
  *idle = false;
  vyr_ctx_t* c = vyr_context();
  vyr__awake_t* slot = NULL;
  vyr__awake_t* oldest = &vyr__awake[0];
  for (int i = 0; i < VYR_THUMBS_AWAKE; i++) {
    vyr__awake_t* a = &vyr__awake[i];
    if (a->w == w && a->ctx == c) { a->t = vyr__thumb_now; return; }
    if (!a->w) { if (!slot) slot = a; continue; }
    if (vyr__thumb_now - a->t > vyr__thumb_now - oldest->t) oldest = a;
  }
  if (!slot) { vyr__thumb_sleep(oldest); slot = oldest; }   /* full: the stillest one hides early */
  slot->w = w; slot->ctx = c; slot->thumb = thumb; slot->idle = idle; slot->held = held;
  slot->t = vyr__thumb_now; slot->delay = delay;
}
/* Once per frame from the host: the clock, and the thumbs idle for their delay
 * hidden. Held (a finger on the view) or gliding (its fling), a thumb stays. */
static void vyr_thumbs_tick(uint32_t now_ms) {
  vyr__thumb_now = now_ms;
  vyr__thumb_clock = true;
  for (int i = 0; i < VYR_THUMBS_AWAKE; i++) {
    vyr__awake_t* a = &vyr__awake[i];
    if (!a->w) continue;
    if (*a->held || vyr__fling_w == a->w) { a->t = now_ms; continue; }
    if (now_ms - a->t >= a->delay) vyr__thumb_sleep(a);
  }
}
/* Cancel the active fling iff it belongs to `ctx`. Call before tearing down or
 * re-initialising a context (e.g. a screen switch rebuilding the content pool):
 * re-init resets node generations, so a surviving fling's stale widget handle
 * would collide with a freshly-allocated node and drive the rebuilt tree. This
 * is the enforcement of "a fling never reaches a context other than its own".
 * The context's awake thumbs (above) are forgotten with it, for the same
 * reason. */
static inline void vyr_fling_cancel_if(const vyr_ctx_t* ctx) {
  if ((const vyr_ctx_t*)vyr__fling_ctx == ctx) vyr__fling_stop();
  for (int i = 0; i < VYR_THUMBS_AWAKE; i++) if ((const vyr_ctx_t*)vyr__awake[i].ctx == ctx) vyr__awake[i].w = NULL;
}

/* ── Layout helpers ─────────────────────────────────────────────────────── */
static inline vyr_layout_t vyr_layout_auto(void) {
  vyr_layout_t l; memset(&l, 0, sizeof l);
  l.flex_basis = -1; l.width = -1; l.height = -1;
  return l;
}

/* Whole-struct layout in ONE statement (clv3-style): auto defaults
 * (flex_basis/width/height = -1) merged with the caller's designated fields
 * via C's last-initializer-wins rule. Prefer this over vyr_layout_auto() +
 * field stores — a single literal compiles to a bulk constant-template copy
 * (one coalesced bounds window in safe blobs) instead of a memset plus a
 * scatter of individually-checked field stores. */
#if defined(__clang__)
#pragma clang diagnostic ignored "-Winitializer-overrides"   /* the override IS the merge */
#elif defined(__GNUC__)
#pragma GCC diagnostic ignored "-Woverride-init"
#endif
#define VYR_LAYOUT(...) \
  ((vyr_layout_t){ .flex_basis = -1, .width = -1, .height = -1, __VA_ARGS__ })

/* ── Plain building blocks ──────────────────────────────────────────────── */
static inline vyr_handle_t vyr_panel(vyr_handle_t parent, uint16_t style, vyr_layout_t layout) {
  vyr_handle_t h = vyr_create();
  vyr_set_layout(h, layout);
  vyr_set_style(h, style);
  if (vyr_valid(parent)) vyr_insert_child_back(parent, h);
  else                   vyr_add_root(h);
  return h;
}

static inline vyr_handle_t vyr_label(vyr_handle_t parent, const char* text,
                                     uint16_t style, uint8_t font_size) {
  vyr_handle_t h = vyr_create();
  vyr_set_layout(h, vyr_layout_auto());      /* sizes to the text */
  vyr_set_style(h, style);
  vyr_set_text(h, text, 0, font_size);
  vyr_insert_child_back(parent, h);
  return h;
}

static inline void vyr_set_scroll_clip(vyr_handle_t h) {
  vyr_node_t* nd = vyr_resolve(h);
  if (nd) nd->flags.scroll_clip = 1;
}
static inline void vyr_set_floating(vyr_handle_t h, bool f) {
  vyr_node_t* nd = vyr_resolve(h);
  if (nd) nd->flags.floating = f;
}

/* ── Button ─────────────────────────────────────────────────────────────── */
typedef struct {
  vyr_widget_t base;          /* FIRST */
  vyr_handle_t root, label;
  uint16_t s_default, s_hover, s_pressed;
  uint8_t  state;             /* 0 idle, 1 hover, 2 pressed */
  void (*on_click)(void* ud);
  void* ud;
} vyr_button_t;

static bool vyr__button_input(void* wp, const vyr_input_event_t* e) {
  vyr_button_t* b = (vyr_button_t*)wp;
  switch (e->phase) {
    case VYR_PTR_MOVE:
      if (b->state != 2) {
        uint8_t ns = e->over ? 1 : 0;
        if (ns != b->state) { b->state = ns; vyr_set_style(b->root, ns ? b->s_hover : b->s_default); }
      }
      return true;
    case VYR_PTR_DOWN:
      b->state = 2; vyr_set_style(b->root, b->s_pressed);
      return true;
    case VYR_PTR_UP:
      if (e->over) { b->state = 1; vyr_set_style(b->root, b->s_hover); if (b->on_click) b->on_click(b->ud); }
      else         { b->state = 0; vyr_set_style(b->root, b->s_default); }
      return true;
    default: return false;     /* wheel → bubble (e.g. to a scroll-view) */
  }
}

static inline void vyr_button_init(vyr_button_t* b, vyr_handle_t parent,
                                   const char* text, const vyr_theme_t* th) {
  b->base.on_input = vyr__button_input;
  b->s_default = th->btn_default; b->s_hover = th->btn_hover; b->s_pressed = th->btn_pressed;
  b->state = 0; b->on_click = 0; b->ud = 0;
  vyr_layout_t l = VYR_LAYOUT(.flex_dir = VYR_ROW, .align = VYR_ALIGN_CENTER,
                              .justify = VYR_JUSTIFY_CENTER, .padding = { 12, 12, 6, 6 });
  b->root = vyr_create();
  vyr_set_layout(b->root, l);
  vyr_set_style(b->root, b->s_default);
  vyr_set_user(b->root, b);
  if (vyr_valid(parent)) vyr_insert_child_back(parent, b->root); else vyr_add_root(b->root);
  b->label = vyr_label(b->root, text, th->btn_text, th->font_size);
}

static inline void vyr_input_set_exclusive(void* w);   /* defined with the dispatcher below */

/* ── Slider geometry (clv3 parity): thin 8px track + 24px circular thumb that
 *    overhangs it, inside a 24px hit area padded 12px on the scrub axis. The
 *    track/fill/thumb are FLOATING children of the hit-area root, positioned by
 *    apply() at parent.origin + offset (== the floating solve), so a re-solve
 *    reproduces them and a layout-dirty elsewhere can't re-flow/redraw them. ── */
#define VYR_SL_PAD     12
#define VYR_SL_TRACK_T 8
#define VYR_SL_THUMB   24

/* Place a floating slider part: record offset + explicit size (so the solver's
 * floating pass reproduces it) AND write the screen box directly (re-solve-free). */
static inline void vyr__sl_place(vyr_handle_t h, vyr_node_t* root, int16_t ox, int16_t oy, int16_t w, int16_t ht) {
  vyr_node_t* n = vyr_resolve(h);
  if (!n) return;
  if (w < 0) w = 0; if (ht < 0) ht = 0;
  n->layout.offset_x = ox; n->layout.offset_y = oy; n->layout.width = w; n->layout.height = ht;
  n->x = (int16_t)(root->x + ox); n->y = (int16_t)(root->y + oy); n->w = w; n->h = ht;
  /* a 0-size part (e.g. fill at value 0) is simply not emitted (emit's w/h>0
   * gate) — no vyr_set_hidden, which would mark layout-dirty on every toggle. */
}
/* Minimal dirty: the union of a thumb's old+new sweep along one axis, full
 * cross-extent of the hit area. Far smaller than the whole widget box. */
static inline void vyr__sl_dirty_x(vyr_id_t root, vyr_node_t* rt, int16_t old_x, int16_t new_x) {
  int16_t lo = old_x < new_x ? old_x : new_x;
  int16_t hi = (int16_t)((old_x > new_x ? old_x : new_x) + VYR_SL_THUMB);
  vyr_region_add_clipped(root, lo, rt->y, (int16_t)(hi - lo), rt->h);
}
static inline void vyr__sl_dirty_y(vyr_id_t root, vyr_node_t* rt, int16_t old_y, int16_t new_y) {
  int16_t lo = old_y < new_y ? old_y : new_y;
  int16_t hi = (int16_t)((old_y > new_y ? old_y : new_y) + VYR_SL_THUMB);
  vyr_region_add_clipped(root, rt->x, lo, rt->w, (int16_t)(hi - lo));
}

/* ── Slider (clv3_slider_v2: thin track + overhanging round thumb) ───────── */
typedef struct {
  vyr_widget_t base;          /* FIRST */
  vyr_handle_t root, track, fill, thumb;
  int16_t value, vmin, vmax;
  bool    pressed;
  void (*on_change)(void* ud, int16_t value);
  void* ud;
} vyr_slider_t;

static inline void vyr__slider_apply(vyr_slider_t* s) {
  vyr_node_t* rt = vyr_resolve(s->root), *th = vyr_resolve(s->thumb);
  if (!rt || !th || rt->w <= 0) return;
  int16_t usable = (int16_t)(rt->w - 2 * VYR_SL_PAD); if (usable < 0) usable = 0;
  int16_t span = (int16_t)(s->vmax - s->vmin); if (span <= 0) span = 1;
  int16_t fillw = (int16_t)((int32_t)usable * (s->value - s->vmin) / span);
  int16_t ty = (int16_t)((rt->h - VYR_SL_TRACK_T) / 2);
  int16_t old_tx = th->x;
  vyr__sl_place(s->track, rt, VYR_SL_PAD, ty, usable, VYR_SL_TRACK_T);
  vyr__sl_place(s->fill,  rt, VYR_SL_PAD, ty, fillw, VYR_SL_TRACK_T);
  vyr__sl_place(s->thumb, rt, (int16_t)(VYR_SL_PAD + fillw - VYR_SL_THUMB / 2),
                (int16_t)((rt->h - VYR_SL_THUMB) / 2), VYR_SL_THUMB, VYR_SL_THUMB);
  th = vyr_resolve(s->thumb);
  vyr__sl_dirty_x(s->root.id, rt, old_tx, th->x);        /* only the thumb sweep, not the whole bar */
}
static inline void vyr_slider_refresh(vyr_slider_t* s) { vyr__slider_apply(s); }

static inline void vyr_slider_set_value(vyr_slider_t* s, int16_t value) {
  if (value < s->vmin) value = s->vmin;
  if (value > s->vmax) value = s->vmax;
  if (value == s->value) return;
  s->value = value; vyr__slider_apply(s);
  if (s->on_change) s->on_change(s->ud, value);
}
static inline void vyr__slider_set_from_x(vyr_slider_t* s, int16_t x) {
  vyr_node_t* rt = vyr_resolve(s->root);
  if (!rt || rt->w <= 0) return;
  int16_t usable = (int16_t)(rt->w - 2 * VYR_SL_PAD); if (usable <= 0) usable = 1;
  int16_t rel = (int16_t)(x - rt->x - VYR_SL_PAD);
  if (rel < 0) rel = 0; if (rel > usable) rel = usable;
  int16_t span = (int16_t)(s->vmax - s->vmin);
  vyr_slider_set_value(s, (int16_t)(s->vmin + (int32_t)rel * span / usable));
}
static bool vyr__slider_input(void* wp, const vyr_input_event_t* e) {
  vyr_slider_t* s = (vyr_slider_t*)wp;
  switch (e->phase) {
    case VYR_PTR_DOWN: s->pressed = true;  vyr__slider_set_from_x(s, e->x); return true;
    case VYR_PTR_MOVE: if (s->pressed)     vyr__slider_set_from_x(s, e->x); return true;
    case VYR_PTR_UP:   s->pressed = false; return true;
    default: return false;
  }
}
static inline void vyr_slider_init(vyr_slider_t* s, vyr_handle_t parent,
                                   int16_t vmin, int16_t vmax, int16_t value,
                                   int16_t width, int16_t height, const vyr_theme_t* th) {
  s->base.on_input = vyr__slider_input;
  s->vmin = vmin; s->vmax = vmax; s->value = value; s->pressed = false; s->on_change = 0; s->ud = 0;
  vyr_layout_t l = VYR_LAYOUT(.width = width, .height = height ? height : 24);
  s->root = vyr_create(); vyr_set_layout(s->root, l); vyr_set_style(s->root, VYR_STYLE_NONE); vyr_set_user(s->root, s);  /* transparent hit area */
  if (vyr_valid(parent)) vyr_insert_child_back(parent, s->root); else vyr_add_root(s->root);
  s->track = vyr_create(); vyr_set_style(s->track, th->sl_track); vyr_set_floating(s->track, true); vyr_insert_child_back(s->root, s->track);
  s->fill  = vyr_create(); vyr_set_style(s->fill,  th->sl_fill);  vyr_set_floating(s->fill,  true); vyr_insert_child_back(s->root, s->fill);
  s->thumb = vyr_create(); vyr_set_style(s->thumb, th->sl_thumb); vyr_set_floating(s->thumb, true); vyr_insert_child_back(s->root, s->thumb);
}

/* ── Slider bar (clv3_slider: thick 32px track with a 24px fill, no thumb) ── */
typedef struct {
  vyr_widget_t base;          /* FIRST */
  vyr_handle_t root, fill;
  int16_t value, vmin, vmax, pad;
  bool    pressed;
  void (*on_change)(void* ud, int16_t value);
  void* ud;
} vyr_slider_bar_t;

static inline void vyr__slider_bar_apply(vyr_slider_bar_t* s) {
  vyr_node_t* rt = vyr_resolve(s->root), *fl = vyr_resolve(s->fill);
  if (!rt || !fl || rt->w <= 0) return;
  int16_t usable = (int16_t)(rt->w - 2 * s->pad); if (usable < 0) usable = 0;
  int16_t span = (int16_t)(s->vmax - s->vmin); if (span <= 0) span = 1;
  int16_t fillw = (int16_t)((int32_t)usable * (s->value - s->vmin) / span);
  int16_t old_w = fl->w;                                   /* track the fill edge that moved */
  fl->x = (int16_t)(rt->x + s->pad); fl->y = (int16_t)(rt->y + 4);
  fl->w = fillw; fl->h = (int16_t)(rt->h - 8); fl->layout.flex_basis = fillw;  /* 0-width fill simply isn't emitted */
  int16_t a = old_w < fillw ? old_w : fillw, b = old_w > fillw ? old_w : fillw;
  vyr_region_add_clipped(s->root.id, (int16_t)(rt->x + s->pad + a - 4), fl->y,
                         (int16_t)(b - a + 8), fl->h);      /* only the swept fill edge (+rounded margin) */
}
static inline void vyr_slider_bar_refresh(vyr_slider_bar_t* s) { vyr__slider_bar_apply(s); }
static inline void vyr_slider_bar_set_value(vyr_slider_bar_t* s, int16_t value) {
  if (value < s->vmin) value = s->vmin; if (value > s->vmax) value = s->vmax;
  if (value == s->value) return;
  s->value = value; vyr__slider_bar_apply(s);
  if (s->on_change) s->on_change(s->ud, value);
}
static inline void vyr__slider_bar_from_x(vyr_slider_bar_t* s, int16_t x) {
  vyr_node_t* rt = vyr_resolve(s->root);
  if (!rt || rt->w <= 0) return;
  int16_t usable = (int16_t)(rt->w - 2 * s->pad); if (usable <= 0) usable = 1;
  int16_t rel = (int16_t)(x - rt->x - s->pad);
  if (rel < 0) rel = 0; if (rel > usable) rel = usable;
  vyr_slider_bar_set_value(s, (int16_t)(s->vmin + (int32_t)rel * (s->vmax - s->vmin) / usable));
}
static bool vyr__slider_bar_input(void* wp, const vyr_input_event_t* e) {
  vyr_slider_bar_t* s = (vyr_slider_bar_t*)wp;
  switch (e->phase) {
    case VYR_PTR_DOWN: s->pressed = true;  vyr__slider_bar_from_x(s, e->x); return true;
    case VYR_PTR_MOVE: if (s->pressed)     vyr__slider_bar_from_x(s, e->x); return true;
    case VYR_PTR_UP:   s->pressed = false; return true;
    default: return false;
  }
}
static inline void vyr_slider_bar_init(vyr_slider_bar_t* s, vyr_handle_t parent,
    int16_t vmin, int16_t vmax, int16_t value, int16_t width, const vyr_theme_t* th) {
  s->base.on_input = vyr__slider_bar_input;
  s->vmin = vmin; s->vmax = vmax; s->value = value; s->pressed = false; s->on_change = 0; s->ud = 0;
  s->pad = th->slider_pad > 0 ? th->slider_pad : 4;
  vyr_layout_t l = VYR_LAYOUT(.flex_dir = VYR_ROW, .align = VYR_ALIGN_CENTER,
                              .width = width, .height = 32,
                              .padding = { s->pad, s->pad, 4, 4 });
  s->root = vyr_create(); vyr_set_layout(s->root, l); vyr_set_style(s->root, th->sl_track); vyr_set_user(s->root, s);
  if (vyr_valid(parent)) vyr_insert_child_back(parent, s->root); else vyr_add_root(s->root);
  s->fill = vyr_create(); vyr_set_style(s->fill, th->sl_fill);
  vyr_set_layout(s->fill, VYR_LAYOUT(.flex_basis = 0, .height = 24));
  vyr_insert_child_back(s->root, s->fill);
}

/* ── Range slider (clv3_range_slider: thin track + two overhanging thumbs) ── */
typedef struct {
  vyr_widget_t base;
  vyr_handle_t root, track, fill, thumb_lo, thumb_hi;
  int16_t lo, hi, vmin, vmax;
  int8_t  active;            /* -1 none, 0 lo, 1 hi (being dragged) */
  void (*on_change)(void* ud, int16_t lo, int16_t hi);
  void* ud;
} vyr_range_t;

static inline void vyr__range_apply(vyr_range_t* r) {
  vyr_node_t* rt = vyr_resolve(r->root);
  if (!rt || rt->w <= 0) return;
  vyr_node_t* nl0 = vyr_resolve(r->thumb_lo), *nh0 = vyr_resolve(r->thumb_hi);
  int16_t old_lo = nl0 ? nl0->x : rt->x, old_hi = nh0 ? nh0->x : rt->x;
  int16_t usable = (int16_t)(rt->w - 2 * VYR_SL_PAD); if (usable < 0) usable = 0;
  int16_t span = (int16_t)(r->vmax - r->vmin); if (span <= 0) span = 1;
  int16_t lo_off = (int16_t)((int32_t)usable * (r->lo - r->vmin) / span);
  int16_t hi_off = (int16_t)((int32_t)usable * (r->hi - r->vmin) / span);
  int16_t ty = (int16_t)((rt->h - VYR_SL_TRACK_T) / 2), thy = (int16_t)((rt->h - VYR_SL_THUMB) / 2);
  vyr__sl_place(r->track, rt, VYR_SL_PAD, ty, usable, VYR_SL_TRACK_T);
  vyr__sl_place(r->fill,  rt, (int16_t)(VYR_SL_PAD + lo_off), ty, (int16_t)(hi_off - lo_off), VYR_SL_TRACK_T);
  vyr__sl_place(r->thumb_lo, rt, (int16_t)(VYR_SL_PAD + lo_off - VYR_SL_THUMB / 2), thy, VYR_SL_THUMB, VYR_SL_THUMB);
  vyr__sl_place(r->thumb_hi, rt, (int16_t)(VYR_SL_PAD + hi_off - VYR_SL_THUMB / 2), thy, VYR_SL_THUMB, VYR_SL_THUMB);
  vyr__sl_dirty_x(r->root.id, rt, old_lo, vyr_resolve(r->thumb_lo)->x);   /* only the thumb(s) that moved */
  vyr__sl_dirty_x(r->root.id, rt, old_hi, vyr_resolve(r->thumb_hi)->x);
}
static inline void vyr_range_refresh(vyr_range_t* r) { vyr__range_apply(r); }
static inline int16_t vyr__range_val(vyr_range_t* r, int16_t x) {
  vyr_node_t* rt = vyr_resolve(r->root);
  if (!rt || rt->w <= 0) return r->vmin;
  int16_t usable = (int16_t)(rt->w - 2 * VYR_SL_PAD); if (usable <= 0) usable = 1;
  int16_t rel = (int16_t)(x - rt->x - VYR_SL_PAD);
  if (rel < 0) rel = 0; if (rel > usable) rel = usable;
  return (int16_t)(r->vmin + (int32_t)rel * (r->vmax - r->vmin) / usable);
}
static inline void vyr__range_set(vyr_range_t* r, int16_t v) {
  if (r->active == 0) { if (v > r->hi) v = r->hi; r->lo = v; }
  else if (r->active == 1) { if (v < r->lo) v = r->lo; r->hi = v; }
  vyr__range_apply(r);
  if (r->on_change) r->on_change(r->ud, r->lo, r->hi);
}
static bool vyr__range_input(void* wp, const vyr_input_event_t* e) {
  vyr_range_t* r = (vyr_range_t*)wp;
  switch (e->phase) {
    case VYR_PTR_DOWN: {
      int16_t v = vyr__range_val(r, e->x);
      int16_t dlo = (int16_t)(v - r->lo), dhi = (int16_t)(v - r->hi);
      if (dlo < 0) dlo = (int16_t)-dlo; if (dhi < 0) dhi = (int16_t)-dhi;
      r->active = (dlo <= dhi) ? 0 : 1;          /* grab the nearer thumb */
      vyr__range_set(r, v); return true;
    }
    case VYR_PTR_MOVE: if (r->active >= 0) vyr__range_set(r, vyr__range_val(r, e->x)); return true;
    case VYR_PTR_UP:   r->active = -1; return true;
    default: return false;
  }
}
static inline void vyr_range_init(vyr_range_t* r, vyr_handle_t parent,
    int16_t vmin, int16_t vmax, int16_t lo, int16_t hi,
    int16_t width, int16_t height, const vyr_theme_t* th) {
  r->base.on_input = vyr__range_input;
  r->vmin = vmin; r->vmax = vmax; r->lo = lo; r->hi = hi; r->active = -1; r->on_change = 0; r->ud = 0;
  vyr_layout_t l = VYR_LAYOUT(.width = width, .height = height ? height : 24);
  r->root = vyr_create(); vyr_set_layout(r->root, l); vyr_set_style(r->root, VYR_STYLE_NONE); vyr_set_user(r->root, r);  /* transparent hit area */
  if (vyr_valid(parent)) vyr_insert_child_back(parent, r->root); else vyr_add_root(r->root);
  r->track    = vyr_create(); vyr_set_style(r->track,    th->sl_track); vyr_set_floating(r->track,    true); vyr_insert_child_back(r->root, r->track);
  r->fill     = vyr_create(); vyr_set_style(r->fill,     th->sl_fill);  vyr_set_floating(r->fill,     true); vyr_insert_child_back(r->root, r->fill);
  r->thumb_lo = vyr_create(); vyr_set_style(r->thumb_lo, th->sl_thumb); vyr_set_floating(r->thumb_lo, true); vyr_insert_child_back(r->root, r->thumb_lo);
  r->thumb_hi = vyr_create(); vyr_set_style(r->thumb_hi, th->sl_thumb); vyr_set_floating(r->thumb_hi, true); vyr_insert_child_back(r->root, r->thumb_hi);
}

/* ── Vertical slider (clv3_slider_vertical: thin track, fill from bottom,
 *    24px overhanging thumb; top = max) ──────────────────────────────────── */
typedef struct {
  vyr_widget_t base;
  vyr_handle_t root, track, fill, thumb;
  int16_t value, vmin, vmax;
  bool pressed;
  void (*on_change)(void* ud, int16_t value);
  void* ud;
} vyr_vslider_t;

static inline void vyr__vslider_apply(vyr_vslider_t* s) {
  vyr_node_t* rt = vyr_resolve(s->root);
  if (!rt || rt->h <= 0) return;
  vyr_node_t* t0 = vyr_resolve(s->thumb); int16_t old_y = t0 ? t0->y : rt->y;
  int16_t usable = (int16_t)(rt->h - 2 * VYR_SL_PAD); if (usable < 0) usable = 0;
  int16_t span = (int16_t)(s->vmax - s->vmin); if (span <= 0) span = 1;
  int16_t frac = (int16_t)((int32_t)usable * (s->value - s->vmin) / span);   /* fill height from bottom */
  int16_t tx = (int16_t)((rt->w - VYR_SL_TRACK_T) / 2), top = (int16_t)(VYR_SL_PAD + usable - frac);
  vyr__sl_place(s->track, rt, tx, VYR_SL_PAD, VYR_SL_TRACK_T, usable);
  vyr__sl_place(s->fill,  rt, tx, top, VYR_SL_TRACK_T, frac);
  vyr__sl_place(s->thumb, rt, (int16_t)((rt->w - VYR_SL_THUMB) / 2),
                (int16_t)(top - VYR_SL_THUMB / 2), VYR_SL_THUMB, VYR_SL_THUMB);
  vyr__sl_dirty_y(s->root.id, rt, old_y, vyr_resolve(s->thumb)->y);   /* only the thumb sweep */
}
static inline void vyr_vslider_refresh(vyr_vslider_t* s) { vyr__vslider_apply(s); }
static inline void vyr__vslider_from_y(vyr_vslider_t* s, int16_t y) {
  vyr_node_t* rt = vyr_resolve(s->root);
  if (!rt || rt->h <= 0) return;
  int16_t usable = (int16_t)(rt->h - 2 * VYR_SL_PAD); if (usable <= 0) usable = 1;
  int16_t rel = (int16_t)(y - rt->y - VYR_SL_PAD);
  if (rel < 0) rel = 0; if (rel > usable) rel = usable;
  int16_t off = (int16_t)(usable - rel);              /* invert: top = max */
  int16_t v = (int16_t)(s->vmin + (int32_t)off * (s->vmax - s->vmin) / usable);
  if (v != s->value) { s->value = v; vyr__vslider_apply(s); if (s->on_change) s->on_change(s->ud, v); }
}
static bool vyr__vslider_input(void* wp, const vyr_input_event_t* e) {
  vyr_vslider_t* s = (vyr_vslider_t*)wp;
  switch (e->phase) {
    case VYR_PTR_DOWN: s->pressed = true; vyr_input_set_exclusive(s); vyr__vslider_from_y(s, e->y); return true;
    case VYR_PTR_MOVE: if (s->pressed)    vyr__vslider_from_y(s, e->y); return true;
    case VYR_PTR_UP:   s->pressed = false; return true;
    default: return false;
  }
}
static inline void vyr_vslider_init(vyr_vslider_t* s, vyr_handle_t parent,
    int16_t vmin, int16_t vmax, int16_t value, int16_t width, int16_t height, const vyr_theme_t* th) {
  s->base.on_input = vyr__vslider_input;
  s->vmin = vmin; s->vmax = vmax; s->value = value; s->pressed = false; s->on_change = 0; s->ud = 0;
  vyr_layout_t l = VYR_LAYOUT(.flex_dir = VYR_COL, .width = width ? width : 24, .height = height);
  s->root = vyr_create(); vyr_set_layout(s->root, l); vyr_set_style(s->root, VYR_STYLE_NONE); vyr_set_user(s->root, s);  /* transparent hit area */
  if (vyr_valid(parent)) vyr_insert_child_back(parent, s->root); else vyr_add_root(s->root);
  s->track = vyr_create(); vyr_set_style(s->track, th->sl_track); vyr_set_floating(s->track, true); vyr_insert_child_back(s->root, s->track);
  s->fill  = vyr_create(); vyr_set_style(s->fill,  th->sl_fill);  vyr_set_floating(s->fill,  true); vyr_insert_child_back(s->root, s->fill);
  s->thumb = vyr_create(); vyr_set_style(s->thumb, th->sl_thumb); vyr_set_floating(s->thumb, true); vyr_insert_child_back(s->root, s->thumb);
}

/* ── Helpers shared by widgets ──────────────────────────────────────────── */
static inline vyr_handle_t vyr__child(vyr_handle_t parent, uint16_t style, vyr_layout_t l) {
  vyr_handle_t h = vyr_create();
  vyr_set_layout(h, l); vyr_set_style(h, style);
  vyr_insert_child_back(parent, h);
  return h;
}
/* point inside a node's current screen box? */
static inline bool vyr__pt_in_node(vyr_handle_t h, int16_t x, int16_t y) {
  vyr_node_t* n = vyr_resolve(h);
  return n && x >= n->x && x < n->x + n->w && y >= n->y && y < n->y + n->h;
}

/* ── Section (titled card) ──────────────────────────────────────────────── */
/* Returns the content column to which the caller adds children. */
static vyr_handle_t vyr_section(vyr_handle_t parent, const char* title,
                                       const vyr_theme_t* th) {
  vyr_handle_t card = vyr_panel(parent, th->card_bg,
      VYR_LAYOUT(.flex_dir = VYR_COL, .align = VYR_ALIGN_STRETCH, .gap = 8,
                 .padding = { 12, 12, 10, 10 }));
  if (title && *title) vyr_label(card, title, th->text_dark, th->font_size);   /* clv3 section title = font_size (18) */
  vyr_layout_t lb = VYR_LAYOUT(.flex_dir = VYR_COL, .align = VYR_ALIGN_STRETCH, .gap = 8);
  /* Content body is TRANSPARENT — the card above already paints card_bg, so an
   * opaque body here would re-fill the identical color (invisible overdraw).
   * Matches clv3_section's STYLE_NONE inner container. */
  return vyr__child(card, VYR_STYLE_NONE, lb);       /* content body */
}

/* ── Badge (small pill label) ───────────────────────────────────────────── */
static vyr_handle_t vyr_badge(vyr_handle_t parent, const char* text,
                                     const vyr_theme_t* th) {
  vyr_handle_t b = vyr_panel(parent, th->badge_bg,
      VYR_LAYOUT(.flex_dir = VYR_ROW, .align = VYR_ALIGN_CENTER,
                 .justify = VYR_JUSTIFY_CENTER, .padding = { 8, 8, 2, 2 }));
  vyr_label(b, text, th->badge_text, th->small_font);
  return b;
}

/* ── Progress bar ───────────────────────────────────────────────────────── */
typedef struct { vyr_handle_t root, fill; int16_t w, h; } vyr_progress_t;
static void vyr_progress_set(vyr_progress_t* p, float v) {  /* v in [0,1] */
  if (v < 0) v = 0; if (v > 1) v = 1;
  vyr_node_t* fl = vyr_resolve(p->fill);
  vyr_node_t* rt = vyr_resolve(p->root);
  if (!fl || !rt) return;
  int16_t fw = (int16_t)(v * (float)rt->w);
  fl->w = fw; fl->x = rt->x; fl->y = rt->y; fl->h = rt->h;
  fl->layout.flex_basis = fw;
  vyr_region_add_clipped(p->root.id, rt->x, rt->y, rt->w, rt->h);   /* small, explicit, clipped */
}
static void vyr_progress_init(vyr_progress_t* p, vyr_handle_t parent,
                                     int16_t width, int16_t height, float v,
                                     const vyr_theme_t* th) {
  p->w = width; p->h = height;
  p->root = vyr_panel(parent, th->step_track,
      VYR_LAYOUT(.flex_dir = VYR_ROW, .width = width, .height = height));
  p->fill = vyr__child(p->root, th->step_active,
      VYR_LAYOUT(.flex_basis = (int16_t)(v * (float)width), .height = height));
}

/* ── Step indicator (clv3_step_indicator: dots joined by progress lines) ─── *
 * Full-width row of 10px dots with grow-lines between them. Dots i<=current and
 * lines i<current are "active" (step_active), the rest step_track. Stateful so
 * the caller can advance `current` (e.g. a Next-Step button). */
typedef struct {
  vyr_handle_t root, dots[VYR_MAX_CELLS], lines[VYR_MAX_CELLS];
  uint8_t  total;
  uint16_t s_active, s_track;
} vyr_steps_t;

static void vyr_steps_set(vyr_steps_t* s, uint8_t current) {
  for (uint8_t i = 0; i < s->total; i++) {
    vyr_set_style(s->dots[i], i <= current ? s->s_active : s->s_track);
    if (i + 1 < s->total) vyr_set_style(s->lines[i], i < current ? s->s_active : s->s_track);
  }
}
static void vyr_steps_init(vyr_steps_t* s, vyr_handle_t parent, uint8_t total,
                                  uint8_t current, const vyr_theme_t* th) {
  s->total = total > VYR_MAX_CELLS ? VYR_MAX_CELLS : total;
  s->s_active = th->step_active; s->s_track = th->step_track;
  s->root = vyr_panel(parent, th->card_bg,
      VYR_LAYOUT(.flex_dir = VYR_ROW, .align = VYR_ALIGN_CENTER, .gap = 5));  /* full width via parent ALIGN_STRETCH */
  for (uint8_t i = 0; i < s->total; i++) {
    s->dots[i] = vyr__child(s->root, i <= current ? th->step_active : th->step_track,
                            VYR_LAYOUT(.width = 10, .height = 10));
    if (i + 1 < s->total) {
      s->lines[i] = vyr__child(s->root, i < current ? th->step_active : th->step_track,
                               VYR_LAYOUT(.flex_grow = 1, .flex_basis = 0, .height = 2));
    }
  }
}

/* ── Strength meter (signal-strength staircase) ─────────────────────────── */
#define VYR_METER_MAX 8
typedef struct { vyr_handle_t bars[VYR_METER_MAX]; uint8_t total; } vyr_strength_meter_t;

/* Light the first round(value*total) bars, dim the rest — paint-only, O(total).
 * Call from a slider on_change to make the meter track the value live. */
static inline void vyr_strength_meter_set(vyr_strength_meter_t* m, float value, const vyr_theme_t* th) {
  if (value < 0) value = 0; if (value > 1) value = 1;
  uint8_t on = (uint8_t)(value * (float)m->total + 0.5f); if (on > m->total) on = m->total;
  for (uint8_t i = 0; i < m->total; i++)
    vyr_set_style(m->bars[i], i < on ? th->meter_on : th->meter_off);
}
/* clv3 parity: narrow fixed-width bars of INCREASING height, bottom-aligned — the
 * signal staircase (not equal-height fill). Row fits its content; center via parent. */
static inline vyr_handle_t vyr_strength_meter_init(vyr_strength_meter_t* m, vyr_handle_t parent,
                                           uint8_t total, float value, const vyr_theme_t* th) {
  if (total > VYR_METER_MAX) total = VYR_METER_MAX;
  m->total = total;
  vyr_handle_t row = vyr_panel(parent, VYR_STYLE_NONE,        /* transparent — bars are the visual */
      VYR_LAYOUT(.flex_dir = VYR_ROW, .gap = 3, .height = 24,
                 .align = VYR_ALIGN_END));                    /* 24 tall, bars hug the bottom */
  for (uint8_t i = 0; i < total; i++)
    m->bars[i] = vyr__child(row, th->meter_off,
                            VYR_LAYOUT(.width = 6, .height = (int16_t)(6 + i * 3)));
  vyr_strength_meter_set(m, value, th);                       /* light the lit bars */
  return row;
}

/* ── Icon button (a button with an icon glyph) ──────────────────────────── */
static void vyr_icon_button_init(vyr_button_t* b, vyr_handle_t parent,
                                        const char* icon, uint8_t size, const vyr_theme_t* th) {
  vyr_button_init(b, parent, icon, th);
  vyr_set_text(b->label, icon, 0, size);
}

/* ── Checkbox ───────────────────────────────────────────────────────────── */
typedef struct {
  vyr_widget_t base;
  vyr_handle_t root, box, mark, label;
  bool checked;
  uint16_t s_box, s_checked;
  void (*on_change)(void* ud, bool checked);
  void* ud;
} vyr_checkbox_t;

static void vyr__checkbox_apply(vyr_checkbox_t* c) {
  vyr_set_style(c->box, c->checked ? c->s_checked : c->s_box);
  vyr_set_hidden(c->mark, !c->checked);
}
static bool vyr__checkbox_input(void* wp, const vyr_input_event_t* e) {
  vyr_checkbox_t* c = (vyr_checkbox_t*)wp;
  if (e->phase == VYR_PTR_UP && e->over) {
    c->checked = !c->checked; vyr__checkbox_apply(c);
    if (c->on_change) c->on_change(c->ud, c->checked);
  }
  return e->phase != VYR_PTR_WHEEL;
}
static void vyr_checkbox_init(vyr_checkbox_t* c, vyr_handle_t parent,
                                     const char* label, bool checked, const vyr_theme_t* th) {
  c->base.on_input = vyr__checkbox_input; c->checked = checked;
  c->s_box = th->chk_box; c->s_checked = th->chk_checked; c->on_change = 0; c->ud = 0;
  /* Full-width settings row: label on the left, box pushed to the right edge. */
  c->root = vyr_panel(parent, th->card_bg,
      VYR_LAYOUT(.flex_dir = VYR_ROW, .align = VYR_ALIGN_CENTER,
                 .justify = VYR_JUSTIFY_BETWEEN, .gap = 8, .padding = { 0, 0, 2, 2 }));
  vyr_set_user(c->root, c);
  c->label = vyr_label(c->root, label, th->text_dark, th->font_size);
  c->box = vyr__child(c->root, checked ? th->chk_checked : th->chk_box,
      VYR_LAYOUT(.width = 24, .height = 24, .flex_dir = VYR_ROW,
                 .align = VYR_ALIGN_CENTER, .justify = VYR_JUSTIFY_CENTER));
  c->mark = vyr_label(c->box, "\xE2\x9C\x93", th->text_light, th->small_font);   /* ✓ */
  if (!checked) vyr_set_hidden(c->mark, true);
}

/* ── Switch ─────────────────────────────────────────────────────────────── */
typedef struct {
  vyr_widget_t base;
  vyr_handle_t root, track, thumb;
  bool on;
  uint16_t s_off, s_on;
  int16_t travel;          /* thumb x offset when on */
  void (*on_change)(void* ud, bool on);
  void* ud;
} vyr_switch_t;

static void vyr__switch_apply(vyr_switch_t* s) {
  vyr_set_style(s->track, s->on ? s->s_on : s->s_off);
  vyr_node_t* tk = vyr_resolve(s->track);
  vyr_node_t* tb = vyr_resolve(s->thumb);
  if (tk && tb) {
    int16_t base = (int16_t)(tk->x + 3);
    tb->x = s->on ? (int16_t)(base + s->travel) : base;
    tb->layout.offset_x = s->on ? s->travel : 0;
    vyr_region_add_clipped(s->track.id, tk->x, tk->y, tk->w, tk->h);
  }
}
static bool vyr__switch_input(void* wp, const vyr_input_event_t* e) {
  vyr_switch_t* s = (vyr_switch_t*)wp;
  if (e->phase == VYR_PTR_UP && e->over) {
    s->on = !s->on; vyr__switch_apply(s);
    if (s->on_change) s->on_change(s->ud, s->on);
  }
  return e->phase != VYR_PTR_WHEEL;
}
static void vyr_switch_init(vyr_switch_t* s, vyr_handle_t parent, const char* label,
                                   bool on, const vyr_theme_t* th) {
  s->base.on_input = vyr__switch_input; s->on = on;
  s->s_off = th->sw_off; s->s_on = th->sw_on; s->on_change = 0; s->ud = 0;
  int16_t w = 44, h = 24, thumb = 18;
  s->travel = (int16_t)(w - thumb - 6);
  /* Full-width settings row: label left, track right (whole row toggles). */
  s->root = vyr_panel(parent, th->card_bg,
      VYR_LAYOUT(.flex_dir = VYR_ROW, .align = VYR_ALIGN_CENTER,
                 .justify = VYR_JUSTIFY_BETWEEN, .padding = { 0, 0, 2, 2 }));
  vyr_set_user(s->root, s);
  if (label && *label) vyr_label(s->root, label, th->text_dark, th->font_size);
  s->track = vyr__child(s->root, on ? th->sw_on : th->sw_off,
      VYR_LAYOUT(.flex_dir = VYR_ROW, .align = VYR_ALIGN_CENTER,
                 .width = w, .height = h, .padding = { 3, 3, 3, 3 }));
  s->thumb = vyr__child(s->track, th->sw_thumb,
      VYR_LAYOUT(.width = thumb, .height = thumb, .offset_x = on ? s->travel : 0));
}

/* ── Segmented control / pill tabs (row, select one) ────────────────────── */
typedef struct {
  vyr_widget_t base;
  vyr_handle_t root;
  vyr_handle_t cells[VYR_MAX_CELLS];
  uint8_t  count, selected;
  uint16_t s_off, s_on;
  void (*on_change)(void* ud, uint8_t index);
  void* ud;
} vyr_segmented_t;

static inline void vyr__segmented_apply(vyr_segmented_t* s) {
  for (uint8_t i = 0; i < s->count; i++)
    vyr_set_style(s->cells[i], i == s->selected ? s->s_on : s->s_off);
}
static bool vyr__segmented_input(void* wp, const vyr_input_event_t* e) {
  vyr_segmented_t* s = (vyr_segmented_t*)wp;
  if (e->phase == VYR_PTR_WHEEL) return false;
  if (e->phase != VYR_PTR_UP || !e->over) return true;
  for (uint8_t i = 0; i < s->count; i++)
    if (vyr__pt_in_node(s->cells[i], e->x, e->y)) {
      if (i != s->selected) { s->selected = i; vyr__segmented_apply(s); if (s->on_change) s->on_change(s->ud, i); }
      break;
    }
  return true;
}
static void vyr__segmented_init_styled(vyr_segmented_t* s, vyr_handle_t parent,
    const char** labels, uint8_t count, uint8_t selected,
    uint16_t bg, uint16_t off, uint16_t on, const vyr_theme_t* th) {
  s->base.on_input = vyr__segmented_input;
  s->count = count > VYR_MAX_CELLS ? VYR_MAX_CELLS : count; s->selected = selected;
  s->s_off = off; s->s_on = on; s->on_change = 0; s->ud = 0;
  s->root = vyr_panel(parent, bg,
      VYR_LAYOUT(.flex_dir = VYR_ROW, .gap = VYR_SEG_INSET,
                 .padding = { VYR_SEG_INSET, VYR_SEG_INSET, VYR_SEG_INSET, VYR_SEG_INSET }));
  vyr_set_user(s->root, s);
  for (uint8_t i = 0; i < s->count; i++) {
    s->cells[i] = vyr__child(s->root, i == selected ? on : off,
        VYR_LAYOUT(.flex_grow = 1, .flex_basis = 0, .flex_dir = VYR_ROW,
                   .align = VYR_ALIGN_CENTER, .justify = VYR_JUSTIFY_CENTER,
                   .padding = { 10, 10, 6, 6 }));
    vyr_label(s->cells[i], labels[i], th->text_dark, th->small_font);
  }
}
static inline void vyr_segmented_init(vyr_segmented_t* s, vyr_handle_t parent,
    const char** labels, uint8_t count, uint8_t selected, const vyr_theme_t* th) {
  vyr__segmented_init_styled(s, parent, labels, count, selected, th->seg_bg, th->seg_bg, th->seg_active, th);
}
static inline void vyr_tabs_init(vyr_segmented_t* s, vyr_handle_t parent,
    const char** labels, uint8_t count, uint8_t selected, const vyr_theme_t* th) {
  vyr__segmented_init_styled(s, parent, labels, count, selected, th->card_bg, th->card_bg, th->tab_pill, th);
}

/* ── Radio group (column of ◦ label cells, select one) ──────────────────── */
typedef struct {
  vyr_widget_t base;
  vyr_handle_t root;
  vyr_handle_t cells[VYR_MAX_CELLS];
  vyr_handle_t dots[VYR_MAX_CELLS];
  uint8_t  count, selected;
  uint16_t s_off, s_on;
  void (*on_change)(void* ud, uint8_t index);
  void* ud;
} vyr_radio_t;

static inline void vyr__radio_apply(vyr_radio_t* r) {
  for (uint8_t i = 0; i < r->count; i++)        /* the 22×22 dot itself toggles on/off (clv3) */
    vyr_set_style(r->dots[i], i == r->selected ? r->s_on : r->s_off);
}
static bool vyr__radio_input(void* wp, const vyr_input_event_t* e) {
  vyr_radio_t* r = (vyr_radio_t*)wp;
  if (e->phase == VYR_PTR_WHEEL) return false;
  if (e->phase != VYR_PTR_UP || !e->over) return true;
  for (uint8_t i = 0; i < r->count; i++)
    if (vyr__pt_in_node(r->cells[i], e->x, e->y)) {
      if (i != r->selected) { r->selected = i; vyr__radio_apply(r); if (r->on_change) r->on_change(r->ud, i); }
      break;
    }
  return true;
}
static void vyr_radio_init(vyr_radio_t* r, vyr_handle_t parent,
    const char* const* labels, uint8_t count, uint8_t selected, const vyr_theme_t* th) {
  r->base.on_input = vyr__radio_input;
  r->count = count > VYR_MAX_CELLS ? VYR_MAX_CELLS : count; r->selected = selected;
  r->s_off = th->rad_off; r->s_on = th->rad_on; r->on_change = 0; r->ud = 0;
  r->root = vyr_panel(parent, th->card_bg,
      VYR_LAYOUT(.flex_dir = VYR_COL, .align = VYR_ALIGN_START, .gap = 6));
  vyr_set_user(r->root, r);
  for (uint8_t i = 0; i < r->count; i++) {
    r->cells[i] = vyr__child(r->root, VYR_STYLE_NONE,    /* transparent FIT row: dot + label */
        VYR_LAYOUT(.flex_dir = VYR_ROW, .align = VYR_ALIGN_CENTER, .gap = 6));
    r->dots[i] = vyr__child(r->cells[i], i == selected ? th->rad_on : th->rad_off,
        VYR_LAYOUT(.width = 22, .height = 22));          /* the radio dot itself */
    vyr_label(r->cells[i], labels[i], th->text_dark, th->font_size);
  }
}

/* ── Stepper (− value +) ────────────────────────────────────────────────── */
typedef struct {
  vyr_widget_t base;
  vyr_handle_t root, dec, inc, value_lbl;
  int16_t  value, vmin, vmax;
  uint8_t  font;
  char     buf[12];
  void (*on_change)(void* ud, int16_t value);
  void* ud;
} vyr_stepper_t;

static inline void vyr__stepper_refresh(vyr_stepper_t* s) {
  snprintf(s->buf, sizeof s->buf, "%d", s->value);
  vyr_set_text(s->value_lbl, s->buf, 0, s->font);
}
static bool vyr__stepper_input(void* wp, const vyr_input_event_t* e) {
  vyr_stepper_t* s = (vyr_stepper_t*)wp;
  if (e->phase == VYR_PTR_WHEEL) return false;
  if (e->phase != VYR_PTR_UP || !e->over) return true;
  int16_t nv = s->value;
  if (vyr__pt_in_node(s->dec, e->x, e->y)) nv--;
  else if (vyr__pt_in_node(s->inc, e->x, e->y)) nv++;
  if (nv < s->vmin) nv = s->vmin; if (nv > s->vmax) nv = s->vmax;
  if (nv != s->value) { s->value = nv; vyr__stepper_refresh(s); if (s->on_change) s->on_change(s->ud, nv); }
  return true;
}
static inline vyr_handle_t vyr__step_btn(vyr_handle_t parent, const char* glyph, const vyr_theme_t* th) {
  vyr_handle_t b = vyr__child(parent, th->btn_default,
      VYR_LAYOUT(.width = 32, .height = 32, .flex_dir = VYR_ROW,
                 .align = VYR_ALIGN_CENTER, .justify = VYR_JUSTIFY_CENTER));
  vyr_label(b, glyph, th->btn_text, th->font_size);
  return b;
}
static void vyr_stepper_init(vyr_stepper_t* s, vyr_handle_t parent,
    int16_t value, int16_t vmin, int16_t vmax, const vyr_theme_t* th) {
  s->base.on_input = vyr__stepper_input;
  s->value = value; s->vmin = vmin; s->vmax = vmax; s->font = th->font_size; s->on_change = 0; s->ud = 0;
  s->root = vyr_panel(parent, th->card_bg,
      VYR_LAYOUT(.flex_dir = VYR_ROW, .align = VYR_ALIGN_CENTER, .gap = 4));
  vyr_set_user(s->root, s);
  s->dec = vyr__step_btn(s->root, "-", th);
  vyr_handle_t box = vyr__child(s->root, th->input_box,            /* white value box (clv3) */
      VYR_LAYOUT(.width = 48, .height = 32, .flex_dir = VYR_ROW,
                 .align = VYR_ALIGN_CENTER, .justify = VYR_JUSTIFY_CENTER));
  snprintf(s->buf, sizeof s->buf, "%d", value);
  s->value_lbl = vyr_label(box, s->buf, th->text_dark, th->font_size);
  s->inc = vyr__step_btn(s->root, "+", th);
}

/* ── Rating (row of ★, click to set) ────────────────────────────────────── */
typedef struct {
  vyr_widget_t base;
  vyr_handle_t root;
  vyr_handle_t stars[VYR_MAX_CELLS];
  uint8_t  count, value;
  uint16_t s_on, s_off;
  void (*on_change)(void* ud, uint8_t value);
  void* ud;
} vyr_rating_t;

static inline void vyr__rating_apply(vyr_rating_t* r) {
  for (uint8_t i = 0; i < r->count; i++)
    vyr_set_style(r->stars[i], i < r->value ? r->s_on : r->s_off);
}
static bool vyr__rating_input(void* wp, const vyr_input_event_t* e) {
  vyr_rating_t* r = (vyr_rating_t*)wp;
  if (e->phase == VYR_PTR_WHEEL) return false;
  if (e->phase != VYR_PTR_UP || !e->over) return true;
  for (uint8_t i = 0; i < r->count; i++)
    if (vyr__pt_in_node(r->stars[i], e->x, e->y)) {
      uint8_t nv = (uint8_t)(i + 1);
      if (nv != r->value) { r->value = nv; vyr__rating_apply(r); if (r->on_change) r->on_change(r->ud, nv); }
      break;
    }
  return true;
}
static void vyr_rating_init(vyr_rating_t* r, vyr_handle_t parent,
    uint8_t count, uint8_t value, const vyr_theme_t* th) {
  r->base.on_input = vyr__rating_input;
  r->count = count > VYR_MAX_CELLS ? VYR_MAX_CELLS : count; r->value = value;
  r->s_on = th->rating_filled; r->s_off = th->rating_empty; r->on_change = 0; r->ud = 0;
  r->root = vyr_panel(parent, th->card_bg, VYR_LAYOUT(.flex_dir = VYR_ROW, .gap = 6));
  vyr_set_user(r->root, r);
  for (uint8_t i = 0; i < r->count; i++) {
    /* The star glyph IS the styled node — its style's text_color (filled/empty)
     * is what recolors on change; re-styling a wrapper cell would do nothing. */
    r->stars[i] = vyr_label(r->root, "\xE2\x98\x85", i < value ? th->rating_filled : th->rating_empty, th->font_size);
  }
}

/* ── Chip (label + × close) ─────────────────────────────────────────────── */
typedef struct {
  vyr_widget_t base;
  vyr_handle_t root, close;
  bool removed;
  void (*on_close)(void* ud);
  void* ud;
} vyr_chip_t;

static bool vyr__chip_input(void* wp, const vyr_input_event_t* e) {
  vyr_chip_t* c = (vyr_chip_t*)wp;
  if (e->phase == VYR_PTR_UP && e->over && vyr__pt_in_node(c->close, e->x, e->y)) {
    vyr_set_hidden(c->root, true); c->removed = true;
    if (c->on_close) c->on_close(c->ud);
  }
  return e->phase != VYR_PTR_WHEEL;
}
static void vyr_chip_init(vyr_chip_t* c, vyr_handle_t parent, const char* label,
    const vyr_theme_t* th) {
  c->base.on_input = vyr__chip_input; c->removed = false; c->on_close = 0; c->ud = 0;
  c->root = vyr_panel(parent, th->chip_bg,
      VYR_LAYOUT(.flex_dir = VYR_ROW, .align = VYR_ALIGN_CENTER, .gap = 6,
                 .padding = { 10, 8, 4, 4 }));
  vyr_set_user(c->root, c);
  vyr_label(c->root, label, th->text_dark, th->small_font);
  c->close = vyr__child(c->root, th->chip_close,
      VYR_LAYOUT(.width = 16, .height = 16, .flex_dir = VYR_ROW,
                 .align = VYR_ALIGN_CENTER, .justify = VYR_JUSTIFY_CENTER));
  vyr_label(c->close, "\xC3\x97", th->text_dark, th->small_font);            /* × */
}

/* ── Accordion (header toggles content; returns content body) ───────────── */
typedef struct {
  vyr_widget_t base;
  vyr_handle_t root, header, content;
  bool open;
  void (*on_toggle)(void* ud, bool open);
  void* ud;
} vyr_accordion_t;

static bool vyr__accordion_input(void* wp, const vyr_input_event_t* e) {
  vyr_accordion_t* a = (vyr_accordion_t*)wp;
  if (e->phase == VYR_PTR_UP && e->over && vyr__pt_in_node(a->header, e->x, e->y)) {
    a->open = !a->open; vyr_set_hidden(a->content, !a->open);
    if (a->on_toggle) a->on_toggle(a->ud, a->open);
  }
  return e->phase != VYR_PTR_WHEEL;
}
static vyr_handle_t vyr_accordion_init(vyr_accordion_t* a, vyr_handle_t parent,
    const char* title, bool open, const vyr_theme_t* th) {
  a->base.on_input = vyr__accordion_input; a->open = open; a->on_toggle = 0; a->ud = 0;
  a->root = vyr_panel(parent, th->card_bg,
      VYR_LAYOUT(.flex_dir = VYR_COL, .align = VYR_ALIGN_STRETCH, .gap = 2));
  vyr_set_user(a->root, a);
  a->header = vyr__child(a->root, th->accordion_hdr,
      VYR_LAYOUT(.flex_dir = VYR_ROW, .align = VYR_ALIGN_CENTER, .padding = { 12, 12, 8, 8 }));
  vyr_label(a->header, title, th->text_dark, th->font_size);
  a->content = vyr__child(a->root, VYR_STYLE_NONE,        /* root paints card_bg */
      VYR_LAYOUT(.flex_dir = VYR_COL, .align = VYR_ALIGN_STRETCH, .gap = 6,
                 .padding = { 12, 12, 8, 8 }));
  if (!open) vyr_set_hidden(a->content, true);
  return a->content;
}

/* ── Select (dropdown: box shows the choice; tap expands an inline list) ── */
typedef struct {
  vyr_widget_t base;
  vyr_handle_t root, box, box_label, list;
  vyr_handle_t items[VYR_MAX_CELLS];
  const char** options;
  uint8_t  count, selected;
  bool     expanded;
  uint8_t  font;
  void (*on_change)(void* ud, uint8_t index);
  void* ud;
} vyr_select_t;

static inline void vyr__select_apply(vyr_select_t* s) {
  vyr_set_text(s->box_label, s->options[s->selected], 0, s->font);
  vyr_set_hidden(s->list, !s->expanded);
}
static bool vyr__select_input(void* wp, const vyr_input_event_t* e) {
  vyr_select_t* s = (vyr_select_t*)wp;
  if (e->phase == VYR_PTR_WHEEL) return false;
  if (e->phase != VYR_PTR_UP || !e->over) return true;
  if (s->expanded) {                                /* pick an item, or collapse */
    for (uint8_t i = 0; i < s->count; i++)
      if (vyr__pt_in_node(s->items[i], e->x, e->y)) {
        bool changed = (i != s->selected);
        s->selected = i; s->expanded = false; vyr__select_apply(s);
        if (changed && s->on_change) s->on_change(s->ud, i);
        return true;
      }
    s->expanded = false; vyr__select_apply(s);
    return true;
  }
  if (vyr__pt_in_node(s->box, e->x, e->y)) { s->expanded = true; vyr__select_apply(s); }
  return true;
}
static void vyr_select_init(vyr_select_t* s, vyr_handle_t parent,
    const char** options, uint8_t count, uint8_t selected, const vyr_theme_t* th) {
  s->base.on_input = vyr__select_input;
  s->options = options; s->count = count > VYR_MAX_CELLS ? VYR_MAX_CELLS : count;
  s->selected = selected; s->expanded = false; s->font = th->font_size; s->on_change = 0; s->ud = 0;
  s->root = vyr_panel(parent, th->card_bg,
      VYR_LAYOUT(.flex_dir = VYR_COL, .align = VYR_ALIGN_STRETCH, .gap = 4));
  vyr_set_user(s->root, s);
  s->box = vyr__child(s->root, th->sel_box,
      VYR_LAYOUT(.flex_dir = VYR_ROW, .align = VYR_ALIGN_CENTER,
                 .justify = VYR_JUSTIFY_BETWEEN, .padding = { 10, 10, 8, 8 }));
  s->box_label = vyr_label(s->box, options[selected], th->text_dark, th->font_size);
  vyr_label(s->box, "\xE2\x96\xBE", th->text_dark, th->small_font);     /* ▾ caret */
  s->list = vyr__child(s->root, VYR_STYLE_NONE,        /* root paints card_bg */
      VYR_LAYOUT(.flex_dir = VYR_COL, .align = VYR_ALIGN_STRETCH, .gap = 2));
  for (uint8_t i = 0; i < s->count; i++) {
    s->items[i] = vyr__child(s->list, th->sel_item,
        VYR_LAYOUT(.flex_dir = VYR_ROW, .align = VYR_ALIGN_CENTER,
                   .padding = { 10, 10, 6, 6 }));
    vyr_label(s->items[i], options[i], th->text_dark, th->small_font);
  }
  vyr_set_hidden(s->list, true);
}

/* ── Text input: one line of text, edited at a caret ───────────────────────── *
 * A tap focuses the field and puts the caret where the finger lifted; on a
 * focused field a press or a drag moves the caret. One field holds the keys at
 * a time: focusing another (a tap or vyr_text_input_focus) blurs the first, a
 * press anywhere else blurs it too.
 *
 * Keys arrive via vyr_key() (the consumer feeds platform key events). vyr-local
 * key codes deliberately mirror the platform's VY_KEY_* values so the consumer
 * can forward raw codes without translation, while the GUI lib stays decoupled.
 * Text is UTF-8: typing inserts at the caret (control characters are dropped;
 * what does not fit is cut at a character), Backspace deletes the character
 * before the caret, Left / Right step a character, Escape leaves the field,
 * Enter calls on_submit (when set).
 *
 * The text scrolls sideways so the caret stays in view with a little of the
 * text on either side, never past the text's end, and goes back to its start
 * when the field loses the focus. The scroll needs the field's laid-out width:
 * a field focused before its first layout settles at the next vyr_input_ex
 * after the solve (the dispatcher passes the key holder VYR_KEY_SYNC each frame,
 * and the field re-works its scroll only when its width changed).
 *
 * App code: vyr_text_input_focus / _blur, _set_text, _refresh (after editing
 * st->buffer itself), _set_mask, _set_placeholder; on_change / on_submit. */
static inline void vyr_set_key_focus(void* w, bool (*cb)(void*, uint32_t, const char*),
                                     void (*blur)(void*));   /* defined with the dispatcher below */
static inline void* vyr_key_focus(void);                     /* the widget holding the keys, or NULL */
#define VYR_KEY_BACKSPACE 8u
#define VYR_KEY_ENTER     13u
#define VYR_KEY_ESCAPE    27u
#define VYR_KEY_LEFT      0x25u
#define VYR_KEY_RIGHT     0x27u
#define VYR_KEY_SYNC      0xFFFFFF01u   /* not a key: the dispatcher's per-frame call to the key holder */

typedef struct {
  vyr_widget_t base;
  vyr_handle_t root, text_lbl, cursor;
  vyr_text_input_state_t* st;
  bool     focused;
  uint8_t  font;
  int16_t  scroll_x;          /* horizontal text scroll (>=0) so the caret stays in view */
  uint16_t s_box, s_focus;
  char*    mask;              /* a secret field: one '*' per character shown from here */
  uint16_t mask_cap;          /* (vyr_text_input_set_mask; NULL shows the text)        */
  /* -- since the caret / focus rework -- */
  vyr_ctx_t*   ctx;           /* the context the field's nodes live in */
  vyr_handle_t hint;          /* the placeholder's label (vyr_text_input_set_placeholder), or none */
  uint16_t     s_hint;        /* its style (the theme's input_placeholder) */
  int16_t      laid_w;        /* the field's width the scroll was worked out for (0: not laid out) */
  bool         pressed;       /* a press on the field is in flight */
  void       (*on_change)(void* ud);   /* the text changed by typing or Backspace */
  void       (*on_submit)(void* ud);   /* Enter */
  void*        ud;
} vyr_text_input_t;

/* UTF-8 steps: the start of the character before `at`, the end of the one at `at`. */
static inline uint16_t vyr__u8_prev(const char* s, uint16_t at) {
  if (!at) return 0;
  uint16_t i = (uint16_t)(at - 1u);
  while (i > 0 && ((uint8_t)s[i] & 0xC0u) == 0x80u) i--;
  return i;
}
static inline uint16_t vyr__u8_next(const char* s, uint16_t at, uint16_t len) {
  if (at >= len) return len;
  uint16_t i = (uint16_t)(at + 1u);
  while (i < len && ((uint8_t)s[i] & 0xC0u) == 0x80u) i++;
  return i;
}

/* Run with the field's own context active (a blur can come from a press in
 * another context); returns the one to restore. */
static inline vyr_ctx_t* vyr__ti_enter(const vyr_text_input_t* ti) {
  vyr_ctx_t* prev = vyr_context();
  if (ti->ctx && ti->ctx != prev) vyr_use_context(ti->ctx);
  return prev;
}
static inline void vyr__ti_leave(const vyr_text_input_t* ti, vyr_ctx_t* prev) {
  if (ti->ctx && ti->ctx != prev && prev) vyr_use_context(prev);
}

/* What the box shows: the text, or for a secret field one '*' per character
 * (UTF-8 aware); *cur is the caret's index into what is shown. */
static inline const char* vyr__ti_shown(vyr_text_input_t* ti, uint16_t* len, uint16_t* cur) {
  vyr_text_input_state_t* st = ti->st;
  if (!st->buffer) { *len = 0; *cur = 0; return ""; }
  if (!ti->mask || !ti->mask_cap) { *len = st->len; *cur = st->cursor; return st->buffer; }
  uint16_t n = 0, c = 0;
  for (uint16_t i = 0; i < st->len; i++) {
    if (((uint8_t)st->buffer[i] & 0xC0u) == 0x80u) continue;   /* a continuation byte */
    if (i < st->cursor) c++;
    if ((uint16_t)(n + 1u) < ti->mask_cap) ti->mask[n++] = '*';
  }
  ti->mask[n] = 0;
  *len = n;
  *cur = c < n ? c : n;
  return ti->mask;
}

static inline int16_t vyr__ti_measure(vyr_ctx_t* c, const char* s, uint16_t n, uint8_t font) {
  int16_t w = 0, h = 0;
  if (n && c && c->measure) c->measure(c->font, s, n, font, &w, &h);
  return w;
}

/* The caret's index into what is shown nearest x (pixels from the text's
 * start): a binary search over character boundaries, a measure per step. */
static inline uint16_t vyr__ti_index_at(vyr_ctx_t* c, const char* s, uint16_t len, uint8_t font,
                                        int16_t full_w, int16_t x) {
  if (!len || x <= 0) return 0;
  if (x >= full_w) return len;
  uint16_t lo = 0, hi = len;                 /* width(lo) <= x < width(hi) */
  int16_t wlo = 0, whi = full_w;
  for (;;) {
    uint16_t mid = (uint16_t)((lo + hi) / 2u);
    while (mid > lo && ((uint8_t)s[mid] & 0xC0u) == 0x80u) mid--;
    if (mid <= lo) mid = vyr__u8_next(s, lo, len);
    if (mid >= hi) break;                    /* lo and hi are neighbouring characters */
    const int16_t w = vyr__ti_measure(c, s, mid, font);
    if (w <= x) { lo = mid; wlo = w; } else { hi = mid; whi = w; }
  }
  return (x - wlo <= whi - x) ? lo : hi;
}

static inline void vyr__ti_apply(vyr_text_input_t* ti) {
  vyr_ctx_t* prev = vyr__ti_enter(ti);
  vyr_text_input_state_t* st = ti->st;
  if (st->buffer) {                          /* the caret on a character's start, inside the text */
    if (st->cursor > st->len) st->cursor = st->len;
    while (st->cursor > 0 && st->cursor < st->len && ((uint8_t)st->buffer[st->cursor] & 0xC0u) == 0x80u) st->cursor--;
  } else st->cursor = st->len = 0;
  uint16_t len, cur;
  const char* shown = vyr__ti_shown(ti, &len, &cur);
  vyr_set_text(ti->text_lbl, shown, len, ti->font);   /* measures it (the full width below) */
  if (vyr_valid(ti->hint)) vyr_set_hidden(ti->hint, len != 0);
  vyr_ctx_t* c = vyr_context();
  vyr_node_t* rt = vyr_resolve(ti->root), *lbl = vyr_resolve(ti->text_lbl);
  if (c && rt && lbl) {
    const vyr_text_t* tx = vyr__text(c, lbl);
    const int16_t tw = (tx && len) ? tx->w : 0;   /* what is shown, its full width */
    const int16_t cw = cur >= len ? tw : vyr__ti_measure(c, shown, cur, ti->font);   /* up to the caret */
    const vyr_padding_t pad = rt->layout.padding;
    const int16_t avail = (int16_t)(rt->w - pad.left - pad.right);
    vyr_node_t* cn = vyr_resolve(ti->cursor);
    const int16_t caret_w = (cn && cn->layout.width > 0) ? cn->layout.width : 2;
    int16_t sx = ti->focused ? ti->scroll_x : 0;
    ti->laid_w = rt->w;
    if (ti->focused && rt->w > 0 && avail > 0) {
      /* Some of the text on each side of the caret stays in view: up to a
       * font size of it, at most a quarter of the box. */
      int16_t m = ti->font;
      if (m > avail / 4) m = (int16_t)(avail / 4);
      const int16_t after = (int16_t)(tw - cw);
      const int16_t right = (int16_t)(avail - caret_w - (after < m ? after : m));
      if (cw - sx > right) sx = (int16_t)(cw - right);
      const int16_t left = cw < m ? cw : m;
      if (cw - sx < left) sx = (int16_t)(cw - left);
      /* Never past the text's end (the solver clamps a scroll the same way). */
      const int16_t over = (int16_t)(tw - avail);
      if (sx > over) sx = over;
    } else if (rt->w <= 0) sx = 0;           /* not laid out yet: VYR_KEY_SYNC settles it */
    if (sx < 0) sx = 0;
    ti->scroll_x = sx;
    vyr_set_scroll(ti->root, (int16_t)-sx, 0);   /* the label moves; the floating caret does not */
    /* The caret, centred on the line as the label is (the box's own height
     * when it has one: right before the first layout as well). */
    const int16_t bh = rt->layout.height > 0 ? rt->layout.height : rt->h;
    const int16_t ch = (cn && cn->layout.height > 0) ? cn->layout.height : ti->font;
    int16_t cy = (int16_t)(pad.top + (bh - pad.top - pad.bottom - ch) / 2);
    if (cy < 0) cy = 0;
    vyr_set_offset(ti->cursor, (int16_t)(pad.left + cw - sx), cy);
  }
  vyr_set_hidden(ti->cursor, !ti->focused);
  vyr__ti_leave(ti, prev);
}

/* Insert UTF-8 text at the caret: control characters dropped, as much as fits
 * (cut at a character). True if anything went in. */
static inline bool vyr__ti_insert(vyr_text_input_state_t* st, const char* text) {
  const uint16_t room = (uint16_t)(st->cap - 1u - st->len);
  uint16_t n = 0;
  for (int pass = 0; pass < 2; pass++) {
    uint16_t o = 0;
    for (const uint8_t* p = (const uint8_t*)text; *p;) {
      const uint8_t b = *p;
      const uint16_t cl = b < 0x80u ? 1u : (b & 0xE0u) == 0xC0u ? 2u : (b & 0xF0u) == 0xE0u ? 3u
                        : (b & 0xF8u) == 0xF0u ? 4u : 0u;
      if (!cl) { p++; continue; }                          /* a stray continuation / bad lead byte */
      uint16_t k = 1;
      while (k < cl && (p[k] & 0xC0u) == 0x80u) k++;
      if (k < cl) { p += k; continue; }                    /* a cut-off sequence */
      if (cl == 1 && (b < 0x20u || b == 0x7Fu)) { p++; continue; }   /* Tab, newline, ... */
      if (pass == 0) {
        if ((uint16_t)(n + cl) > room) break;
        n = (uint16_t)(n + cl);
      } else {
        if ((uint16_t)(o + cl) > n) break;
        memcpy(st->buffer + st->cursor + o, p, cl);
        o = (uint16_t)(o + cl);
      }
      p += cl;
    }
    if (pass == 0) {
      if (!n) return false;
      memmove(st->buffer + st->cursor + n, st->buffer + st->cursor, (size_t)(st->len - st->cursor));
    }
  }
  st->len = (uint16_t)(st->len + n); st->cursor = (uint16_t)(st->cursor + n); st->buffer[st->len] = 0;
  return true;
}

static void vyr__ti_blur(void* wp);
static inline void vyr_text_input_blur(vyr_text_input_t* ti);
static bool vyr__ti_key(void* wp, uint32_t code, const char* text) {
  vyr_text_input_t* ti = (vyr_text_input_t*)wp;
  vyr_text_input_state_t* st = ti->st;
  if (code == VYR_KEY_SYNC) {                /* each frame: settle the scroll once laid out / resized */
    if (vyr_context() != ti->ctx || !ti->focused) return false;
    const vyr_node_t* rt = vyr_resolve(ti->root);
    if (rt && rt->w != ti->laid_w) vyr__ti_apply(ti);
    return true;
  }
  if (!st->buffer || !st->cap) return false;
  bool edit = false;
  if (code == 0) {
    if (!text || !text[0]) return false;
    edit = vyr__ti_insert(st, text);
  } else if (code == VYR_KEY_BACKSPACE) {
    if (st->cursor > 0) {
      const uint16_t from = vyr__u8_prev(st->buffer, st->cursor);
      memmove(st->buffer + from, st->buffer + st->cursor, (size_t)(st->len - st->cursor));
      st->len = (uint16_t)(st->len - (st->cursor - from)); st->cursor = from; st->buffer[st->len] = 0;
      edit = true;
    }
  } else if (code == VYR_KEY_LEFT) {
    st->cursor = vyr__u8_prev(st->buffer, st->cursor);
  } else if (code == VYR_KEY_RIGHT) {
    st->cursor = vyr__u8_next(st->buffer, st->cursor, st->len);
  } else if (code == VYR_KEY_ENTER) {
    if (ti->on_submit) ti->on_submit(ti->ud);
    return true;
  } else if (code == VYR_KEY_ESCAPE) {
    vyr_text_input_blur(ti);
    return true;
  } else {
    return false;
  }
  vyr__ti_apply(ti);
  if (edit && ti->on_change) ti->on_change(ti->ud);
  return true;
}
/* The look of a field without the focus (the key holder is the caller's to
 * clear: vyr_text_input_blur does both). The text goes back to its start. */
static void vyr__ti_blur(void* wp) {
  vyr_text_input_t* ti = (vyr_text_input_t*)wp;
  vyr_ctx_t* prev = vyr__ti_enter(ti);
  ti->focused = false; ti->pressed = false; ti->scroll_x = 0;
  vyr_set_style(ti->root, ti->s_box); vyr_set_hidden(ti->cursor, true);
  vyr_set_scroll(ti->root, 0, 0);
  vyr__ti_leave(ti, prev);
}
/* Give the field the keys (another field holding them loses them) and show
 * its caret. */
static inline void vyr_text_input_focus(vyr_text_input_t* ti) {
  vyr_set_key_focus(ti, vyr__ti_key, vyr__ti_blur);
  vyr_ctx_t* prev = vyr__ti_enter(ti);
  ti->focused = true; vyr_set_style(ti->root, ti->s_focus);
  vyr__ti_leave(ti, prev);
  vyr__ti_apply(ti);
}
static inline void vyr_text_input_blur(vyr_text_input_t* ti) {
  if (vyr_key_focus() == ti) vyr_set_key_focus(0, 0, 0);   /* blurs it */
  else if (ti->focused) vyr__ti_blur(ti);
}
/* The caret to the character boundary nearest x (context coordinates). */
static inline void vyr__ti_caret_at(vyr_text_input_t* ti, int16_t x) {
  vyr_text_input_state_t* st = ti->st;
  if (!st->buffer) return;
  vyr_ctx_t* prev = vyr__ti_enter(ti);
  vyr_ctx_t* c = vyr_context();
  const vyr_node_t* rt = vyr_resolve(ti->root), *lbl = vyr_resolve(ti->text_lbl);
  if (c && rt && lbl) {
    uint16_t len, cur;
    const char* shown = vyr__ti_shown(ti, &len, &cur);
    const vyr_text_t* tx = vyr__text(c, lbl);
    const int16_t tw = (tx && len) ? tx->w : vyr__ti_measure(c, shown, len, ti->font);
    const int16_t lx = (int16_t)(x - rt->x - rt->layout.padding.left + ti->scroll_x);
    uint16_t i = vyr__ti_index_at(c, shown, len, ti->font, tw, lx);
    if (ti->mask && ti->mask_cap) {          /* the i-th character's start in the text itself */
      uint16_t b = 0;
      for (uint16_t k = 0; k < i && b < st->len; k++) b = vyr__u8_next(st->buffer, b, st->len);
      i = b;
    }
    st->cursor = i;
  }
  vyr__ti_leave(ti, prev);
  vyr__ti_apply(ti);
}
static bool vyr__ti_input(void* wp, const vyr_input_event_t* e) {
  vyr_text_input_t* ti = (vyr_text_input_t*)wp;
  switch (e->phase) {
    case VYR_PTR_DOWN:                       /* a focused field: the caret follows the finger from here */
      ti->pressed = true;
      if (ti->focused) vyr__ti_caret_at(ti, e->x);
      return true;
    case VYR_PTR_MOVE:
      if (ti->pressed && ti->focused) vyr__ti_caret_at(ti, e->x);
      return true;
    case VYR_PTR_UP: {                       /* a tap: the focus, the caret where it lifted */
      const bool was = ti->pressed;
      ti->pressed = false;
      if (was && e->over) {                  /* (not a press a scroll took over: over is false) */
        if (!ti->focused) vyr_text_input_focus(ti);
        vyr__ti_caret_at(ti, e->x);
      }
      return true;
    }
    default:
      return false;                          /* a wheel goes on to a scroll view */
  }
}
/* A secret field (a password): the box shows one '*' per character, kept in
 * buf (cap bytes, owned by the caller as long as the field). NULL shows the
 * text again. */
static inline void vyr_text_input_set_mask(vyr_text_input_t* ti, char* buf, uint16_t cap) {
  ti->mask = buf;
  ti->mask_cap = buf ? cap : 0;
  vyr__ti_apply(ti);
}
/* Shown in the theme's input_placeholder style while the field is empty
 * (borrowed: the caller keeps `text` alive); NULL removes it. */
static inline void vyr_text_input_set_placeholder(vyr_text_input_t* ti, const char* text) {
  vyr_ctx_t* prev = vyr__ti_enter(ti);
  if (!text) {
    if (vyr_valid(ti->hint)) vyr_destroy(ti->hint);
    ti->hint = VYR_NULL_HANDLE;
  } else if (vyr_valid(ti->hint)) {
    vyr_set_text(ti->hint, text, 0, ti->font);
  } else {
    ti->hint = vyr_label(ti->root, text, ti->s_hint, ti->font);
    vyr_move_to_front(ti->cursor);           /* the caret paints over it */
  }
  vyr__ti_leave(ti, prev);
  vyr__ti_apply(ti);
}
/* The text replaced (cut at a character to fit), the caret at its end. */
static inline void vyr_text_input_set_text(vyr_text_input_t* ti, const char* text) {
  vyr_text_input_state_t* st = ti->st;
  if (!st->buffer || !st->cap) return;
  st->len = st->cursor = 0; st->buffer[0] = 0;
  if (text) vyr__ti_insert(st, text);
  ti->scroll_x = 0;
  vyr__ti_apply(ti);
}
/* After the app changed st->buffer itself: the length again, the caret kept
 * inside it, the box redrawn. */
static inline void vyr_text_input_refresh(vyr_text_input_t* ti) {
  vyr_text_input_state_t* st = ti->st;
  if (st->buffer && st->cap) { st->buffer[st->cap - 1] = 0; st->len = (uint16_t)strlen(st->buffer); }
  vyr__ti_apply(ti);
}

/* The state both builders (here and vyr_text_input_finit) share. */
static inline void vyr__ti_setup(vyr_text_input_t* ti, vyr_text_input_state_t* st, const vyr_theme_t* th) {
  ti->base.on_input = vyr__ti_input; ti->st = st; ti->focused = false; ti->font = th->font_size; ti->scroll_x = 0;
  ti->mask = NULL; ti->mask_cap = 0;
  ti->s_box = th->input_box; ti->s_focus = th->input_focus; ti->s_hint = th->input_placeholder;
  ti->ctx = vyr_context(); ti->hint = VYR_NULL_HANDLE; ti->laid_w = 0; ti->pressed = false;
  ti->on_change = 0; ti->on_submit = 0; ti->ud = 0;
  if (st->buffer && st->cap) { st->buffer[st->cap - 1] = 0; st->len = (uint16_t)strlen(st->buffer); st->cursor = st->len; }
  else { st->len = st->cursor = 0; }
}

static void vyr_text_input_init(vyr_text_input_t* ti, vyr_handle_t parent,
    vyr_text_input_state_t* st, const vyr_theme_t* th) {
  vyr__ti_setup(ti, st, th);
  ti->root = vyr_panel(parent, th->input_box,
      VYR_LAYOUT(.flex_dir = VYR_ROW, .align = VYR_ALIGN_CENTER,
                 .height = (int16_t)(th->font_size + 16), .padding = { 10, 10, 0, 0 }));
  vyr_set_user(ti->root, ti);
  vyr_set_scroll_clip(ti->root);               /* clip overflowing text to the box; scroll horizontally */
  ti->text_lbl = vyr_label(ti->root, st->buffer ? st->buffer : "", th->text_dark, th->font_size);
  ti->cursor = vyr_create();
  vyr_set_layout(ti->cursor, VYR_LAYOUT(.width = 2, .height = th->font_size));
  vyr_set_style(ti->cursor, th->input_cursor);
  vyr_set_floating(ti->cursor, true);          /* positioned by offset in vyr__ti_apply, not flow */
  vyr_insert_child_back(ti->root, ti->cursor);
  vyr_set_hidden(ti->cursor, true);
}

/* ── Scroll-view (clipped viewport + draggable content + scrollbar) ───────
 *    Axis-generic: vertical (default, COL content, thumb on the right edge) or
 *    horizontal (ROW content, thumb on the bottom edge). `scroll` is <= 0 and
 *    shifts the content along the active axis.
 *
 *    The padding rule (every scroller in the repo): the viewport (root) and
 *    whatever holds it carry no padding; the content and its children do. The
 *    thumb sits flush with the viewport's trailing edge (clv3 parity: a view as
 *    wide as the screen has it on the screen's edge, as far from the content as
 *    it can be), in a track of thumb + margin -- the margin is the gap between
 *    the thumb and the content -- and while the thumb can show, the content's
 *    trailing padding never falls below that track, so the thumb is never drawn
 *    over content.
 *    The track stays when nothing overflows (a stable gutter: no reflow when the
 *    content starts to scroll). Glass insets (round or rounded displays) are
 *    not padding: they size and place the viewport itself. ──────────────── */
typedef struct {
  vyr_widget_t base;
  vyr_handle_t root, content, thumb;
  int16_t scroll;            /* <= 0; content shifted by -scroll along the axis */
  bool    dragging;
  bool    horizontal;        /* false = vertical (default), true = horizontal */
  int32_t drag_p0, drag_s0;  /* pointer-at-press along the axis + scroll-at-press, in steps (drag_k per unit) */
  float   vel;               /* smoothed drag velocity (steps/frame) → fling on release */
  uint8_t sub;               /* sub-unit scroll: steps past `scroll` toward 0 (0 in whole units) */
  uint8_t drag_k;            /* steps per unit at the press (1: whole units) */
  bool    hide_thumb;        /* no thumb, drag-scroll only (e.g. a nav strip):
                              * set with vyr_scroll_set_thumb, which drops the track */
  uint8_t sb_w, sb_m;        /* thumb thickness, its gap to the content (theme)    */
  vyr_padding_t pad;         /* the caller's content padding, before the track     */
  void* ud;
  uint16_t sb_hide_ms;       /* theme scrollbar_hide_delay_ms (0: the thumb never idles) */
  uint8_t  sb_min_div;       /* theme scrollbar_min_div */
  bool     sb_idle;          /* still for the delay: the thumb is hidden */
#if VYR_LENS
  vyr_thumb_place_fn thumb_fn;   /* the owner places the thumb (NULL: the bar in its track) */
  void*    thumb_ud;
  vyr_handle_t lens_h[VYR_LENS_ROWS];   /* the rows vyr_scroll_lens has sized: those on show, and those just gone */
  int16_t  lens_w[VYR_LENS_ROWS];       /* ... and the width each was built with */
  uint8_t  lens_n;
#endif
} vyr_scroll_t;

#define VYR_SCROLLBAR_W_DEFAULT 5
#define VYR_SCROLLBAR_M_DEFAULT 2
static inline uint8_t vyr__sb_w(const vyr_theme_t* th) {
  return (th && th->scrollbar_w) ? th->scrollbar_w : (uint8_t)VYR_SCROLLBAR_W_DEFAULT;
}
static inline uint8_t vyr__sb_m(const vyr_theme_t* th) {
  return (th && th->scrollbar_margin) ? th->scrollbar_margin : (uint8_t)VYR_SCROLLBAR_M_DEFAULT;
}
/* The thumb's track along a view's trailing edge: the thumb, flush with the
 * edge, and its gap to the content. */
static inline int16_t vyr__sb_track(const vyr_theme_t* th) { return (int16_t)(vyr__sb_w(th) + vyr__sb_m(th)); }
/* A scroll view's track (0 without a thumb). */
static inline int16_t vyr_scroll_track(const vyr_scroll_t* s) {
  return s->hide_thumb ? 0 : (int16_t)(s->sb_m + s->sb_w);
}
/* Raise the content's trailing padding to the track if a caller's layout left
 * it short. Only raises: the caller's padding stays its own. */
static void vyr__scroll_keep_track(vyr_scroll_t* s) {
  vyr_node_t* ct = vyr_resolve(s->content);
  if (!ct) return;
  const int16_t tr = vyr_scroll_track(s);
  const int16_t have = s->horizontal ? ct->layout.padding.bottom : ct->layout.padding.right;
  if (have >= tr) return;
  vyr_layout_t l = ct->layout;
  if (s->horizontal) l.padding.bottom = tr; else l.padding.right = tr;
  vyr_set_layout(s->content, l);
}

/* Minimum thumb length — clv3 parity (clv3_widgets.h CLV3W_SCROLLBAR_MIN_THUMB_H). */
#define VYR_SCROLLBAR_MIN_THUMB 64
static void vyr__scroll_update_thumb(vyr_scroll_t* s) {
  vyr_node_t* vp = vyr_resolve(s->root);
  vyr_node_t* ct = vyr_resolve(s->content);
  vyr_node_t* th = vyr_resolve(s->thumb);
  if (!vp || !ct || !th) return;
  if (s->hide_thumb) { vyr_set_hidden(s->thumb, true); return; }  /* drag-only strip */
  int16_t vdim = s->horizontal ? vp->w : vp->h;   /* viewport size along axis */
  int16_t cdim = s->horizontal ? ct->w : ct->h;   /* content size along axis */
  if (cdim <= vdim || s->sb_idle) { vyr_set_hidden(s->thumb, true); return; }
  vyr_set_hidden(s->thumb, false);
  /* clv3 thumb length: vd^2/cd, clamped to [MIN_THUMB, vd] (never < the min,
   * never longer than the viewport); the theme may set the min as a share of
   * the view instead. vyr previously capped only min=16. */
  int16_t th_d = (int16_t)((int32_t)vdim * vdim / cdim);
  const int16_t th_min = s->sb_min_div ? (int16_t)(vdim / s->sb_min_div) : (int16_t)VYR_SCROLLBAR_MIN_THUMB;
  if (th_d < th_min) th_d = th_min;
  if (th_d > vdim)                    th_d = vdim;
  int16_t overflow = (int16_t)(cdim - vdim);
  int16_t pos = (int16_t)((int32_t)(-s->scroll) * (vdim - th_d) / (overflow > 0 ? overflow : 1));
  int16_t nx, ny, nw, nh;
  const int16_t sw = s->sb_w, se = s->sb_w;   /* thickness; flush with the trailing edge */
  if (s->horizontal) { nw = th_d; nh = sw;   nx = (int16_t)(vp->x + pos);        ny = (int16_t)(vp->y + vp->h - se); }
  else               { nw = sw;   nh = th_d; nx = (int16_t)(vp->x + vp->w - se); ny = (int16_t)(vp->y + pos); }
#if VYR_LENS
  if (s->thumb_fn && !s->horizontal) s->thumb_fn(s->thumb_ud, vp->x, vp->y, vp->w, vp->h, pos, th_d, &nx, &ny, &nw, &nh);
#endif
  if (th->x == nx && th->y == ny && th->w == nw && th->h == nh) return;   /* unchanged → no repaint */
  /* Direct geometry writes alone don't re-render — the thumb must enter the
   * dirty region (slider pattern, vyr__sl_dirty). Without this the thumb was
   * stale at its build-time default (top-left, min size) until the first scroll
   * re-dirtied the viewport. Mark old box (erase) + new box (draw). */
  vyr_region_add_clipped(s->thumb.id, th->x, th->y, th->w, th->h);
  th->x = nx; th->y = ny; th->w = nw; th->h = nh;
  th->layout.width = nw; th->layout.height = nh;
  th->layout.offset_x = (int16_t)(nx - vp->x); th->layout.offset_y = (int16_t)(ny - vp->y);
  vyr_region_add_clipped(s->thumb.id, th->x, th->y, th->w, th->h);
}
/* The view at t steps (k per unit; k = 1: t is the scroll in units): the whole
 * units through vyr_set_scroll, the rest -- steps toward 0, the content drawn
 * that many device pixels further along -- as the residual. */
static void vyr__scroll_set_k(vyr_scroll_t* s, int32_t t, int32_t k, bool moved) {
  vyr_node_t* vp = vyr_resolve(s->root);
  vyr_node_t* ct = vyr_resolve(s->content);
  if (!vp || !ct) return;
  int16_t vdim = s->horizontal ? vp->w : vp->h;
  int16_t cdim = s->horizontal ? ct->w : ct->h;
  int16_t overflow = (int16_t)(cdim - vdim); if (overflow < 0) overflow = 0;
  if (k < 1) k = 1;
  if (t > 0) t = 0;
  if (t < -(int32_t)overflow * k) t = -(int32_t)overflow * k;
  const int16_t scroll = (int16_t)vyr__floordiv(t, k);
  const uint8_t sub = (uint8_t)(t - (int32_t)scroll * k);
  if (scroll == s->scroll && sub == s->sub) return;
  const bool unit = scroll != s->scroll;
  s->scroll = scroll;
  s->sub = sub;
  if (moved) vyr__thumb_wake(s, &s->thumb, &s->sb_idle, &s->dragging, s->sb_hide_ms);
  if (unit) {
    if (s->horizontal) vyr_set_scroll(s->root, scroll, 0);   /* re-solve-free content shift + region */
    else               vyr_set_scroll(s->root, 0, scroll);
  }
  vyr_set_scroll_sub(s->root, s->horizontal ? sub : 0, s->horizontal ? 0 : sub);   /* (no-op in whole units) */
  vyr__scroll_update_thumb(s);
}
static void vyr__scroll_set(vyr_scroll_t* s, int16_t scroll, bool moved) { vyr__scroll_set_k(s, scroll, 1, moved); }
static void vyr_scroll_to(vyr_scroll_t* s, int16_t scroll) { vyr__scroll_set(s, scroll, true); }
/* Put the view back where it was (a page built again): not a movement, so an
 * idle thumb stays hidden. */
static void vyr_scroll_restore(vyr_scroll_t* s, int16_t scroll) { vyr__scroll_set(s, scroll, false); }
static void vyr_scroll_refresh(vyr_scroll_t* s) {
  vyr_node_t* rn = vyr_resolve(s->root);                  /* the solver may have re-clamped the */
  if (rn) s->scroll = s->horizontal ? rn->scroll_x : rn->scroll_y;  /* scroll (e.g. IME resize) */
  vyr__scroll_keep_track(s);                              /* a replaced content layout keeps the track */
  vyr__scroll_update_thumb(s);                            /* → reposition the thumb to match */
}
/* clay_lite-style wheel chaining: a scroll owns the wheel only if it can still
 * move in the delta's direction; at the boundary it returns false so the
 * dispatcher bubbles the delta to an ancestor scroll. scroll ∈ [-overflow,0];
 * d>0 scrolls toward 0 (top), d<0 toward -overflow (bottom). */
static inline bool vyr__wheel_can_consume(int16_t scroll, int16_t overflow, int16_t d) {
  if (overflow <= 0 || d == 0) return false;
  return d > 0 ? (scroll < 0) : (scroll > (int16_t)(-overflow));
}
static inline int16_t vyr__scroll_overflow(vyr_scroll_t* s) {
  vyr_node_t* vp = vyr_resolve(s->root), *ct = vyr_resolve(s->content);
  if (!vp || !ct) return 0;
  int16_t o = (int16_t)((s->horizontal ? ct->w : ct->h) - (s->horizontal ? vp->w : vp->h));
  return o < 0 ? 0 : o;
}
static bool vyr__scroll_input(void* wp, const vyr_input_event_t* e) {
  vyr_scroll_t* s = (vyr_scroll_t*)wp;
  switch (e->phase) {
    case VYR_PTR_DOWN:  vyr__fling_stop(); s->dragging = true;
                        { vyr_node_t* rn = vyr_resolve(s->root);   /* pick up an engine re-clamp (e.g. after an IME resize) */
                          if (rn) s->scroll = s->horizontal ? rn->scroll_x : rn->scroll_y; }
                        s->drag_k = (uint8_t)vyr__k();   /* pointer along the active axis, and the scroll, in steps */
                        s->drag_p0 = vyr__ev_steps(e, s->horizontal, s->drag_k);
                        s->drag_s0 = (int32_t)s->scroll * s->drag_k + s->sub; s->vel = 0; return true;
    case VYR_PTR_MOVE:  if (s->dragging) {
                          const int32_t k = s->drag_k ? s->drag_k : 1;
                          const int32_t b = (int32_t)s->scroll * k + s->sub;
                          vyr__scroll_set_k(s, s->drag_s0 + (vyr__ev_steps(e, s->horizontal, k) - s->drag_p0), k, true);
                          s->vel = vyr__vel_step(s->vel, (int32_t)s->scroll * k + s->sub - b);   /* smoothed consumed motion */
                        } return true;
    case VYR_PTR_UP:    s->dragging = false; s->vel = vyr__vel_release(s->vel);
                        { const float k = s->drag_k ? (float)s->drag_k : 1.0f;   /* (the thresholds in steps) */
                          if (s->vel > k || s->vel < -k) vyr__fling_start_k(s, s->vel * VYR_FLING_FACTOR, (int32_t)k); }
                        return true;
    case VYR_PTR_WHEEL: {                                  /* horizontal: dx; vertical: dy */
      int16_t d = s->horizontal ? e->dx : e->dy;
      if (!vyr__wheel_can_consume(s->scroll, vyr__scroll_overflow(s), d))
        return false;                                      /* no axis delta / at limit → bubble */
      vyr_scroll_to(s, (int16_t)(s->scroll + d)); return true;
    }
  }
  return false;
}
/* Shared init for both axes. */
static vyr_handle_t vyr__scroll_init_axis(vyr_scroll_t* s, vyr_handle_t parent,
    int16_t width, int16_t height, bool horizontal, const vyr_theme_t* th) {
  s->base.on_input = vyr__scroll_input; s->scroll = 0; s->dragging = false; s->ud = 0;
  s->sub = 0; s->drag_k = 1;
  s->horizontal = horizontal; s->hide_thumb = false;
#if VYR_LENS
  s->thumb_fn = NULL; s->thumb_ud = NULL; s->lens_n = 0;
#endif
  s->sb_w = vyr__sb_w(th); s->sb_m = vyr__sb_m(th);
  s->pad = (vyr_padding_t){ 0, 0, 0, 0 };
  s->sb_hide_ms = th->scrollbar_hide_delay_ms; s->sb_min_div = th->scrollbar_min_div;
  vyr__thumb_forget_w(s);
  s->sb_idle = s->sb_hide_ms && vyr__thumb_clock;   /* hidden until the view moves */
  /* root + content share the scroll axis as their main axis, so the content's
   * main size stays FIT (overflows the viewport → scrollable) while STRETCH
   * fills its cross axis to the viewport. */
  s->root = vyr_panel(parent, th->card_bg,
      VYR_LAYOUT(.width = width, .height = height,
                 .flex_dir = horizontal ? VYR_ROW : VYR_COL, .align = VYR_ALIGN_STRETCH));
  vyr_set_scroll_clip(s->root); vyr_set_user(s->root, s);
  s->content = vyr__child(s->root, VYR_STYLE_NONE,        /* root paints the fixed viewport bg */
      VYR_LAYOUT(.flex_dir = horizontal ? VYR_ROW : VYR_COL,
                 .align = VYR_ALIGN_STRETCH, .gap = 6));
  s->thumb = vyr_create();
  vyr_set_layout(s->thumb, VYR_LAYOUT(.width = horizontal ? 16 : s->sb_w, .height = horizontal ? s->sb_w : 16));
  vyr_set_style(s->thumb, th->scrollbar_thumb);
  vyr_set_floating(s->thumb, true);
  vyr_insert_child_back(s->root, s->thumb);
  if (s->sb_idle) vyr_set_hidden(s->thumb, true);
  vyr__scroll_keep_track(s);   /* the content starts clear of the thumb's track */
  return s->content;        /* caller adds rows here, then calls vyr_scroll_refresh */
}
static inline vyr_handle_t vyr_scroll_init(vyr_scroll_t* s, vyr_handle_t parent,
    int16_t width, int16_t height, const vyr_theme_t* th) {
  return vyr__scroll_init_axis(s, parent, width, height, false, th);
}
/* Horizontal scroll-view: caller adds cells to the returned ROW content. */
static inline vyr_handle_t vyr_hscroll_init(vyr_scroll_t* s, vyr_handle_t parent,
    int16_t width, int16_t height, const vyr_theme_t* th) {
  return vyr__scroll_init_axis(s, parent, width, height, true, th);
}
/* Set the scroll content's padding + gap (clv3 sets these per scroll node:
 * MAIN_SCROLL = {10,10,10,10}/10, PLAIN_HSCROLL = {0}/8, SYMBOLS = {0}/0). The
 * trailing side never goes below the thumb's track (the padding rule above). */
static void vyr_scroll_set_pad(vyr_scroll_t* s, vyr_padding_t pad, int16_t gap) {
  vyr_node_t* ct = vyr_resolve(s->content);
  if (!ct) return;
  s->pad = pad;
  const int16_t tr = vyr_scroll_track(s);
  if (s->horizontal) { if (pad.bottom < tr) pad.bottom = tr; }
  else               { if (pad.right < tr)  pad.right = tr; }
  vyr_layout_t l = ct->layout; l.padding = pad; l.gap = gap;
  vyr_set_layout(s->content, l);
}
/* Show or hide the thumb. Hidden, the track is given back to the content (its
 * trailing padding returns to what vyr_scroll_set_pad asked for). */
static void vyr_scroll_set_thumb(vyr_scroll_t* s, bool show) {
  s->hide_thumb = !show;
  if (!show) vyr_set_hidden(s->thumb, true);   /* shown: update_thumb decides (overflow) */
  vyr_node_t* ct = vyr_resolve(s->content);
  if (!ct) return;
  vyr_layout_t l = ct->layout;
  if (s->horizontal) l.padding.bottom = s->pad.bottom; else l.padding.right = s->pad.right;
  vyr_set_layout(s->content, l);
  vyr__scroll_keep_track(s);
  if (show) vyr__scroll_update_thumb(s);
}
#if VYR_LENS
/* The owner places this view's thumb from now on (fn NULL: the bar again). */
static inline void vyr_scroll_set_thumb_fn(vyr_scroll_t* s, vyr_thumb_place_fn fn, void* ud) {
  s->thumb_fn = fn; s->thumb_ud = ud;
}
/* The least width a row's content needs, where the lens can know it: a ROW of
 * things of their own size (a label, a control) needs their widths, the gaps
 * between them (a touch target's quarter at least, so a label never meets its
 * control) and the padding. A row whose content follows its width -- a column,
 * a child that grows, a line of text -- needs min_w, the width it was built
 * for: it is never made narrower. */
static int16_t vyr__lens_need(const vyr_ctx_t* c, const vyr_node_t* n, int16_t min_w) {
  if (n->text != VYR_NONE || n->layout.flex_dir != VYR_ROW || n->first_child == VYR_NONE) return min_w;
  int32_t need = n->layout.padding.left + n->layout.padding.right;
  const int32_t gap = n->layout.gap > 8 ? n->layout.gap : 8;
  int count = 0;
  for (vyr_id_t k = n->first_child; k != VYR_NONE && k < c->cap; k = c->pool[k].next_sibling) {
    const vyr_node_t* ch = &c->pool[k];
    if (ch->flags.hidden || ch->flags.floating) continue;
    if (ch->layout.flex_grow > 0) return min_w;
    need += ch->w;
    count++;
  }
  if (count > 1) need += (int32_t)(count - 1) * gap;
  return (int16_t)(need < min_w ? need : min_w);
}
/* Lens, a vertical scroll view: each row of the content -- an in-flow child
 * that spans the content (min_w, the width the content gives its rows) --
 * takes the width fn allows at the rows it shows on, centred on the view:
 * wider than min_w where the shape is wider, narrower where the shape is
 * narrower -- as far as the row's content lets it (vyr__lens_need: a row that
 * cannot be narrowed keeps min_w there and the shape cuts its ends, as the
 * view's edge cuts its foot), never under floor_w. A row out of view is as it
 * was built. Only the row's width and a non-flow shift (offset_x) change, and no
 * row's height follows from either -- a line of text is never re-wrapped:
 * nothing moves up or down under a finger as the view scrolls. A line of
 * text, and anything narrower than the content, keeps its width and only
 * moves in with the shape's edge where the shape is narrower. The rows
 * it has taken over are remembered while they are on show (lens_h: a row is
 * known by its handle, not by its width, which this changes), so a list may
 * have any number of them. Call after the solve, every frame the
 * view may have moved; true when a row's layout changed (solve again before
 * drawing). */
static bool vyr_scroll_lens(vyr_scroll_t* s, vyr_lens_fn fn, void* ud, int16_t min_w, int16_t floor_w) {
  vyr_ctx_t* c = vyr_context();
  const vyr_node_t* vp = vyr_resolve(s->root);
  const vyr_node_t* ct = vyr_resolve(s->content);
  if (!c || !vp || !ct || !fn || s->horizontal || min_w < 1) return false;
  if (floor_w < 1 || floor_w > min_w) floor_w = min_w;
  bool changed = false;
  const int16_t v0 = vp->y, v1 = (int16_t)(vp->y + vp->h - 1);
  vyr_handle_t keep[VYR_LENS_ROWS];
  int16_t keep_w[VYR_LENS_ROWS];
  uint8_t nkeep = 0;
  for (vyr_id_t id = ct->first_child; id != VYR_NONE && id < c->cap; ) {
    const vyr_node_t* n = &c->pool[id];
    const vyr_id_t next = n->next_sibling;
    const vyr_handle_t h = { id, n->generation };
    if (n->flags.hidden || n->flags.floating || n->h <= 0) { id = next; continue; }
    uint8_t q = 0;
    while (q < s->lens_n && !(s->lens_h[q].id == id && s->lens_h[q].generation == n->generation)) q++;
    const bool known = q < s->lens_n;
    const int16_t built = known ? s->lens_w[q] : n->layout.width;
    const bool row = known || (n->text == VYR_NONE && n->layout.offset_x == 0 && n->w >= min_w - 1);   /* a box that spans the content */
    int16_t y0 = n->y, y1 = (int16_t)(n->y + n->h - 1);
    if (y0 < v0) y0 = v0;
    if (y1 > v1) y1 = v1;
    const bool shown = y1 >= y0;
    const int16_t fw = shown ? fn(ud, y0, y1) : min_w;   /* what the shape allows here */
    if (row) {
      const bool room = nkeep < VYR_LENS_ROWS;
      const bool solved = n->w >= min_w - 1;           /* (out of view: laid out as built again, so it can be forgotten) */
      int16_t w = built, ox = 0;
      if (shown && room) {
        w = fw;
        if (w < min_w) {   /* narrower: only as far as its content lets it */
          const int16_t need = vyr__lens_need(c, n, min_w);
          if (w < need) w = need;
        }
        if (w < floor_w) w = floor_w;
        ox = (int16_t)((min_w - w) / 2);                /* centred on the content: left of it when wider */
      }
      const bool moved = n->layout.width != w || n->layout.offset_x != ox;
      if (moved) {
        vyr_layout_t l = n->layout;
        l.width = w; l.offset_x = ox;
        vyr_set_layout(h, l);
        changed = true;
      }
      if (room && (shown || (known && (moved || !solved)))) { keep[nkeep] = h; keep_w[nkeep++] = built; }
    } else {
      /* Narrower than the content: its width is its own, but where the shape
       * is narrower than the content it moves in with the shape's edge. */
      int16_t ox = 0;
      if (shown) {
        const int16_t edge = (int16_t)(ct->x + ct->layout.padding.left + (min_w - fw) / 2);   /* the shape's start */
        const int16_t base = (int16_t)(n->x - n->layout.offset_x);                            /* its place unshifted */
        if (fw < min_w && base < edge) ox = (int16_t)(edge - base);
      }
      if (n->layout.offset_x != ox) {
        vyr_layout_t l = n->layout;
        l.offset_x = ox;
        vyr_set_layout(h, l);
        changed = true;
      }
    }
    id = next;
  }
  memcpy(s->lens_h, keep, sizeof(vyr_handle_t) * nkeep);
  memcpy(s->lens_w, keep_w, sizeof(int16_t) * nkeep);
  s->lens_n = nkeep;
  return changed;
}
#endif

/* ── Recycler (virtualized list; clv3_recycler parity) ────────────────────
 *    Renders `total` items along one axis but materializes only the visible
 *    window of slots, repositioning + rebinding them on scroll (stride =
 *    item_dim + gap; item i at offset i*stride+1; start = -scroll/stride;
 *    window = viewport/stride + 2). Each slot is a FLOATING fixed-dim container
 *    clipped to the scroll viewport; the widget assumes NOTHING about its
 *    content. Like clv3's item callback, the user fills the item nodes:
 *      build(r, slot, si, ud)        — populate slot si's subtree ONCE (init).
 *        Free-form: any layout/children. The widget owns the slot's outer
 *        dims (item_dim x cross) + floating; read r->horizontal / r->item_dim /
 *        r->cross to size inner nodes.
 *      bind(r, slot, si, index, ud)  — refresh slot si's content to show item
 *        `index` (seed + every ring-wrap while scrolling). Layout-marking
 *        setters (vyr_set_text on FIT labels, set_hidden, set_layout) are FINE
 *        here: the slot is a fixed-box LAYOUT BOUNDARY, so the dirty walk stops
 *        at it and the next vyr_compute re-flows just the slot subtree
 *        (O(slot), not O(tree) — varying per-item content stays cheap). ── */
/* Suggested default storage size for callers with a small/unknown viewport;
 * NOT an internal limit — the materialized window is computed at runtime from
 * item height + viewport height (vmain/stride + 2) and bounded only by the
 * slot_cap the caller passes. Size your storage for your tallest viewport /
 * shortest item. */
#define VYR_RECYCLER_MAX 16
typedef struct vyr_recycler_t vyr_recycler_t;
typedef void (*vyr_recycler_build_fn)(vyr_recycler_t* r, vyr_handle_t slot, int si, void* ud);
typedef void (*vyr_recycler_bind_fn) (vyr_recycler_t* r, vyr_handle_t slot, int si, int index, void* ud);
struct vyr_recycler_t {
  vyr_widget_t base;
  vyr_handle_t root, thumb;
  vyr_handle_t* slot;                        /* caller-provided, slot_cap entries */
  int*          bound;                       /* caller-provided; item per slot, -1 = hidden */
  int           slot_cap;                    /* capacity of slot[]/bound[] */
  int           window, total;
  int16_t      item_dim, gap, stride, vmain, cross, thumb_len;
  int16_t      scroll;                      /* <= 0 */
  int16_t      pad_main, pad_cross;         /* item inset: start/end along scroll
                                             * axis + left/right; thumb unaffected */
  int16_t      pad_main_end;                /* the end inset along the scroll axis    */
  int16_t      slot_cross;                  /* the items' cross size as last applied */
  uint8_t      sb_w, sb_m;                  /* thumb thickness, its gap to the items */
  bool         horizontal, dragging;
  int32_t      drag_p0, drag_s0;            /* in steps (drag_k per unit; units when whole) */
  float        vel;                         /* smoothed drag velocity (steps/frame) → fling */
  uint8_t      sub;                         /* sub-unit scroll: steps past `scroll` toward 0 */
  uint8_t      drag_k;                      /* steps per unit at the press */
  vyr_recycler_build_fn build;
  vyr_recycler_bind_fn  bind;
  void*        ud;
  uint16_t     sb_hide_ms;                  /* theme scrollbar_hide_delay_ms */
  uint8_t      sb_min_div;                  /* theme scrollbar_min_div */
  bool         sb_idle;                     /* still for the delay: the thumb is hidden */
#if VYR_LENS
  vyr_thumb_place_fn thumb_fn;              /* the owner places the thumb (NULL: the bar in its track) */
  void*        thumb_ud;
  vyr_lens_fn  lens_fn;                     /* each slot as wide as the owner's shape is at its rows, as it is placed
                                             * (vyr_recycler_set_lens; NULL: the list's width) */
  void*        lens_ud;
#endif
};

static inline int32_t vyr__recycler_extent(vyr_recycler_t* r) {
  /* last item has no trailing gap; + the start and end insets */
  return (int32_t)r->total * r->stride - r->gap + r->pad_main + r->pad_main_end;
}
/* The padding rule (see the scroll view): items stay out of the thumb's track.
 * Cross-axis insets: pad_cross at the start, at least the track at the end. */
static inline int16_t vyr__recycler_cross_end(const vyr_recycler_t* r) {
  const int16_t tr = (int16_t)(r->sb_m + r->sb_w);
  return r->pad_cross > tr ? r->pad_cross : tr;
}
static inline int16_t vyr__recycler_slot_cross(const vyr_recycler_t* r) {
  if (r->cross <= 0) return -1;                    /* not solved yet: sized at layout */
  int16_t inner = (int16_t)(r->cross - r->pad_cross - vyr__recycler_cross_end(r));
  return inner < 1 ? 1 : inner;
}
static void vyr__recycler_size_slots(vyr_recycler_t* r) {
  const int16_t want = vyr__recycler_slot_cross(r);
  if (want == r->slot_cross) return;
  r->slot_cross = want;
  for (int s = 0; s < r->window; s++) {
    vyr_node_t* sn = vyr_resolve(r->slot[s]);
    vyr_layout_t ls = sn ? sn->layout : vyr_layout_auto();
    if (r->horizontal) { ls.width = r->item_dim; ls.height = want; }
    else               { ls.width = want; ls.height = r->item_dim; }
    vyr_set_layout(r->slot[s], ls);
  }
}
static inline void vyr__recycler_thumb(vyr_recycler_t* r) {
  int32_t cdim = vyr__recycler_extent(r);
  if (cdim <= r->vmain || r->sb_idle) { vyr_set_hidden(r->thumb, true); return; }
  vyr_set_hidden(r->thumb, false);
  if (r->vmain > 0) {   /* the length from the solved view and the list as it is now (the theme's shortest, else the
                          * scroll view's: a thumb sized before the view was solved never stays) */
    int16_t len = (int16_t)((int32_t)r->vmain * r->vmain / cdim);
    int16_t mn = r->sb_min_div ? (int16_t)(r->vmain / r->sb_min_div) : (int16_t)VYR_SCROLLBAR_MIN_THUMB;
    if (mn > r->vmain) mn = r->vmain;
    if (len < mn) len = mn;
    if (len > r->vmain) len = r->vmain;
    vyr_node_t* tn = vyr_resolve(r->thumb);
    if (tn && len != r->thumb_len) {
      vyr_region_add_clipped(r->thumb.id, tn->x, tn->y, tn->w, tn->h);   /* vacate the old box */
      if (r->horizontal) { tn->w = len; tn->layout.width = len; }
      else               { tn->h = len; tn->layout.height = len; }
      vyr_region_add_clipped(r->thumb.id, tn->x, tn->y, tn->w, tn->h);
    }
    r->thumb_len = len;
  }
  int32_t overflow = cdim - r->vmain;
  int16_t pos = (int16_t)((int32_t)(-r->scroll) * (r->vmain - r->thumb_len) / (overflow > 0 ? overflow : 1));
  const int16_t at = (int16_t)(r->cross - r->sb_w);   /* flush with the trailing edge */
#if VYR_LENS
  if (r->thumb_fn && !r->horizontal) {
    /* The owner's box for the thumb: its size as well as its place. */
    vyr_node_t* rt = vyr_resolve(r->root);
    vyr_node_t* tn = vyr_resolve(r->thumb);
    if (rt && tn) {
      int16_t nx = (int16_t)(rt->x + at), ny = (int16_t)(rt->y + pos), nw = r->sb_w, nh = r->thumb_len;
      r->thumb_fn(r->thumb_ud, rt->x, rt->y, rt->w, rt->h, pos, r->thumb_len, &nx, &ny, &nw, &nh);
      if (tn->x != nx || tn->y != ny || tn->w != nw || tn->h != nh) {
        vyr_region_add_clipped(r->thumb.id, tn->x, tn->y, tn->w, tn->h);   /* vacate the old box */
        tn->w = nw; tn->h = nh; tn->layout.width = nw; tn->layout.height = nh;
        vyr_reposition(r->thumb, (int16_t)(nx - rt->x), (int16_t)(ny - rt->y));
        vyr_region_add_clipped(r->thumb.id, tn->x, tn->y, tn->w, tn->h);
      }
    }
    return;
  }
#endif
  if (r->horizontal) vyr_reposition(r->thumb, pos, at);
  else               vyr_reposition(r->thumb, at, pos);
}
/* The first item the window holds. With a sub-unit residual the content is
 * drawn up to a unit further along, so the item over the unit before the view
 * may show a sliver: the window starts there (window = vmain/stride + 2 items
 * cover any vmain + 1 units, so the far end stays covered). */
static inline int vyr__recycler_start(const vyr_recycler_t* r) {
  const int stride = r->stride > 0 ? r->stride : 1;
  const int start = r->sub ? (int)vyr__floordiv((int32_t)-r->scroll - 1, stride) : (-r->scroll) / stride;
  return start < 0 ? 0 : start;
}
static void vyr__recycler_layout(vyr_recycler_t* r) {
  /* Refresh the viewport extents from the SOLVED root — the init width/height
   * may have been -1 (auto/stretch), which would leave vmain (scroll math →
   * "sticky") or cross (thumb position → off-screen) wrong. */
  vyr_node_t* rt = vyr_resolve(r->root);
  if (rt && rt->w > 0 && rt->h > 0) {
    r->vmain = r->horizontal ? rt->w : rt->h;
    r->cross = r->horizontal ? rt->h : rt->w;
  }
  vyr__recycler_size_slots(r);   /* a stretched viewport: the items follow its solved cross size */
  int stride = r->stride > 0 ? r->stride : 1;
  int start = vyr__recycler_start(r);
  for (int s = 0; s < r->window; s++) {
    int idx = start + s;
    /* RING: physical slot for item idx = idx % window. Keeps each slot's binding
     * stable as `start` advances, so crossing an item boundary rebinds only the
     * ONE slot that wrapped — not all `window` of them. The old `slot[s]` mapping
     * re-bound every slot per boundary (16× fmt + set_text → whole-subtree re-solve
     * → re-measure all 16 strings), which was the scroll-CPU spike. */
    int si = idx % r->window;
    if (idx >= r->total) {
      if (r->bound[si] != -1) { vyr_set_hidden(r->slot[si], true); r->bound[si] = -1; }
      continue;
    }
    vyr_node_t* sn = vyr_resolve(r->slot[si]);
    if (sn && sn->flags.hidden) vyr_set_hidden(r->slot[si], false);
    int16_t off = (int16_t)(idx * stride + r->scroll + r->pad_main);
#if VYR_LENS
    if (!r->horizontal && r->lens_fn && rt && rt->w > 0 && r->slot_cross > 0) {
      /* The slot as wide as the owner's shape is at the rows it shows on -- never narrower than the list makes it,
       * never wider than the list --, centred on the list. Part of placing it, so a client whose layout another
       * side solves (a guest: the host, after its turn) hands over the width and the place together. */
      int16_t y0 = (int16_t)(rt->y + off), y1 = (int16_t)(y0 + r->item_dim - 1), lw = r->slot_cross;
      if (y0 < rt->y) y0 = rt->y;
      if (y1 > rt->y + rt->h - 1) y1 = (int16_t)(rt->y + rt->h - 1);
      if (y1 >= y0) { lw = r->lens_fn(r->lens_ud, y0, y1); if (lw < r->slot_cross) lw = r->slot_cross; }
      if (lw > rt->w) lw = rt->w;
      const int16_t lx = (int16_t)((rt->w - lw) / 2);
      if (sn && (sn->layout.width != lw || sn->layout.offset_x != lx)) vyr_mark_paint_dirty(r->root.id);   /* (wider, narrower or moved across: the list's rows drawn again) */
      if (sn && sn->layout.width != lw) { vyr_layout_t ls = sn->layout; ls.width = lw; vyr_set_layout(r->slot[si], ls); }
      vyr_reposition(r->slot[si], lx, off);
    } else
#endif
    if (r->horizontal) vyr_reposition(r->slot[si], off, r->pad_cross);
    else               vyr_reposition(r->slot[si], r->pad_cross, off);
    if (r->bound[si] != idx) {
      r->bind(r, r->slot[si], si, idx, r->ud);
      r->bound[si] = idx;
    }
  }
}
/* The list at t steps (k per unit; k = 1: t is the scroll in units): the whole
 * units slide the slots, the rest is the residual -- the slots are floating, so
 * the residual moves the viewport's floating children, all but the thumb. */
static void vyr__recycler_set_k(vyr_recycler_t* r, int32_t t, int32_t k, bool moved) {
  int16_t overflow = (int16_t)(vyr__recycler_extent(r) - r->vmain); if (overflow < 0) overflow = 0;
  if (k < 1) k = 1;
  if (t > 0) t = 0;
  if (t < -(int32_t)overflow * k) t = -(int32_t)overflow * k;
  const int16_t scroll = (int16_t)vyr__floordiv(t, k);
  const uint8_t sub = (uint8_t)(t - (int32_t)scroll * k);
  if (scroll == r->scroll && sub == r->sub) return;
  int stride = r->stride > 0 ? r->stride : 1;
  int16_t delta = (int16_t)(scroll - r->scroll);
  r->scroll = scroll;
  r->sub = sub;
  if (moved) vyr__thumb_wake(r, &r->thumb, &r->sb_idle, &r->dragging, r->sb_hide_ms);
  /* Slide ALL slots by the scroll delta in one subtree pass (even at fling speed,
   * the in-window slots only translate). */
  if (r->horizontal) vyr_shift_descendants(r->root, delta, 0);
  else               vyr_shift_descendants(r->root, 0, delta);
  /* Then re-place + rebind ONLY the slots whose item changed (wrapped around the
   * ring) — at most a couple per frame, vs all `window`. Everything else was just
   * translated above and is already correct. */
  int start = vyr__recycler_start(r);
  for (int s = 0; s < r->window; s++) {
    int idx = start + s, si = idx % r->window;
    if (idx >= r->total) {
      if (r->bound[si] != -1) { vyr_set_hidden(r->slot[si], true); r->bound[si] = -1; }
      continue;
    }
    if (r->bound[si] == idx) continue;                 /* unchanged — already translated into place */
    vyr_node_t* sn = vyr_resolve(r->slot[si]);
    if (sn && sn->flags.hidden) vyr_set_hidden(r->slot[si], false);
    int16_t off = (int16_t)(idx * stride + scroll + r->pad_main);
    if (r->horizontal) vyr_reposition(r->slot[si], off, r->pad_cross);
    else               vyr_reposition(r->slot[si], r->pad_cross, off);
    /* HOT rebind — the slot is a fixed-box layout boundary, so the user cb's
     * layout-marking setters cost one O(slot) subtree re-flow, not O(tree). */
    r->bind(r, r->slot[si], si, idx, r->ud);
    r->bound[si] = idx;
  }
  vyr__recycler_thumb(r);
  /* Items can overflow their item_dim box (long text), so per-slot dirty rects
   * leave gaps. Repaint the whole clipped viewport — like clv3's scroll redraw. */
  vyr_mark_paint_dirty(r->root.id);
  vyr_set_scroll_sub_ex(r->root, r->horizontal ? sub : 0, r->horizontal ? 0 : sub,   /* (no-op in whole units) */
                        VYR_SUBF_FLOATING, r->thumb.id);
}
static void vyr__recycler_set(vyr_recycler_t* r, int16_t scroll, bool moved) { vyr__recycler_set_k(r, scroll, 1, moved); }
static void vyr_recycler_to(vyr_recycler_t* r, int16_t scroll) { vyr__recycler_set(r, scroll, true); }
/* Put the list back where it was (a list built again): not a movement, so an
 * idle thumb stays hidden. */
static void vyr_recycler_restore(vyr_recycler_t* r, int16_t scroll) { vyr__recycler_set(r, scroll, false); }
static inline void vyr_recycler_refresh(vyr_recycler_t* r) { vyr__recycler_layout(r); vyr__recycler_thumb(r); }

/* Inset list items without moving the scroll thumb. pad_main = start/end gap
 * along the scroll axis; pad_cross = the items' inset from the cross edges --
 * at the end, never less than the thumb's track (the thumb keeps hugging the
 * viewport's edge, inside the track). Call AFTER vyr_recycler_init (slots
 * exist), BEFORE the first refresh. */
static void vyr_recycler_set_pad(vyr_recycler_t* r, int16_t pad_main, int16_t pad_cross) {
  r->pad_main = pad_main; r->pad_main_end = pad_main; r->pad_cross = pad_cross;
  r->slot_cross = 0;                           /* force: re-size every slot */
  vyr__recycler_size_slots(r);
}
/* A different inset at the end of the list than at its start (after set_pad):
 * the list rests clear of what is below the viewport, yet scrolls to its edge. */
static void vyr_recycler_set_pad_end(vyr_recycler_t* r, int16_t pad_main_end) {
  r->pad_main_end = pad_main_end;
}
#if VYR_LENS
/* The owner places this list's thumb from now on (fn NULL: the bar again). */
static inline void vyr_recycler_set_thumb_fn(vyr_recycler_t* r, vyr_thumb_place_fn fn, void* ud) {
  r->thumb_fn = fn; r->thumb_ud = ud;
}
/* The list's slots take the width fn allows at their rows from now on, as they are placed (fn NULL: the list's
 * width again, at the next placing after its padding is set). For a client that does not solve its own layout;
 * one that does may size them after its solve instead (vyr_recycler_lens). */
static inline void vyr_recycler_set_lens(vyr_recycler_t* r, vyr_lens_fn fn, void* ud) {
  r->lens_fn = fn; r->lens_ud = ud;
}
/* Lens, a vertical list: each shown slot takes the width fn allows at the rows
 * it shows on (never under floor_w, never over the list's), centred on the
 * list. A slot is a fixed-box layout boundary of a fixed height, so a width
 * change re-flows that slot alone and moves nothing. Call after the solve,
 * every frame the list may have moved; true when a slot's layout changed
 * (solve again before drawing). */
static bool vyr_recycler_lens(vyr_recycler_t* r, vyr_lens_fn fn, void* ud, int16_t floor_w) {
  const int16_t min_w = floor_w;
  const vyr_node_t* rt = vyr_resolve(r->root);
  if (!rt || !fn || r->horizontal || min_w < 1 || rt->w <= 0) return false;
  bool changed = false, moved = false;
  const int16_t v0 = rt->y, v1 = (int16_t)(rt->y + rt->h - 1);
  for (int s = 0; s < r->window; s++) {
    if (r->bound[s] < 0) continue;
    const vyr_node_t* sn = vyr_resolve(r->slot[s]);
    if (!sn || sn->flags.hidden) continue;
    int16_t y0 = sn->y, y1 = (int16_t)(sn->y + r->item_dim - 1), w = min_w;
    if (y0 < v0) y0 = v0;
    if (y1 > v1) y1 = v1;
    if (y1 >= y0) { w = fn(ud, y0, y1); if (w < min_w) w = min_w; }
    if (w > rt->w) w = rt->w;
    const int16_t x = (int16_t)((rt->w - w) / 2);
    if (sn->layout.width != w) {
      vyr_layout_t l = sn->layout;
      l.width = w;
      vyr_set_layout(r->slot[s], l);
      changed = true;
    }
    if (sn->x - rt->x != x) { vyr_reposition(r->slot[s], x, (int16_t)(sn->y - rt->y)); moved = true; }
  }
  if (changed || moved) vyr_mark_paint_dirty(r->root.id);
  return changed;
}
#endif
static bool vyr__recycler_input(void* wp, const vyr_input_event_t* e) {
  vyr_recycler_t* r = (vyr_recycler_t*)wp;
  switch (e->phase) {
    case VYR_PTR_DOWN:  vyr__fling_stop(); r->dragging = true;
                        r->drag_k = (uint8_t)vyr__k();   /* pointer and scroll in steps (the scroll view's rule) */
                        r->drag_p0 = vyr__ev_steps(e, r->horizontal, r->drag_k);
                        r->drag_s0 = (int32_t)r->scroll * r->drag_k + r->sub; r->vel = 0; return true;
    case VYR_PTR_MOVE:  if (r->dragging) {
                          const int32_t k = r->drag_k ? r->drag_k : 1;
                          const int32_t b = (int32_t)r->scroll * k + r->sub;
                          vyr__recycler_set_k(r, r->drag_s0 + (vyr__ev_steps(e, r->horizontal, k) - r->drag_p0), k, true);
                          r->vel = vyr__vel_step(r->vel, (int32_t)r->scroll * k + r->sub - b);
                        } return true;
    case VYR_PTR_UP:    r->dragging = false; r->vel = vyr__vel_release(r->vel);
                        { const float k = r->drag_k ? (float)r->drag_k : 1.0f;
                          if (r->vel > k || r->vel < -k) vyr__fling_start_k(r, r->vel * VYR_FLING_FACTOR, (int32_t)k); }
                        return true;
    case VYR_PTR_WHEEL: {                                  /* horizontal: dx; vertical: dy */
      int16_t d = r->horizontal ? e->dx : e->dy;
      int16_t overflow = (int16_t)(vyr__recycler_extent(r) - r->vmain);
      if (!vyr__wheel_can_consume(r->scroll, overflow < 0 ? 0 : overflow, d))
        return false;                                      /* no axis delta / at limit → bubble */
      vyr_recycler_to(r, (int16_t)(r->scroll + d)); return true;
    }
  }
  return false;
}
/* slots/bound: caller-provided storage of slot_cap entries each. The
 * materialized window = min(vmain/stride + 2, slot_cap) — runtime-sized by the
 * item height (stride) and viewport height (vmain); slot_cap is just the
 * caller's storage ceiling, not a design limit. */
static void vyr_recycler_init(vyr_recycler_t* r, vyr_handle_t parent,
    int16_t width, int16_t height, bool horizontal,
    int total, int16_t item_dim, int16_t gap,
    vyr_recycler_build_fn build, vyr_recycler_bind_fn bind, void* ud,
    const vyr_theme_t* th,
    vyr_handle_t* slots, int* bound, int slot_cap) {
  r->base.on_input = vyr__recycler_input;
  r->horizontal = horizontal; r->total = total; r->item_dim = item_dim; r->gap = gap;
  r->stride = (int16_t)(item_dim + gap); r->scroll = 0; r->dragging = false; r->sub = 0; r->drag_k = 1;
  r->build = build; r->bind = bind; r->ud = ud;
  r->slot = slots; r->bound = bound; r->slot_cap = slot_cap;
  r->pad_main = 0; r->pad_main_end = 0; r->pad_cross = 0;
#if VYR_LENS
  r->thumb_fn = NULL; r->thumb_ud = NULL;
  r->lens_fn = NULL; r->lens_ud = NULL;
#endif
  r->sb_w = vyr__sb_w(th); r->sb_m = vyr__sb_m(th);
  r->sb_hide_ms = th->scrollbar_hide_delay_ms; r->sb_min_div = th->scrollbar_min_div;
  vyr__thumb_forget_w(r);
  r->sb_idle = r->sb_hide_ms && vyr__thumb_clock;   /* hidden until the list moves */
  r->vmain  = horizontal ? width : height;
  r->cross  = horizontal ? height : width;
  r->root = vyr_panel(parent, th->card_bg,
      VYR_LAYOUT(.width = width, .height = height,
                 .flex_dir = VYR_COL, .align = VYR_ALIGN_STRETCH));
  vyr_set_scroll_clip(r->root); vyr_set_user(r->root, r);
  /* Slot count = visible window + 2 buffer. A concrete main axis gives it
   * directly; a stretched main (width/height -1, sized by the solver later) is
   * unknown at init, so allocate the full slot pool — the layout uses the real
   * solved vmain and any surplus slots sit off-screen (clipped). No reliance on
   * screen/viewport dimensions. */
  int win = (r->vmain > 0) ? (r->vmain / (r->stride > 0 ? r->stride : 1) + 2) : slot_cap;
  if (win > slot_cap) win = slot_cap;
  if (win < 1) win = 1;
  r->window = win;
  for (int s = 0; s < win; s++) {
    r->bound[s] = -1;
    vyr_handle_t slot = vyr_create();
    vyr_set_style(slot, VYR_STYLE_NONE);
    vyr_set_floating(slot, true); vyr_insert_child_back(r->root, slot);
    r->slot[s] = slot;
    if (r->build) r->build(r, slot, s, r->ud);   /* user fills the item's nodes */
    /* Enforce the slot's outer geometry AFTER build (the cb may have set its own
     * inner layout — dir/align/gap/padding are the user's, the dims are ours). */
    vyr_node_t* sn = vyr_resolve(slot);
    vyr_layout_t ls = sn ? sn->layout : vyr_layout_auto();
    const int16_t cs = vyr__recycler_slot_cross(r);   /* clear of the thumb's track */
    if (horizontal) { ls.width = item_dim; ls.height = cs; }
    else            { ls.width = cs; ls.height = item_dim; }
    vyr_set_layout(slot, ls);
    vyr_set_hidden(slot, true);
  }
  r->slot_cross = vyr__recycler_slot_cross(r);
  int32_t cdim0 = vyr__recycler_extent(r);
  r->thumb_len = cdim0 > r->vmain ? (int16_t)((int32_t)r->vmain * r->vmain / cdim0) : r->vmain;
  const int16_t th_min = (r->sb_min_div && r->vmain > 0) ? (int16_t)(r->vmain / r->sb_min_div)
                                                         : (int16_t)VYR_SCROLLBAR_MIN_THUMB;   /* clv3 parity */
  if (r->thumb_len < th_min) r->thumb_len = th_min;
  if (r->vmain > 0 && r->thumb_len > r->vmain) r->thumb_len = r->vmain;                /* never exceed viewport — but only once vmain is solved (-1 = stretch, sized at layout) */
  r->thumb = vyr_create();
  vyr_set_layout(r->thumb, VYR_LAYOUT(.width  = horizontal ? r->thumb_len : r->sb_w,
                                      .height = horizontal ? r->sb_w : r->thumb_len));
  vyr_set_style(r->thumb, th->scrollbar_thumb);
  vyr_set_floating(r->thumb, true); vyr_insert_child_back(r->root, r->thumb);
  if (r->sb_idle) vyr_set_hidden(r->thumb, true);
}

/* ── Tumbler (snap-scroll picker column; clv3 calendar tumbler) ───────────
 *    A vertical clip viewport showing `visible` (odd) item rows. Items are real
 *    nodes in a padded content column; dragging/wheel scrolls, release snaps to
 *    the nearest item, and the centred item gets st_sel (others st_dim). Two
 *    fixed divider lines mark the centre selection band. ──────────────────── */
#ifndef VYR_TUMBLER_MAX
#define VYR_TUMBLER_MAX 40   /* items a column holds; a client that needs more (sixty minutes) defines it first */
#endif
typedef struct {
  vyr_widget_t base;
  vyr_handle_t root, content;
  vyr_handle_t item[VYR_TUMBLER_MAX];     /* the label nodes (restyled on snap) */
  int      count, sel;
  int16_t  item_h, visible, scroll;       /* scroll <= 0 */
  bool     dragging; int32_t drag_p0, drag_s0;   /* in steps (drag_k per unit) */
  float    vel;                           /* smoothed drag velocity (steps/frame) → fling, then snap */
  uint8_t  sub;                           /* sub-unit scroll: steps past `scroll` toward 0 */
  uint8_t  drag_k;                        /* steps per unit at the press */
  uint16_t st_sel, st_dim;
  void   (*on_change)(void* ud, int sel);
  void*    ud;
} vyr_tumbler_t;

static inline void vyr__tumbler_restyle(vyr_tumbler_t* t) {
  for (int i = 0; i < t->count; i++)
    vyr_set_style(t->item[i], i == t->sel ? t->st_sel : t->st_dim);
}
static inline void vyr_tumbler_set(vyr_tumbler_t* t, int sel, bool fire) {
  if (sel < 0) sel = 0; if (sel >= t->count) sel = t->count - 1;
  t->sel = sel; t->scroll = (int16_t)(-sel * t->item_h); t->sub = 0;
  vyr_set_scroll(t->root, 0, t->scroll);      /* content-shift + full viewport redraw */
  vyr_set_scroll_sub(t->root, 0, 0);          /* (on an item: no residual) */
  vyr__tumbler_restyle(t);
  if (fire && t->on_change) t->on_change(t->ud, sel);
}
/* The column at t steps (k per unit; k = 1: t is the scroll in units). */
static void vyr__tumbler_to_k(vyr_tumbler_t* t, int32_t pos, int32_t k) {
  int16_t mx = (int16_t)((t->count - 1) * t->item_h);
  if (k < 1) k = 1;
  if (pos > 0) pos = 0;
  if (pos < -(int32_t)mx * k) pos = -(int32_t)mx * k;
  const int16_t scroll = (int16_t)vyr__floordiv(pos, k);
  const uint8_t sub = (uint8_t)(pos - (int32_t)scroll * k);
  if (scroll == t->scroll && sub == t->sub) return;
  if (scroll != t->scroll) { t->scroll = scroll; vyr_set_scroll(t->root, 0, scroll); }
  t->sub = sub;
  vyr_set_scroll_sub(t->root, 0, sub);       /* (no-op in whole units) */
}
static void vyr__tumbler_to(vyr_tumbler_t* t, int16_t scroll) { vyr__tumbler_to_k(t, scroll, 1); }
/* The nearest item, from the exact position (its residual included). */
static inline void vyr__tumbler_snap(vyr_tumbler_t* t) {
  const int32_t k = t->drag_k ? t->drag_k : 1, ih = (int32_t)t->item_h * k;
  vyr_tumbler_set(t, (int)((-((int32_t)t->scroll * k + t->sub) + ih / 2) / (ih > 0 ? ih : 1)), true);
}
static bool vyr__tumbler_input(void* wp, const vyr_input_event_t* e) {
  vyr_tumbler_t* t = (vyr_tumbler_t*)wp;
  switch (e->phase) {
    case VYR_PTR_DOWN:  vyr__fling_stop(); t->dragging = true;
                        t->drag_k = (uint8_t)vyr__k();   /* pointer and scroll in steps (the scroll view's rule) */
                        t->drag_p0 = vyr__ev_steps(e, false, t->drag_k);
                        t->drag_s0 = (int32_t)t->scroll * t->drag_k + t->sub; t->vel = 0; return true;
    case VYR_PTR_MOVE:  if (t->dragging) {
                          const int32_t k = t->drag_k ? t->drag_k : 1;
                          const int32_t b = (int32_t)t->scroll * k + t->sub;
                          vyr__tumbler_to_k(t, t->drag_s0 + (vyr__ev_steps(e, false, k) - t->drag_p0), k);
                          t->vel = vyr__vel_step(t->vel, (int32_t)t->scroll * k + t->sub - b);
                        } return true;
    case VYR_PTR_UP:    t->dragging = false; t->vel = vyr__vel_release(t->vel);
                        { const float k = t->drag_k ? (float)t->drag_k : 1.0f;
                          if (t->vel > k || t->vel < -k) vyr__fling_start_k(t, t->vel * VYR_FLING_FACTOR, (int32_t)k);
                          else vyr__tumbler_snap(t); }        /* slow release → snap immediately */
                        return true;
    case VYR_PTR_WHEEL: {
      int16_t overflow = (int16_t)((t->count - 1) * t->item_h);
      if (!vyr__wheel_can_consume(t->scroll, overflow, e->dy)) return false;  /* at end → bubble */
      vyr__tumbler_to(t, (int16_t)(t->scroll + e->dy)); vyr__tumbler_snap(t); return true;
    }
  }
  return false;
}
/* labels[]: borrowed pointers (caller owns). sel centred initially. */
static void vyr_tumbler_init(vyr_tumbler_t* t, vyr_handle_t parent, int16_t width,
    const char* const* labels, int count, int sel, int16_t item_h, int16_t visible,
    uint16_t st_sel, uint16_t st_dim, const vyr_theme_t* th) {
  t->base.on_input = vyr__tumbler_input;
  t->count = count > VYR_TUMBLER_MAX ? VYR_TUMBLER_MAX : count;
  t->item_h = item_h; t->visible = visible; t->st_sel = st_sel; t->st_dim = st_dim;
  t->dragging = false; t->on_change = 0; t->ud = 0; t->sel = sel; t->scroll = (int16_t)(-sel * item_h);
  t->sub = 0; t->drag_k = 1;
  t->root = vyr_panel(parent, VYR_STYLE_NONE,
      VYR_LAYOUT(.width = width, .height = (int16_t)(visible * item_h),
                 .flex_dir = VYR_COL, .align = VYR_ALIGN_STRETCH));
  vyr_set_scroll_clip(t->root); vyr_set_user(t->root, t);
  int16_t vpad = (int16_t)((visible / 2) * item_h);   /* so item 0 / last can centre */
  t->content = vyr__child(t->root, VYR_STYLE_NONE,
      VYR_LAYOUT(.flex_dir = VYR_COL, .align = VYR_ALIGN_STRETCH,
                 .padding = { 0, 0, vpad, vpad }));
  for (int i = 0; i < t->count; i++) {
    vyr_handle_t cell = vyr__child(t->content, VYR_STYLE_NONE,
        VYR_LAYOUT(.height = item_h, .align = VYR_ALIGN_CENTER, .justify = VYR_JUSTIFY_CENTER));
    t->item[i] = vyr_label(cell, labels[i], i == sel ? st_sel : st_dim, 18);
  }
  for (int k = 0; k < 2; k++) {                       /* centre-band divider lines (pinned) */
    vyr_handle_t ln = vyr_create();
    vyr_set_layout(ln, VYR_LAYOUT(.width = width, .height = 1,
                                  .offset_y = (int16_t)(vpad + k * item_h)));
    vyr_set_style(ln, th->sl_track);
    vyr_set_floating(ln, true); vyr_insert_child_back(t->root, ln);
  }
}
static inline void vyr_tumbler_refresh(vyr_tumbler_t* t) { vyr_tumbler_set(t, t->sel, false); }

/* ── Scroll driver interface (drag-owner selection + fling) ───────────────
 * Scroll widgets are identified by their on_input fn so the dispatcher can
 * query/drive any of them generically without adding a vtable to the base. */
static inline bool vyr__is_scroll(void* w) {
  vyr_on_input_fn f = w ? ((vyr_widget_t*)w)->on_input : 0;
  return f == vyr__scroll_input || f == vyr__recycler_input || f == vyr__tumbler_input;
}
/* Can w still scroll in the (ddx,ddy) direction (i.e. not at the limit)? */
static bool vyr__sc_can(void* w, int16_t ddx, int16_t ddy) {
  vyr_on_input_fn f = ((vyr_widget_t*)w)->on_input;
  if (f == vyr__scroll_input)   { vyr_scroll_t* s = w;   return vyr__wheel_can_consume(s->scroll, vyr__scroll_overflow(s), s->horizontal ? ddx : ddy); }
  if (f == vyr__recycler_input) { vyr_recycler_t* r = w; int16_t o = (int16_t)(vyr__recycler_extent(r) - r->vmain); return vyr__wheel_can_consume(r->scroll, o < 0 ? 0 : o, r->horizontal ? ddx : ddy); }
  if (f == vyr__tumbler_input)  { vyr_tumbler_t* t = w;  return vyr__wheel_can_consume(t->scroll, (int16_t)((t->count - 1) * t->item_h), ddy); }
  return false;
}
/* Does w's scroll axis carry a nonzero component of (ddx,ddy)? (A vertical list
 * must NOT claim a horizontal drag as a fallback owner — that would steal a
 * horizontal slider's gesture.) */
static bool vyr__sc_axis(void* w, int16_t ddx, int16_t ddy) {
  vyr_on_input_fn f = ((vyr_widget_t*)w)->on_input;
  if (f == vyr__scroll_input)   return ((vyr_scroll_t*)w)->horizontal   ? (ddx != 0) : (ddy != 0);
  if (f == vyr__recycler_input) return ((vyr_recycler_t*)w)->horizontal ? (ddx != 0) : (ddy != 0);
  if (f == vyr__tumbler_input)  return ddy != 0;
  return false;
}
/* Apply `delta` along w's scroll axis; return the amount actually consumed. */
static int16_t vyr__sc_drive(void* w, int16_t delta) {
  vyr_on_input_fn f = ((vyr_widget_t*)w)->on_input;
  if (f == vyr__scroll_input)   { vyr_scroll_t* s = w;   int16_t b = s->scroll; vyr_scroll_to(s, (int16_t)(s->scroll + delta)); return (int16_t)(s->scroll - b); }
  if (f == vyr__recycler_input) { vyr_recycler_t* r = w; int16_t b = r->scroll; vyr_recycler_to(r, (int16_t)(r->scroll + delta)); return (int16_t)(r->scroll - b); }
  if (f == vyr__tumbler_input)  { vyr_tumbler_t* t = w;  int16_t b = t->scroll; vyr__tumbler_to(t, (int16_t)(t->scroll + delta)); return (int16_t)(t->scroll - b); }
  return 0;
}
/* A fling in steps (k per unit): the scroll view, the list and the picker. */
static int16_t vyr__sc_drive_k(void* w, int16_t delta, int32_t k) {
  if (k < 2) return vyr__sc_drive(w, delta);
  vyr_on_input_fn f = ((vyr_widget_t*)w)->on_input;
  if (f == vyr__scroll_input) {
    vyr_scroll_t* s = (vyr_scroll_t*)w;
    const int32_t b = (int32_t)s->scroll * k + s->sub;
    vyr__scroll_set_k(s, b + delta, k, true);
    return (int16_t)((int32_t)s->scroll * k + s->sub - b);
  }
  if (f == vyr__recycler_input) {
    vyr_recycler_t* r = (vyr_recycler_t*)w;
    const int32_t b = (int32_t)r->scroll * k + r->sub;
    vyr__recycler_set_k(r, b + delta, k, true);
    return (int16_t)((int32_t)r->scroll * k + r->sub - b);
  }
  if (f == vyr__tumbler_input) {
    vyr_tumbler_t* t = (vyr_tumbler_t*)w;
    const int32_t b = (int32_t)t->scroll * k + t->sub;
    vyr__tumbler_to_k(t, b + delta, k);
    return (int16_t)((int32_t)t->scroll * k + t->sub - b);
  }
  return vyr__sc_drive(w, delta);
}
static inline void vyr__sc_settle(void* w) {     /* fling settled → a tumbler snaps */
  if (((vyr_widget_t*)w)->on_input == vyr__tumbler_input) vyr__tumbler_snap((vyr_tumbler_t*)w);
}
/* Advance the active fling one frame — call once per frame before vyr_compute().
 * Decays by friction; stops (and settles) at the velocity floor or a scroll limit. */
static void vyr_scroll_animate(void) {
  if (!vyr__fling_w) return;
  vyr__fling_acc += vyr__fling_vel;
  int16_t step = (int16_t)vyr__fling_acc;
  vyr__fling_acc -= (float)step;
  /* Drive + settle under the widget's OWN context: vyr__sc_drive resolves the
   * widget's handles through the global context, so a caller that left a foreign
   * context active (the shell's per-frame tick) would otherwise shift the wrong
   * pool — corrupting whatever chrome context happened to be current. */
  vyr_ctx_t* prev = vyr_context();
  if (vyr__fling_ctx) vyr_use_context(vyr__fling_ctx);
  int16_t consumed = step ? vyr__sc_drive_k(vyr__fling_w, step, vyr__fling_k) : 0;
  vyr__fling_vel *= VYR_FLING_FRICTION;
  bool at_limit = (step != 0 && consumed == 0);
  const float stop = VYR_FLING_STOP * (float)vyr__fling_k;   /* (in the fling's steps: the same speed) */
  bool slow = (vyr__fling_vel < stop && vyr__fling_vel > -stop);
  if (at_limit || slow) { vyr__sc_settle(vyr__fling_w); vyr__fling_stop(); }
  if (prev) vyr_use_context(prev);
}

/* ── Grid (fixed columns; cells auto-wrap into rows) ────────────────────── */
typedef struct {
  vyr_handle_t root, row;
  uint8_t  cols, in_row;
  int16_t  gap;
  uint16_t bg;
} vyr_grid_t;

static void vyr_grid_init(vyr_grid_t* g, vyr_handle_t parent, uint8_t cols,
    int16_t gap, uint16_t bg) {
  g->cols = cols ? cols : 1; g->in_row = 0; g->gap = gap; g->bg = bg; g->row = VYR_NULL_HANDLE;
  g->root = vyr_panel(parent, bg,
      VYR_LAYOUT(.flex_dir = VYR_COL, .align = VYR_ALIGN_STRETCH, .gap = gap));
}
static vyr_handle_t vyr_grid_cell(vyr_grid_t* g, uint16_t style, int16_t height) {
  if (g->in_row == 0)
    g->row = vyr__child(g->root, g->bg,
        VYR_LAYOUT(.flex_dir = VYR_ROW, .gap = g->gap, .align = VYR_ALIGN_STRETCH));
  vyr_handle_t cell = vyr__child(g->row, style,
      VYR_LAYOUT(.flex_grow = 1, .flex_basis = 0, .height = height));
  if (++g->in_row >= g->cols) g->in_row = 0;
  return cell;
}

/* ── Toast (floating top-centered notification; tap to dismiss) ─────────── */
typedef struct {
  vyr_widget_t base;
  vyr_handle_t root, label;
  int16_t width;
  bool open;
} vyr_toast_t;

static inline void vyr_toast_show(vyr_toast_t* t) {
  t->open = true;  vyr_set_hidden(t->root, false);
  /* Center horizontally over the PARENT's SOLVED width — no screen_w. The
   * parent box is current from the last solve; vyr_set_offset also re-derives
   * the screen box from parent.x + this offset on the re-solve. */
  vyr_node_t* rn = vyr_resolve(t->root); vyr_ctx_t* c = vyr_context();
  if (rn && c && rn->parent != VYR_NONE)
    vyr_set_offset(t->root, (int16_t)((c->pool[rn->parent].w - t->width) / 2), 20);
}
static inline void vyr_toast_hide(vyr_toast_t* t) { if (!t->open) return; t->open = false; vyr_set_hidden(t->root, true); }
static bool vyr__toast_input(void* wp, const vyr_input_event_t* e) {
  vyr_toast_t* t = (vyr_toast_t*)wp;
  if (e->phase == VYR_PTR_UP && e->over) vyr_toast_hide(t);
  return e->phase != VYR_PTR_WHEEL;
}
static void vyr_toast_init(vyr_toast_t* t, vyr_handle_t root_parent, const char* text,
    int16_t width, uint16_t style, const vyr_theme_t* th) {
  t->base.on_input = vyr__toast_input; t->open = false; t->width = width;
  vyr_layout_t l = VYR_LAYOUT(.width = width, .flex_dir = VYR_ROW,
                              .align = VYR_ALIGN_CENTER, .justify = VYR_JUSTIFY_CENTER,
                              .padding = { 16, 16, 12, 12 },
                              .offset_y = 20);  /* top edge; centered horizontally at show time */
  t->root = vyr_create();
  vyr_set_layout(t->root, l); vyr_set_style(t->root, style); vyr_set_floating(t->root, true);
  vyr_insert_child_back(root_parent, t->root); vyr_set_user(t->root, t);
  t->label = vyr_label(t->root, text, th->text_light, th->font_size);
  vyr_set_hidden(t->root, true);
}

/* ── Modal / overlay (floating backdrop + centered card) ────────────────── */
typedef struct {
  vyr_widget_t base;
  vyr_handle_t root, card;
  bool open;
  void (*on_close)(void* ud);
  void* ud;
} vyr_modal_t;

static inline void vyr_modal_open (vyr_modal_t* m) { m->open = true;  vyr_set_hidden(m->root, false); }
static inline void vyr_modal_close(vyr_modal_t* m) {
  if (!m->open) return; m->open = false; vyr_set_hidden(m->root, true);
  if (m->on_close) m->on_close(m->ud);
}
static bool vyr__modal_input(void* wp, const vyr_input_event_t* e) {
  vyr_modal_t* m = (vyr_modal_t*)wp;
  if (e->phase == VYR_PTR_UP && e->over && !vyr__pt_in_node(m->card, e->x, e->y))
    vyr_modal_close(m);          /* click outside the card → dismiss */
  return true;                   /* backdrop blocks ALL input (incl. wheel) from the page behind */
}
static vyr_handle_t vyr_modal_init(vyr_modal_t* m, vyr_handle_t root_parent,
    uint16_t backdrop_style, int16_t card_w, int16_t card_h, const vyr_theme_t* th) {
  vyr_ctx_t* c = vyr_context();
  m->base.on_input = vyr__modal_input; m->open = false; m->on_close = 0; m->ud = 0;
  m->root = vyr_create();
  (void)c;
  /* Backdrop fills the screen-root dynamically: auto size + flex_grow (the
   * solver's "floating fills parent" rule) instead of a fixed screen_w/h baked
   * at build — so it tracks on-the-fly viewport changes. align/justify CENTER
   * still center the card inside. */
  vyr_set_layout(m->root, VYR_LAYOUT(.flex_grow = 1, .flex_dir = VYR_ROW,
                                     .align = VYR_ALIGN_CENTER, .justify = VYR_JUSTIFY_CENTER));
  vyr_set_style(m->root, backdrop_style); vyr_set_floating(m->root, true);
  vyr_insert_child_back(root_parent, m->root); vyr_set_user(m->root, m);
  m->card = vyr__child(m->root, th->modal_card,
      VYR_LAYOUT(.width = card_w, .height = card_h, .flex_dir = VYR_COL,
                 .align = VYR_ALIGN_STRETCH, .gap = 10, .padding = { 16, 16, 16, 16 }));
  vyr_set_hidden(m->root, true);
  return m->card;            /* caller fills the card */
}

/* ── Calendar (trigger row → modal month grid; tap a day to pick) ────────── */
static inline int vyr__cal_dow(int y, int m, int d) {        /* 0 = Sunday (Sakamoto) */
  static const int t[] = { 0,3,2,5,0,3,5,1,4,6,2,4 };
  if (m < 3) y -= 1;
  return (y + y/4 - y/100 + y/400 + t[m-1] + d) % 7;
}
static inline int vyr__cal_dim(int y, int m) {
  static const int d[] = { 31,28,31,30,31,30,31,31,30,31,30,31 };
  if (m == 2 && ((y%4==0 && y%100!=0) || y%400==0)) return 29;
  return d[m-1];
}
static const char* const vyr__cal_mon[12] = {
  "January","February","March","April","May","June","July","August","September","October","November","December" };

typedef struct {
  vyr_widget_t base;
  vyr_handle_t root, lbl, prev, next, title, cancel;
  vyr_handle_t cells[42], cell_lbls[42];
  vyr_modal_t  modal;
  vyr_calendar_state_t* date;
  uint16_t vyear; uint8_t vmonth;
  uint8_t  font, small;
  uint16_t s_cell, s_sel;
  char titlebuf[20], lblbuf[24], daybuf[42][3];
  void (*on_change)(void* ud, vyr_calendar_state_t d);
  void* ud;
} vyr_calendar_t;

static inline void vyr__cal_update_label(vyr_calendar_t* c) {
  snprintf(c->lblbuf, sizeof c->lblbuf, "%04u-%02u-%02u",
           (unsigned)c->date->year, (unsigned)c->date->month, (unsigned)c->date->day);
  vyr_set_text(c->lbl, c->lblbuf, 0, c->font);
}
static inline void vyr__cal_render(vyr_calendar_t* c) {
  snprintf(c->titlebuf, sizeof c->titlebuf, "%s %u", vyr__cal_mon[c->vmonth-1], (unsigned)c->vyear);
  vyr_set_text(c->title, c->titlebuf, 0, 16);
  int first = vyr__cal_dow(c->vyear, c->vmonth, 1), dim = vyr__cal_dim(c->vyear, c->vmonth);
  for (int i = 0; i < 42; i++) {
    int day = i - first + 1;
    if (day >= 1 && day <= dim) {
      snprintf(c->daybuf[i], sizeof c->daybuf[i], "%d", day);
      vyr_set_text(c->cell_lbls[i], c->daybuf[i], 0, 12);
      bool sel = (c->vyear == c->date->year && c->vmonth == c->date->month && day == c->date->day);
      vyr_set_style(c->cells[i], sel ? c->s_sel : c->s_cell);   /* selected = blue circle, else transparent */
    } else {
      vyr_set_text(c->cell_lbls[i], "", 0, 12);                 /* blank, but cell keeps its 24×24 column slot */
      vyr_set_style(c->cells[i], c->s_cell);
    }
  }
}
static bool vyr__cal_input(void* wp, const vyr_input_event_t* e) {
  vyr_calendar_t* c = (vyr_calendar_t*)wp;
  if (e->phase == VYR_PTR_WHEEL) return false;
  if (e->phase != VYR_PTR_UP || !e->over) return true;
  if (!c->modal.open && vyr__pt_in_node(c->root, e->x, e->y)) {     /* trigger → open */
    c->vyear = c->date->year; c->vmonth = c->date->month;
    vyr__cal_render(c); vyr_modal_open(&c->modal); return true;
  }
  if (vyr__pt_in_node(c->prev, e->x, e->y)) {
    if (c->vmonth == 1) { c->vmonth = 12; c->vyear--; } else c->vmonth--; vyr__cal_render(c); return true;
  }
  if (vyr__pt_in_node(c->next, e->x, e->y)) {
    if (c->vmonth == 12) { c->vmonth = 1; c->vyear++; } else c->vmonth++; vyr__cal_render(c); return true;
  }
  if (vyr__pt_in_node(c->cancel, e->x, e->y)) { vyr_modal_close(&c->modal); return true; }
  int first = vyr__cal_dow(c->vyear, c->vmonth, 1), dim = vyr__cal_dim(c->vyear, c->vmonth);
  for (int i = 0; i < 42; i++) {
    int day = i - first + 1;
    if (day >= 1 && day <= dim && vyr__pt_in_node(c->cells[i], e->x, e->y)) {
      c->date->year = c->vyear; c->date->month = c->vmonth; c->date->day = (uint8_t)day;
      vyr__cal_update_label(c); vyr_modal_close(&c->modal);
      if (c->on_change) c->on_change(c->ud, *c->date);
      return true;
    }
  }
  return true;
}
static void vyr_calendar_init(vyr_calendar_t* c, vyr_handle_t parent, vyr_handle_t root_parent,
    vyr_calendar_state_t* date, uint16_t backdrop_style, const vyr_theme_t* th) {
  c->base.on_input = vyr__cal_input; c->date = date; c->font = th->font_size; c->small = th->small_font;
  c->s_cell = VYR_STYLE_NONE; c->s_sel = th->btn_hover; c->on_change = 0; c->ud = 0;   /* clv3: day cells transparent, selected = blue circle */
  c->vyear = date->year; c->vmonth = date->month;
  /* Trigger row: "Pick Date:" label (left) + input-styled date box (right) — clv3_calendar_widget. */
  c->root = vyr_panel(parent, VYR_STYLE_NONE,
      VYR_LAYOUT(.flex_dir = VYR_ROW, .align = VYR_ALIGN_CENTER, .justify = VYR_JUSTIFY_BETWEEN));
  vyr_set_user(c->root, c);
  vyr_label(c->root, "Pick Date:", th->text_dark, th->font_size);
  vyr_handle_t box = vyr__child(c->root, th->input_box,
      VYR_LAYOUT(.flex_dir = VYR_ROW, .align = VYR_ALIGN_CENTER,
                 .justify = VYR_JUSTIFY_CENTER, .padding = { 6, 6, 4, 4 }));
  c->lbl = vyr_label(box, "", th->text_dark, th->font_size); vyr__cal_update_label(c);
  /* Modal: 206-wide card (pad 8, gap 4), COL stretch — clv3_calendar_modal_fn. */
  vyr_handle_t card = vyr_modal_init(&c->modal, root_parent, backdrop_style, 206, -1, th);
  vyr_set_user(card, c);                                   /* clicks inside the card route to the calendar */
  vyr_set_layout(card, VYR_LAYOUT(.width = 206, .flex_dir = VYR_COL, .align = VYR_ALIGN_STRETCH,
                                  .gap = 4, .padding = { 8, 8, 8, 8 }));

  /* Header: "<" (blue 24×24 circle) + title (grow, centered) + ">" (blue 24×24 circle). */
  vyr_handle_t hdr = vyr__child(card, VYR_STYLE_NONE,
      VYR_LAYOUT(.flex_dir = VYR_ROW, .align = VYR_ALIGN_CENTER));
  vyr_layout_t lnav = VYR_LAYOUT(.width = 24, .height = 24, .flex_dir = VYR_ROW,
                                 .align = VYR_ALIGN_CENTER, .justify = VYR_JUSTIFY_CENTER);
  c->prev = vyr__child(hdr, th->btn_default, lnav); vyr_label(c->prev, "<", th->btn_text, 16);
  { vyr_handle_t tc = vyr__child(hdr, VYR_STYLE_NONE,
        VYR_LAYOUT(.flex_grow = 1, .flex_basis = 0, .flex_dir = VYR_ROW,
                   .align = VYR_ALIGN_CENTER, .justify = VYR_JUSTIFY_CENTER));
    c->title = vyr_label(tc, c->titlebuf, th->text_dark, 16); }
  c->next = vyr__child(hdr, th->btn_default, lnav); vyr_label(c->next, ">", th->btn_text, 16);

  /* Weekday header (Su..Sa) + 6-row day grid — transparent 24×24 cells, gap 4
   * (fixed cells, NOT justify-between, so empty leading cells hold their column). */
  static const char* const wd[7] = { "Su","Mo","Tu","We","Th","Fr","Sa" };
  vyr_layout_t lcell = VYR_LAYOUT(.width = 24, .height = 24, .flex_dir = VYR_ROW,
                                  .align = VYR_ALIGN_CENTER, .justify = VYR_JUSTIFY_CENTER);
  vyr_handle_t wkrow = vyr__child(card, VYR_STYLE_NONE,
      VYR_LAYOUT(.flex_dir = VYR_ROW, .gap = 4));
  for (int i = 0; i < 7; i++) {
    vyr_handle_t wc = vyr__child(wkrow, VYR_STYLE_NONE, lcell);
    vyr_label(wc, wd[i], th->text_dark, 12);
  }
  for (int r = 0; r < 6; r++) {
    vyr_handle_t row = vyr__child(card, VYR_STYLE_NONE,
        VYR_LAYOUT(.flex_dir = VYR_ROW, .gap = 4));
    for (int col = 0; col < 7; col++) {
      int i = r * 7 + col;
      c->cells[i] = vyr__child(row, VYR_STYLE_NONE, lcell);
      c->cell_lbls[i] = vyr_label(c->cells[i], "", th->text_dark, 12);
    }
  }

  /* Cancel button (full-width blue) — closes the modal (handled in vyr__cal_input). */
  c->cancel = vyr__child(card, th->btn_default,
      VYR_LAYOUT(.flex_dir = VYR_ROW, .align = VYR_ALIGN_CENTER,
                 .justify = VYR_JUSTIFY_CENTER, .padding = { 12, 12, 6, 6 }));
  vyr_label(c->cancel, "Cancel", th->btn_text, th->font_size);
  vyr__cal_render(c);
}

/* ── Pointer dispatcher — capture + bubbling + wheel + scroll-steal ──────── *
 * Modeled on clay_lite's input model:
 *   - vyr__captured  ≈ active_pointer_id  : the widget that consumed DOWN keeps
 *     all drag MOVEs and the UP, even off-element (capture).
 *   - vyr__exclusive ≈ pointer_exclusive_id: a widget (e.g. a vertical slider)
 *     locks the gesture so a scroll ancestor can't steal a vertical drag.
 *   - vyr__focused   ≈ focused_id          : keyboard focus (text input).
 * Events bubble: the hit node's nearest widget gets first refusal; if it
 * returns false the event passes to the next ancestor widget. */
static void* vyr__hover;
static void* vyr__captured;
static vyr_id_t vyr__captured_node = VYR_NONE;
static void* vyr__exclusive;
static void* vyr__focused;
static bool  vyr__was_down;
static int16_t vyr__press_x, vyr__press_y;
static uint8_t vyr__press_sx, vyr__press_sy;   /* the press's pixel within its unit (sub-unit scroll) */
static bool  vyr__steal_checked;
/* Input-change gate (clay_lite_route_input parity): -32768 sentinel forces the
 * first frame through; cont_no_move keeps MOVEs flowing 3 extra frames after a
 * held pointer stops (press-hold widgets), then idle frames skip the walk. */
static int16_t vyr__prev_mx = -32768, vyr__prev_my = -32768;
static uint8_t vyr__prev_sx, vyr__prev_sy;   /* ... and its pixel within the unit (sub-unit scroll) */
static uint8_t vyr__cont_no_move;

/* Keyboard routing: a focused text-input registers a key handler + blur cb via
 * vyr_set_key_focus; vyr_key delivers events to it, and a press on any OTHER
 * widget blurs it (cleared in the dispatcher press block below). */
static void*  vyr__key_w;
static bool  (*vyr__key_cb)(void*, uint32_t, const char*);
static void  (*vyr__key_blur)(void*);
/* A widget taking the keys blurs the one that held them (two text inputs never
 * both show a caret); vyr_set_key_focus(0, 0, 0) blurs the holder and clears it. */
static inline void vyr_set_key_focus(void* w, bool (*cb)(void*, uint32_t, const char*), void (*blur)(void*)) {
  if (vyr__key_w && vyr__key_w != w) {
    void* old = vyr__key_w;
    void (*old_blur)(void*) = vyr__key_blur;
    vyr__key_w = 0; vyr__key_cb = 0; vyr__key_blur = 0;   /* cleared first: a blur that takes the keys again is not undone */
    if (old_blur) old_blur(old);
  }
  vyr__key_w = w; vyr__key_cb = cb; vyr__key_blur = blur;
}
static inline void* vyr_key_focus(void) { return vyr__key_w; }
static inline void vyr_key(uint32_t code, const char* text) { if (vyr__key_cb) vyr__key_cb(vyr__key_w, code, text); }

static inline void vyr_input_reset(void) {
  vyr__hover = vyr__captured = vyr__exclusive = vyr__focused = 0;
  vyr__captured_node = VYR_NONE; vyr__was_down = false; vyr__steal_checked = false;
  vyr__key_w = 0; vyr__key_cb = 0; vyr__key_blur = 0;
  vyr__prev_mx = vyr__prev_my = -32768; vyr__cont_no_move = 0;
}
/* Cancel the gesture in flight without moving the pointer: the captured
 * widget gets an UP away from it (no click), the hovered one a leave, and the
 * router forgets both. A leave sent as a move to (-1,-1) instead reaches a
 * pressed slider as a drag to the far left. Call under the widgets' context. */
static inline void vyr_input_cancel(void) {
  if (vyr__captured) {
    vyr_input_event_t up = { .phase = VYR_PTR_UP, .x = -1, .y = -1, .over = false };
    ((vyr_widget_t*)vyr__captured)->on_input(vyr__captured, &up);
  }
  if (vyr__hover) {
    vyr_input_event_t lv = { .phase = VYR_PTR_MOVE, .x = -1, .y = -1, .over = false };
    ((vyr_widget_t*)vyr__hover)->on_input(vyr__hover, &lv);
  }
  vyr__hover = vyr__captured = vyr__exclusive = 0;
  vyr__captured_node = VYR_NONE; vyr__was_down = false; vyr__steal_checked = false;
  vyr__prev_mx = vyr__prev_my = -32768; vyr__cont_no_move = 0;
}
/* A widget calls this in its DOWN handler to prevent scroll-steal of its drag. */
static inline void vyr_input_set_exclusive(void* w) { vyr__exclusive = w; }
static inline void  vyr_input_set_focus(void* w) { vyr__focused = w; }
static inline void* vyr_input_focused(void) { return vyr__focused; }

#define VYR_N(c, i) (&(c)->pool[(i)])
/* Node's widget back-ref via the client's users table (node diet: u16 slot), held to the table's count. */
static inline void* vyr__usr(vyr_ctx_t* c, const vyr_node_t* nd) {
  return (c->users && nd->user_idx && nd->user_idx < c->users_cap) ? c->users[nd->user_idx] : 0;
}
/* Nearest ancestor widget of the hit node (deepest first). */
static inline void* vyr__deepest(vyr_ctx_t* c, vyr_node_t* nd) {
  for (; nd; nd = (nd->parent != VYR_NONE) ? VYR_N(c, nd->parent) : 0)
    { void* u = vyr__usr(c, nd); if (u) return u; }
  return 0;
}
/* Bubble an event up from `nd`; return the consuming widget and (out) its node. */
static inline void* vyr__bubble(vyr_ctx_t* c, vyr_node_t* nd, const vyr_input_event_t* e, vyr_id_t* node_out) {
  for (; nd; nd = (nd->parent != VYR_NONE) ? VYR_N(c, nd->parent) : 0) {
    void* u = vyr__usr(c, nd);
    if (u && ((vyr_widget_t*)u)->on_input(u, e)) {
      if (node_out) *node_out = (vyr_id_t)(nd - c->pool);
      return u;
    }
  }
  return 0;
}
/* Is `w` an ancestor-or-self (by user) of the hit node? (the "over" test) */
static inline bool vyr__over(vyr_ctx_t* c, vyr_node_t* nd, void* w) {
  for (; nd; nd = (nd->parent != VYR_NONE) ? VYR_N(c, nd->parent) : 0)
    if (vyr__usr(c, nd) == w) return true;
  return false;
}
/* Nearest SCROLL_CLIP ancestor (strictly above `from`) carrying a widget. */
static inline void* vyr__scroll_ancestor(vyr_ctx_t* c, vyr_id_t from) {
  if (from == VYR_NONE) return 0;
  for (vyr_id_t p = VYR_N(c, from)->parent; p != VYR_NONE; p = VYR_N(c, p)->parent)
    if (VYR_N(c, p)->flags.scroll_clip) { void* u = vyr__usr(c, VYR_N(c, p)); if (u) return u; }
  return 0;
}
/* Pick the drag's sticky owner (clay_lite parity): the deepest scroll from
 * `captured`/`node` upward that can still scroll in the (ddx,ddy) direction. If
 * every scroll in the chain is at its limit, the deepest one still owns it (and
 * clamps); 0 if there is no scroll in the chain (keep the original capture). */
static inline void* vyr__drag_owner(vyr_ctx_t* c, void* captured, vyr_id_t node, int16_t ddx, int16_t ddy) {
  void* deepest = 0;   /* fallback: deepest AXIS-MATCHING scroll (owns + clamps at its limit) */
  if (vyr__is_scroll(captured)) {
    if (vyr__sc_can(captured, ddx, ddy)) return captured;
    if (vyr__sc_axis(captured, ddx, ddy)) deepest = captured;
  }
  for (vyr_id_t p = (node != VYR_NONE) ? VYR_N(c, node)->parent : VYR_NONE; p != VYR_NONE; p = VYR_N(c, p)->parent) {
    void* w = vyr__usr(c, VYR_N(c, p));
    if (VYR_N(c, p)->flags.scroll_clip && w && vyr__is_scroll(w)) {
      if (vyr__sc_can(w, ddx, ddy)) return w;
      if (!deepest && vyr__sc_axis(w, ddx, ddy)) deepest = w;
    }
  }
  return deepest;
}

/* Returns true when the frame carried real input (clay_lite_route_input's
 * change-detection contract). Idle frames — pointer unchanged, no press edge,
 * no wheel — return false WITHOUT running the hit-test / hover / dispatch
 * walk. That walk is O(live nodes) (children can escape their parent box, so
 * only clip rects prune) and is the dominant per-frame guest-resident cost;
 * with a parked pointer it is pure waste, every tick, at full sandbox tax.
 * Trade-off (same as clv3): hover under content animating beneath a
 * motionless pointer refreshes on the next real pointer event. */
static bool vyr_input_ex(int16_t x, int16_t y, bool down, int16_t wheel_dx, int16_t wheel_dy) {
  vyr_ctx_t* c = vyr_context();
  if (!c) return false;
  /* The key holder's per-frame call (a text input settles its scroll once the
   * host laid it out, or after a resize); before the idle gate below. */
  if (vyr__key_cb) vyr__key_cb(vyr__key_w, VYR_KEY_SYNC, 0);
  /* With sub-unit scroll the host says where in its unit the pointer is: a move
   * within one unit is a move. */
  const bool subk = vyr_sub_steps(c) >= 2;
  const vyr_tail3_t* t3 = vyr__tail3(c);
  const uint8_t sx = subk ? t3->ptr_sub_x : 0, sy = subk ? t3->ptr_sub_y : 0;
  if (down && x == vyr__prev_mx && y == vyr__prev_my && sx == vyr__prev_sx && sy == vyr__prev_sy) {
    if (vyr__cont_no_move < 4) vyr__cont_no_move++;       /* clamp: no wrap-glitch */
  } else vyr__cont_no_move = 0;
  bool changed = x != vyr__prev_mx || y != vyr__prev_my || sx != vyr__prev_sx || sy != vyr__prev_sy
              || (vyr__cont_no_move && vyr__cont_no_move < 4)
              || down != vyr__was_down
              || wheel_dx || wheel_dy;
  if (!changed) return false;
  vyr__prev_mx = x; vyr__prev_my = y;
  vyr__prev_sx = sx; vyr__prev_sy = sy;
  vyr_node_t* hit = vyr_resolve(vyr_hit_test(x, y));

  /* Wheel: bubble from the hit node (independent of capture). Carries both axes
   * so horizontal lists scroll on dx while vertical lists scroll on dy. */
  if (wheel_dx || wheel_dy) {
    vyr_input_event_t e = { .phase = VYR_PTR_WHEEL, .x = x, .y = y, .dx = wheel_dx, .dy = wheel_dy, .over = true, .sx = sx, .sy = sy };
    vyr__bubble(c, hit, &e, 0);
  }

  /* Hover (deepest widget gets enter/leave). */
  void* hv = vyr__deepest(c, hit);
  if (hv != vyr__hover) {
    vyr_input_event_t lv = { .phase = VYR_PTR_MOVE, .x = x, .y = y, .over = false, .sx = sx, .sy = sy };
    vyr_input_event_t en = { .phase = VYR_PTR_MOVE, .x = x, .y = y, .over = true, .sx = sx, .sy = sy };
    if (vyr__hover) ((vyr_widget_t*)vyr__hover)->on_input(vyr__hover, &lv);
    if (hv)         ((vyr_widget_t*)hv)->on_input(hv, &en);
    vyr__hover = hv;
  }

  if (down && !vyr__was_down) {                         /* press → capture (bubbled) */
    vyr__exclusive = 0; vyr__steal_checked = false;
    vyr__press_x = x; vyr__press_y = y; vyr__captured_node = VYR_NONE;
    vyr__press_sx = sx; vyr__press_sy = sy;
    vyr_input_event_t e = { .phase = VYR_PTR_DOWN, .x = x, .y = y, .over = true, .sx = sx, .sy = sy };
    vyr__captured = vyr__bubble(c, hit, &e, &vyr__captured_node);
    vyr__focused = vyr__captured;                       /* click sets/clears focus */
    if (vyr__key_w && vyr__captured != vyr__key_w)     /* pressed elsewhere → blur the text input */
      vyr_set_key_focus(0, 0, 0);
  } else if (!down && vyr__was_down) {                  /* release → UP to captured */
    if (vyr__captured) {
      vyr_input_event_t e = { .phase = VYR_PTR_UP, .x = x, .y = y, .over = vyr__over(c, hit, vyr__captured), .sx = sx, .sy = sy };
      ((vyr_widget_t*)vyr__captured)->on_input(vyr__captured, &e);
    }
    vyr__captured = 0; vyr__captured_node = VYR_NONE; vyr__exclusive = 0;
  } else if (down && vyr__captured) {                   /* drag → MOVE to captured, with drag-owner handoff */
    if (!vyr__steal_checked && vyr__exclusive != vyr__captured) {
      int16_t dx = (int16_t)(x - vyr__press_x), dy = (int16_t)(y - vyr__press_y);
      int16_t adx = dx < 0 ? (int16_t)-dx : dx, ady = dy < 0 ? (int16_t)-dy : dy;
      if (adx >= 8 || ady >= 8) {                       /* gesture committed → pick the sticky scroll owner */
        int16_t lx = (adx >= ady) ? dx : 0;             /* axis-lock: only the dominant axis claims */
        int16_t ly = (adx >= ady) ? 0 : dy;
        void* owner = vyr__drag_owner(c, vyr__captured, vyr__captured_node, lx, ly);
        if (owner && owner != vyr__captured) {          /* hand the whole gesture to the owning scroll */
          vyr_input_event_t cancel = { .phase = VYR_PTR_UP, .x = x, .y = y, .over = false, .sx = sx, .sy = sy };
          ((vyr_widget_t*)vyr__captured)->on_input(vyr__captured, &cancel);
          vyr_input_event_t start = { .phase = VYR_PTR_DOWN, .x = vyr__press_x, .y = vyr__press_y, .over = true,
                                      .sx = vyr__press_sx, .sy = vyr__press_sy };
          ((vyr_widget_t*)owner)->on_input(owner, &start);
          vyr__captured = owner;
        }
        vyr__steal_checked = true;
      }
    }
    vyr_input_event_t e = { .phase = VYR_PTR_MOVE, .x = x, .y = y, .over = vyr__over(c, hit, vyr__captured), .sx = sx, .sy = sy };
    ((vyr_widget_t*)vyr__captured)->on_input(vyr__captured, &e);
  }
  vyr__was_down = down;
  return true;
}
/* Back-compat: vertical-wheel-only entry point (dx = 0). */
static inline bool vyr_input(int16_t x, int16_t y, bool down, int16_t wheel_dy) {
  return vyr_input_ex(x, y, down, 0, wheel_dy);
}
#undef VYR_N

static inline bool vyr_input_pointer(int16_t x, int16_t y, bool down) { return vyr_input(x, y, down, 0); }

/* Nearest widget at (x,y) — convenience for callers/tests. */
static inline void* vyr__widget_at(int16_t x, int16_t y) {
  vyr_ctx_t* c = vyr_context();
  return c ? vyr__deepest(c, vyr_resolve(vyr_hit_test(x, y))) : 0;
}

/* ── Keyboard focus: an app driven without a pointer ────────────────────────
 * The app registers the widgets a tap can reach, in reading order, once they
 * are built (vyr_focus_add; one inside a scroll view names the view, which
 * then scrolls it into sight). Each frame it passes the pointer through
 * vyr_focus_pointer() before vyr_input_ex(), and a key through
 * vyr_focus_key() before vyr_key():
 *   TAB / BACKTAB  the next / previous widget, wrapping;
 *   arrows         the nearest widget that way (the distance along it plus
 *                  three times the distance across, between centres); past
 *                  the last one on screen, UP / DOWN go on in reading order;
 *   ENTER          a tap at its centre, through the router (no widget knows).
 * While the keys have the focus and the pointer rests, the router sees the
 * pointer over the focused widget: its own hover look marks the focus.
 * Moving or pressing the pointer takes it back. A text input holding the keys
 * keeps the arrows and ENTER; TAB still leaves it. A widget whose centre
 * something covers (a modal, the edge of its scroll view) takes no focus. */
#define VYR_KEY_TAB     9u
#define VYR_KEY_ENTER   13u
#define VYR_KEY_UP      0x26u
#define VYR_KEY_DOWN    0x28u
#define VYR_KEY_BACKTAB 0x109u   /* Shift+Tab (the platform's private code) */
#ifndef VYR_FOCUS_MAX
#define VYR_FOCUS_MAX 32
#endif

typedef struct {
  vyr_handle_t  item[VYR_FOCUS_MAX];
  vyr_scroll_t* view[VYR_FOCUS_MAX];   /* the scroll view holding it, or NULL */
  uint8_t       n;
  int8_t        cur;                    /* -1: none yet */
  bool          on;                     /* the keys have the focus */
  int16_t       px, py;                 /* the pointer while they have it */
} vyr_focus_t;

static inline void vyr_focus_clear(vyr_focus_t* f) { f->n = 0; f->cur = -1; f->on = false; }
static inline void vyr_focus_add(vyr_focus_t* f, vyr_handle_t h, vyr_scroll_t* view) {
  if (f->n >= VYR_FOCUS_MAX) return;
  f->item[f->n] = h;
  f->view[f->n] = view;
  f->n++;
}

/* Its centre, when a tap there reaches it. */
static inline bool vyr__focus_at(vyr_handle_t h, int16_t* x, int16_t* y) {
  vyr_ctx_t* c = vyr_context();
  const vyr_node_t* n = vyr_resolve(h);
  if (!c || !n || n->flags.hidden || n->w <= 0 || n->h <= 0) return false;
  const int16_t cx = (int16_t)(n->x + n->w / 2), cy = (int16_t)(n->y + n->h / 2);
  void* w = vyr_get_user(h);
  if (w && vyr__deepest(c, vyr_resolve(vyr_hit_test(cx, cy))) != w) return false;
  *x = cx;
  *y = cy;
  return true;
}

static inline bool vyr__focus_live(vyr_handle_t h) {
  const vyr_node_t* n = vyr_resolve(h);
  return n && !n->flags.hidden;
}

/* Scroll the focused widget's view until all of it shows. */
static inline void vyr__focus_reveal(vyr_focus_t* f, int i) {
  vyr_scroll_t* s = f->view[i];
  if (!s) return;
  const vyr_node_t* n = vyr_resolve(f->item[i]);
  const vyr_node_t* vp = vyr_resolve(s->root);
  if (!n || !vp) return;
  const int16_t a0 = s->horizontal ? n->x : n->y, a1 = (int16_t)(a0 + (s->horizontal ? n->w : n->h));
  const int16_t v0 = s->horizontal ? vp->x : vp->y, v1 = (int16_t)(v0 + (s->horizontal ? vp->w : vp->h));
  int16_t to = s->scroll;
  if (a0 < v0) to = (int16_t)(to + (v0 - a0));
  else if (a1 > v1) to = (int16_t)(to - (a1 - v1));
  vyr_scroll_to(s, to);
}

/* The next (dir 1) or previous (-1) live widget in reading order. */
static inline int vyr__focus_step(const vyr_focus_t* f, int dir) {
  const int n = f->n;
  const int start = f->cur >= 0 ? f->cur : (dir > 0 ? n - 1 : 0);
  for (int k = 1; k <= n; k++) {
    const int i = ((start + dir * k) % n + n) % n;
    if (vyr__focus_live(f->item[i])) return i;
  }
  return -1;
}

/* The nearest reachable widget in an arrow's direction (-1: none). */
static inline int vyr__focus_near(const vyr_focus_t* f, uint32_t key) {
  int16_t ax, ay;
  if (f->cur < 0 || !vyr__focus_at(f->item[f->cur], &ax, &ay)) return -1;
  int best = -1;
  int32_t best_score = 0x7FFFFFFF;
  for (int k = 0; k < f->n; k++) {
    int16_t bx, by;
    if (k == f->cur || !vyr__focus_at(f->item[k], &bx, &by)) continue;
    const int32_t dx = bx - ax, dy = by - ay;
    int32_t along, across;
    if (key == VYR_KEY_RIGHT)     { if (dx <= 0) continue; along = dx;  across = dy < 0 ? -dy : dy; }
    else if (key == VYR_KEY_LEFT) { if (dx >= 0) continue; along = -dx; across = dy < 0 ? -dy : dy; }
    else if (key == VYR_KEY_DOWN) { if (dy <= 0) continue; along = dy;  across = dx < 0 ? -dx : dx; }
    else                          { if (dy >= 0) continue; along = -dy; across = dx < 0 ? -dx : dx; }
    const int32_t score = along + 3 * across;
    if (score < best_score) { best_score = score; best = k; }
  }
  return best;
}

/* A key: true when the focus used it (the app then skips vyr_key). */
static inline bool vyr_focus_key(vyr_focus_t* f, uint32_t code, bool down) {
  if (!down || !f->n) return false;
  const bool typing = vyr__key_cb != 0;   /* a text input holds the keys */
  int to;
  if (code == VYR_KEY_TAB || code == VYR_KEY_BACKTAB) {
    /* The next one a tap can reach, scrolled into sight first; one that
     * stays covered (behind a modal) is passed over. */
    const int dir = code == VYR_KEY_TAB ? 1 : -1;
    const int8_t was = f->cur;
    to = -1;
    for (int tries = 0; tries < f->n && to < 0; tries++) {
      const int k = vyr__focus_step(f, dir);
      if (k < 0) break;
      f->cur = (int8_t)k;
      int16_t x, y;
      if (!vyr__focus_at(f->item[k], &x, &y) && f->view[k]) vyr__focus_reveal(f, k);
      if (vyr__focus_at(f->item[k], &x, &y)) to = k;
    }
    f->cur = was;
  } else if (code == VYR_KEY_UP || code == VYR_KEY_DOWN || code == VYR_KEY_LEFT || code == VYR_KEY_RIGHT) {
    if (typing) return false;
    if (!f->on || f->cur < 0) to = vyr__focus_step(f, 1);
    else {
      to = vyr__focus_near(f, code);
      if (to < 0 && (code == VYR_KEY_UP || code == VYR_KEY_DOWN)) {
        const int k = vyr__focus_step(f, code == VYR_KEY_DOWN ? 1 : -1);
        /* On in reading order, without wrapping round. */
        if (k >= 0 && ((code == VYR_KEY_DOWN) ? k > f->cur : k < f->cur)) to = k;
      }
      if (to < 0) return true;   /* nothing that way: the key is still the focus's */
    }
  } else if (code == VYR_KEY_ENTER) {
    int16_t x, y;
    if (typing || !f->on || f->cur < 0 || !vyr__focus_at(f->item[f->cur], &x, &y)) return false;
    vyr_input_ex(x, y, false, 0, 0);
    vyr_input_ex(x, y, true, 0, 0);
    vyr_input_ex(x, y, false, 0, 0);
    return true;
  } else {
    return false;
  }
  if (to < 0) return false;
  if (typing) vyr_set_key_focus(0, 0, 0);   /* TAB leaves a text input (blurs it) */
  f->cur = (int8_t)to;
  f->on = true;
  vyr__focus_reveal(f, to);
  int16_t x, y;
  if (vyr__focus_at(f->item[to], &x, &y)) vyr_input_ex(x, y, false, 0, 0);   /* its hover, now */
  return true;
}

/* The pointer for vyr_input_ex: while the keys have the focus and the pointer
 * rests, the focused widget's centre; a moved or pressed pointer takes over. */
static inline void vyr_focus_pointer(vyr_focus_t* f, int16_t* x, int16_t* y, bool* down) {
  if (f->on && !*down && *x == f->px && *y == f->py) {
    int16_t cx, cy;
    if (f->cur >= 0 && vyr__focus_at(f->item[f->cur], &cx, &cy)) { *x = cx; *y = cy; }
    return;
  }
  f->on = false;
  f->px = *x;
  f->py = *y;
}

#endif /* VYR_WIDGETS_H */
