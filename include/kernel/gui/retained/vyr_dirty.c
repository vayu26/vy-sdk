/* vyr_dirty.c — paint/visibility/scroll setters and the per-frame dirty
 * orchestration. Setters own dirty marking (guest mutations); save-old-boxes
 * and clear-via-list are host tick steps. No gui_core dependency here — the
 * region is touched through the plain-int vyr_region_* API.
 */

#include <gui/retained/vyr.h>

#define N(c, i) (&(c)->pool[(i)])

/* ── Paint setters (geometry unchanged → paint-dirty, no upward walk).
 *    Each is a NO-OP when the value is unchanged, so callers that re-apply a
 *    whole group's styles (e.g. a segmented/radio re-style loop) only dirty the
 *    cells that actually changed. ──────────────────────────────────────────── */
void vyr_set_color(vyr_handle_t h, uint32_t argb) {
  vyr_node_t* nd = vyr_resolve(h);
  if (!nd || nd->color_override == argb) return;
  nd->color_override = argb;
  vyr_mark_paint_dirty(h.id);
}

void vyr_set_opacity(vyr_handle_t h, uint8_t opa) {
  vyr_node_t* nd = vyr_resolve(h);
  if (!nd || nd->opacity == opa) return;
  nd->opacity = opa;
  vyr_mark_paint_dirty(h.id);
}

void vyr_set_style(vyr_handle_t h, uint16_t style) {
  vyr_node_t* nd = vyr_resolve(h);
  if (!nd || nd->style == style) return;
  /* A style that painted the node's whole box (a background, a border) leaves that box stale, whatever the new one
   * paints: the region builder sees only the new style, and repaints a node with no fill by its text's width --
   * so a label going from a fill to none kept the old fill where its text does not reach. The box is added here,
   * as vyr_set_hidden adds the one a node vacates: exactly what was painted, and only when it was. */
  const vyr_ctx_t* c = vyr_context();
  if (c && !nd->flags.hidden && vyr__style_fills(c->styles, nd->style)) vyr_region_add_clipped(h.id, nd->x, nd->y, nd->w, nd->h);
  nd->style = style;
  vyr_mark_paint_dirty(h.id);
}

/* ── Visibility (geometry-affecting → layout-dirty; ghost-erase on hide) ── */
void vyr_set_hidden(vyr_handle_t h, bool hidden) {
  vyr_node_t* nd = vyr_resolve(h);
  if (!nd || (bool)nd->flags.hidden == hidden) return;
  if (hidden) vyr_region_add_clipped(h.id, nd->x, nd->y, nd->w, nd->h); /* vacate old box before it stops emitting */
  nd->flags.hidden = hidden;
  /* A client with an extension record keeps a hidden node's box (LVGL lays
   * hidden objects out too), so showing it again may not move it — and an
   * unmoved node adds no region on its own. Its box is repainted here; a legacy
   * node's box is still 0x0 and the solve's move does the job. */
  if (!hidden) vyr_region_add_clipped(h.id, nd->x, nd->y, nd->w, nd->h);
  vyr_mark_layout_dirty(h.id);
}

/* ── Scroll: re-solve-free box-shift of the descendant subtree ──────────── */
/* Shift EVERY descendant, including floating ones: a floating node below the
 * top level is pinned to an INNER scroll whose viewport moves with this (outer)
 * scroll, so it must move too (e.g. a nested list's scrollbar thumb). */
static void shift_descendants(vyr_ctx_t* c, vyr_id_t id, int16_t dx, int16_t dy) {
  for (vyr_id_t ch = N(c, id)->first_child; ch != VYR_NONE; ch = N(c, ch)->next_sibling) {
    N(c, ch)->x = (int16_t)(N(c, ch)->x + dx);
    N(c, ch)->y = (int16_t)(N(c, ch)->y + dy);
    shift_descendants(c, ch, dx, dy);
  }
}
/* Only the scrolled node's DIRECT floating children (its own thumb / overlays
 * pinned to its viewport) stay put; everything else — including deeper floating
 * nodes pinned to inner scrolls — shifts with the content. */
static void shift_subtree(vyr_ctx_t* c, vyr_id_t id, int16_t dx, int16_t dy) {
  for (vyr_id_t ch = N(c, id)->first_child; ch != VYR_NONE; ch = N(c, ch)->next_sibling) {
    if (N(c, ch)->flags.floating) continue;   /* pinned to this scroll's viewport */
    N(c, ch)->x = (int16_t)(N(c, ch)->x + dx);
    N(c, ch)->y = (int16_t)(N(c, ch)->y + dy);
    shift_descendants(c, ch, dx, dy);
  }
}

void vyr_set_scroll(vyr_handle_t h, int16_t sx, int16_t sy) {
  vyr_ctx_t* c = vyr_context();
  vyr_node_t* nd = vyr_resolve(h);
  if (!c || !nd) return;
  int16_t dx = (int16_t)(sx - nd->scroll_x), dy = (int16_t)(sy - nd->scroll_y);
  if (dx == 0 && dy == 0) return;
  nd->scroll_x = sx;
  nd->scroll_y = sy;
  shift_subtree(c, h.id, dx, dy);              /* children move to new screen pos, no re-solve */
  vyr_region_add_clipped(h.id, nd->x, nd->y, nd->w, nd->h);  /* viewport repaints, clipped to outer scroll */
  vyr_mark_paint_dirty(h.id);
}

void vyr_set_scroll_sub(vyr_handle_t h, uint8_t rx, uint8_t ry) { vyr_set_scroll_sub_ex(h, rx, ry, 0, VYR_NONE); }
void vyr_set_scroll_sub_ex(vyr_handle_t h, uint8_t rx, uint8_t ry, uint8_t flags, vyr_id_t pin) {
  vyr_ctx_t* c = vyr_context();
  vyr_node_t* nd = vyr_resolve(h);
  vyr_tail3_t* t = vyr__tail3(c);
  if (!c || !nd || !t) return;
  const uint8_t n = t->sub_n < VYR_SUB_CAP ? t->sub_n : (uint8_t)VYR_SUB_CAP;
  int at = -1;
  for (uint8_t i = 0; i < n; i++) if (t->sub[i].id == h.id) { at = i; break; }
  const uint8_t orx = at >= 0 ? t->sub[at].rx : 0, ory = at >= 0 ? t->sub[at].ry : 0;
  if (orx == rx && ory == ry && (at < 0 || (t->sub[at].flags == flags && t->sub[at].pin == pin))) return;
  if (!rx && !ry) vyr__sub_drop(c, h.id);
  else if (at >= 0) { t->sub[at].rx = rx; t->sub[at].ry = ry; t->sub[at].flags = flags; t->sub[at].pin = pin; }
  else if (n < VYR_SUB_CAP) { t->sub[n] = (vyr_sub_t){ h.id, rx, ry, pin, flags, 0 }; t->sub_n = (uint8_t)(n + 1); }
  else return;                                 /* full: whole units for this one */
  vyr_region_add_clipped(h.id, nd->x, nd->y, nd->w, nd->h);  /* the viewport repaints */
  vyr_mark_paint_dirty(h.id);
}

/* Reposition a node to (parent screen origin + offset), re-solve-free. Mirrors
 * vyr_set_scroll's box-shift: vacate the old screen box, move this node + its
 * subtree by the delta, repaint the new box — paint-dirty only, no relayout.
 * The offset is also stored so a later full re-solve can reproduce the place. */
void vyr_set_offset(vyr_handle_t h, int16_t ox, int16_t oy) {
  vyr_ctx_t* c = vyr_context();
  vyr_node_t* nd = vyr_resolve(h);
  if (!c || !nd) return;
  vyr_node_t* p = (nd->parent != VYR_NONE) ? N(c, nd->parent) : (vyr_node_t*)0;
  int16_t nx = (int16_t)((p ? p->x : 0) + ox);
  int16_t ny = (int16_t)((p ? p->y : 0) + oy);
  nd->layout.offset_x = ox; nd->layout.offset_y = oy;
  int16_t dx = (int16_t)(nx - nd->x), dy = (int16_t)(ny - nd->y);
  if (dx == 0 && dy == 0) return;
  vyr_region_add_clipped(h.id, nd->x, nd->y, nd->w, nd->h);  /* vacate old box, clipped to scroll viewport */
  nd->x = nx; nd->y = ny;
  shift_subtree(c, h.id, dx, dy);              /* descendants follow, no re-solve */
  vyr_region_add_clipped(h.id, nd->x, nd->y, nd->w, nd->h);  /* new box, clipped to scroll viewport */
  vyr_mark_paint_dirty(h.id);
}

/* Region-free reposition (mirrors vyr_set_offset's box math). For hot loops whose
 * caller already marks a coarse repaint — e.g. the recycler shifts all ~16 slots +
 * thumb every scroll frame and repaints its whole viewport, so the per-node
 * vacate+new rects are redundant AND overflow ctx.region (16 cap), forcing an O(n)
 * coalesce-merge on each add past the cap for the rest of the frame. */
void vyr_reposition(vyr_handle_t h, int16_t ox, int16_t oy) {
  vyr_ctx_t* c = vyr_context();
  vyr_node_t* nd = vyr_resolve(h);
  if (!c || !nd) return;
  vyr_node_t* p = (nd->parent != VYR_NONE) ? N(c, nd->parent) : (vyr_node_t*)0;
  int16_t nx = (int16_t)((p ? p->x : 0) + ox);
  int16_t ny = (int16_t)((p ? p->y : 0) + oy);
  nd->layout.offset_x = ox; nd->layout.offset_y = oy;
  int16_t dx = (int16_t)(nx - nd->x), dy = (int16_t)(ny - nd->y);
  if (dx == 0 && dy == 0) return;
  nd->x = nx; nd->y = ny;
  shift_subtree(c, h.id, dx, dy);
}

/* Shift a node's whole descendant subtree by (dx,dy) in one pass — includes
 * floating children (shift_subtree skips those). No region, no offset rewrite:
 * the recycler translates every visible slot by the scroll delta in a single call
 * (vs a vyr_reposition per slot) and repaints its viewport coarsely. */
void vyr_shift_descendants(vyr_handle_t h, int16_t dx, int16_t dy) {
  vyr_ctx_t* c = vyr_context();
  vyr_node_t* nd = vyr_resolve(h);
  if (!c || !nd || (dx == 0 && dy == 0)) return;
  /* Direct children moved relative to the (unmoved) parent → bump their OFFSET too
   * so a re-solve reproduces the shifted position; deeper descendants keep their
   * parent-relative offset (only x/y shift). Still one flat pass + recursion, no
   * per-child resolve/region — far cheaper than a vyr_reposition per slot. */
  for (vyr_id_t ch = nd->first_child; ch != VYR_NONE; ch = N(c, ch)->next_sibling) {
    vyr_node_t* cn = N(c, ch);
    cn->layout.offset_x = (int16_t)(cn->layout.offset_x + dx);
    cn->layout.offset_y = (int16_t)(cn->layout.offset_y + dy);
    cn->x = (int16_t)(cn->x + dx); cn->y = (int16_t)(cn->y + dy);
    shift_descendants(c, ch, dx, dy);
  }
}

/* ── Per-frame steps (host-only) ─────────────────────────────────────────────
 * save-old-boxes / clear-dirty / compute / commit run on the HOST tick; the
 * guest only mutates via the setters above. Stripped from the guest SDK via
 * VYR_BUILD_ONLY. */
