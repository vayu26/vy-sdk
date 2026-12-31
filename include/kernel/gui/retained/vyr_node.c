/* vyr_node.c — slot pool, intrusive free list, generational handles, and
 * O(1) tree surgery. This is the "guest half": pure index topology, no
 * rasterization, no gui_core dependency.
 *
 * One ACTIVE context (g_vyr) is set by vyr_init / vyr_use_context; the public
 * API has no ctx argument. Other TUs read the active context via vyr_context().
 */

#include <gui/retained/vyr.h>
#include "vyr_abi_table.h"      /* what an app and the system share has not moved (every app and every system builds this file) */
#ifndef VYR_FREESTANDING        /* guest unity build: mem* / strlen come from libc_freestanding */
#include <string.h>
#endif

static vyr_ctx_t* g_vyr = NULL;

vyr_ctx_t* vyr_context(void) { return g_vyr; }
void vyr_use_context(vyr_ctx_t* c) { g_vyr = c; }

/* Convenience: pool[id] on the active context. Undefined again at the end: the other vyr sources have an N(c, i)
 * of their own, and a guest builds them all in one translation unit (ess_app.h includes them in a row). */
#undef N
#define N(i) (&g_vyr->pool[(i)])

/* ── Pool lifecycle ─────────────────────────────────────────────────────── */

void vyr_init(vyr_ctx_t* c, vyr_node_t* pool, uint32_t buf_bytes, void** users, uint16_t users_cap) {
  memset(c, 0, sizeof(*c));
  c->abi       = VYR_CTX_ABI;            /* the layout's name and size: what the host asks first */
  c->ctx_bytes = (uint32_t)sizeof(*c);
  c->tail_magic = VYR_CTX_TAIL_MAGIC;   /* tells the host this ctx has a v2 tail */
  c->tail3_at   = VYR_CTX_TAIL3_MAGIC;   /* ... and a v3 tail (sub-unit scroll) */
  c->pool      = pool;
  c->buf_bytes = buf_bytes;
  /* cap is the node WATERMARK (slots ever allocated), not a reservation —
   * node_alloc bumps it until the tail's text watermark pushes back. No
   * up-front free-list threading: fresh slots come off the bump, freed
   * slots chain through next_sibling as before. */
  c->free_head = VYR_NONE;
  c->text_free = VYR_NONE;              /* memset 0 is a VALID entry index */
  c->users     = users_cap ? users : NULL;   /* the caller's table of widget back-refs */
  c->users_cap = users ? users_cap : 0;
  c->user_n    = 1;                     /* users[0] reserved = "no widget" */
  g_vyr = c;                            /* vyr_init also activates the context */
}

void vyr_set_styles(vyr_style_pool_t* styles) { if (g_vyr) g_vyr->styles = styles; }
void vyr_set_screen(int16_t w, int16_t h) { if (g_vyr) { g_vyr->screen_w = w; g_vyr->screen_h = h; } }

/* ── Slot allocator (free-list pop/push, O(1)) ──────────────────────────── */

static vyr_id_t node_alloc(void) {
  vyr_ctx_t* c = g_vyr;
  vyr_id_t n = c->free_head;
  if (n != VYR_NONE) {
    /* The free list lives in pool memory the client writes, and the host runs
     * this on a client's pool (GUI.tree_build): a head or link past the node
     * watermark is not a slot, and popping it would write a node anywhere. */
    if (n >= c->cap) { c->free_head = VYR_NONE; c->oom = 1; return VYR_NONE; }
    c->free_head = N(n)->next_sibling;          /* pop a recycled slot */
  } else {
    /* Fresh slot off the bump — fails when it would collide with the text
     * watermark growing down from the tail (clay buffer-full contract). */
    if (((uint32_t)c->cap + 1u) * sizeof(vyr_node_t)
      + (uint32_t)c->text_hi * sizeof(vyr_text_t) > (c->buf_bytes & ~7u)) {
      c->oom = 1;
      return VYR_NONE;
    }
    n = c->cap++;
    N(n)->generation = 0;                       /* fresh slot: first gen = 1 */
  }

  vyr_node_t* nd = N(n);
  uint16_t gen = (uint16_t)(nd->generation + 1u); /* bump on alloc (per design) */
  memset(nd, 0, sizeof(*nd));
  nd->generation   = gen;
  nd->flags.in_use = 1;
  nd->parent       = VYR_NONE;
  nd->first_child  = VYR_NONE;
  nd->last_child   = VYR_NONE;
  nd->prev_sibling = VYR_NONE;
  nd->next_sibling = VYR_NONE;
  nd->text         = VYR_NONE;          /* no text entry */
  nd->opacity      = 255;
  /* Sizing defaults to auto (-1): the solver then uses measured text / grow,
   * rather than a literal 0 from the zero-init. */
  nd->layout.flex_basis = -1;
  nd->layout.width      = -1;
  nd->layout.height     = -1;
  g_vyr->live_count++;
  return n;
}

/* Push a slot back onto the free list. Generation is NOT bumped here (the next
 * alloc bumps it); in_use clears so a stale handle can't validate. */
static void node_free(vyr_id_t n) {
  vyr_node_t* nd = N(n);
  if (!nd->flags.in_use) return;               /* double-free guard */
  vyr__text_release(g_vyr, nd);                /* recycle the text entry */
  if (nd->user_idx) {                          /* recycle the widget back-ref slot (if the table is there and holds it) */
    if (g_vyr->users && nd->user_idx < g_vyr->users_cap) {
      g_vyr->users[nd->user_idx] = (void*)(uintptr_t)g_vyr->user_free;
      g_vyr->user_free = nd->user_idx;
    }
    nd->user_idx = 0;
  }
  vyr__sub_drop(g_vyr, n);                     /* a residual never outlives its node */
  nd->flags.raw    = 0;                         /* in_use = 0 */
  nd->next_sibling = g_vyr->free_head;          /* push */
  g_vyr->free_head = n;
  g_vyr->live_count--;
}

/* ── Handle resolution ──────────────────────────────────────────────────── */

vyr_node_t* vyr_resolve(vyr_handle_t h) {
  vyr_ctx_t* c = g_vyr;
  if (!c || h.id >= c->cap) return NULL;
  vyr_node_t* nd = &c->pool[h.id];
  if (!nd->flags.in_use || nd->generation != h.generation) return NULL;
  return nd;
}

bool vyr_valid(vyr_handle_t h) { return vyr_resolve(h) != NULL; }

static vyr_handle_t handle_of(vyr_id_t n) {
  vyr_handle_t h = { n, (n == VYR_NONE) ? 0 : N(n)->generation };
  return h;
}

/* ── Dirty marking ──────────────────────────────────────────────────────── */

static void mark_layout_walk(vyr_ctx_t* c, vyr_id_t n, bool origin);
void vyr_mark_layout_dirty(vyr_id_t n) { mark_layout_walk(g_vyr, n, true); }
void vyr_mark_layout_dirty_inner(vyr_id_t n) { mark_layout_walk(g_vyr, n, false); }

static void mark_layout_walk(vyr_ctx_t* c, vyr_id_t n, bool origin) {
  /* Walk to root, flagging each ancestor, stopping at the first already-dirty
   * one. Bounds total cost to O(unique paths to root) across a frame.
   *
   * LAYOUT BOUNDARY: an ANCESTOR with explicit fixed dims (width>0 && height>0)
   * absorbs descendant-originated layout changes — its own box cannot change
   * from inner content, so nothing outside it can move. The walk flags it (it
   * must re-flow its children) and stops; vyr_layout_frame solves it in place
   * as a local root instead of re-solving the tree root. The ORIGIN node never
   * stops the walk — its own change may alter its box (set_layout, FIT text),
   * which its parent must see; an already-dirty origin (e.g. a boundary marked
   * earlier by inner dirt that now changes its own layout) keeps walking so
   * the change still propagates above. An INNER mark (vyr_mark_layout_dirty_inner)
   * starts as if from a child: it is a boundary itself. */
  while (n != VYR_NONE) {
    if (n >= c->cap) return;                   /* a link the client wrote; never past the pool */
    vyr_node_t* nd = &c->pool[n];
    if (!nd->flags.dirty_layout) {
      nd->flags.dirty_layout = 1;
      if (c->dirty_layout_n < VYR_MAX_DIRTY) c->dirty_layout[c->dirty_layout_n++] = n;
      else { c->all_dirty = true; return; }    /* overflow → full-tree branch */
    } else if (!origin) return;                /* dirty ancestor: chain already handled */
    if (!origin && nd->layout.width > 0 && nd->layout.height > 0)
      return;                                  /* fixed-box boundary absorbs the change */
    origin = false;
    n = nd->parent;
  }
}

void vyr_mark_paint_dirty(vyr_id_t n) {
  vyr_ctx_t* c = g_vyr;
  if (c->pool[n].flags.dirty_paint) return;     /* dedup via flag */
  c->pool[n].flags.dirty_paint = 1;
  if (c->dirty_paint_n < VYR_MAX_DIRTY) c->dirty_paint[c->dirty_paint_n++] = n;
  else c->all_dirty = true;
}

/* ── Roots ──────────────────────────────────────────────────────────────── */

static void root_remove(vyr_id_t n) {
  vyr_ctx_t* c = g_vyr;
  for (uint8_t i = 0; i < c->root_count; i++) {
    if (c->roots[i] == n) {
      c->roots[i] = c->roots[--c->root_count];  /* swap-remove (root order irrelevant) */
      return;
    }
  }
}

void vyr_add_root(vyr_handle_t h) {
  vyr_node_t* nd = vyr_resolve(h);
  if (!nd || nd->parent != VYR_NONE) return;    /* must be detached */
  if (g_vyr->root_count >= VYR_MAX_ROOTS) return;
  g_vyr->roots[g_vyr->root_count++] = h.id;
  vyr_mark_layout_dirty(h.id);
}

/* ── Tree surgery (O(1)) ────────────────────────────────────────────────── */

/* Detach n from whatever holds it (a parent's child list, or the root set). */
static void unlink_node(vyr_id_t n) {
  vyr_id_t p = N(n)->parent;
  if (p == VYR_NONE) { root_remove(n); return; }
  vyr_node_t* pn = N(p);
  vyr_id_t prev = N(n)->prev_sibling, next = N(n)->next_sibling;
  if (prev != VYR_NONE) N(prev)->next_sibling = next; else pn->first_child = next;
  if (next != VYR_NONE) N(next)->prev_sibling = prev; else pn->last_child  = prev;
  N(n)->parent = VYR_NONE;
  N(n)->prev_sibling = VYR_NONE;
  N(n)->next_sibling = VYR_NONE;
  vyr_mark_layout_dirty(p);
}

void vyr_insert_child_back(vyr_handle_t hp, vyr_handle_t hc) {
  vyr_node_t* pn = vyr_resolve(hp);
  vyr_node_t* cn = vyr_resolve(hc);
  if (!pn || !cn) return;
  if (cn->parent != VYR_NONE) unlink_node(hc.id); else root_remove(hc.id);
  cn->parent = hp.id;
  cn->prev_sibling = pn->last_child;
  cn->next_sibling = VYR_NONE;
  if (pn->last_child != VYR_NONE) N(pn->last_child)->next_sibling = hc.id;
  else pn->first_child = hc.id;
  pn->last_child = hc.id;
  vyr_mark_layout_dirty(hp.id);
}

void vyr_insert_child_front(vyr_handle_t hp, vyr_handle_t hc) {
  vyr_node_t* pn = vyr_resolve(hp);
  vyr_node_t* cn = vyr_resolve(hc);
  if (!pn || !cn) return;
  if (cn->parent != VYR_NONE) unlink_node(hc.id); else root_remove(hc.id);
  cn->parent = hp.id;
  cn->next_sibling = pn->first_child;
  cn->prev_sibling = VYR_NONE;
  if (pn->first_child != VYR_NONE) N(pn->first_child)->prev_sibling = hc.id;
  else pn->last_child = hc.id;
  pn->first_child = hc.id;
  vyr_mark_layout_dirty(hp.id);
}

void vyr_remove(vyr_handle_t h) {
  if (!vyr_resolve(h)) return;
  unlink_node(h.id);
}

void vyr_move_to_back(vyr_handle_t h) {   /* first child = painted first = bottom */
  vyr_node_t* cn = vyr_resolve(h);
  if (!cn || cn->parent == VYR_NONE) return;
  vyr_insert_child_front(handle_of(cn->parent), h);
}

void vyr_move_to_front(vyr_handle_t h) {  /* last child = painted last = top */
  vyr_node_t* cn = vyr_resolve(h);
  if (!cn || cn->parent == VYR_NONE) return;
  vyr_insert_child_back(handle_of(cn->parent), h);
}

/* ── Destroy (strict removal sequence) ──────────────────────────────────── */

/* Add the whole subtree's vacated SCREEN boxes to the dirty region — run while
 * the subtree is STILL ATTACHED so each box can be clipped to its scroll-clip
 * ancestors (after unlink the parent chain to the outer scroll is gone). */
static void region_add_subtree(vyr_id_t n) {
  vyr_node_t* nd = N(n);
  if (!nd->flags.hidden) vyr_region_add_clipped(n, nd->x, nd->y, nd->w, nd->h);
  for (vyr_id_t ch = nd->first_child; ch != VYR_NONE; ch = N(ch)->next_sibling)
    region_add_subtree(ch);
}

/* Recursively free a subtree. Capture next_sibling BEFORE node_free overwrites
 * it with the free-list link. (Region boxes were added before unlink, above.) */
static void free_subtree(vyr_id_t n) {
  vyr_node_t* nd = N(n);
  vyr_id_t ch = nd->first_child;
  while (ch != VYR_NONE) {
    vyr_id_t next = N(ch)->next_sibling;     /* capture before free corrupts */
    free_subtree(ch);
    ch = next;
  }
  node_free(n);
}

void vyr_destroy(vyr_handle_t h) {
  if (!vyr_resolve(h)) return;
  region_add_subtree(h.id);   /* vacated boxes (clipped) while still attached */
  unlink_node(h.id);          /* detach root from parent/root-set BEFORE freeing */
  free_subtree(h.id);
}

/* ── Create (after the helpers it uses) ─────────────────────────────────── */
vyr_handle_t vyr_create(void) {
  vyr_id_t n = node_alloc();
  if (n == VYR_NONE) return VYR_NULL_HANDLE;
  return handle_of(n);
}

/* ── Table-driven construction (host-only) ──────────────────────────────────
 * The one shared instantiation loop behind VY_SC_GUI_TREE_BUILD: walks a
 * fragment's descriptor stream, allocating + linking directly beneath the
 * public setters (no per-node resolve, no per-insert dirty walks — one mark
 * for the whole batch). Guests never carry this code: their trees are const
 * tables; construction cost moves across the trust boundary to native. */

#undef N   /* (this file's N(i): see its definition) */
