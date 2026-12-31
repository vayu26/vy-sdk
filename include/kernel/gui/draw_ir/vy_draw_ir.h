/* vy_draw_ir.h — engine-neutral guest -> host draw-command IR ("Tier 1").
 *
 * The standard raster vocabulary any guest GUI engine emits; the host replays
 * it agnostic of the producer. Single source of truth shared by:
 *   - a producer/adapter that lowers its engine's draw ops -> this IR
 *     (today: the LVGL guest's vyl_draw_unit, from lv_draw_task_t)
 *   - host's vy_draw_replay (decodes ops -> gui_draw_*)
 *
 * Versioned: every flush buffer opens with a vy_draw_stream_hdr_t (magic +
 * version) so producer and host negotiate the wire format.
 *
 * Stream framing follows the same shape as clay_lite v3
 * (kernel/gui/clay_lite/clv3_renderer.h): a 4-byte header per op carries the
 * total payload length as a count of 4-byte words. Decoders advance by
 * `hdr.length_words * 4`. A 0-words header is the end-of-stream sentinel.
 *
 * ABI: guest is wasm32, host is host64. Use fixed-width integer types only.
 * No pointers cross the boundary — fonts and images are resolved by id, both
 * sides agree on the same id table populated at app startup via
 * VY_SC_GUI_FONT_OPEN / VY_SC_GUI_IMAGE_OPEN.
 */
#pragma once

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
  VY_DRAW_OP_INVALID    = 0,
  VY_DRAW_OP_FILL       = 1,   /* rect + radius + color + opa + grad */
  VY_DRAW_OP_BORDER     = 2,   /* rect + side mask + width + radius + color */
  VY_DRAW_OP_BOX_SHADOW = 3,   /* rect + radius + width + spread + offset */
  VY_DRAW_OP_ARC        = 4,   /* center + r1/r2 + start/end + color */
  VY_DRAW_OP_LINE       = 5,   /* p0/p1 + width + color */
  VY_DRAW_OP_TRIANGLE   = 6,   /* p0/p1/p2 + color */
  VY_DRAW_OP_GLYPH      = 7,   /* dst_x/y + font_id + codepoint + color */
  VY_DRAW_OP_TEXT_RUN   = 8,   /* base + font_id + color + count + glyphs[] */
  VY_DRAW_OP_BLIT_IMG   = 9,   /* dst rect + image_id + affine + recolor */
  VY_DRAW_OP_SET_CLIP   = 10,  /* per-task rect clip */
  VY_DRAW_OP_PUSH_CLIP  = 11,  /* push current clip onto stack */
  VY_DRAW_OP_POP_CLIP   = 12,  /* restore clip from stack */
  VY_DRAW_OP_CIRCLE     = 13,  /* center + radius + fill + ring (square AA shape) */
  VY_DRAW_OP_FRAME_END  = 14,  /* sentinel: release dirty rects to flush */
  VY_DRAW_OP_TRIANGLE_GOURAUD = 15, /* p0/p1/p2 + per-vertex color (smooth shade) */
  VY_DRAW_OP_TRIANGLE_TEX     = 16, /* p0/p1/p2 + per-vertex uv + texture ref + per-vertex shade */
  VY_DRAW_OP_DEPTH_CLEAR      = 17, /* clear (lazily allocating) the surface depth buffer;
                                     * emit once per 3D frame before z-tested TRIANGLE_TEX ops */
  VY_DRAW_OP_LAYER_BEGIN      = 18, /* following ops draw into an offscreen layer over the area */
  VY_DRAW_OP_LAYER_END        = 19, /* composite the innermost layer: opacity + blend mode */
  VY_DRAW_OP_TEXT_BOX         = 20, /* a label's text + its box; the host breaks lines + places glyphs */
  VY_DRAW_OP_BLIT_VIEW        = 21, /* a host-held picture at exact device pixels: area + 16.16 source point + step (VY_DRAW_VIEW) */
} vy_draw_op_t;

#ifndef VY_DRAW_VIEW
#define VY_DRAW_VIEW 0   /* OP_BLIT_VIEW replayed (the root CMakeLists.txt: on for posix) */
#endif
#ifndef VY_DRAW_BLIT_DEVPX
#define VY_DRAW_BLIT_DEVPX 0   /* BLIT_IMG's VY_DRAW_BLIT_FLAG_DEVICE_PX taken (CMake VY_DRAW_BLIT_DEVPX) */
#endif

/* Per-op header. Total payload bytes (incl. this header) = length_words * 4. */
typedef struct {
  uint16_t length_words;   /* 0 = end-of-stream sentinel; clamp >= 1 for real ops */
  uint8_t  opcode;         /* vy_draw_op_t */
  uint8_t  flags;          /* op-specific bits */
} vy_draw_op_hdr_t;

/* Color packed BGRA (matches gui_color_t union layout: b, g, r, a). */
typedef uint32_t vy_draw_color_t;

/* Stream preamble — one per flush buffer, ahead of the first op. Versions the
 * wire format (an SDK guest and the host negotiate on it) and lets the host
 * reject a foreign/garbage stream. The host checks the magic; a buffer WITHOUT
 * the magic is treated as a legacy raw-op stream from offset 0 (back-compat
 * during the incremental migration — an un-rebuilt guest or a hand-built test
 * stream still replays). A real op's first word can never collide with the
 * magic (its length_words would be absurdly large). */
#define VY_DRAW_IR_MAGIC   0x52494456u   /* 'VDIR' little-endian */
#define VY_DRAW_IR_VERSION 1u
typedef struct {
  uint32_t magic;     /* VY_DRAW_IR_MAGIC */
  uint16_t version;   /* VY_DRAW_IR_VERSION */
  uint16_t flags;     /* reserved, 0 */
} vy_draw_stream_hdr_t;          /* 8 bytes = 2 words */

/* ── Op bodies ────────────────────────────────────────────────────────────
 *
 * Each body struct includes the header as its first member so the decoder
 * can cast `&stream[off]` to the body type. All sizes must be multiples of
 * 4 bytes (pad with explicit fields).
 */

typedef struct {
  vy_draw_op_hdr_t hdr;
  int16_t  x, y, w, h;       /* dst rect */
  int16_t  radius;
  uint8_t  opa;
  uint8_t  grad_dir;         /* 0=NONE, 1=HOR, 2=VER */
  vy_draw_color_t color;            /* solid OR first gradient stop */
  vy_draw_color_t color_stop1;      /* second gradient stop; valid when grad_dir != 0 */
} vy_draw_op_fill_t;            /* 24 bytes = 6 words */

/* Border side bits — neutral spec, defined here (not borrowed from any engine).
 * A producer ORs these into vy_draw_op_border_t.side_mask; ALL = a full box. */
#define VY_DRAW_SIDE_BOTTOM 0x01u
#define VY_DRAW_SIDE_TOP    0x02u
#define VY_DRAW_SIDE_LEFT   0x04u
#define VY_DRAW_SIDE_RIGHT  0x08u
#define VY_DRAW_SIDE_ALL    0x0Fu

typedef struct {
  vy_draw_op_hdr_t hdr;
  int16_t  x, y, w, h;
  int16_t  radius;
  int16_t  width;
  uint8_t  side_mask;        /* VY_DRAW_SIDE_* bitmask (VY_DRAW_SIDE_ALL = full box) */
  uint8_t  opa;
  uint16_t _pad;
  vy_draw_color_t color;
} vy_draw_op_border_t;          /* 24 bytes = 6 words */

/* Circle — a square AA shape. fill_color alpha 0 ⇒ ring only; border_thickness 0
 * ⇒ fill only. Producers emit this in place of a FILL/BORDER whose radius ≥
 * half-extent on a square box, so the host uses the dedicated circle rasterizer
 * (clean ring + AA) instead of the rounded-rect path. */
typedef struct {
  vy_draw_op_hdr_t hdr;
  int16_t  cx, cy;           /* center */
  int16_t  radius;
  uint16_t border_thickness; /* 0 = no ring */
  vy_draw_color_t fill_color;   /* alpha 0 = no fill */
  vy_draw_color_t border_color;
} vy_draw_op_circle_t;          /* 20 bytes = 5 words */

typedef struct {
  vy_draw_op_hdr_t hdr;
  int16_t  cx, cy;
  int16_t  r1, r2;           /* r1 = outer, r2 = inner (for stroke arcs) */
  int16_t  start_deg, end_deg;
  int16_t  width;
  uint8_t  opa;
  uint8_t  _pad;
  vy_draw_color_t color;
} vy_draw_op_arc_t;             /* 24 bytes = 6 words */

typedef struct {
  vy_draw_op_hdr_t hdr;
  int16_t  x0, y0, x1, y1;
  int16_t  width;
  uint8_t  opa;
  uint8_t  _pad;
  vy_draw_color_t color;
} vy_draw_op_line_t;             /* 20 bytes = 5 words */

typedef struct {
  vy_draw_op_hdr_t hdr;
  int16_t  x0, y0, x1, y1, x2, y2;   /* three points */
  uint8_t  opa;
  uint8_t  grad_dir;       /* 0=NONE, 1=HOR, 2=VER */
  uint8_t  _pad[2];
  vy_draw_color_t color;        /* primary / first gradient stop */
  vy_draw_color_t color_stop1;  /* second gradient stop; valid when grad_dir != 0 */
} vy_draw_op_triangle_t;         /* 28 bytes = 7 words */

/* Gouraud triangle: one color per vertex, barycentric-interpolated across the
 * face by the host. The cheap way to get smooth (per-vertex) shading on 3D
 * meshes without a z-buffer — producers compute per-vertex lit colors guest
 * side and emit this; c0/c1/c2 bind to (x0,y0)/(x1,y1)/(x2,y2). c0==c1==c2
 * degenerates to a flat fill, so a producer can route all its triangles here. */
typedef struct {
  vy_draw_op_hdr_t hdr;
  int16_t  x0, y0, x1, y1, x2, y2;   /* three points */
  uint8_t  opa;                      /* global opacity, modulates vertex alpha */
  uint8_t  _pad[3];
  vy_draw_color_t c0, c1, c2;        /* per-vertex colors */
} vy_draw_op_triangle_gouraud_t;     /* 32 bytes = 8 words */

/* flags bits for vy_draw_op_triangle_tex_t.flags */
#define VY_DRAW_TRITEX_FLAG_SRC_ASSET 0x01u /* tex_src is a v7 blob ASSET ID (+tex_off); else guest offset */
#define VY_DRAW_TRITEX_FLAG_PAL_ASSET 0x02u /* pal_src is a v7 blob ASSET ID; else guest offset */
#define VY_DRAW_TRITEX_FLAG_TEX_ALPHA 0x04u /* honour source alpha (ARGB8888/PAL8); else fully opaque */
#define VY_DRAW_TRITEX_FLAG_PERSP     0x08u /* perspective-correct: iz0/1/2 live (per-vertex 1/z, Q16);
                                             * host interpolates u/z,v/z,1/z + divides per pixel */
#define VY_DRAW_TRITEX_FLAG_ZTEST     0x10u /* per-pixel depth test vs the surface depth buffer
                                             * (see VY_DRAW_OP_DEPTH_CLEAR); needs PERSP + opaque.
                                             * Exact ordering without a painter's sort. */

/* Textured triangle. (u,v) texel coords at each vertex are AFFINE-interpolated
 * across the face (no perspective correction — the period-authentic PSX/TR look)
 * and NEAREST-sampled by the host; an optional per-vertex `shade` (0..255, 255 =
 * unmodulated) is interpolated and modulates the sampled RGB for lit surfaces.
 *
 * TEXTURE SOURCE (never copied into guest memory — the host samples it directly):
 *   base = (SRC_ASSET ? asset_ptr(tex_src) : guest_ptr(tex_src)) + tex_off
 *   so one big atlas asset holds many textures, each addressed by tex_off + UVs.
 * PAL8 (src_cf == VY_DRAW_IMG_CF_PAL8) additionally needs `pal_src`: a 256-entry
 * ARGB8888/BGRA (== gui_color_t) palette, resolved like the texture (PAL_ASSET
 * flag). The host bounds-validates the texture extent (tex_off + stride*src_h)
 * and the palette (256*4) against the asset/guest mapping; UVs are clamped, and
 * PAL8 indices are always in-range for a 256-entry palette. */
typedef struct {
  vy_draw_op_hdr_t hdr;
  int16_t  x0, y0, x1, y1, x2, y2;   /* screen-space vertices */
  int16_t  u0, v0, u1, v1, u2, v2;   /* texel coords at p0/p1/p2 */
  uint8_t  s0, s1, s2;               /* per-vertex shade 0..255 (255 = unmodulated) */
  uint8_t  opa;                      /* global opacity 0..255 */
  uint32_t tex_src;                  /* texture base: asset ID or guest offset (see flags) */
  uint32_t tex_off;                  /* byte offset within the asset to texel[0][0] (sub-atlas; 0 for whole/guest) */
  uint32_t pal_src;                  /* PAL8: 256-entry BGRA palette (asset ID or guest offset); 0 = none */
  uint16_t src_w, src_h;             /* texture size (px) */
  uint16_t src_stride;               /* source row stride (bytes) */
  uint8_t  src_cf;                   /* vy_draw_img_cf_t */
  uint8_t  flags;                    /* VY_DRAW_TRITEX_FLAG_* */
  int32_t  iz0, iz1, iz2;            /* per-vertex 1/z, Q16 (PERSP flag only; 0 = affine, ignored) */
} vy_draw_op_triangle_tex_t;         /* 64 bytes = 16 words */

/* Depth-buffer clear.  The host lazily allocates a u16/pixel depth attachment
 * for the target surface on first use and zero-fills it (0 = far).  A 3D guest
 * emits this once per frame, then sets ZTEST on its TRIANGLE_TEX ops — face
 * ordering becomes exact per pixel and no guest-side depth sort is needed.
 * The depth buffer persists across submissions (mid-frame ring flushes). */
typedef struct {
  vy_draw_op_hdr_t hdr;
} vy_draw_op_depth_clear_t;          /* 4 bytes = 1 word */

typedef struct {
  vy_draw_op_hdr_t hdr;
  int16_t  x, y, w, h;           /* shadow caster rect (the widget bbox) */
  int16_t  radius;               /* corner radius of the caster shape */
  int16_t  width;                /* blur radius — width = 0 ⇒ solid drop shape */
  int16_t  spread;               /* expand caster shape outward before blur */
  int16_t  ofs_x, ofs_y;         /* shadow offset relative to caster */
  uint8_t  opa;
  uint8_t  _pad[3];
  vy_draw_color_t color;
} vy_draw_op_box_shadow_t;       /* 28 bytes = 7 words */

typedef struct {
  vy_draw_op_hdr_t hdr;
  int16_t  x, y;
  uint16_t font_id;
  uint16_t size_px;          /* render size in pixels; matches what the
                                guest's lv_font_t shim queried metrics at */
  uint32_t codepoint;
  uint8_t  opa;
  uint8_t  _pad[3];
  vy_draw_color_t color;
} vy_draw_op_glyph_t;            /* 24 bytes = 6 words */

/* TEXT_RUN body is the header + base struct, followed by `count` packed
 * vy_draw_glyph_run_entry_t entries inline. length_words covers the whole
 * thing. */
typedef struct {
  int16_t  dx;               /* x offset relative to base_x */
  uint16_t codepoint;        /* trimmed to BMP for the fast path; LABEL with
                                non-BMP characters fans into per-glyph OPs */
} vy_draw_glyph_run_entry_t;     /* 4 bytes = 1 word per glyph */

typedef struct {
  vy_draw_op_hdr_t hdr;
  int16_t  base_x, base_y;
  uint16_t font_id;
  uint16_t size_px;          /* render size in px (matches GLYPH op) */
  uint16_t count;
  uint8_t  opa;
  uint8_t  _pad;
  vy_draw_color_t color;
  /* vy_draw_glyph_run_entry_t entries[count]; */
} vy_draw_op_text_run_t;         /* 20 bytes base + 4 * count */

/* TEXT_BOX: a label as text plus the box it is laid out in. The host breaks it
 * into lines with LVGL's rules and places every glyph (vy_lvtext.c), so the
 * guest neither measures a glyph nor carries the layout code. text_bytes of
 * UTF-8 follow the struct inline — the whole string, to its NUL — padded to a
 * word; length_words covers both. Unlike other ops it may exceed
 * VY_DRAW_SLICE_OP_MAX, up to VY_DRAW_TEXT_BOX_OP_MAX: the host replays it in
 * place rather than through the per-op translate buffer. */
#define VY_DRAW_TEXT_BOX_MAX_TEXT 16384u
typedef struct {
  vy_draw_op_hdr_t hdr;
  int16_t  x1, y1, x2, y2;     /* the text area */
  int16_t  ofs_x, ofs_y;       /* the label's scroll offset inside it */
  int16_t  letter_space, line_space;
  int16_t  line_height, base_line;   /* the guest font's metrics */
  uint16_t size_px;            /* host font size (FONT_OPEN's internal_size_px) */
  uint16_t text_bytes;         /* UTF-8 bytes that follow */
  uint16_t text_len;           /* lines are drawn from the first text_len bytes; 0 = all */
  uint8_t  align;              /* 0 left, 1 center, 2 right */
  uint8_t  flags;              /* LV_TEXT_FLAG_* */
  uint8_t  opa;
  uint8_t  _pad[3];
  vy_draw_color_t color;       /* packed, opacity folded in (as TEXT_RUN) */
} vy_draw_op_text_box_t;         /* 40 bytes + text */
#define VY_DRAW_TEXT_BOX_OP_MAX ((uint32_t)sizeof(vy_draw_op_text_box_t) + VY_DRAW_TEXT_BOX_MAX_TEXT)

/* Source pixel format for BLIT_IMG.  The guest maps its LVGL color format to
 * one of these so the host stays decoupled from LVGL's enum values. */
typedef enum {
  VY_DRAW_IMG_CF_NONE     = 0,  /* no/unsupported source — host skips the op   */
  VY_DRAW_IMG_CF_ARGB8888 = 1,  /* 32bpp, BGRA byte order (== host gui_color_t) */
  VY_DRAW_IMG_CF_XRGB8888 = 2,  /* 32bpp, alpha byte ignored (opaque)           */
  VY_DRAW_IMG_CF_RGB565   = 3,  /* 16bpp little-endian, opaque                  */
  VY_DRAW_IMG_CF_PAL8     = 4,  /* 8bpp palette-indexed (TRIANGLE_TEX only; needs pal_src) */
} vy_draw_img_cf_t;

/* flags bits for vy_draw_op_blit_img_t.flags */
#define VY_DRAW_BLIT_FLAG_AFFINE 0x01u  /* rotation/scale/pivot fields are live */
/* src_off is a v7 blob ASSET ID, not a guest-memory offset (mirrors the
 * font_id indirection): the host resolves it via the replay's asset
 * callback (vy_vm_asset_ptr-backed) to blob-resident bytes — flash on
 * device, zero-copy, never in guest linear memory.  Emit via the
 * vy_draw_blit_asset() guest helper; IDs come from the generated
 * VY_ASSET_* header (blob_extract --emit-asset-header). */
#define VY_DRAW_BLIT_FLAG_SRC_ASSET 0x02u
/* Axis-aligned only: the source is in the surface's own pixels -- copied 1:1, its top left at (x, y) (mapped as any
 * position of the app's) moved on by (pivot_x, pivot_y) surface pixels; w x h not used. What an app in dp gives an
 * image it drew at the glass's resolution (GUI.image PIX_SCALE: the glass pixels a unit covers, and whether the shell
 * takes this flag): sharp where the shell scales the app, and pieces of it that meet at any glass pixel. On a glass
 * of one pixel a unit it is the plain blit at (x + pivot_x, y + pivot_y). A shell built without it (VY_DRAW_BLIT_DEVPX)
 * ignores the flag. */
#define VY_DRAW_BLIT_FLAG_DEVICE_PX 0x04u

/* Image blit.  The source pixels live in GUEST linear memory; `src_off` is the
 * guest offset of the buffer (the host translates it to a readable pointer the
 * same way it maps the IR ring).
 *
 * Two modes, selected by VY_DRAW_BLIT_FLAG_AFFINE in `flags`:
 *   - axis-aligned (flag clear): 1:1 blit.  (x,y,w,h) is the on-screen dest
 *     rect and src_w/src_h the pixel dimensions; rotation/scale/pivot ignored.
 *   - affine (flag set): rotated/scaled blit.  (x,y) is the UNTRANSFORMED image
 *     origin on screen (LVGL dsc->image_area top-left), w/h echo src_w/src_h
 *     (unused by the host — it derives the dest bbox from the transform).  The
 *     host rotates by `rotation` (0.1°, CW+) and scales by scale_x/scale_y
 *     (256 = 1.0) about the pivot (pivot_x,pivot_y, in SOURCE-image pixels);
 *     the screen-space pivot is (x+pivot_x, y+pivot_y).  Clipping is the
 *     surface clip set by the preceding SET_CLIP op. */
typedef struct {
  vy_draw_op_hdr_t hdr;
  int16_t  x, y, w, h;        /* dest rect (axis) / untransformed origin (affine) */
  uint32_t src_off;           /* guest offset of source pixels (0 = none) */
  uint16_t src_w, src_h;      /* source size in pixels */
  uint16_t src_stride;        /* source row stride in bytes */
  uint8_t  src_cf;            /* vy_draw_img_cf_t */
  uint8_t  opa;
  uint8_t  blend_mode;
  uint8_t  flags;             /* VY_DRAW_BLIT_FLAG_* */
  int16_t  rotation;          /* 0.1° CW (== LVGL dsc->rotation); affine only */
  int16_t  scale_x, scale_y;  /* 256 = 1.0 (== LVGL dsc->scale_*); affine only */
  int16_t  pivot_x, pivot_y;  /* rotation/scale pivot in source px; affine only */
  vy_draw_color_t recolor;    /* alpha = recolor intensity (0 = none) */
} vy_draw_op_blit_img_t;         /* 40 bytes = 10 words */

typedef struct {
  vy_draw_op_hdr_t hdr;
  int16_t  x1, y1, x2, y2;
} vy_draw_op_set_clip_t;         /* 12 bytes = 3 words */

typedef struct {
  vy_draw_op_hdr_t hdr;
  uint32_t frame_index;
} vy_draw_op_frame_end_t;        /* 8 bytes = 2 words */

/* Layers — LVGL's opa_layered / blend-mode / transform layers.
 *
 * Everything between a LAYER_BEGIN and its LAYER_END is drawn into an
 * offscreen ARGB buffer covering the area (intersected with the clip in force
 * at BEGIN), which END then composites onto whatever the BEGIN drew over, as
 * an image: with the layer's opacity and blend mode. Nesting is allowed; a
 * replay that cannot allocate the buffer draws the content straight through
 * (the effect is lost, the content is not). A producer must keep a BEGIN and
 * its END in one submission. */
typedef struct {
  vy_draw_op_hdr_t hdr;
  int16_t  x1, y1, x2, y2;         /* layer area, inclusive, same space as the ops */
} vy_draw_op_layer_begin_t;      /* 12 bytes = 3 words */

typedef struct {
  vy_draw_op_hdr_t hdr;
  int16_t  x1, y1, x2, y2;         /* the matching BEGIN's area */
  uint8_t  opa;                    /* layer opacity (LVGL opa_layered) */
  uint8_t  blend_mode;             /* GUI_BLEND_* == lv_blend_mode_t */
  int16_t  rotation;               /* 0.1 deg (carried; composited untransformed for now) */
  int16_t  scale_x, scale_y;       /* 256 = 1.0 (carried) */
  int16_t  pivot_x, pivot_y;       /* relative to x1,y1 (carried) */
  uint16_t _rsvd0, _rsvd1;
} vy_draw_op_layer_end_t;        /* 28 bytes = 7 words */
_Static_assert(sizeof(vy_draw_op_layer_begin_t) == 12, "layer_begin is 3 words on every ABI");
_Static_assert(sizeof(vy_draw_op_layer_end_t) == 28, "layer_end is 7 words on every ABI");
_Static_assert(sizeof(vy_draw_op_text_box_t) == 40, "text_box is 10 words on every ABI");

/* VY_DRAW_OP_BLIT_VIEW (VY_DRAW_VIEW): a picture the host holds for the app (a handle: see vy_draw_pix_fn in
 * vy_draw_replay.h; GUI.image's PIX ops make them) painted into an area at the surface's own pixels, whatever the
 * app's dp scale: the area (x, y, w, h) is in stream units and is scaled like a FILL's; the picture is sampled at
 * the 16.16 source point (sx, sy) for the area's top-left surface pixel and moves `step` source pixels (16.16) per
 * surface pixel -- 65536 is exactly 1:1 on any glass (a row copy), more is smaller, less is larger (nearest).
 * Where the area is outside the picture: `bg` (its alpha 0: left as it is). An unknown handle paints bg. */
typedef struct {
  vy_draw_op_hdr_t hdr;
  int16_t  x, y, w, h;        /* the area painted, stream units */
  uint32_t pix;               /* the picture's handle */
  int32_t  sx, sy;            /* 16.16 source point under the area's top-left surface pixel */
  int32_t  step;              /* 16.16 source pixels per surface pixel; <= 0: 65536 */
  vy_draw_color_t bg;         /* outside the picture */
  uint8_t  opa;               /* 255: opaque (0 is taken as 255) */
  uint8_t  flags;             /* VY_DRAW_VIEW_FLAG_* (0: none) */
  uint16_t _rsvd;
} vy_draw_op_blit_view_t;     /* 36 bytes = 9 words */
/* The picture repeats past its edges both ways (the source point taken modulo its size; bg is never painted): a
 * picture kept as a torus -- a canvas that pans by drawing only the rows and columns that came in -- shown whole by one
 * op, its seams at any surface pixel. */
#define VY_DRAW_VIEW_FLAG_WRAP 0x01u
_Static_assert(sizeof(vy_draw_op_blit_view_t) == 36, "blit_view is 9 words on every ABI");

/* ── Translating a stream ──────────────────────────────────────────────────
 * Retained drawing is stored relative to the object it belongs to, so that
 * moving the object costs a different origin rather than a regenerated
 * drawing. Both sides of the boundary need the same arithmetic — the producer
 * to make a stream relative once, the consumer to place it absolutely on every
 * replay — so it lives here rather than being written twice.
 *
 * Only ABSOLUTE coordinates move. Extents (w/h), deltas (a glyph's dx, a
 * shadow's offset) and values in another space entirely (texture coordinates,
 * a blit's pivot in source pixels) are left alone: translating those would
 * distort the drawing instead of moving it. */
/* Largest single op a retained slice may contain. It bounds the consumer's
 * translate buffer, and equally the producer's: an op that cannot fit here
 * cannot be stored, so both sides must agree on the number. */
#ifndef VY_DRAW_SLICE_OP_MAX
#define VY_DRAW_SLICE_OP_MAX 1024u
#endif

static inline void vy_draw_ir_translate_op(vy_draw_op_hdr_t* h, int16_t dx, int16_t dy) {
  switch ((vy_draw_op_t)h->opcode) {
    case VY_DRAW_OP_FILL: {
      vy_draw_op_fill_t* o = (vy_draw_op_fill_t*)h; o->x += dx; o->y += dy; break; }
    case VY_DRAW_OP_BORDER: {
      vy_draw_op_border_t* o = (vy_draw_op_border_t*)h; o->x += dx; o->y += dy; break; }
    case VY_DRAW_OP_BOX_SHADOW: {
      vy_draw_op_box_shadow_t* o = (vy_draw_op_box_shadow_t*)h; o->x += dx; o->y += dy; break; }
    case VY_DRAW_OP_CIRCLE: {
      vy_draw_op_circle_t* o = (vy_draw_op_circle_t*)h; o->cx += dx; o->cy += dy; break; }
    case VY_DRAW_OP_ARC: {
      vy_draw_op_arc_t* o = (vy_draw_op_arc_t*)h; o->cx += dx; o->cy += dy; break; }
    case VY_DRAW_OP_LINE: {
      vy_draw_op_line_t* o = (vy_draw_op_line_t*)h;
      o->x0 += dx; o->y0 += dy; o->x1 += dx; o->y1 += dy; break; }
    case VY_DRAW_OP_TRIANGLE: {
      vy_draw_op_triangle_t* o = (vy_draw_op_triangle_t*)h;
      o->x0 += dx; o->y0 += dy; o->x1 += dx; o->y1 += dy; o->x2 += dx; o->y2 += dy; break; }
    case VY_DRAW_OP_TRIANGLE_GOURAUD: {
      vy_draw_op_triangle_gouraud_t* o = (vy_draw_op_triangle_gouraud_t*)h;
      o->x0 += dx; o->y0 += dy; o->x1 += dx; o->y1 += dy; o->x2 += dx; o->y2 += dy; break; }
    case VY_DRAW_OP_TRIANGLE_TEX: {   /* the texture's coordinates are its own */
      vy_draw_op_triangle_tex_t* o = (vy_draw_op_triangle_tex_t*)h;
      o->x0 += dx; o->y0 += dy; o->x1 += dx; o->y1 += dy; o->x2 += dx; o->y2 += dy; break; }
    case VY_DRAW_OP_GLYPH: {
      vy_draw_op_glyph_t* o = (vy_draw_op_glyph_t*)h; o->x += dx; o->y += dy; break; }
    case VY_DRAW_OP_TEXT_RUN: {
      vy_draw_op_text_run_t* o = (vy_draw_op_text_run_t*)h;
      o->base_x += dx; o->base_y += dy; break; }   /* per-glyph dx stays relative */
    case VY_DRAW_OP_BLIT_IMG: {
      vy_draw_op_blit_img_t* o = (vy_draw_op_blit_img_t*)h; o->x += dx; o->y += dy; break; }
    case VY_DRAW_OP_BLIT_VIEW: {
      vy_draw_op_blit_view_t* o = (vy_draw_op_blit_view_t*)h; o->x += dx; o->y += dy; break; }   /* (the source point is the picture's) */
    case VY_DRAW_OP_SET_CLIP: {
      vy_draw_op_set_clip_t* o = (vy_draw_op_set_clip_t*)h;
      o->x1 += dx; o->y1 += dy; o->x2 += dx; o->y2 += dy; break; }
    case VY_DRAW_OP_LAYER_BEGIN: {
      vy_draw_op_layer_begin_t* o = (vy_draw_op_layer_begin_t*)h;
      o->x1 += dx; o->y1 += dy; o->x2 += dx; o->y2 += dy; break; }
    case VY_DRAW_OP_LAYER_END: {
      vy_draw_op_layer_end_t* o = (vy_draw_op_layer_end_t*)h;
      o->x1 += dx; o->y1 += dy; o->x2 += dx; o->y2 += dy; break; }   /* pivot is layer-relative */
    case VY_DRAW_OP_TEXT_BOX: {
      vy_draw_op_text_box_t* o = (vy_draw_op_text_box_t*)h;
      o->x1 += dx; o->y1 += dy; o->x2 += dx; o->y2 += dy; break; }   /* ofs is box-relative */
    default: break;                                 /* header-only, nothing to move */
  }
}

/* Translate a whole stream in place. Stops at the first malformed or truncated
 * op, returning the bytes it covered, so a producer whose transport filled up
 * mid-stream still ends with a consistent prefix. */
static inline uint32_t vy_draw_ir_translate(void* ops, uint32_t len,
                                            int16_t dx, int16_t dy) {
  uint32_t off = 0;
  while (off + sizeof(vy_draw_op_hdr_t) <= len) {
    vy_draw_op_hdr_t* h = (vy_draw_op_hdr_t*)((uint8_t*)ops + off);
    if (h->length_words == 0) break;
    const uint32_t step = (uint32_t)h->length_words * 4u;
    if (off + step > len) break;
    vy_draw_ir_translate_op(h, dx, dy);
    off += step;
  }
  return off;
}

#ifdef __cplusplus
}
#endif
