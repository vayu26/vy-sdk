#ifndef VYR_EXT_PLACE_H
#define VYR_EXT_PLACE_H

/* vyr_ext_place.h — absolute placement + size clamping for ext nodes.
 *
 * This header is PURE: no globals, no allocation, no engine state — just the
 * arithmetic that turns (parent box, padding, scroll, own size, ext record)
 * into a screen position. It is compiled into BOTH halves:
 *
 *   - the HOST solver (vyr_layout.c), which places every out-of-flow node, and
 *   - the GUEST, whose re-solve-free fast paths (set_pos on an absolutely
 *     positioned child, translate, scroll) move a box without asking the host
 *     to solve at all.
 *
 * Sharing the function is what makes "guest shift == host solve" true BY
 * CONSTRUCTION rather than by two implementations agreeing today and drifting
 * tomorrow. A guest that shifts a box itself and a host that later re-solves
 * the same node must land on the same pixel, or the next incremental frame
 * paints the node in one place while the dirty region covers another.
 *
 * All arithmetic is done in int32 and clamped to int16 on the way out: the
 * inputs are guest-supplied and a percentage of a large box, or a margin added
 * to a coordinate, can overflow a signed 16-bit intermediate.
 */

#include <gui/retained/vyr_types.h>

/* Percent helper: LVGL's scale, where 100 means "100%". */
static inline int32_t vyr__pct_of(int32_t base, int32_t v) {
  if (v > VYR_PCT_MAX)  v = VYR_PCT_MAX;
  if (v < -VYR_PCT_MAX) v = -VYR_PCT_MAX;
  return (base * v) / 100;
}

static inline int16_t vyr__clamp16(int32_t v) {
  return (int16_t)(v > 32767 ? 32767 : (v < -32768 ? -32768 : v));
}

/* Centre `size` within `avail`, halving each term separately rather than
 * halving the difference.
 *
 * The two agree whenever avail and size are both even and disagree by one
 * pixel otherwise, and which one an engine picked is not a detail a client can
 * paper over: it decides where every centred label lands. This is the form
 * LVGL uses, and matching it is what lets a client's centred content sit on
 * exactly the pixel it did before. */
static inline int32_t vyr__center(int32_t avail, int32_t size) {
  return avail / 2 - size / 2;
}

/* One axis of a size clamp: applies min/max (either of which may be a percent
 * of the parent content extent). A zero bound means "unset" — which is why
 * min/max are 0-based rather than -1-based: a client that leaves the record
 * zeroed gets no clamping at all. max < min lets min win (LVGL does the same:
 * min is applied last). */
static inline int32_t vyr__clamp_axis(int32_t size, int32_t mn, int32_t mx,
                                      bool mn_pct, bool mx_pct, int32_t parent_content) {
  if (mx) {
    int32_t m = mx_pct ? vyr__pct_of(parent_content, mx) : mx;
    if (size > m) size = m;
  }
  if (mn) {
    int32_t m = mn_pct ? vyr__pct_of(parent_content, mn) : mn;
    if (size < m) size = m;
  }
  return size;
}

/* Clamp a node's resolved size against its ext min/max. Safe to call with a
 * NULL ext (returns the size unchanged), so call sites need no branch. */
static inline void vyr_ext_clamp(const vyr_node_ext_t* e,
                                 int32_t parent_content_w, int32_t parent_content_h,
                                 int16_t* w, int16_t* h) {
  if (!e) return;
  if (w) *w = vyr__clamp16(vyr__clamp_axis(*w, e->min_w, e->max_w,
                                           (e->pct & VYR_PCT_MIN_W) != 0,
                                           (e->pct & VYR_PCT_MAX_W) != 0, parent_content_w));
  if (h) *h = vyr__clamp16(vyr__clamp_axis(*h, e->min_h, e->max_h,
                                           (e->pct & VYR_PCT_MIN_H) != 0,
                                           (e->pct & VYR_PCT_MAX_H) != 0, parent_content_h));
}

/* The parent geometry an absolute placement is measured against. Passed as a
 * struct because the caller (host solver vs guest fast path) derives it from
 * different places — the host from the node pool, the guest from its own
 * mirror — and a 6-argument function would be easy to transpose. */
typedef struct {
  int16_t bx, by, bw, bh;          /* parent BORDER box, screen coords */
  int16_t pad_l, pad_t, pad_r, pad_b;
  int16_t scroll_x, scroll_y;      /* parent's scroll offset (already signed) */
} vyr_ext_parent_t;

/* Absolute placement of one child.
 *
 * `align` picks an anchor; anchors 1..9 are measured against the parent's
 * CONTENT box (inside padding) because that is where a container's children
 * live, while the OUT_* anchors (10..21) are measured against its BORDER box
 * because their whole purpose is to sit outside it. x/y are then added as an
 * offset from that anchor, and the parent's scroll is applied last for
 * children that scroll with their container.
 *
 * `apply_scroll` is the caller's decision, not a flag read from the ext
 * record, because the two out-of-flow kinds differ exactly here: a node that
 * is merely out of the layout flow still scrolls with its parent, while a
 * floating overlay must stay put. Passing it in keeps that policy at the call
 * site where the flag is already in hand.
 */
static inline void vyr_ext_place(const vyr_ext_parent_t* p, const vyr_node_ext_t* e,
                                 int16_t w, int16_t h, bool apply_scroll,
                                 int16_t* out_x, int16_t* out_y) {
  int32_t cx = p->bx + p->pad_l;                       /* content origin */
  int32_t cy = p->by + p->pad_t;
  int32_t cw = (int32_t)p->bw - p->pad_l - p->pad_r;   /* content extent */
  int32_t ch = (int32_t)p->bh - p->pad_t - p->pad_b;
  /* Not clamped at zero: LVGL's content extent goes negative when the padding
   * outgrows the box (lv_obj_get_content_height), and a centred child of such
   * a box lands by that negative extent — a window header's 21 px button with
   * 12 px padding centres its icon at -3/2 - 13/2 = -7, not 0 - 6. */

  int32_t ax = cx, ay = cy;
  uint8_t al = e ? e->align : VYR_EXT_ALIGN_DEFAULT;
  if (al >= VYR_EXT_ALIGN_MAX_) al = VYR_EXT_ALIGN_DEFAULT;   /* guest value, clamp */

  switch (al) {
    case VYR_EXT_ALIGN_DEFAULT:
    case VYR_EXT_ALIGN_TOP_LEFT:      ax = cx;                ay = cy;                break;
    case VYR_EXT_ALIGN_TOP_MID:       ax = cx + vyr__center(cw, w); ay = cy;          break;
    case VYR_EXT_ALIGN_TOP_RIGHT:     ax = cx + cw - w;       ay = cy;                break;
    case VYR_EXT_ALIGN_BOTTOM_LEFT:   ax = cx;                ay = cy + ch - h;       break;
    case VYR_EXT_ALIGN_BOTTOM_MID:    ax = cx + vyr__center(cw, w); ay = cy + ch - h; break;
    case VYR_EXT_ALIGN_BOTTOM_RIGHT:  ax = cx + cw - w;       ay = cy + ch - h;       break;
    case VYR_EXT_ALIGN_LEFT_MID:      ax = cx;                ay = cy + vyr__center(ch, h); break;
    case VYR_EXT_ALIGN_RIGHT_MID:     ax = cx + cw - w;       ay = cy + vyr__center(ch, h); break;
    case VYR_EXT_ALIGN_CENTER:        ax = cx + vyr__center(cw, w); ay = cy + vyr__center(ch, h); break;
    /* OUT_* — anchored on the parent's BORDER box, placing the child outside it. */
    case VYR_EXT_ALIGN_OUT_TOP_LEFT:      ax = p->bx;                       ay = p->by - h;                   break;
    case VYR_EXT_ALIGN_OUT_TOP_MID:       ax = p->bx + vyr__center(p->bw, w); ay = p->by - h;                 break;
    case VYR_EXT_ALIGN_OUT_TOP_RIGHT:     ax = p->bx + p->bw - w;           ay = p->by - h;                   break;
    case VYR_EXT_ALIGN_OUT_BOTTOM_LEFT:   ax = p->bx;                       ay = p->by + p->bh;               break;
    case VYR_EXT_ALIGN_OUT_BOTTOM_MID:    ax = p->bx + vyr__center(p->bw, w); ay = p->by + p->bh;             break;
    case VYR_EXT_ALIGN_OUT_BOTTOM_RIGHT:  ax = p->bx + p->bw - w;           ay = p->by + p->bh;               break;
    case VYR_EXT_ALIGN_OUT_LEFT_TOP:      ax = p->bx - w;                   ay = p->by;                       break;
    case VYR_EXT_ALIGN_OUT_LEFT_MID:      ax = p->bx - w;                   ay = p->by + vyr__center(p->bh, h); break;
    case VYR_EXT_ALIGN_OUT_LEFT_BOTTOM:   ax = p->bx - w;                   ay = p->by + p->bh - h;           break;
    case VYR_EXT_ALIGN_OUT_RIGHT_TOP:     ax = p->bx + p->bw;               ay = p->by;                       break;
    case VYR_EXT_ALIGN_OUT_RIGHT_MID:     ax = p->bx + p->bw;               ay = p->by + vyr__center(p->bh, h); break;
    case VYR_EXT_ALIGN_OUT_RIGHT_BOTTOM:  ax = p->bx + p->bw;               ay = p->by + p->bh - h;           break;
    default: break;
  }

  if (e) {
    ax += (e->pct & VYR_PCT_X) ? vyr__pct_of(cw, e->x) : e->x;
    ay += (e->pct & VYR_PCT_Y) ? vyr__pct_of(ch, e->y) : e->y;
    /* No margins here. LVGL's lv_obj_refr_pos + lv_obj_move_to place an
     * absolutely positioned object from its x/y, translate and align anchor
     * and nothing else; a margin on such an object acts only through its SIZE
     * (a percentage size gives the margins back, see vyr_ext_size). Adding the
     * margin here as well offset every margined child — the upstream demo's
     * gauge arcs, centred with margins of 40, 10 and 5, came out 20 px apart
     * instead of concentric. */
  }
  if (apply_scroll) { ax += p->scroll_x; ay += p->scroll_y; }

  if (out_x) *out_x = vyr__clamp16(ax);
  if (out_y) *out_y = vyr__clamp16(ay);
}

/* Resolve one explicit size field that may be a percentage of the parent
 * content extent. `v` is the raw layout.width/height (-1 = auto); returns -1
 * unchanged so the caller's auto path still runs.
 *
 * A PERCENTAGE size gives back the margins on its axis: LVGL's refr_size
 * computes `pct * parent_content / 100 - (margin_a + margin_b)`. That is what
 * makes "100% with a margin of 40" mean "fill the parent, leaving 40 on each
 * side" rather than "fill the parent and spill 80 past it". A pixel size is
 * taken as given, margins or not. */
static inline int16_t vyr_ext_size(int16_t v, bool is_pct, int32_t parent_content,
                                   int32_t margins) {
  if (v < 0) return v;                       /* auto — caller resolves */
  return vyr__clamp16(is_pct ? vyr__pct_of(parent_content, v) - margins : v);
}

#endif /* VYR_EXT_PLACE_H */
