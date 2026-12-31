/* vk_busy.h -- the suite's loader, for a wait the user should see (vk_app.h first, then this):
 *
 *   spinner   an arc turning in a small square node (a slice: guests/include/vy_guest_pix.h), for a wait with nothing
 *             to show yet -- on its own in an empty page, beside a caption, or where a header's button was;
 *   bar       a thin line across its parent, for a wait while what is shown stays (a refresh, the next part of a
 *             page): the share done when the length is known (vk_busy_progress), else a segment sliding to and fro.
 *             It floats over its parent (nothing moves when it shows), across its width, along the bottom edge
 *             of an anchor (a header) or at the parent's top.
 *
 *   vk_busy_t spin, bar;
 *   vk_spin_make(&spin, parent, 28);        // hidden until a wait has lasted VK_BUSY_DELAY_MS
 *   vk_bar_make(&bar, parent, 3, head);     // over parent, under head's bottom edge (VK_NO_ANCHOR: its top)
 *   vk_busy_set(&spin, true) ... false;     // a wait begins / ends
 *   in VK_EV_FRAME: vk_busy_frame(now_ms); // every loader made: shows, hides, turns
 *
 * A wait shorter than VK_BUSY_DELAY_MS shows nothing; one shown stays at least VK_BUSY_MIN_MS (no flash). Driven by
 * the app's frames only: hidden, behind other apps or with the display asleep (no frames) it costs nothing, and a
 * step is drawn only when the arc or the segment has moved. Colours: the app's accent on the suite's faint track.
 *
 * Slices need the context's ext array -- a flags byte a node (vy_pix_flags_init): the app's own (#define VK_EXT
 * g_ext before this header, for an app that paints its own slices -- it calls vy_pix_flags_init before any loader is
 * made) or one made here; and a batch
 * (#define VK_BATCH g_batch to share the app's). */
#ifndef VK_BUSY_H
#define VK_BUSY_H

/* The kit's own batch carries one node at a time -- a spinner's two arcs, a picture's fill and view: under 200
 * bytes. (An app that paints more with its own batch includes vy_guest_pix.h first, at the size it wants.) */
#ifndef VY_PIX_BATCH_BYTES
#define VY_PIX_BATCH_BYTES 512u
#endif
#include "guests/include/vy_guest_pix.h"

#ifndef VK_BUSY_DELAY_MS
#define VK_BUSY_DELAY_MS 250u
#endif
#ifndef VK_BUSY_MIN_MS
#define VK_BUSY_MIN_MS 400u
#endif
#define VK_BUSY_TURN_MS 900u     /* one turn of the spinner          */
#define VK_BUSY_STEPS   24u      /* ... in this many steps (15 deg)  */
#define VK_BUSY_SWEEP_MS 1400u   /* the bar's segment across and back */
#define VK_BUSY_MAX     8

#ifndef VK_EXT
static uint8_t vk__ext[sizeof vk_pool / sizeof vk_pool[0]];   /* (a flags byte a node: VYR_EXT_SPARSE_FLAGS) */
#define VK_EXT vk__ext
#endif
#ifndef VK_BATCH
static vy_pix_batch_t vk__batch;
#define VK_BATCH vk__batch
#endif

enum { VK_BUSY_SPIN = 1, VK_BUSY_BAR };
#define VK_NO_ANCHOR ((vyr_handle_t){ VYR_NONE, 0 })
typedef struct {
  vyr_handle_t root;          /* the spinner's node, or the bar's track            */
  vyr_handle_t seg;           /* the bar's segment                                 */
  vyr_handle_t anchor;        /* the bar: under this node's bottom edge (id VYR_NONE: the parent's top) */
  vyr_handle_t parent;
  int16_t      off_y;         /* the bar's offset as placed last                   */
  uint8_t      kind;
  uint8_t      want;          /* a wait is on                                      */
  uint8_t      shown;
  int16_t      size;          /* the spinner's side, the bar's height (dp)         */
  int16_t      at;            /* the step drawn last (-1: none since shown)        */
  int16_t      seg_x, seg_w;  /* the bar's segment as placed last                  */
  uint32_t     t_want, t_shown;
  uint32_t     done, total;   /* the bar's share (total 0: not known: it slides)   */
} vk_busy_t;

static vk_busy_t* vk__busy[VK_BUSY_MAX];
static uint8_t     vk__busy_n;
static uint32_t    vk__busy_now;   /* the last frame's time (ms, wraps): a wait begun between frames starts there */

static void vk__busy_ext(void) {
  if (!ess.ctx.ext) vy_pix_flags_init(&ess.ctx, VK_EXT, (uint32_t)sizeof VK_EXT);
}
static void vk__busy_add(vk_busy_t* b) {
  if (vk__busy_n < VK_BUSY_MAX) vk__busy[vk__busy_n++] = b;
}

/* A spinner `size` dp square under parent (laid out by the parent like any child), hidden. */
static void vk_spin_make(vk_busy_t* b, vyr_handle_t parent, int16_t size) {
  __builtin_memset(b, 0, sizeof *b);
  b->kind = VK_BUSY_SPIN; b->size = size; b->at = -1;
  vk__busy_ext();
  b->root = vyr_panel(parent, VYR_STYLE_NONE, VYR_LAYOUT(.width = size, .height = size));
  vy_pix_ext_mark(&ess.ctx, b->root, 0);
  vyr_set_hidden(b->root, true);
  vk__busy_add(b);
}
/* A bar `h` dp tall floating over parent across its width, under anchor's bottom edge (anchor.id VYR_NONE: at the
 * parent's top), hidden. */
static void vk_bar_make(vk_busy_t* b, vyr_handle_t parent, int16_t h, vyr_handle_t anchor) {
  __builtin_memset(b, 0, sizeof *b);
  b->kind = VK_BUSY_BAR; b->size = h; b->at = -1; b->anchor = anchor; b->parent = parent;
  b->root = vyr_panel(parent, VYR_STYLE_NONE, VYR_LAYOUT(.flex_dir = VYR_ROW, .flex_grow = 1, .height = h));
  vyr_set_floating(b->root, true);
  b->seg = vyr_panel(b->root, VK_ST_ACCENT, VYR_LAYOUT(.width = 0, .height = h));
  vyr_set_hidden(b->root, true);
  vk__busy_add(b);
}
/* A new size (a relayout: another glass, another display size). */
static void vk_busy_size(vk_busy_t* b, int16_t size) {
  if (b->size == size) return;
  b->size = size; b->at = -1;
  if (b->kind == VK_BUSY_SPIN) vyr_set_layout(b->root, VYR_LAYOUT(.width = size, .height = size));
  else {
    vyr_set_layout(b->root, VYR_LAYOUT(.flex_dir = VYR_ROW, .flex_grow = 1, .height = size, .offset_y = b->off_y));
    b->seg_w = -1;
  }
}
/* A wait begins (on) or ends. */
static void vk_busy_set(vk_busy_t* b, bool on) {
  if (on && !b->want) { b->t_want = vk__busy_now; b->done = b->total = 0; }
  b->want = on;
}
/* The bar's share: done of total (bytes, items); total 0: not known. */
static void vk_busy_progress(vk_busy_t* b, uint32_t done, uint32_t total) {
  b->done = done; b->total = total;
}
static inline bool vk_busy_on(const vk_busy_t* b) { return b->want || b->shown; }

static void vk__spin_draw(vk_busy_t* b, uint32_t t) {
  const int16_t at = (int16_t)(((t - b->t_shown) % VK_BUSY_TURN_MS) * VK_BUSY_STEPS / VK_BUSY_TURN_MS);
  if (at == b->at) return;
  b->at = at;
  const int16_t s = b->size, r = (int16_t)(s / 2 - 1), w = (int16_t)(s >= 24 ? 3 : 2);
  const int16_t a0 = (int16_t)(at * (360 / VK_BUSY_STEPS) - 90);
  vy_pix_batch_begin(&VK_BATCH);
  if (vy_pix_batch_node(&VK_BATCH, b->root, 0, s, s) < 0) return;
  vy_pix_batch_arc(&VK_BATCH, (int16_t)(s / 2), (int16_t)(s / 2), r, w, 0, 360, vk_pal.faint);
  vy_pix_batch_arc(&VK_BATCH, (int16_t)(s / 2), (int16_t)(s / 2), r, w, a0, (int16_t)(a0 + 100), vk_pal.accent);
  vy_pix_batch_submit(&VK_BATCH);
}
static void vk__bar_place(vk_busy_t* b) {
  int16_t y = 0;
  if (b->anchor.id != VYR_NONE) {
    int16_t a[4], p[4];
    vk_box(b->anchor, a); vk_box(b->parent, p);
    y = (int16_t)(a[1] + a[3] - p[1]);
  }
  if (y != b->off_y) { b->off_y = y; vyr_set_offset(b->root, 0, y); }
}
static void vk__bar_draw(vk_busy_t* b, uint32_t t) {
  int16_t box[4];
  vk__bar_place(b);
  vk_box(b->root, box);
  const int tw = box[2];
  if (tw <= 0) return;
  int x, w;
  if (b->total) {
    x = 0;
    w = (int)((uint64_t)tw * (b->done > b->total ? b->total : b->done) / b->total);
  } else {
    w = tw / 3 > 8 ? tw / 3 : 8;
    const uint32_t ph = (t - b->t_shown) % VK_BUSY_SWEEP_MS, half = VK_BUSY_SWEEP_MS / 2;
    const uint32_t f = ph < half ? ph : VK_BUSY_SWEEP_MS - ph;          /* 0..half..0 */
    x = (int)((uint64_t)(tw - w) * f / half);
  }
  if (w != b->seg_w) { vyr_set_layout(b->seg, VYR_LAYOUT(.width = (int16_t)w, .height = b->size)); b->seg_w = (int16_t)w; }
  if (x != b->seg_x) { vyr_set_offset(b->seg, (int16_t)x, 0); b->seg_x = (int16_t)x; }
}

/* From every VK_EV_FRAME (now: the frame's now_ms): each loader shown, hidden or moved on. */
static void vk_busy_frame(uint64_t now_ms) {
  const uint32_t t = (uint32_t)now_ms;
  static uint8_t dark = 0xFF;
  vk__busy_now = t;
  if (dark != vk_env.dark) { dark = vk_env.dark; for (int i = 0; i < vk__busy_n; i++) vk__busy[i]->at = -1; }   /* (a new theme: drawn again in its colours) */
  for (int i = 0; i < vk__busy_n; i++) {
    vk_busy_t* b = vk__busy[i];
    if (!b->shown) {
      if (!b->want || t - b->t_want < VK_BUSY_DELAY_MS) continue;
      b->shown = 1; b->t_shown = t; b->at = -1; b->seg_x = -1; b->seg_w = -1;
      if (b->kind == VK_BUSY_BAR) { vyr_set_style(b->root, VK_ST_DIVIDER); vk__bar_place(b); }
      vyr_set_hidden(b->root, false);
    } else if (!b->want && t - b->t_shown >= VK_BUSY_MIN_MS) {
      b->shown = 0;
      vyr_set_hidden(b->root, true);
      continue;
    }
    if (b->kind == VK_BUSY_SPIN) vk__spin_draw(b, t); else vk__bar_draw(b, t);
  }
}

#endif /* VK_BUSY_H */
