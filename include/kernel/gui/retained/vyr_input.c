/* vyr_input.c — hit-testing (guest half: input handling).
 *
 * Walks z-order topmost-first (children before parent; later sibling over
 * earlier) and returns the topmost node whose SCREEN box contains the point.
 * Clip-aware: a SCROLL_CLIP ancestor restricts the hittable area to its
 * viewport, so a child scrolled past the clip edge is not hittable. Geometry
 * is screen-space (the solver baked offset/scroll into x/y), so no offset
 * composition is needed here. No gui_core dependency.
 */

#include <gui/retained/vyr.h>

#define N(c, i) (&(c)->pool[(i)])

static bool pt_in(int16_t x, int16_t y, int16_t bx, int16_t by, int16_t bw, int16_t bh) {
  return x >= bx && x < (int16_t)(bx + bw) && y >= by && y < (int16_t)(by + bh);
}

static vyr_id_t hit_rec(vyr_ctx_t* c, vyr_id_t id, int16_t x, int16_t y,
                        int16_t cx1, int16_t cy1, int16_t cx2, int16_t cy2) {
  vyr_node_t* nd = N(c, id);
  if (nd->flags.hidden) return VYR_NONE;

  /* Restrict the clip to this node's viewport if it clips its children. */
  int16_t nx1 = cx1, ny1 = cy1, nx2 = cx2, ny2 = cy2;
  if (nd->flags.scroll_clip) {
    int16_t bx2 = (int16_t)(nd->x + nd->w - 1), by2 = (int16_t)(nd->y + nd->h - 1);
    if (nd->x > nx1) nx1 = nd->x;
    if (nd->y > ny1) ny1 = nd->y;
    if (bx2 < nx2) nx2 = bx2;
    if (by2 < ny2) ny2 = by2;
  }
  if (x < nx1 || x > nx2 || y < ny1 || y > ny2) return VYR_NONE;  /* outside clip */

  /* Children topmost-first: walk siblings in reverse (last_child → prev). */
  for (vyr_id_t ch = nd->last_child; ch != VYR_NONE; ch = N(c, ch)->prev_sibling) {
    vyr_id_t r = hit_rec(c, ch, x, y, nx1, ny1, nx2, ny2);
    if (r != VYR_NONE) return r;
  }
  /* Otherwise the node itself, if the point is within its box. */
  if (pt_in(x, y, nd->x, nd->y, nd->w, nd->h)) return id;
  return VYR_NONE;
}

vyr_handle_t vyr_hit_test(int16_t x, int16_t y) {
  vyr_ctx_t* c = vyr_context();
  if (!c) return VYR_NULL_HANDLE;
  /* Roots topmost-first: a later root paints on top → test it first. */
  for (int i = (int)c->root_count - 1; i >= 0; i--) {
    vyr_id_t r = hit_rec(c, c->roots[i], x, y,
                         0, 0, (int16_t)(c->screen_w - 1), (int16_t)(c->screen_h - 1));
    if (r != VYR_NONE) { vyr_handle_t h = { r, N(c, r)->generation }; return h; }
  }
  return VYR_NULL_HANDLE;
}

/* Widget back-refs live in the client's own table (vyr_init's `users`; a node carries a u16 index into it) — the
 * host never follows it, and pulling the pointer out of the node was part of the 112→72-byte node diet. Freed
 * slots chain through the entries (node_free); slot 0 is reserved as "none". Every access is held to the table's
 * count: an index is a node's field, and a node is memory anything may have written. */
void vyr_set_user(vyr_handle_t h, void* user) {
  vyr_ctx_t* c = vyr_context();
  vyr_node_t* nd = vyr_resolve(h);
  if (!c || !nd) return;
  const bool held = c->users && nd->user_idx && nd->user_idx < c->users_cap;   /* the node has a slot of the table's */
  if (!user) {                                  /* clear → recycle the slot */
    if (held) {
      c->users[nd->user_idx] = (void*)(uintptr_t)c->user_free;
      c->user_free = nd->user_idx;
    }
    nd->user_idx = 0;
    return;
  }
  if (!held) {
    uint16_t i;
    nd->user_idx = 0;
    if (!c->users) { c->oom = 1; return; }      /* no table */
    if (c->user_free && c->user_free < c->users_cap) { i = c->user_free; c->user_free = (uint16_t)(uintptr_t)c->users[i]; }
    else if (c->user_n < c->users_cap) i = c->user_n++;
    else { c->oom = 1; return; }                /* the table is full: the attach fails, and says so */
    nd->user_idx = i;
  }
  c->users[nd->user_idx] = user;
}

void* vyr_get_user(vyr_handle_t h) {
  vyr_ctx_t* c = vyr_context();
  vyr_node_t* nd = vyr_resolve(h);
  return (c && nd && c->users && nd->user_idx && nd->user_idx < c->users_cap) ? c->users[nd->user_idx] : 0;
}
