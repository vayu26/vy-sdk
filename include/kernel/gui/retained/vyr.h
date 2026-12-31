#ifndef VYR_H
#define VYR_H

/* vyr — retained-mode GUI library. Public API.
 *
 * Lifecycle (contrast with clay_lite's immediate open/close): nodes are
 * created once and mutated by handle across frames; the per-frame vyr_tick()
 * reacts only to dirty flags. The app/guest owns the tree, performs mutations,
 * and handles input; the host does layout/region/emit/raster (see plan).
 *
 * There is one ACTIVE context (set by vyr_init / vyr_use_context); every call
 * below operates on it — no ctx argument is threaded through the API.
 */

#include <gui/retained/vyr_types.h>

/* ── Active context ─────────────────────────────────────────────────────── */
/* `pool` is ONE caller-owned slab; pass sizeof(pool). Nothing is reserved —
 * nodes and text entries carve it from opposite ends at RUNTIME (clv3 buffer
 * contract); any mix that fits, fits, and a full buffer fails the allocation
 * and sets ctx->oom. Size with VYR_POOL_SLOTS(nodes, texts) as a guideline.
 * `users` is the caller's array for widget back-refs (vyr_set_user), `users_cap` entries: one a widget and one
 * besides (entry 0 is "none"); VYR_USERS_DEFAULT if nothing particular is in mind, NULL / 0 for a context with no
 * widgets. An attach the array has no room for fails and sets ctx->oom.
 * vyr_init() also makes `c` the active context. */
void         vyr_init(vyr_ctx_t* c, vyr_node_t* pool, uint32_t buf_bytes, void** users, uint16_t users_cap);
void         vyr_use_context(vyr_ctx_t* c);   /* switch the active context */
vyr_ctx_t*   vyr_context(void);               /* the active context (NULL if none) */

void         vyr_set_styles(vyr_style_pool_t* styles);
void         vyr_set_screen(int16_t w, int16_t h);
void         vyr_set_measure(vyr_measure_fn fn, void* font);

/* ── Node create / destroy / resolve ────────────────────────────────────── */
vyr_handle_t vyr_create(void);                  /* detached node; VYR_NULL_HANDLE if pool full */
void         vyr_destroy(vyr_handle_t h);       /* detaches + frees the whole subtree */
bool         vyr_valid(vyr_handle_t h);
vyr_node_t*  vyr_resolve(vyr_handle_t h);       /* NULL on stale/invalid handle */

/* ── Tree topology — all O(1) link surgery, all by handle ───────────────── */
void         vyr_add_root(vyr_handle_t h);
void         vyr_insert_child_back (vyr_handle_t parent, vyr_handle_t child);
void         vyr_insert_child_front(vyr_handle_t parent, vyr_handle_t child);
void         vyr_remove(vyr_handle_t h);        /* detach from parent, keep node alive */
void         vyr_move_to_front(vyr_handle_t h); /* among siblings: paint last (on top) */
void         vyr_move_to_back (vyr_handle_t h);

/* ── Dirty marking (setters call these; exposed for tests) ──────────────── */
void         vyr_mark_layout_dirty(vyr_id_t n);
/* A change INSIDE `n` (its children, its content), not to its own layout inputs:
 * marked as an ancestor of the change is, so the walk stops at `n` when its box is
 * fixed. A client that re-derives a node's inputs separately (and marks the node
 * itself when they change) uses this for "re-flow this node". */
void         vyr_mark_layout_dirty_inner(vyr_id_t n);
void         vyr_mark_paint_dirty (vyr_id_t n);

/* Content+size fingerprint (FNV-1a) shared by vyr_set_text and the
 * table-driven build below, so both stamp identical hashes (the wrap cache
 * and set_text's redraw dedup key on it). */
static inline uint32_t vyr_text_hash(const char* s, uint16_t n, uint8_t size) {
  uint32_t h = 2166136261u;
  for (uint16_t i = 0; i < n; i++) { h ^= (uint8_t)s[i]; h *= 16777619u; }
  h ^= (uint32_t)size; h *= 16777619u;
  return h;
}

/* ── Table-driven construction (HOST-ONLY: the syscall service + native
 *    tests; guests ship descriptor tables, not this loop) ──────────────────
 * Resolve a descriptor/arg text reference to readable bytes. `*len_io` in:
 * the descriptor's text_len (0 = unknown); out: the final byte count
 * (resolver bounds a strlen). NULL = unresolvable (node is built textless). */
typedef const char* (*vyr_tree_text_fn)(void* u, uint32_t off, uint16_t* len_io);
/* Instantiate a fragment (descriptor stream) under `parent` (VYR_NULL_HANDLE
 * = build roots) with per-instance `args`. out[i] (optional) receives t[i]'s
 * handle. Links directly beneath the public setters — no per-node resolve,
 * no per-insert dirty walk; ONE layout-dirty mark covers the batch. Returns
 * the first node's handle; VYR_NULL_HANDLE on a malformed stream (depth
 * skip, bad lay/arg index) or a full buffer (ctx->oom latches), with the
 * partial subtree left attached — the failure mode hand-building has.
 * text_is_offset: store guest offsets into text entries (syscall service)
 * vs resolver-returned host pointers (native tests). */
vyr_handle_t vyr_tree_build(vyr_handle_t parent,
                            const vy_gui_tdesc_t* t, uint16_t n,
                            const vyr_layout_t* lays, uint16_t nlays,
                            const vy_gui_targ_t* args, uint16_t nargs,
                            vyr_tree_text_fn text_at, bool text_is_offset,
                            void* user, vyr_handle_t* out);

/* ── Layout (host) ──────────────────────────────────────────────────────── */
void         vyr_layout_solve(vyr_handle_t root); /* solve one root subtree in place */
void         vyr_layout_frame(void);              /* solve every layout-dirty root */
/* After a solve that ran mid-tick: clear the layout-dirty mark of everything that
 * solve handled and drop it from the list, so a later solve in the same tick —
 * and the end-of-frame compute — sees only dirt raised since. */
void         vyr_layout_retire_solved(void);
/* A node's own measured content (its extension record's intrinsic size) changed
 * on `axes` (bit 0 width, bit 1 height), nothing else about it: lay out only what
 * that reaches -- a parent re-arranges only if its layout reads the dimension that
 * changed (vyr_layout.c). Host side, before the solve. */
void         vyr_layout_content_changed(vyr_id_t n, uint8_t axes);
/* Harness self-check: every solve that used the walk is redone from nothing and
 * compared (vyr_incr_verify; counts in vyr_incr_checks / vyr_incr_mismatch). */
void         vyr_layout_incr_verify(void);
extern bool     vyr_incr_verify;
extern uint32_t vyr_incr_checks, vyr_incr_mismatch;
/* Refill the solver's work allowance (see vyr_layout.c): once per frame tick
 * for the solves a client asks for, and by vyr_compute for its own pass. Until
 * the next refill, a pass that has spent it measures what is left as empty.
 * vyr_layout_budget_exhausted counts the passes that ran out. */
void         vyr_layout_budget_reset(void);
extern uint32_t vyr_layout_budget_exhausted;
/* The text measures kept between frames -- a string's single-line size, a node's wrapped lines -- forgotten: what a
 * context's font pointer stands for changed (an app in dp laid out at another scale: another glass, a new display
 * size), and they were made at the old one. Host only. */
void         vyr_measure_forget(void);
void         vyr_set_layout(vyr_handle_t h, vyr_layout_t layout); /* → layout-dirty */
/* Borrowed text (NOT copied; caller owns lifetime). len 0 ⇒ strlen at use. */
void         vyr_set_text(vyr_handle_t h, const char* text, uint16_t len, uint8_t font_size);
/* A node's single line of text ends in an ellipsis where its box cuts it (on), or is cut at the box's edge (off: as
 * ever). Said after the node has its text (the word is kept with the text's entry, through later vyr_set_text). */
void         vyr_set_text_cut(vyr_handle_t h, bool ellipsis);

/* ── Paint / visibility / scroll setters ────────────────────────────────── */
void         vyr_set_color  (vyr_handle_t h, uint32_t argb);   /* 0 = use the style color → paint-dirty */
void         vyr_set_opacity(vyr_handle_t h, uint8_t opa);     /* 255 = opaque → paint-dirty */
void         vyr_set_style  (vyr_handle_t h, uint16_t style);  /* paint-dirty */
void         vyr_set_hidden (vyr_handle_t h, bool hidden);     /* layout-dirty (+ ghost-erase on hide) */
void         vyr_set_scroll (vyr_handle_t h, int16_t sx, int16_t sy); /* re-solve-free box-shift */
/* A scroll's sub-unit residual: its children drawn rx / ry device pixels right /
 * down of their unit places, each below vyr_sub_steps (whole units: 0, 0). The
 * viewport repaints when it changes; a no-op without the v3 tail or when the
 * table is full (that scroll then moves in whole units). */
void         vyr_set_scroll_sub(vyr_handle_t h, uint8_t rx, uint8_t ry);
/* ... and with VYR_SUBF_FLOATING its floating children move too, all but `pin`
 * (a list of floating slots, its thumb pinned). */
void         vyr_set_scroll_sub_ex(vyr_handle_t h, uint8_t rx, uint8_t ry, uint8_t flags, vyr_id_t pin);
/* Reposition a node to parent-origin + (ox,oy), re-solve-free: invalidate old
 * box, shift the subtree, invalidate new box, paint-dirty. For animated/dragged
 * leaves (balls, drag ghosts) — O(subtree), never triggers a relayout. */
void         vyr_set_offset (vyr_handle_t h, int16_t ox, int16_t oy);
/* Like vyr_set_offset but with NO dirty-region tracking — for callers that already
 * mark a coarse repaint (e.g. the recycler repaints its whole clipped viewport).
 * The per-node vacate/new rects are then pure overhead, and many per frame overflow
 * ctx.region (VYR_MAX_REGION) and force an O(n) coalesce on every add. Box-shift only. */
void         vyr_reposition (vyr_handle_t h, int16_t ox, int16_t oy);
/* Translate a node's whole descendant subtree by (dx,dy) in one pass — no per-child
 * resolve/offset bookkeeping, no region. The recycler uses it to shift every visible
 * slot by a scroll delta in a single op (vs one vyr_reposition per slot). */
void         vyr_shift_descendants (vyr_handle_t h, int16_t dx, int16_t dy);

/* ── Auto text wrapping (host) ──────────────────────────────────────────────
 * If `node` is a width-constrained text node whose text overflows one line,
 * returns its wrapped line count and points *lines at the cached segment array
 * (+ *line_h). Returns 0 for non-wrapping text (caller draws a single line).
 * The result is cached in a node-keyed side pool (vyr_types.h), recomputed only
 * when the node's text_hash or box width changes. */
uint8_t      vyr_text_wrap(vyr_id_t node, const vyr_wrapline_t** lines, int16_t* line_h);

/* ── Per-frame steps (host) ─────────────────────────────────────────────── */
void         vyr_compute(void);   /* save old boxes → solve dirty roots → build dirty region */
void         vyr_commit (void);   /* clear dirty flags + reset the region (after emit/render) */

/* ── Dirty region (host) ────────────────────────────────────────────────── */
void         vyr_region_reset(void);
void         vyr_region_add(int16_t x, int16_t y, int16_t w, int16_t h); /* internal + tests */
/* Add a node's dirty rect intersected with every SCROLL_CLIP ancestor's
 * viewport, so a node inside a (possibly nested) scroll never contributes a
 * dirty rect outside its clipping viewport(s). All node-box adds route here. */
void         vyr_region_add_clipped(vyr_id_t node, int16_t x, int16_t y, int16_t w, int16_t h);
/* Emit one solver-moved node's dirty contribution (old ∪ new). Called inline from
 * the layout solve at each box-set, so the layout region is built O(changed) as a
 * byproduct of the solve walk — no whole-pool diff. */
void         vyr_region_emit_moved(vyr_id_t node);
/* Record which nodes the next solve moves into ctx->changed[] (host-only).
 * Off by default: only a client that mirrors the tree on its side needs it. */
void         vyr_changed_begin(void);
void         vyr_changed_end(void);
void         vyr_region_build(void); /* paint-dirty extents + fixpoint overlap + coalesce */
/* Bbox-merge intersecting region rects to fixpoint. vyr_emit runs this first:
 * emit's prune, the renderer's clears, and its per-rect clip must all agree on
 * ONE disjoint rect set (overlaps double-blend AA glyphs; a render-side-only
 * merge clears bbox corners whose nodes emit never visited). */
void         vyr_region_disjoint(void);
uint8_t      vyr_region_count(void);
void         vyr_region_get(uint8_t i, int16_t* x, int16_t* y, int16_t* w, int16_t* h);
bool         vyr_region_hits(int16_t x, int16_t y, int16_t w, int16_t h); /* box ∩ region? */

/* ── Command emission (host) ────────────────────────────────────────────── */
void         vyr_set_cmd_buf(uint8_t* buf, uint32_t cap);
/* Walk z-order over the region → command IR in cmd_buf; returns byte length.
 * (The renderer in vyr_renderer.h consumes cmd_buf / cmd_len.) */
uint32_t     vyr_emit(void);

/* ── Input ──────────────────────────────────────────────────────────────── */
/* Topmost node containing (x,y), clip-aware (a node scrolled past a SCROLL_CLIP
 * ancestor's viewport is not hittable). Returns a validated handle. */
vyr_handle_t vyr_hit_test(int16_t x, int16_t y);
/* Opaque per-node back-reference (e.g. a widget), set at create time. */
void         vyr_set_user(vyr_handle_t h, void* user);
void*        vyr_get_user(vyr_handle_t h);

#endif /* VYR_H */
