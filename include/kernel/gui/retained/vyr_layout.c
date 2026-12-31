/* vyr_layout.c — resolve-root flexbox solver (host half).
 *
 * Pure integer flexbox. Two-pass per container: (1) measure children's
 * hypothetical main sizes + sum → free space; (2) distribute flex_grow,
 * place along the main axis (justify), align on the cross axis, and write
 * SCREEN-space x/y/w/h (parent origin + parent scroll baked in). Recurses
 * top-down so every node ends with an absolute box.
 *
 * v1 sizing is explicit / flex-basis driven; content-sized (FIT) containers
 * and flex-shrink are deferred (overflow keeps base sizes). A node's main
 * size is its flex_basis (or width/height, or measured text), grown within
 * its parent.
 *
 * Operates on the active context (vyr_context()); no ctx argument.
 */

#include <gui/retained/vyr.h>
#include <gui/retained/vyr_ext_place.h>
#ifndef VYR_FREESTANDING        /* guest unity build: mem* / strlen come from libc_freestanding */
#include <string.h>
#endif

#define N(c, i) (&(c)->pool[(i)])

/* ── Text-wrap side cache (node-keyed; node struct untouched) ───────────────
 * vyr__wrecs[id % VYR_WRAP_RECS] holds one record per (recently) wrapping node;
 * its `lines` live in the vyr__wlines ring. A record is reused as long as the
 * node's text_hash and box width match (else re-wrapped). */

/* ── Setters ────────────────────────────────────────────────────────────── */
void vyr_set_measure(vyr_measure_fn fn, void* font) {
  vyr_ctx_t* c = vyr_context();
  if (c) { c->measure = fn; c->font = font; }
}

void vyr_set_layout(vyr_handle_t h, vyr_layout_t layout) {
  vyr_node_t* nd = vyr_resolve(h);
  if (!nd) return;                 /* stale handle → no-op, no dirty */
  nd->layout = layout;
  vyr_mark_layout_dirty(h.id);
}

void vyr_set_text(vyr_handle_t h, const char* text, uint16_t len, uint8_t font_size) {
  vyr_ctx_t* c = vyr_context();
  vyr_node_t* nd = vyr_resolve(h);
  if (!c || !nd) return;
  if (!text) {                     /* clear: recycle the entry, vacate the ink */
    if (nd->text != VYR_NONE) {
      vyr__text_release(c, nd);
      vyr_mark_layout_dirty(h.id);
      vyr_mark_paint_dirty(h.id);
    }
    return;
  }
  vyr_text_t* tx = vyr__text(c, nd);
  if (!tx) {                       /* first text on this node → allocate an entry */
    vyr_id_t ti = vyr__text_alloc(c);
    if (ti == VYR_NONE) return;    /* entry pool exhausted → node stays textless */
    nd->text = ti;
    tx = vyr__text_at(c, ti);
  }
  uint16_t L = (len == 0) ? (uint16_t)strlen(text) : len;
  uint32_t hsh = vyr_text_hash(text, L, font_size);

  /* Borrowed — not copied; always refresh the pointer (the caller's buffer may
   * have moved). str_u64 was zeroed at alloc/release, so the 32-bit guest's
   * pointer store leaves the upper half clean for the host's offset read. */
  tx->str = text;
  if (hsh == tx->hash) return;     /* identical content + size → no redraw (e.g. Reset→0) */

  /* Content changed: measure the new ink width, remember the old, mark dirty. */
  int16_t tw = 0, th = 0;
  if (L && c->measure) c->measure(c->font, text, L, font_size, &tw, &th);
  /* old_w is the ink on the glass, which the region repaints over. Changed again before a frame drew the last
   * change, the glass still shows the text before that: the wider of the two is kept (a guest measures nothing, so
   * the last change's w is still 0 then). */
  if (nd->flags.dirty_paint) { if (tx->w > tx->old_w) tx->old_w = tx->w; }
  else tx->old_w = tx->w;
  tx->w     = tw;
  tx->len   = L;
  tx->font  = font_size;
  tx->hash  = hsh;
  vyr_mark_layout_dirty(h.id);     /* text may resize an auto-sized box (diffed) … */
  vyr_mark_paint_dirty(h.id);      /* … and the ink changed even if the box didn't */
}

void vyr_set_text_cut(vyr_handle_t h, bool ellipsis) {
  vyr_ctx_t* c = vyr_context();
  vyr_node_t* nd = vyr_resolve(h);
  vyr_text_t* tx = (c && nd) ? vyr__text(c, nd) : 0;
  if (!tx) return;
  const uint8_t f = (uint8_t)(ellipsis ? (tx->_rsvd | VYR_TXF_ELLIPSIS) : (tx->_rsvd & (uint8_t)~VYR_TXF_ELLIPSIS));
  if (f == tx->_rsvd) return;
  tx->_rsvd = f;
  vyr_mark_paint_dirty(h.id);
}

/* ── Measurement + flexbox solver (host-only) ───────────────────────────────
 * Everything below runs on the HOST during vyr_compute(); the guest only builds
 * the tree (setters above) and routes input. Stripped from the guest SDK via
 * VYR_BUILD_ONLY. */

