/* vy_guest_pix.h -- pictures the system holds for the app, drawn at the glass's own pixels (GUI.image's PIX ops and
 * draw-IR OP_BLIT_VIEW: os_syscall.h, VY_DRAW_VIEW). A photo viewer's whole path: a file on the card decoded into a
 * picture at the size it is wanted, drawn 1:1 or zoomed, without its pixels ever crossing into the app.
 *
 *   int32_t fh = ...;                              // vy_file_openp(VY_FS_SCOPE_CARD, "/DCIM/IMG_0001.JPG") -> its event
 *   uint32_t pic = (uint32_t)vy_pix_decode(fh, 480, 320, VY_DRAW_IMG_CF_RGB565, 0);   // > 0: begun
 *   ...in event_handler: ev_gui_image_t ev; if (vy_pix_event(sc, &ev)) { ev.pix ready, ev.w x ev.h (or ev.result < 0) }
 *   vy_pix_batch_begin(&b);
 *   vy_pix_batch_node(&b, node_handle, VY_GUI_SLICEF_COVERS, w, h);       // a vyr node marked as painted by a slice
 *   vy_pix_batch_view(&b, 0, 0, w, h, pic, sx, sy, 65536, 0xFF000000u);    // 1:1 from (sx, sy), 16.16
 *   vy_pix_batch_submit(&b);
 *
 * A node a slice paints is marked in the vyr context's sparse ext array: vy_pix_ext_init(ctx, ext, cap) once, then
 * vy_pix_ext_mark(ctx, node, covers) for each such node. The steps of a view are in surface pixels: 65536 is exactly
 * one picture pixel a glass pixel on any glass, whatever the app's dp scale -- vy_pix_scale_q8() tells the scale,
 * so a "fit" step is the picture's size over the node's size in glass pixels. A system without pictures answers
 * VY_GUI_IMAGE_E_ARG to every call (never traps): vy_pix_supported() asks once. */
#ifndef VY_GUEST_PIX_H
#define VY_GUEST_PIX_H

#include "guests/include/vy_guest.h"
#include "sys/syscall/os_syscall.h"
#include "kernel/gui/draw_ir/vy_draw_ir.h"

static inline sc_gui_image_t* vy_pix__req(uint8_t op) {
  os_syscall_t* sc = (os_syscall_t*)vy_syscall_buf();
  __builtin_memset(sc, 0, sizeof *sc);
  sc->hdr.group_id = VY_SYSCALL_GROUP_GUI;
  sc->hdr.oper_id = VY_SC_GUI_IMAGE;
  sc_gui_image_t* r = (sc_gui_image_t*)sc->arg_buff;
  r->op = op;
  r->result = VY_GUI_IMAGE_E_ARG;
  return r;
}
/* A blank picture w x h of cf (VY_DRAW_IMG_CF_RGB565 / _ARGB8888): its handle (> 0), or VY_GUI_IMAGE_E_*. */
static inline int32_t vy_pix_new(uint16_t w, uint16_t h, uint8_t cf) {
  sc_gui_image_t* r = vy_pix__req(VY_GUI_IMAGE_OP_PIX_NEW);
  r->surf_w = w; r->surf_h = h; r->cf = cf;
  vy_syscall();
  return r->result;
}
/* A picture file's bytes (PNG / JPEG) in the app's memory decoded, in the call, into a new picture of cf, `bg`
 * (0xRRGGBB) under what is transparent: its handle (> 0), *w x *h its size -- or VY_GUI_IMAGE_E_* (_ARG: a system
 * without the op). max_bytes (0: none): the most bytes of pixels it may hold -- a row wider fails (_SIZE), the rows
 * past it are cut. None of its pixels are in the app's memory. */
static inline int32_t vy_pix_decode_mem(const void* bytes, uint32_t n, uint8_t cf, uint32_t bg, uint32_t max_bytes, uint16_t* w, uint16_t* h) {
  sc_gui_image_t* r = vy_pix__req(VY_GUI_IMAGE_OP_PIX_DECODE_MEM);
  r->src_off = (uint32_t)(uintptr_t)bytes; r->src_len = n; r->cf = cf; r->bg = bg; r->surf_stride = max_bytes;
  vy_syscall();
  if (r->result > 0) { if (w) *w = r->img_w; if (h) *h = r->img_h; }
  return r->result;
}
static inline int32_t vy_pix_free(uint32_t pix) {
  sc_gui_image_t* r = vy_pix__req(VY_GUI_IMAGE_OP_PIX_FREE);
  r->pix = pix;
  vy_syscall();
  return r->result;
}
/* w x h of the app's pixels (rows `stride` bytes apart, the picture's cf) into the picture at (x, y). */
static inline int32_t vy_pix_write(uint32_t pix, int16_t x, int16_t y, const void* src, uint16_t w, uint16_t h, uint32_t stride, uint8_t cf) {
  sc_gui_image_t* r = vy_pix__req(VY_GUI_IMAGE_OP_PIX_WRITE);
  r->pix = pix; r->x = x; r->y = y;
  r->surf_off = (uint32_t)(uintptr_t)src; r->surf_stride = stride; r->surf_w = w; r->surf_h = h; r->cf = cf;
  vy_syscall();
  return r->result;
}
/* The file open on fs_handle decoded into a new picture, at the smallest reduction still at least min_w x min_h (0 0:
 * its size): the picture's handle at once (> 0), VY_EV_GUI_IMAGE when it is ready; or VY_GUI_IMAGE_E_*. bg: under
 * transparent pixels (RGB565). */
static inline int32_t vy_pix_decode(int32_t fs_handle, uint16_t min_w, uint16_t min_h, uint8_t cf, uint32_t bg) {
  sc_gui_image_t* r = vy_pix__req(VY_GUI_IMAGE_OP_PIX_DECODE);
  r->fs_handle = fs_handle; r->surf_w = min_w; r->surf_h = min_h; r->cf = cf; r->bg = bg;
  vy_syscall();
  return r->result;
}
/* ... at the smallest reduction that still covers the picture fitted in box_w x box_h (as a viewer shows it whole:
 * one side reaching the box is enough) -- a picture of another shape than the box is not decoded larger than it is
 * shown. An older system takes it as vy_pix_decode (both sides at least the box). */
static inline int32_t vy_pix_decode_fit(int32_t fs_handle, uint16_t box_w, uint16_t box_h, uint8_t cf, uint32_t bg) {
  sc_gui_image_t* r = vy_pix__req(VY_GUI_IMAGE_OP_PIX_DECODE);
  r->fs_handle = fs_handle; r->surf_w = box_w; r->surf_h = box_h; r->cf = cf; r->bg = bg;
  r->clip_x = VY_GUI_PIX_INTO_FIT;
  vy_syscall();
  return r->result;
}
/* The file decoded into a box (x, y, w x h) of the app's picture `pix` (a grid's thumbnails in one picture): mode
 * VY_GUI_PIX_INTO_FILL (the box filled, the picture cropped to its shape) or VY_GUI_PIX_INTO_FIT (all of it inside,
 * bg around). A ticket at once (> 0: it counts among the app's pictures until its event), VY_EV_GUI_IMAGE with it as
 * `pix` when the box is painted; or VY_GUI_IMAGE_E_*. */
static inline int32_t vy_pix_decode_into(int32_t fs_handle, uint32_t pix, int16_t x, int16_t y, uint16_t w, uint16_t h, uint8_t mode, uint32_t bg) {
  sc_gui_image_t* r = vy_pix__req(VY_GUI_IMAGE_OP_PIX_DECODE_INTO);
  r->fs_handle = fs_handle; r->pix = pix; r->x = x; r->y = y; r->surf_w = w; r->surf_h = h; r->clip_x = (int16_t)mode; r->bg = bg;
  vy_syscall();
  return r->result;
}
/* 0 ready (*w x *h), 1 being decoded, or the decode's VY_GUI_IMAGE_E_*. */
static inline int32_t vy_pix_info(uint32_t pix, uint16_t* w, uint16_t* h) {
  sc_gui_image_t* r = vy_pix__req(VY_GUI_IMAGE_OP_PIX_INFO);
  r->pix = pix;
  vy_syscall();
  if (w) *w = r->img_w;
  if (h) *h = r->img_h;
  return r->result;
}
/* The glass pixels one of the app's units covers, q8 (256: one): a node w units wide is about w * q8 / 256 glass
 * pixels, so a picture that size shows 1:1 (step 65536). Answered with or without pictures (256 from an older shell
 * without them). */
static inline uint16_t vy_pix_scale_q8(void) {
  sc_gui_image_t* r = vy_pix__req(VY_GUI_IMAGE_OP_PIX_SCALE);
  vy_syscall();
  return r->result > 0 ? (uint16_t)r->result : 256u;
}
/* The glass's pixels per inch (0: not known, or a system without pictures): with vy_pix_scale_q8, a length on the
 * glass -- an app unit is q8 / 256 / ppi inches. */
static inline uint16_t vy_pix_ppi(void) {
  sc_gui_image_t* r = vy_pix__req(VY_GUI_IMAGE_OP_PIX_SCALE);
  r->img_w = 0;
  vy_syscall();
  return r->result > 0 ? r->img_w : 0u;
}
/* The shell shows a BLIT_IMG source at the glass's own pixels (draw-IR VY_DRAW_BLIT_FLAG_DEVICE_PX): an app in dp can
 * draw an image at vy_pix_scale_q8()'s resolution and have it 1:1. 0 on a shell without it (the source is the app's
 * units, scaled). */
static inline int vy_pix_devpx(void) {
  sc_gui_image_t* r = vy_pix__req(VY_GUI_IMAGE_OP_PIX_SCALE);
  r->img_h = 0;
  vy_syscall();
  return r->result > 0 && r->img_h == VY_GUI_PIX_SCALE_DEVPX;
}
/* The system holds pictures for apps. */
static inline int vy_pix_supported(void) {
  const int32_t p = vy_pix_new(1, 1, VY_DRAW_IMG_CF_RGB565);
  if (p <= 0) return 0;
  vy_pix_free((uint32_t)p);
  return 1;
}
/* In event_handler: is the event a picture's decode ending? Copied out (the buffer is every syscall's). */
static inline int vy_pix_event(const os_syscall_t* sc, ev_gui_image_t* out) {
  if (sc->hdr.group_id != VY_SYSCALL_GROUP_GUI || sc->hdr.oper_id != VY_EV_GUI_IMAGE) return 0;
  if (out) __builtin_memcpy(out, sc->arg_buff, sizeof *out);
  return 1;
}

/* ── the nodes slices paint (a vyr context's sparse ext array) ── */
#ifdef VYR_EXTF_SLICE
static inline void vy_pix_ext_init(vyr_ctx_t* ctx, vyr_node_ext_t* ext, uint32_t cap) {
  __builtin_memset(ext, 0, sizeof *ext * cap);
  ctx->ext = ext;
  ctx->ext_sparse = VYR_EXT_SPARSE_RECS;   /* (only the nodes marked have records: the rest of the tree as before) */
}
/* The same with a BYTE a node in place of a 56-byte record (VYR_EXT_SPARSE_FLAGS): for a client that only marks the
 * nodes its slices paint -- `flags`, one byte for each slot of its pool. A host built without VY_VYR_EXT_FLAGS
 * draws none of its slices. */
static inline void vy_pix_flags_init(vyr_ctx_t* ctx, uint8_t* flags, uint32_t cap) {
  __builtin_memset(flags, 0, cap);
  ctx->ext = (vyr_node_ext_t*)(void*)flags;
  ctx->ext_sparse = VYR_EXT_SPARSE_FLAGS;
}
static inline void vy_pix_ext_mark(vyr_ctx_t* ctx, vyr_handle_t node, int covers) {
  if (!ctx->ext || node.id >= ctx->cap) return;
  const uint8_t f = (uint8_t)(VYR_EXTF_SLICE | (covers ? VYR_EXTF_COVERS : 0u));
  if (ctx->ext_sparse == VYR_EXT_SPARSE_FLAGS) ((uint8_t*)(void*)ctx->ext)[node.id] = f;
  else ctx->ext[node.id].flags = f;
  vyr_mark_paint_dirty(node.id);
}
#endif

/* ── a batch of slices: a record a node, its ops after it ── */
#ifndef VY_PIX_BATCH_BYTES
#define VY_PIX_BATCH_BYTES 8192u
#endif
typedef struct {
  uint32_t buf[VY_PIX_BATCH_BYTES / 4u];
  uint32_t len, count, rec;      /* bytes used; records; where the record being filled begins */
} vy_pix_batch_t;
static inline void vy_pix_batch_begin(vy_pix_batch_t* b) {
  vy_gui_slice_hdr_t* h = (vy_gui_slice_hdr_t*)(void*)b->buf;
  __builtin_memset(h, 0, sizeof *h);
  h->magic = VY_GUI_SLICE_MAGIC;
  b->len = sizeof *h; b->count = 0; b->rec = 0;
}
#ifdef VYR_H                                           /* (a vyr app's: include the toolkit first) */
/* A record for the node (its box w x h, dp): the ops added after it paint it. flags: VY_GUI_SLICEF_COVERS (it paints
 * its whole box opaquely: nothing is drawn under it). 0; -1 when the batch is full (submit, then begin again); -2 for
 * no node. */
static inline int vy_pix_batch_node(vy_pix_batch_t* b, vyr_handle_t node, uint8_t flags, int16_t w, int16_t h) {
  if (node.id == VYR_NONE) return -2;   /* (no node: a pool that ran out) */
  if (b->len + sizeof(vy_gui_slice_rec_t) > VY_PIX_BATCH_BYTES || b->count >= VY_GUI_SLICE_MAX_RECS) return -1;
  vy_gui_slice_rec_t* r = (vy_gui_slice_rec_t*)(void*)((uint8_t*)b->buf + b->len);
  __builtin_memset(r, 0, sizeof *r);
  r->node = node.id; r->generation = node.generation; r->phase = 0; r->flags = flags;
  r->bl = 0; r->bt = 0; r->br = w; r->bb = h;
  b->rec = b->len; b->len += sizeof *r; b->count++;
  return 0;
}
#endif
static inline int vy_pix__op(vy_pix_batch_t* b, const void* op, uint32_t n) {
  if (!b->count || b->len + n > VY_PIX_BATCH_BYTES) return -1;
  __builtin_memcpy((uint8_t*)b->buf + b->len, op, n);
  b->len += n;
  ((vy_gui_slice_rec_t*)(void*)((uint8_t*)b->buf + b->rec))->len += n;
  return 0;
}
/* The picture in an area of the node (dp), from the 16.16 source point (sx, sy) at `step` source pixels a glass
 * pixel (65536: 1:1); bg outside the picture (alpha 0: nothing there). */
static inline int vy_pix_batch_view(vy_pix_batch_t* b, int16_t x, int16_t y, int16_t w, int16_t h, uint32_t pix, int32_t sx, int32_t sy, int32_t step, uint32_t bg) {
  vy_draw_op_blit_view_t o;
  __builtin_memset(&o, 0, sizeof o);
  o.hdr.opcode = VY_DRAW_OP_BLIT_VIEW; o.hdr.length_words = (uint16_t)(sizeof o / 4u);
  o.x = x; o.y = y; o.w = w; o.h = h; o.pix = pix; o.sx = sx; o.sy = sy; o.step = step; o.bg = bg; o.opa = 255;
  return vy_pix__op(b, &o, sizeof o);
}
/* ... with VY_DRAW_VIEW_FLAG_* flags: VY_DRAW_VIEW_FLAG_WRAP shows a picture kept as a torus (the source point taken
 * modulo its size, bg never painted) by one view, its seams at any glass pixel. */
static inline int vy_pix_batch_view_ex(vy_pix_batch_t* b, int16_t x, int16_t y, int16_t w, int16_t h, uint32_t pix, int32_t sx, int32_t sy, int32_t step, uint32_t bg, uint8_t flags) {
  vy_draw_op_blit_view_t o;
  __builtin_memset(&o, 0, sizeof o);
  o.hdr.opcode = VY_DRAW_OP_BLIT_VIEW; o.hdr.length_words = (uint16_t)(sizeof o / 4u);
  o.x = x; o.y = y; o.w = w; o.h = h; o.pix = pix; o.sx = sx; o.sy = sy; o.step = step; o.bg = bg; o.opa = 255; o.flags = flags;
  return vy_pix__op(b, &o, sizeof o);
}
/* A solid area of the node (dp): a frame's ground around a picture. */
static inline int vy_pix_batch_fill(vy_pix_batch_t* b, int16_t x, int16_t y, int16_t w, int16_t h, uint32_t argb) {
  vy_draw_op_fill_t o;
  __builtin_memset(&o, 0, sizeof o);
  o.hdr.opcode = VY_DRAW_OP_FILL; o.hdr.length_words = (uint16_t)(sizeof o / 4u);
  o.x = x; o.y = y; o.w = w; o.h = h; o.color = argb; o.opa = 255;
  return vy_pix__op(b, &o, sizeof o);
}
/* A line from (x0, y0) to (x1, y1) of the node, w wide (dp), argb. */
static inline int vy_pix_batch_line(vy_pix_batch_t* b, int16_t x0, int16_t y0, int16_t x1, int16_t y1, int16_t w, uint32_t argb) {
  vy_draw_op_line_t o;
  __builtin_memset(&o, 0, sizeof o);
  o.hdr.opcode = VY_DRAW_OP_LINE; o.hdr.length_words = (uint16_t)(sizeof o / 4u);
  o.x0 = x0; o.y0 = y0; o.x1 = x1; o.y1 = y1; o.width = w; o.color = argb; o.opa = 255;
  return vy_pix__op(b, &o, sizeof o);
}
/* A ring (or a part of one): outer radius r about (cx, cy), w wide, from start to end degrees (0 at 3 o'clock,
 * clockwise; 0 360: all of it). */
static inline int vy_pix_batch_arc(vy_pix_batch_t* b, int16_t cx, int16_t cy, int16_t r, int16_t w, int16_t start, int16_t end, uint32_t argb) {
  vy_draw_op_arc_t o;
  __builtin_memset(&o, 0, sizeof o);
  o.hdr.opcode = VY_DRAW_OP_ARC; o.hdr.length_words = (uint16_t)(sizeof o / 4u);
  o.cx = cx; o.cy = cy; o.r1 = r; o.r2 = (int16_t)(r - w); o.start_deg = start; o.end_deg = end; o.width = w; o.color = argb; o.opa = 255;
  return vy_pix__op(b, &o, sizeof o);
}
/* A disc of radius r about (cx, cy) in fill, its edge `ring` wide in ring_argb (0: none). (A ring alone: the arc --
 * the shell paints the ring's colour under the whole disc.) */
static inline int vy_pix_batch_circle(vy_pix_batch_t* b, int16_t cx, int16_t cy, int16_t r, uint32_t fill, uint16_t ring, uint32_t ring_argb) {
  vy_draw_op_circle_t o;
  __builtin_memset(&o, 0, sizeof o);
  o.hdr.opcode = VY_DRAW_OP_CIRCLE; o.hdr.length_words = (uint16_t)(sizeof o / 4u);
  o.cx = cx; o.cy = cy; o.radius = r; o.border_thickness = ring; o.fill_color = fill; o.border_color = ring_argb;
  return vy_pix__op(b, &o, sizeof o);
}
/* A filled triangle. */
static inline int vy_pix_batch_triangle(vy_pix_batch_t* b, int16_t x0, int16_t y0, int16_t x1, int16_t y1, int16_t x2, int16_t y2, uint32_t argb) {
  vy_draw_op_triangle_t o;
  __builtin_memset(&o, 0, sizeof o);
  o.hdr.opcode = VY_DRAW_OP_TRIANGLE; o.hdr.length_words = (uint16_t)(sizeof o / 4u);
  o.x0 = x0; o.y0 = y0; o.x1 = x1; o.y1 = y1; o.x2 = x2; o.y2 = y2; o.color = argb; o.opa = 255;
  return vy_pix__op(b, &o, sizeof o);
}
/* The batch to the system: records accepted, or < 0. In a vyr app (vyr's headers before this one) each node a record
 * names is marked to be painted again. */
static inline int32_t vy_pix_batch_submit(vy_pix_batch_t* b) {
  if (!b->count) return 0;
  vy_gui_slice_hdr_t* h = (vy_gui_slice_hdr_t*)(void*)b->buf;
  h->count = b->count; h->total_len = b->len;
  os_syscall_t* sc = (os_syscall_t*)vy_syscall_buf();
  __builtin_memset(sc, 0, sizeof *sc);
  sc->hdr.group_id = VY_SYSCALL_GROUP_GUI;
  sc->hdr.oper_id = VY_SC_GUI_SLICE;
  sc_gui_slice_t* req = (sc_gui_slice_t*)sc->arg_buff;
  req->buf_off = (uint32_t)(uintptr_t)b->buf;
  req->buf_len = b->len;
  vy_syscall();
  const int32_t r = req->result;
#ifdef VYR_EXTF_SLICE
  /* the nodes repainted from their new slices (the shell draws a node again only when it is dirty) */
  for (uint32_t at = sizeof *h, k = 0; k < b->count && at + sizeof(vy_gui_slice_rec_t) <= b->len; k++) {
    const vy_gui_slice_rec_t* rec = (const vy_gui_slice_rec_t*)(const void*)((const uint8_t*)b->buf + at);
    if (vyr_resolve((vyr_handle_t){ (vyr_id_t)rec->node, rec->generation })) vyr_mark_paint_dirty((vyr_id_t)rec->node);
    at += (uint32_t)sizeof *rec + rec->len;
  }
#endif
  vy_pix_batch_begin(b);
  return r;
}

#endif
