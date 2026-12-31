/* vy_guest_draw.h -- immediate drawing for draw-IR guests (VY_GUI_GUEST_DRAW):
 * a ring of draw ops in guest memory, submitted to the host each frame.
 *
 *   vyd_frame_begin(clip)   start a frame's ops (the clip in force);
 *   vyd_fill / vyd_vgrad / vyd_tri / vyd_circle / vyd_arc / vyd_line / vyd_text
 *                           primitives, culled against the clip (a culled op
 *                           costs nothing on the host);
 *   vyd_frame_end(index)    the FRAME_END op and the submit.
 * A full ring is submitted mid-frame; the next stream restates the clip.
 *
 * The host repaints only what the ops cover (each op adds its own bounds to the
 * damage), so a frame that draws nothing costs nothing, and an app that redraws
 * just the parts that changed pays only for those. Draw a changed part over its
 * own background: the host does not erase anything for you.
 *
 * Text uses the host's font (vyd_font_open; px sizes), with a 5x7 fallback
 * from fills when the host has none. Colours are 0xRRGGBB.
 *
 * One translation unit per guest: the ring and the state are static here.
 */
#ifndef VY_GUEST_DRAW_H
#define VY_GUEST_DRAW_H

#include "guests/include/vy_guest.h"
#include "sys/syscall/os_syscall.h"
#include "kernel/gui/draw_ir/vy_draw_ir.h"

#ifndef VYD_RING_BYTES
#define VYD_RING_BYTES (16u * 1024u)
#endif

static uint8_t  vyd__ring[VYD_RING_BYTES] __attribute__((aligned(4)));
static uint32_t vyd__off;
static int16_t  vyd__cx1, vyd__cy1, vyd__cx2, vyd__cy2;   /* the clip in force, inclusive */
static int32_t  vyd_w, vyd_h;                              /* the viewport */
static int      vyd_ops;                                   /* ops this frame */

static inline void vyd__begin(void) {
  vy_draw_stream_hdr_t* sh = (vy_draw_stream_hdr_t*)vyd__ring;
  sh->magic = VY_DRAW_IR_MAGIC; sh->version = VY_DRAW_IR_VERSION; sh->flags = 0;
  vyd__off = sizeof *sh;
}
static inline void vyd__flush(void) {
  if (!vyd__off) return;
  os_syscall_t* sc = (os_syscall_t*)vy_syscall_buf();
  sc->hdr.group_id = VY_SYSCALL_GROUP_GUI; sc->hdr.oper_id = VY_SC_GUI_SUBMIT;
  sc_gui_submit_t* r = (sc_gui_submit_t*)sc->arg_buff;
  r->ring_off = (uint32_t)(uintptr_t)vyd__ring; r->ring_len = vyd__off; r->ops_decoded = 0;
  vy_syscall();
  vyd__off = 0;
}
static inline void* vyd__raw(uint32_t n) { void* p = vyd__ring + vyd__off; vyd__off += n; return p; }
static inline void vyd__put_clip(void) {
  vy_draw_op_set_clip_t* op = (vy_draw_op_set_clip_t*)vyd__raw(sizeof *op);
  op->hdr.length_words = sizeof(*op) / 4; op->hdr.opcode = VY_DRAW_OP_SET_CLIP; op->hdr.flags = 0;
  op->x1 = vyd__cx1; op->y1 = vyd__cy1; op->x2 = vyd__cx2; op->y2 = vyd__cy2;
}
static inline void* vyd__emit(uint32_t n) {
  if (vyd__off + n + 16u > VYD_RING_BYTES) vyd__flush();
  if (!vyd__off) { vyd__begin(); vyd__put_clip(); }
  if (vyd__off + n > VYD_RING_BYTES) return 0;
  vyd_ops++;
  return vyd__raw(n);
}
static inline int16_t vyd__i16(int v) { return (int16_t)(v > 30000 ? 30000 : v < -30000 ? -30000 : v); }

/* The clip (inclusive corners), clamped to the viewport. */
static inline void vyd_clip(int x1, int y1, int x2, int y2) {
  if (x1 < 0) x1 = 0;
  if (y1 < 0) y1 = 0;
  if (x2 > vyd_w - 1) x2 = vyd_w - 1;
  if (y2 > vyd_h - 1) y2 = vyd_h - 1;
  vyd__cx1 = (int16_t)x1; vyd__cy1 = (int16_t)y1; vyd__cx2 = (int16_t)x2; vyd__cy2 = (int16_t)y2;
  if (!vyd__off) return;   /* no stream open: the first op's stream starts with this clip */
  if (vyd__off + sizeof(vy_draw_op_set_clip_t) + 16u > VYD_RING_BYTES) { vyd__flush(); return; }
  vyd__put_clip();
}
static inline void vyd_clip_all(void) { vyd_clip(0, 0, vyd_w - 1, vyd_h - 1); }
static inline int vyd_culled(int x0, int y0, int x1, int y1) {
  return x1 < vyd__cx1 || x0 > vyd__cx2 || y1 < vyd__cy1 || y0 > vyd__cy2 || vyd__cx2 < vyd__cx1 || vyd__cy2 < vyd__cy1;
}

static inline void vyd_frame_begin(void) { vyd_ops = 0; vyd__off = 0; vyd_clip_all(); }
/* The FRAME_END and the submit; a frame that drew nothing submits nothing. */
static inline void vyd_frame_end(uint32_t index) {
  if (!vyd_ops) return;
  vy_draw_op_frame_end_t* fe = (vy_draw_op_frame_end_t*)vyd__emit(sizeof *fe);
  if (fe) { fe->hdr.length_words = sizeof(*fe) / 4; fe->hdr.opcode = VY_DRAW_OP_FRAME_END; fe->hdr.flags = 0; fe->frame_index = index; }
  vyd__flush();
}

/* A rectangle (radius > 0: rounded), clamped to the clip when square. */
static inline void vyd_fill_r(int x, int y, int w, int h, int radius, uint32_t rgb, uint8_t opa) {
  if (w <= 0 || h <= 0 || opa == 0 || vyd_culled(x, y, x + w - 1, y + h - 1)) return;
  if (!radius) {
    if (x < vyd__cx1) { w -= vyd__cx1 - x; x = vyd__cx1; }
    if (y < vyd__cy1) { h -= vyd__cy1 - y; y = vyd__cy1; }
    if (x + w - 1 > vyd__cx2) w = vyd__cx2 - x + 1;
    if (y + h - 1 > vyd__cy2) h = vyd__cy2 - y + 1;
  }
  vy_draw_op_fill_t* op = (vy_draw_op_fill_t*)vyd__emit(sizeof *op);
  if (!op) return;
  op->hdr.length_words = sizeof(*op) / 4; op->hdr.opcode = VY_DRAW_OP_FILL; op->hdr.flags = 0;
  op->x = vyd__i16(x); op->y = vyd__i16(y); op->w = vyd__i16(w); op->h = vyd__i16(h);
  op->radius = (int16_t)radius; op->opa = opa; op->grad_dir = 0;
  op->color = 0xFF000000u | rgb; op->color_stop1 = 0;
}
static inline void vyd_fill(int x, int y, int w, int h, uint32_t rgb, uint8_t opa) { vyd_fill_r(x, y, w, h, 0, rgb, opa); }
/* A gradient, top to bottom (dir 2) or left to right (dir 1). */
static inline void vyd_grad(int x, int y, int w, int h, uint32_t c0, uint32_t c1, uint8_t dir) {
  if (w <= 0 || h <= 0 || vyd_culled(x, y, x + w - 1, y + h - 1)) return;
  if (c0 == c1) { vyd_fill(x, y, w, h, c0, 255); return; }
  vy_draw_op_fill_t* op = (vy_draw_op_fill_t*)vyd__emit(sizeof *op);
  if (!op) return;
  op->hdr.length_words = sizeof(*op) / 4; op->hdr.opcode = VY_DRAW_OP_FILL; op->hdr.flags = 0;
  op->x = vyd__i16(x); op->y = vyd__i16(y); op->w = vyd__i16(w); op->h = vyd__i16(h);
  op->radius = 0; op->opa = 255; op->grad_dir = dir;
  op->color = 0xFF000000u | c0; op->color_stop1 = 0xFF000000u | c1;
}
static inline void vyd_vgrad(int x, int y, int w, int h, uint32_t c0, uint32_t c1) { vyd_grad(x, y, w, h, c0, c1, 2); }
static inline void vyd_tri(int x0, int y0, int x1, int y1, int x2, int y2, uint32_t rgb, uint8_t opa) {
  if (opa == 0) return;
  int mnx = x0 < x1 ? (x0 < x2 ? x0 : x2) : (x1 < x2 ? x1 : x2);
  int mxx = x0 > x1 ? (x0 > x2 ? x0 : x2) : (x1 > x2 ? x1 : x2);
  int mny = y0 < y1 ? (y0 < y2 ? y0 : y2) : (y1 < y2 ? y1 : y2);
  int mxy = y0 > y1 ? (y0 > y2 ? y0 : y2) : (y1 > y2 ? y1 : y2);
  if (vyd_culled(mnx, mny, mxx, mxy)) return;
  if ((x1 - x0) * (y2 - y0) - (x2 - x0) * (y1 - y0) == 0) return;   /* no area */
  vy_draw_op_triangle_t* op = (vy_draw_op_triangle_t*)vyd__emit(sizeof *op);
  if (!op) return;
  op->hdr.length_words = sizeof(*op) / 4; op->hdr.opcode = VY_DRAW_OP_TRIANGLE; op->hdr.flags = 0;
  op->x0 = vyd__i16(x0); op->y0 = vyd__i16(y0); op->x1 = vyd__i16(x1); op->y1 = vyd__i16(y1);
  op->x2 = vyd__i16(x2); op->y2 = vyd__i16(y2);
  op->opa = opa; op->grad_dir = 0; op->_pad[0] = op->_pad[1] = 0;
  op->color = ((uint32_t)opa << 24) | rgb; op->color_stop1 = 0;   /* the replay blends by the colour's alpha */
}
/* A convex quad as two triangles (corners in order). */
static inline void vyd_quad(int x0, int y0, int x1, int y1, int x2, int y2, int x3, int y3, uint32_t rgb, uint8_t opa) {
  vyd_tri(x0, y0, x1, y1, x2, y2, rgb, opa);
  vyd_tri(x0, y0, x2, y2, x3, y3, rgb, opa);
}
static inline void vyd_circle(int cx, int cy, int r, uint32_t rgb, uint8_t alpha) {
  if (r <= 0 || alpha == 0 || vyd_culled(cx - r, cy - r, cx + r, cy + r)) return;
  vy_draw_op_circle_t* op = (vy_draw_op_circle_t*)vyd__emit(sizeof *op);
  if (!op) return;
  op->hdr.length_words = sizeof(*op) / 4; op->hdr.opcode = VY_DRAW_OP_CIRCLE; op->hdr.flags = 0;
  op->cx = vyd__i16(cx); op->cy = vyd__i16(cy); op->radius = vyd__i16(r); op->border_thickness = 0;
  op->fill_color = ((uint32_t)alpha << 24) | rgb; op->border_color = 0;
}
/* An arc of thickness th inside radius r, degrees clockwise from 3 o'clock. */
static inline void vyd_arc(int cx, int cy, int r, int th, int start_deg, int end_deg, uint32_t rgb, uint8_t opa) {
  if (r <= 0 || opa == 0 || vyd_culled(cx - r, cy - r, cx + r, cy + r)) return;
  vy_draw_op_arc_t* op = (vy_draw_op_arc_t*)vyd__emit(sizeof *op);
  if (!op) return;
  op->hdr.length_words = sizeof(*op) / 4; op->hdr.opcode = VY_DRAW_OP_ARC; op->hdr.flags = 0;
  op->cx = vyd__i16(cx); op->cy = vyd__i16(cy); op->r1 = vyd__i16(r); op->r2 = vyd__i16(r - th);
  op->start_deg = (int16_t)start_deg; op->end_deg = (int16_t)end_deg; op->width = (int16_t)th; op->opa = opa; op->_pad = 0;
  op->color = ((uint32_t)opa << 24) | rgb;
}
/* Pixels from guest memory (w x h, rows `stride` bytes apart, cf
 * VY_DRAW_IMG_CF_*) with their top-left at (x, y): 1:1, or scaled by scale_q8
 * (256 = 1.0) about that corner. Clipped by the clip in force. */
static inline void vyd_blit(int x, int y, const void* px, int w, int h, int stride, uint8_t cf, int scale_q8) {
  if (!px || w <= 0 || h <= 0 || scale_q8 <= 0) return;
  const int dw = scale_q8 == 256 ? w : (w * scale_q8 + 255) >> 8, dh = scale_q8 == 256 ? h : (h * scale_q8 + 255) >> 8;
  if (vyd_culled(x, y, x + dw - 1, y + dh - 1)) return;
  vy_draw_op_blit_img_t* op = (vy_draw_op_blit_img_t*)vyd__emit(sizeof *op);
  if (!op) return;
  op->hdr.length_words = sizeof(*op) / 4; op->hdr.opcode = VY_DRAW_OP_BLIT_IMG; op->hdr.flags = 0;
  op->x = vyd__i16(x); op->y = vyd__i16(y); op->w = (int16_t)w; op->h = (int16_t)h;
  op->src_off = (uint32_t)(uintptr_t)px;
  op->src_w = (uint16_t)w; op->src_h = (uint16_t)h; op->src_stride = (uint16_t)stride;
  op->src_cf = cf; op->opa = 255; op->blend_mode = 0;
  op->flags = scale_q8 == 256 ? 0 : VY_DRAW_BLIT_FLAG_AFFINE;
  op->rotation = 0;
  op->scale_x = op->scale_y = (int16_t)(scale_q8 > 30000 ? 30000 : scale_q8);
  op->pivot_x = op->pivot_y = 0;
  op->recolor = 0;
}
static inline void vyd_line(int x0, int y0, int x1, int y1, int width, uint32_t rgb, uint8_t opa) {
  const int hw = width / 2 + 1;
  if (opa == 0 || vyd_culled((x0 < x1 ? x0 : x1) - hw, (y0 < y1 ? y0 : y1) - hw, (x0 > x1 ? x0 : x1) + hw, (y0 > y1 ? y0 : y1) + hw)) return;
  vy_draw_op_line_t* op = (vy_draw_op_line_t*)vyd__emit(sizeof *op);
  if (!op) return;
  op->hdr.length_words = sizeof(*op) / 4; op->hdr.opcode = VY_DRAW_OP_LINE; op->hdr.flags = 0;
  op->x0 = vyd__i16(x0); op->y0 = vyd__i16(y0); op->x1 = vyd__i16(x1); op->y1 = vyd__i16(y1);
  op->width = (int16_t)width; op->opa = opa; op->_pad = 0;
  op->color = ((uint32_t)opa << 24) | rgb;
}

/* ── text ─────────────────────────────────────────────────────────────────── */
typedef struct { int ok; uint16_t isz; int16_t lh, bl; int px; } vyd_font_t;

static inline void vyd_font_open(vyd_font_t* f, int px) {
  os_syscall_t* sc = (os_syscall_t*)vy_syscall_buf();
  sc->hdr.group_id = VY_SYSCALL_GROUP_GUI; sc->hdr.oper_id = VY_SC_GUI_FONT_OPEN;
  sc_gui_font_open_t* r = (sc_gui_font_open_t*)sc->arg_buff;
  r->name_off = 0; r->name_len = 0; r->size_px = (uint16_t)px; r->ok = 0; r->internal_size_px = 0;
  vy_syscall();
  f->px = px;
  f->ok = r->ok == 1 && r->internal_size_px > 0;
  f->isz = r->internal_size_px; f->lh = r->line_height; f->bl = r->base_line;
}

/* 5x7 cells, rows top->bottom, bit4 = the left cell: A-Z 0-9 space . - : / % */
static const uint8_t vyd__font5[42][7] = {
  {0x0E,0x11,0x11,0x1F,0x11,0x11,0x11}, {0x1E,0x11,0x11,0x1E,0x11,0x11,0x1E},
  {0x0E,0x11,0x10,0x10,0x10,0x11,0x0E}, {0x1E,0x11,0x11,0x11,0x11,0x11,0x1E},
  {0x1F,0x10,0x10,0x1E,0x10,0x10,0x1F}, {0x1F,0x10,0x10,0x1E,0x10,0x10,0x10},
  {0x0E,0x11,0x10,0x17,0x11,0x11,0x0F}, {0x11,0x11,0x11,0x1F,0x11,0x11,0x11},
  {0x0E,0x04,0x04,0x04,0x04,0x04,0x0E}, {0x07,0x02,0x02,0x02,0x02,0x12,0x0C},
  {0x11,0x12,0x14,0x18,0x14,0x12,0x11}, {0x10,0x10,0x10,0x10,0x10,0x10,0x1F},
  {0x11,0x1B,0x15,0x15,0x11,0x11,0x11}, {0x11,0x19,0x15,0x13,0x11,0x11,0x11},
  {0x0E,0x11,0x11,0x11,0x11,0x11,0x0E}, {0x1E,0x11,0x11,0x1E,0x10,0x10,0x10},
  {0x0E,0x11,0x11,0x11,0x15,0x12,0x0D}, {0x1E,0x11,0x11,0x1E,0x14,0x12,0x11},
  {0x0F,0x10,0x10,0x0E,0x01,0x01,0x1E}, {0x1F,0x04,0x04,0x04,0x04,0x04,0x04},
  {0x11,0x11,0x11,0x11,0x11,0x11,0x0E}, {0x11,0x11,0x11,0x11,0x11,0x0A,0x04},
  {0x11,0x11,0x11,0x15,0x15,0x1B,0x11}, {0x11,0x11,0x0A,0x04,0x0A,0x11,0x11},
  {0x11,0x11,0x0A,0x04,0x04,0x04,0x04}, {0x1F,0x01,0x02,0x04,0x08,0x10,0x1F},
  {0x0E,0x11,0x13,0x15,0x19,0x11,0x0E}, {0x04,0x0C,0x04,0x04,0x04,0x04,0x0E},
  {0x0E,0x11,0x01,0x02,0x04,0x08,0x1F}, {0x1E,0x01,0x01,0x0E,0x01,0x01,0x1E},
  {0x02,0x06,0x0A,0x12,0x1F,0x02,0x02}, {0x1F,0x10,0x1E,0x01,0x01,0x11,0x0E},
  {0x06,0x08,0x10,0x1E,0x11,0x11,0x0E}, {0x1F,0x01,0x02,0x04,0x08,0x08,0x08},
  {0x0E,0x11,0x11,0x0E,0x11,0x11,0x0E}, {0x0E,0x11,0x11,0x0F,0x01,0x02,0x0C},
  {0x00,0x00,0x00,0x00,0x00,0x00,0x00}, {0x00,0x00,0x00,0x00,0x00,0x0C,0x0C},
  {0x00,0x00,0x00,0x1F,0x00,0x00,0x00}, {0x00,0x0C,0x0C,0x00,0x0C,0x0C,0x00},
  {0x01,0x01,0x02,0x04,0x08,0x10,0x10}, {0x19,0x19,0x02,0x04,0x08,0x13,0x13},
};
static inline int vyd__glyph5(char c) {
  if (c >= 'A' && c <= 'Z') return c - 'A';
  if (c >= 'a' && c <= 'z') return c - 'a';
  if (c >= '0' && c <= '9') return 26 + (c - '0');
  switch (c) { case '.': return 37; case '-': return 38; case ':': return 39; case '/': return 40; case '%': return 41; }
  return 36;
}
static inline int vyd_strlen(const char* s) { int n = 0; while (s && s[n]) n++; return n; }
static inline void vyd__text5(int x1, int y1, int x2, uint8_t align, int cell, const char* s, int n, uint32_t rgb) {
  const int w = (n * 6 - 1) * cell;
  int x = align == 1 ? (x1 + x2 + 1 - w) / 2 : align == 2 ? x2 + 1 - w : x1;
  for (int k = 0; k < n; k++, x += 6 * cell) {
    const uint8_t* g = vyd__font5[vyd__glyph5(s[k])];
    for (int r = 0; r < 7; r++) {
      int b = 0;
      while (b < 5) {
        if (!(g[r] & (0x10 >> b))) { b++; continue; }
        int e = b; while (e < 5 && (g[r] & (0x10 >> e))) e++;
        vyd_fill(x + b * cell, y1 + r * cell, (e - b) * cell, cell, rgb, 255);
        b = e;
      }
    }
  }
}
/* n bytes of UTF-8 in the box (x1,y1)-(x2,y2): align 0 left, 1 centre, 2
 * right; vertically centred. Clipped to the box: text too long for it wraps,
 * and a second line must not land outside what the caller erases. */
static inline void vyd_text_n(int x1, int y1, int x2, int y2, const vyd_font_t* f, const char* s, int n,
                              uint32_t rgb, uint8_t align) {
  if (n <= 0 || vyd_culled(x1, y1, x2, y2)) return;
  if (!f->ok) {
    const int cell = f->px >= 20 ? 3 : f->px >= 14 ? 2 : 1;
    vyd__text5(x1, y1 + (y2 - y1 + 1 - 7 * cell) / 2, x2, align, cell, s, n, rgb);
    return;
  }
  const int lh = f->lh > 0 ? f->lh : f->px;
  const int pad = (y2 - y1 + 1 - lh) / 2;
  const int16_t ox1 = vyd__cx1, oy1 = vyd__cy1, ox2 = vyd__cx2, oy2 = vyd__cy2;
  const int bx1 = x1 > ox1 ? x1 : ox1, by1 = y1 > oy1 ? y1 : oy1, bx2 = x2 < ox2 ? x2 : ox2, by2 = y2 < oy2 ? y2 : oy2;
  const int narrow = bx1 != ox1 || by1 != oy1 || bx2 != ox2 || by2 != oy2;
  if (narrow) vyd_clip(bx1, by1, bx2, by2);
  const uint32_t bytes = ((uint32_t)sizeof(vy_draw_op_text_box_t) + (uint32_t)n + 3u) & ~3u;
  vy_draw_op_text_box_t* op = (vy_draw_op_text_box_t*)vyd__emit(bytes);
  if (!op) { if (narrow) vyd_clip(ox1, oy1, ox2, oy2); return; }
  op->hdr.length_words = (uint16_t)(bytes / 4u); op->hdr.opcode = VY_DRAW_OP_TEXT_BOX; op->hdr.flags = 0;
  op->x1 = (int16_t)x1; op->y1 = (int16_t)(y1 + (pad > 0 ? pad : 0)); op->x2 = (int16_t)x2; op->y2 = (int16_t)y2;
  op->ofs_x = 0; op->ofs_y = 0; op->letter_space = 0; op->line_space = 0;
  op->line_height = f->lh; op->base_line = f->bl; op->size_px = f->isz;
  op->text_bytes = (uint16_t)n; op->text_len = 0; op->align = align; op->flags = 0; op->opa = 255;
  op->_pad[0] = op->_pad[1] = op->_pad[2] = 0;
  op->color = 0xFF000000u | rgb;
  uint8_t* t = (uint8_t*)op + sizeof(*op);
  for (int i = 0; i < n; i++) t[i] = (uint8_t)s[i];
  for (uint32_t i = (uint32_t)n; i < bytes - (uint32_t)sizeof(*op); i++) t[i] = 0;
  if (narrow) vyd_clip(ox1, oy1, ox2, oy2);
}
static inline void vyd_text(int x1, int y1, int x2, int y2, const vyd_font_t* f, const char* s, uint32_t rgb, uint8_t align) {
  vyd_text_n(x1, y1, x2, y2, f, s, vyd_strlen(s), rgb, align);
}
/* One line, left aligned, never wrapped, shifted left by `scroll` px and
 * clipped to the box: a marquee. (The host's no-wrap layout measures against
 * an unbounded width, so only left alignment means anything here.) */
static inline void vyd_text_scroll(int x1, int y1, int x2, int y2, const vyd_font_t* f, const char* s,
                                   uint32_t rgb, int scroll) {
  const int n = vyd_strlen(s);
  if (n <= 0 || vyd_culled(x1, y1, x2, y2)) return;
  if (!f->ok) { vyd_text_n(x1, y1, x2, y2, f, s, n, rgb, 0); return; }
  const int lh = f->lh > 0 ? f->lh : f->px;
  const int pad = (y2 - y1 + 1 - lh) / 2;
  const int16_t ox1 = vyd__cx1, oy1 = vyd__cy1, ox2 = vyd__cx2, oy2 = vyd__cy2;
  const int bx1 = x1 > ox1 ? x1 : ox1, by1 = y1 > oy1 ? y1 : oy1, bx2 = x2 < ox2 ? x2 : ox2, by2 = y2 < oy2 ? y2 : oy2;
  vyd_clip(bx1, by1, bx2, by2);
  const uint32_t bytes = ((uint32_t)sizeof(vy_draw_op_text_box_t) + (uint32_t)n + 3u) & ~3u;
  vy_draw_op_text_box_t* op = (vy_draw_op_text_box_t*)vyd__emit(bytes);
  if (op) {
    op->hdr.length_words = (uint16_t)(bytes / 4u); op->hdr.opcode = VY_DRAW_OP_TEXT_BOX; op->hdr.flags = 0;
    op->x1 = (int16_t)x1; op->y1 = (int16_t)(y1 + (pad > 0 ? pad : 0)); op->x2 = (int16_t)x2; op->y2 = (int16_t)y2;
    op->ofs_x = (int16_t)-scroll; op->ofs_y = 0; op->letter_space = 0; op->line_space = 0;
    op->line_height = f->lh; op->base_line = f->bl; op->size_px = f->isz;
    op->text_bytes = (uint16_t)n; op->text_len = 0; op->align = 0; op->flags = 0x01u /* EXPAND */; op->opa = 255;
    op->_pad[0] = op->_pad[1] = op->_pad[2] = 0;
    op->color = 0xFF000000u | rgb;
    uint8_t* t = (uint8_t*)op + sizeof(*op);
    for (int i = 0; i < n; i++) t[i] = (uint8_t)s[i];
    for (uint32_t i = (uint32_t)n; i < bytes - (uint32_t)sizeof(*op); i++) t[i] = 0;
  }
  vyd_clip(ox1, oy1, ox2, oy2);
}

/* ── small math (no libm) ─────────────────────────────────────────────────── */
static const int16_t vyd__qsin[65] = {
      0,   402,   804,  1205,  1606,  2006,  2404,  2801,  3196,  3590,  3981,  4370,  4756,  5139,  5520,  5897,
   6270,  6639,  7005,  7366,  7723,  8076,  8423,  8765,  9102,  9434,  9760, 10080, 10394, 10702, 11003, 11297,
  11585, 11866, 12140, 12406, 12665, 12916, 13160, 13395, 13623, 13842, 14053, 14256, 14449, 14635, 14811, 14978,
  15137, 15286, 15426, 15557, 15679, 15791, 15893, 15986, 16069, 16143, 16207, 16261, 16305, 16340, 16364, 16379,
  16384
};
/* sine of a 16-bit angle (65536 = a turn), in Q14 */
static inline int vyd_sin16(uint16_t a) {
  const int q = (a >> 14) & 3, i = (a >> 8) & 63, f = a & 255;
  int lo, hi;
  if (q & 1) { lo = vyd__qsin[64 - i]; hi = vyd__qsin[63 - i]; }
  else       { lo = vyd__qsin[i];      hi = vyd__qsin[i + 1]; }
  const int v = lo + (((hi - lo) * f) >> 8);
  return (q & 2) ? -v : v;
}
static inline float vyd_frac(float x) { int i = (int)x; if ((float)i > x) i--; return x - (float)i; }
/* sine and cosine of an angle in turns (1.0 = 360 degrees) */
static inline float vyd_sinT(float t) { return (float)vyd_sin16((uint16_t)(int32_t)(vyd_frac(t) * 65536.0f)) * (1.0f / 16384.0f); }
static inline float vyd_cosT(float t) { return vyd_sinT(t + 0.25f); }
static inline float vyd_clampf(float v, float lo, float hi) { return v < lo ? lo : v > hi ? hi : v; }
static inline float vyd_sat(float v) { return vyd_clampf(v, 0.0f, 1.0f); }
static inline float vyd_smooth(float v) { v = vyd_sat(v); return v * v * (3.0f - 2.0f * v); }
static inline uint32_t vyd_hash(uint32_t x) {
  x ^= x >> 16; x *= 0x7FEB352Du; x ^= x >> 15; x *= 0x846CA68Bu; x ^= x >> 16;
  return x;
}
static inline float vyd_h01(uint32_t x) { return (float)(vyd_hash(x) >> 8) * (1.0f / 16777216.0f); }
static inline uint32_t vyd_mix(uint32_t a, uint32_t b, float t) {
  int q = (int)(vyd_sat(t) * 256.0f); if (q > 256) q = 256;
  const int ar = (int)(a >> 16 & 255), ag = (int)(a >> 8 & 255), ab = (int)(a & 255);
  const int br = (int)(b >> 16 & 255), bg = (int)(b >> 8 & 255), bb = (int)(b & 255);
  return (uint32_t)((ar + (((br - ar) * q) >> 8)) << 16 | (ag + (((bg - ag) * q) >> 8)) << 8 | (ab + (((bb - ab) * q) >> 8)));
}
static inline uint32_t vyd_scale(uint32_t c, float s) {
  if (s < 0) s = 0;
  int r = (int)((float)(c >> 16 & 255) * s), g = (int)((float)(c >> 8 & 255) * s), b = (int)((float)(c & 255) * s);
  if (r > 255) r = 255;
  if (g > 255) g = 255;
  if (b > 255) b = 255;
  return (uint32_t)(r << 16 | g << 8 | b);
}

/* ── number formatting ────────────────────────────────────────────────────── */
static inline int vyd_put_int(char* o, int n, int32_t v) {
  char t[12]; int k = 0;
  uint32_t u = v < 0 ? (uint32_t)(-v) : (uint32_t)v;
  do { t[k++] = (char)('0' + u % 10u); u /= 10u; } while (u && k < 11);
  if (v < 0) o[n++] = '-';
  while (k) o[n++] = t[--k];
  o[n] = 0;
  return n;
}
/* v with `dec` decimals (0..3), rounded */
static inline int vyd_put_fix(char* o, int n, float v, int dec) {
  int scale = 1;
  for (int i = 0; i < dec; i++) scale *= 10;
  int neg = v < 0;
  if (neg) v = -v;
  const int32_t q = (int32_t)(v * (float)scale + 0.5f);
  if (neg && q) o[n++] = '-';
  n = vyd_put_int(o, n, q / scale);
  if (dec) {
    o[n++] = '.';
    int32_t f = q % scale;
    for (int d = scale / 10; d >= 1; d /= 10) { o[n++] = (char)('0' + (f / d) % 10); }
  }
  o[n] = 0;
  return n;
}
static inline int vyd_put_str(char* o, int n, const char* s) { while (s && *s) o[n++] = *s++; o[n] = 0; return n; }

/* ── the app's side of the shell ── */
static inline int vyd_clamp(int v, int lo, int hi) { return v < lo ? lo : v > hi ? hi : v; }
/* In guest_entry, once: the app draws by hand. vyd_w and vyd_h hold the size of its part of the display from here on. */
static inline void vyd_register(void) {
  os_syscall_t* sc = (os_syscall_t*)vy_syscall_buf();
  sc->hdr.group_id = VY_SYSCALL_GROUP_GUI; sc->hdr.oper_id = VY_SC_GUI_REGISTER_CTX;
  sc_gui_register_ctx_t* q = (sc_gui_register_ctx_t*)sc->arg_buff;
  q->ctx_off = 0; q->guest_kind = VY_GUI_GUEST_DRAW; q->req_flags = 0; q->result = 0;
  vy_syscall();
  vyd_w = q->viewport_w; vyd_h = q->viewport_h;
}
/* In event_handler: 1 and *t filled when the event is the app's turn to draw (t->screen_w, t->screen_h: how large it is
 * now; t->full_redraw: something was over it, all of it is to be drawn). *t is a copy: any call reuses the buffer. */
static inline int vyd_event(ev_gui_frame_tick_t* t) {
  const os_syscall_t* sc = (const os_syscall_t*)vy_syscall_buf();
  if (sc->hdr.group_id != VY_SYSCALL_GROUP_GUI || sc->hdr.oper_id != VY_EV_GUI_FRAME_TICK) return 0;
  *t = *(const ev_gui_frame_tick_t*)sc->arg_buff;
  return t->screen_w > 0 && t->screen_h > 0;
}

#endif /* VY_GUEST_DRAW_H */
