/* vyr_region.c — dirty-region accumulation (shared) + host-only coalesce.
 *
 * The region lives IN the context (ctx->region) so a wasm guest's re-solve-free
 * invalidations (vyr_set_offset / _scroll / _hidden) reach the host across the
 * shared node pool — the host can't reconstruct a vacated box from the dirty
 * lists alone (paint-dirty contributes only the new box). Region rects are
 * vyr-local int16 (vyr_rrect_t) so the guest appends without linking gui_core;
 * the host-only final coalesce (vyr_region_build) borrows gui_dirty.
 *
 * Coordinates are SCREEN-space (the solver bakes offset/scroll into x/y), so
 * region/emit/hit-test all read raw node boxes in one consistent space.
 */

#include <gui/retained/vyr.h>
#include <stdint.h>

#define N(c, i) (&(c)->pool[(i)])


/* Append a screen rect to ctx->region. Pure int16 (no gui_dirty) so guest-side
 * callers (vyr_set_offset/_scroll/_hidden) don't pull in the drawing layer. On
 * overflow, force-merge the new rect into the least-growing existing rect, so
 * coverage is never dropped (a coarser superset is always correct). */
void vyr_region_add(int16_t x, int16_t y, int16_t w, int16_t h) {
  if (w <= 0 || h <= 0) return;                 /* drop degenerate boxes */
  vyr_ctx_t* c = vyr_context();
  if (!c) return;
  vyr_region_t* rg = &c->region;
  int16_t x1 = x, y1 = y, x2 = (int16_t)(x + w - 1), y2 = (int16_t)(y + h - 1);
  if (rg->count < VYR_MAX_REGION) {
    vyr_rrect_t* r = &rg->rects[rg->count++];
    r->x1 = x1; r->y1 = y1; r->x2 = x2; r->y2 = y2;
    return;
  }
  int best = 0; int32_t best_grow = INT32_MAX;
  for (int i = 0; i < VYR_MAX_REGION; i++) {
    vyr_rrect_t* e = &rg->rects[i];
    int16_t ux1 = e->x1 < x1 ? e->x1 : x1, uy1 = e->y1 < y1 ? e->y1 : y1;
    int16_t ux2 = e->x2 > x2 ? e->x2 : x2, uy2 = e->y2 > y2 ? e->y2 : y2;
    int32_t before = (int32_t)(e->x2 - e->x1 + 1) * (e->y2 - e->y1 + 1);
    int32_t after  = (int32_t)(ux2 - ux1 + 1) * (uy2 - uy1 + 1);
    if (after - before < best_grow) { best_grow = after - before; best = i; }
  }
  vyr_rrect_t* e = &rg->rects[best];
  if (x1 < e->x1) e->x1 = x1;
  if (y1 < e->y1) e->y1 = y1;
  if (x2 > e->x2) e->x2 = x2;
  if (y2 > e->y2) e->y2 = y2;
}

/* Add `rect` clipped to the intersection of every SCROLL_CLIP ancestor of
 * `node` (their current viewport boxes). A node deep inside a nested scroll is
 * thus confined to viewport ∩ viewport ∩ …; if it lies wholly outside, nothing
 * is added. This is what keeps dirty rects from spilling past a scroll viewport
 * into the header/footer (or an outer scroll) when content is at the edge. */
static void region_add_confined(vyr_ctx_t* c, vyr_id_t node,
                                int16_t x1, int16_t y1, int16_t x2, int16_t y2);
void vyr_region_add_clipped(vyr_id_t node, int16_t x, int16_t y, int16_t w, int16_t h) {
  if (w <= 0 || h <= 0) return;
  vyr_ctx_t* c = vyr_context();
  if (!c || node == VYR_NONE) { vyr_region_add(x, y, w, h); return; }
  int16_t x1 = x, y1 = y, x2 = (int16_t)(x + w - 1), y2 = (int16_t)(y + h - 1);
  /* Paint that overhangs the box (a drop shadow, an outline) has to be part of
   * the dirty rect, or moving the node would leave the old shadow on screen.
   * Growing here rather than at each caller covers every add: this is the sole
   * entry point for node-box rects. */
  {
    const int16_t g = vyr__ext_draw(c, node);
    if (g) { x1 = (int16_t)(x1 - g); y1 = (int16_t)(y1 - g);
             x2 = (int16_t)(x2 + g); y2 = (int16_t)(y2 + g); }
  }
  region_add_confined(c, node, x1, y1, x2, y2);
}

/* Add [x1..x2]x[y1..y2] (inclusive, screen space) confined to every ancestor
 * of `node` that clips its children. No overhang is added: callers that hold a
 * node box go through vyr_region_add_clipped, which grows it first.
 *
 * Sub-unit scroll (ctx v3 tail): a scroll with a residual draws its content
 * less than a unit right / down of its boxes, so before the rect is confined
 * to that viewport it grows one unit right / down -- content just above the
 * viewport shows a sliver inside it. Not for a child the residual leaves where
 * it is (vyr__sub_moves: the scroll's own floating child, unless it asked). */
static void region_add_confined(vyr_ctx_t* c, vyr_id_t node,
                                int16_t x1, int16_t y1, int16_t x2, int16_t y2) {
  vyr_id_t prev = node;
  for (vyr_id_t p = c->pool[node].parent; p != VYR_NONE; prev = p, p = c->pool[p].parent) {
    vyr_node_t* pn = &c->pool[p];
    /* A container that clips its children confines their dirty rects the same
     * way a scroll viewport does — paint that is never drawn need never be
     * repainted. */
    if (!pn->flags.scroll_clip && !pn->flags.clip_kids) continue;
    int16_t rx = 0, ry = 0;
    if (pn->flags.scroll_clip && vyr__sub_moves(c, p, prev) && vyr__sub_of(c, p, &rx, &ry)) {
      if (rx) x2 = (int16_t)(x2 + 1);
      if (ry) y2 = (int16_t)(y2 + 1);
    }
    int16_t px1, py1, px2, py2;
    vyr__kids_clip(c, p, &px1, &py1, &px2, &py2);
    if (px1 > x1) x1 = px1;
    if (py1 > y1) y1 = py1;
    if (px2 < x2) x2 = px2;
    if (py2 < y2) y2 = py2;
  }
  if (x2 >= x1 && y2 >= y1) vyr_region_add(x1, y1, (int16_t)(x2 - x1 + 1), (int16_t)(y2 - y1 + 1));
}

/* ── Region query + box-diff coalesce (host-only) ────────────────────────────
 * count/get/hits and vyr_region_build run on the HOST during vyr_compute; the
 * guest only appends via vyr_region_add(_clipped) above. Stripped from the guest
 * SDK via VYR_BUILD_ONLY. */
