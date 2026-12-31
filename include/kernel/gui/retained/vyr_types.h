#ifndef VYR_TYPES_H
#define VYR_TYPES_H

/* vyr — retained-mode GUI library: core types.
 *
 * Identity is index-only: a node is referenced by its slot index (vyr_id_t),
 * never by a pointer. Internal tree links store the bare slot id; external
 * references (vyr_handle_t) add a generation that vyr_resolve() validates.
 * The node pool is a caller-supplied flat slab — no heap, no allocator.
 */

#include <stdint.h>
#include <stdbool.h>

/* ── Compile-time capacities (MCU-lean defaults; override per build) ─────── */
#ifndef VYR_MAX_NODES
#define VYR_MAX_NODES 128
#endif
#ifndef VYR_MAX_STYLES
#define VYR_MAX_STYLES 64
/* The segmented control's cell inset (vyr_widgets.h), px: a theme derives the
 * selected cell's corner radius from its track's less this, so the two curves
 * are concentric. */
#define VYR_SEG_INSET 2
#endif
#ifndef VYR_MAX_DIRTY
#define VYR_MAX_DIRTY 64        /* per dirty list */
#endif
#ifndef VYR_MAX_ROOTS
#define VYR_MAX_ROOTS 4
#endif
/* (Widget back-refs: no count here -- the table is the client's own array, given to vyr_init. VYR_USERS_DEFAULT
 * is a size for a client with nothing particular in mind: slot 0 is "none", so it holds 63 widgets.) */
#define VYR_USERS_DEFAULT 64
/* VYR_RICH_STYLE undefined (off) by default. No string pool — caller owns text. */

/* ── Text-wrap side cache (keyed by node slot; node struct stays lean) ──────
 * A wrapping label's lines are NOT stored on the node — they live in a small
 * host-side pool indexed by node id, validated against the node's text_hash +
 * box width so it self-invalidates. This is the unified per-node cache layer
 * (no global content-hash tables; retained identity gives an O(1) handle). */
#ifndef VYR_WRAP_RECS
#define VYR_WRAP_RECS 16        /* concurrent wrapping nodes cached */
#endif
#ifndef VYR_WRAP_LINES
#define VYR_WRAP_LINES 512      /* ring of line segments across all recs */
#endif
#ifndef VYR_WRAP_MAX_LINES
#define VYR_WRAP_MAX_LINES 64   /* per-text line cap (longer texts truncate the cache) */
#endif
#ifndef VYR_LINE_GAP
#define VYR_LINE_GAP 6          /* px between wrapped lines of 16 px text (clv3 line_gap); see vyr_line_gap */
#endif
/* The gap between a label's wrapped lines: VYR_LINE_GAP at 16 px, in proportion
 * at other sizes (6 px under 11 px text set its lines 1.64 sizes apart, against
 * 1.44 at 16 px). The solver's height and the painter's line positions both
 * come from here. */
static inline int16_t vyr_line_gap(uint8_t font_size) {
  return (int16_t)(((int32_t)font_size * VYR_LINE_GAP * 2 + 16) / 32);
}
/* One wrapped line: byte window into the node's borrowed text + its ink width. */
typedef struct { uint16_t off, len; int16_t w; } vyr_wrapline_t;

/* ── Dirty region — lives in the context (shared across the guest/host seam) ──
 * The guest's re-solve-free invalidations (vyr_set_offset/_scroll/_hidden) and
 * the host's vyr_region_build both append here, so a wasm guest's vacated-box
 * adds reach the host. Plain int16 rects (inclusive, SCREEN-space) — no gui_core
 * type, keeping the guest half independent of the drawing layer. The host-only
 * coalesce (gui_dirty) casts these to gui_rect_t (identical layout). */
#ifndef VYR_MAX_REGION
#define VYR_MAX_REGION 16
#endif
typedef struct { int16_t x1, y1, x2, y2; } vyr_rrect_t;
typedef struct { vyr_rrect_t rects[VYR_MAX_REGION]; uint8_t count; } vyr_region_t;

/* ── Identity ───────────────────────────────────────────────────────────── */
typedef uint16_t vyr_id_t;                 /* a NodeId IS the slot index */
#define VYR_NONE ((vyr_id_t)0xFFFF)

typedef struct { vyr_id_t id; uint16_t generation; } vyr_handle_t;
#define VYR_NULL_HANDLE ((vyr_handle_t){VYR_NONE, 0})

/* Style handle that paints nothing (out of the pool range) — for transparent
 * containers like a slider's hit area, so they don't fall back to style 0. */
#define VYR_STYLE_NONE ((uint16_t)0xFFFF)

/* Own padding type keeps the guest-half types independent of gui_core. */
typedef struct { int16_t left, right, top, bottom; } vyr_padding_t;

/* ── Flags — union of raw byte + bitfields (no &/| masks at call sites) ──── */
typedef union {
  uint8_t raw;
  struct {
    uint8_t in_use      : 1;
    uint8_t dirty_layout: 1;
    uint8_t dirty_paint : 1;
    uint8_t hidden      : 1;
    uint8_t floating    : 1;
    uint8_t scroll_clip : 1;
    /* clip_kids — HOST-computed during solve (never trusted from a guest):
     * some child's paint box escapes this node's box and the node is not
     * OVERFLOW_VISIBLE, so emit must bracket the children with a clip. Only
     * honoured when ctx->ext is present, so legacy guests carrying garbage in
     * the old _rsvd bits cannot turn it on. */
    uint8_t clip_kids   : 1;
    uint8_t _rsvd       : 1;
  };
} vyr_flags_t;

/* ── Layout enums ───────────────────────────────────────────────────────── */
enum { VYR_ROW = 0, VYR_COL = 1 };                                  /* flex_dir */
enum { VYR_ALIGN_START = 0, VYR_ALIGN_CENTER, VYR_ALIGN_END, VYR_ALIGN_STRETCH };
enum { VYR_JUSTIFY_START = 0, VYR_JUSTIFY_CENTER, VYR_JUSTIFY_END,
       VYR_JUSTIFY_BETWEEN, VYR_JUSTIFY_AROUND,
       VYR_JUSTIFY_EVENLY   /* equal space before, between and after; ext clients */ };

/* All sizing-affecting inputs — configured in one go via vyr_set_layout(). */
typedef struct {
  uint8_t  flex_dir;          /* VYR_ROW | VYR_COL */
  uint8_t  justify;           /* main-axis distribution */
  uint8_t  align;             /* cross-axis alignment */
  uint8_t  wrap;              /* 1 = wrap children onto new lines when the main axis overflows */
  int16_t  flex_grow;         /* share of free main-axis space */
  int16_t  flex_basis;        /* hypothetical main size (-1 = use width/height) */
  int16_t  width, height;     /* explicit size (-1 = auto/flex) */
  int16_t  gap;               /* between-children spacing */
  int16_t  offset_x, offset_y;/* non-flow shift of this node (doesn't move siblings) */
  vyr_padding_t padding;
} vyr_layout_t;

/* ── Text entry — clv3-style: nodes don't OWN text, they reference an entry
 * carved at runtime from the shared slab's tail. Only text-bearing nodes
 * consume one, so the per-node cost is a 2-byte index instead of 19 bytes of
 * payload plus the u64 union's alignment padding. The string stays borrowed
 * (never copied); the {ptr,u32,u64} union keeps the ENTRY layout-identical on
 * wasm32 (guest) and host64 — host passes resolve str_u64 per use, exactly
 * the old per-node lazy-resolve contract one indirection later. */
typedef struct {
  union { const char* str; uint32_t str_u32; uint64_t str_u64; };  /* 0 = free entry */
  uint32_t hash;              /* content+size fingerprint → skip redraw when unchanged */
  int16_t  w;                 /* measured ink width (≤ box w when stretched) */
  int16_t  old_w;             /* previous ink width → dirty only max(old,new) on change */
  uint16_t len;               /* byte count; doubles as free-list next when str_u64==0 */
  uint8_t  font;              /* font size */
  uint8_t  _rsvd;             /* VYR_TXF_* (it was reserved: 0 in a client built before) */
} vyr_text_t;                 /* 24 bytes on both wasm32 and host64 */
/* A single line wider than its box ends in an ellipsis where it is cut (vyr_set_text_cut; drawn so by a host with
 * VY_VYR_TEXT_ELLIPSIS -- one without it cuts the line at the box's edge, as every line is). For a line whose box
 * follows its row -- a list's rows on a round glass are as wide as the glass is where they are -- so that the row's
 * owner need not cut the text for a width and cut it again as the row moves. */
#define VYR_TXF_ELLIPSIS 0x01u
#ifndef VY_VYR_TEXT_ELLIPSIS
#define VY_VYR_TEXT_ELLIPSIS 1
#endif

/* ── Node — persistent across frames; lives in the caller's pool slab ──────
 * Dieted to 72 bytes (wasm32 AND host64 — no pointer-width member): text and
 * widget back-refs live in side pools referenced by index, child_count had no
 * readers, and the field order leaves no padding holes. The pool is the
 * dominant vyr RAM cost (cap × sizeof), so node bytes are the RAM knob. */
typedef struct {
  /* hierarchy — raw slot ids; next_sibling doubles as free-list link when !in_use */
  vyr_id_t parent, first_child, last_child, prev_sibling, next_sibling;
  vyr_id_t text;              /* index into the ctx text pool; VYR_NONE = no text */
  /* layout inputs */
  vyr_layout_t layout;
  int16_t  scroll_x, scroll_y;
  /* layout outputs — SCREEN-space (offset/scroll already composed) */
  int16_t  x, y, w, h;
  int16_t  old_x, old_y, old_w, old_h;
  /* paint */
  uint16_t style;             /* handle into the style pool — paint-only */
  uint16_t user_idx;          /* ctx->users[] slot (widget back-ref); 0 = none */
  uint16_t generation;
  uint32_t color_override;    /* 0 = none; per-node tint/fade */
  uint8_t  opacity;           /* 255 = opaque */
  vyr_flags_t flags;
} __attribute__((aligned(8))) vyr_node_t;   /* aligned(8): slab tail carve below */

/* The node/text records share ONE caller slab with clv3's buffer contract:
 * nothing is reserved up front — nodes bump UP from the base, text entries
 * bump DOWN from the (8-aligned) tail, the free lists recycle both, and an
 * allocation that would make the watermarks collide FAILS (ctx->oom, like
 * clay's buffer-full error). The split point is purely runtime.
 *
 * Both record types are pointer-free with identical sizes on wasm32 and
 * host64, and the carve is OFFSET-based (anchored at buf_bytes & ~7), so the
 * shared-memory layout is identical on both sides of the trust boundary.
 * The asserts ARE that contract: a field added to either type must keep the
 * sizes equal across both ABIs or the guest/host carves diverge silently. */
_Static_assert(sizeof(vyr_node_t) == 72, "vyr_node_t must be 72B on wasm32 AND host64");
_Static_assert(sizeof(vyr_text_t) == 24, "vyr_text_t must be 24B on wasm32 AND host64");
/* Sizing convenience ONLY (callers pass sizeof(pool) to vyr_init; the runtime
 * carve is not bound to these counts — any node/text mix that fits, fits). */
#define VYR_POOL_SLOTS(nodes, texts) \
  ((nodes) + ((uint32_t)(texts) * sizeof(vyr_text_t) + sizeof(vyr_node_t) - 1) / sizeof(vyr_node_t))

/* ── Node extension — the "foreign layout inputs" plane (OPTIONAL) ──────────
 * vyr_node_t is frozen at 72 B (the pool is the dominant RAM cost and the
 * guest/host carve depends on the size), so a client that needs richer layout
 * inputs than vyr_layout_t carries them in a PARALLEL array: ext[i] describes
 * node i. The array lives in GUEST memory and is referenced from the ctx tail
 * (ctx->ext); the host resolves+validates the span like the pool and then only
 * ever READS it. ctx->ext == 0 means "no ext" and every solver call site falls
 * back to the byte-identical legacy path — a guest that does not opt in pays
 * nothing, not even a struct.
 *
 * The field set is deliberately CSS/LVGL-shaped (absolute position + align
 * anchor + margins + min/max + percentage sizing + an explicit intrinsic size)
 * because the engine cannot measure a foreign client's content: a node whose
 * paint is an opaque slice has no text for vyr to measure, so the client hands
 * the host the content size it computed itself.
 *
 * Pointer-free and 4-aligned ⇒ identical layout on wasm32 and host64, same
 * contract as vyr_node_t / vyr_text_t. */
typedef struct {
  int16_t  x, y;                 /* position relative to the parent CONTENT box
                                  * (inside padding, before scroll); percent of
                                  * the parent content when PCT_X / PCT_Y */
  int16_t  min_w, max_w;         /* 0 = unset (pct-capable) */
  int16_t  min_h, max_h;
  int16_t  margin_l, margin_r;   /* outside the box; flow adds them to the extent */
  int16_t  margin_t, margin_b;
  int16_t  intrinsic_w, intrinsic_h; /* client-computed content size; 0 = none,
                                      * host then folds children as usual */
  uint16_t ext_draw;             /* px the node's paint extends past its box
                                  * (shadow/outline) — grows dirty + clip */
  uint16_t pct;                  /* VYR_PCT_* bits; the percent VALUE rides in
                                  * the corresponding field, 0..1000 */
  uint8_t  align;                /* VYR_EXT_ALIGN_* anchor for abs placement */
  uint8_t  layout_kind;          /* VYR_EXT_LAYOUT_* — how this node's CHILDREN
                                  * are placed */
  uint8_t  flags;                /* VYR_EXTF_* */
  uint8_t  flags2;               /* VYR_EXTF2_* (was reserved; 0 = nothing set) */
  /* The part of this node that actually changed, relative to its own box, when
   * VYR_EXTF2_PARTIAL_PAINT says so; otherwise unused and ignored.
   *
   * A retained slice is captured whole — the client re-runs the widget's draw
   * code and hands over the result — but that says nothing about how much of
   * the SCREEN has to be repainted. A gauge sweeping one sector rewrites a
   * hundred pixels inside a box of ninety thousand, and repainting the box is
   * three orders of magnitude of raster work for a change the client could
   * describe exactly. So it does: capture stays whole, the dirty area does
   * not. */
  int16_t  paint_l, paint_t, paint_r, paint_b;
  /* Gap between flex TRACKS (across the flow), when this node is a flex
   * container: LVGL's pad_row for a row flow, pad_column for a column flow.
   * layout.gap is the gap between items along the flow; the two differ
   * whenever a wrapping container sets them separately (lv_demo_benchmark's
   * cards: 32 between rows, the default between columns). */
  int16_t  gap_cross;
  /* With VYR_EXTF2_LAYER: this node and its subtree are drawn into a layer of
   * their own and composited over what is underneath with this opacity and
   * blend mode (LVGL's opa_layered / blend_mode). Opacity 0 draws nothing. */
  uint8_t  layer_opa;
  uint8_t  layer_blend;          /* GUI_BLEND_* == lv_blend_mode_t */
  /* Grid (layout_kind == VYR_EXT_LAYOUT_GRID), as a CONTAINER: its column and
   * row templates live in the ctx's grid pool (VYR_GRID_* track encoding) at
   * [grid_cols_at, +grid_cols_n) and [grid_rows_at, +grid_rows_n); the gaps
   * are layout.gap (between columns) and gap_cross (between rows). */
  uint16_t grid_cols_at, grid_rows_at;
  uint8_t  grid_cols_n, grid_rows_n;
  uint8_t  grid_place;           /* track placement: columns (low 4) | rows (high 4), VYR_GRID_ALIGN_* */
  /* ... and as a CHILD of a grid container: its cell. */
  uint8_t  grid_cell_align;      /* in the cell: x (low 4) | y (high 4), VYR_GRID_ALIGN_* */
  uint8_t  grid_col, grid_col_span, grid_row, grid_row_span;
} vyr_node_ext_t;
_Static_assert(sizeof(vyr_node_ext_t) == 56, "vyr_node_ext_t must be 56B on wasm32 AND host64");

/* Grid track encoding in the ctx's grid pool (int16 per track): a fixed size
 * in px, CONTENT (the widest/tallest single-span item in the track), or FR(n)
 * — a share of the free space. LVGL's LV_GRID_* values, compacted. Fixed sizes
 * may be NEGATIVE (VYR_GRID_PX_MIN..MAX): LVGL takes them as given, and apps
 * use one to pull the next track up over the previous (lv_demo_widgets' "-20"
 * between the email and phone rows), so CONTENT and FR sit far below them. */
#define VYR_GRID_PX_MIN   (-16384)
#define VYR_GRID_PX_MAX   16383
#define VYR_GRID_CONTENT  ((int16_t)-32768)
#define VYR_GRID_FR(n)    ((int16_t)(-32767 + (int16_t)(n)))   /* n = 0..255 */
#define VYR_GRID_IS_FR(v) ((v) > VYR_GRID_CONTENT && (v) <= -32767 + 255)
#define VYR_GRID_GET_FR(v) ((int16_t)((v) + 32767))
#define VYR_GRID_TRACKS_MAX 32           /* per axis; larger templates fall back to the client */
#define VYR_GRID_POOL_MAX   4096         /* int16 entries the host will resolve */
/* Alignment values: LVGL's lv_grid_align_t. */
enum { VYR_GRID_ALIGN_START = 0, VYR_GRID_ALIGN_CENTER, VYR_GRID_ALIGN_END, VYR_GRID_ALIGN_STRETCH,
       VYR_GRID_ALIGN_SPACE_EVENLY, VYR_GRID_ALIGN_SPACE_AROUND, VYR_GRID_ALIGN_SPACE_BETWEEN };

/* Second flag byte. Split from `flags` only because that one is full; the
 * distinction carries no meaning, and a client that zeroes the record gets the
 * behaviour it had before either byte existed. */
#define VYR_EXTF2_FLEX_NEW_TRACK 0x01u  /* this child starts a new flex track */
#define VYR_EXTF2_PARTIAL_PAINT  0x02u  /* paint_* holds the changed sub-rect */
#define VYR_EXTF2_CULL_CONTENT  0x04u  /* main slice is skipped when the node's content box
                                         * (box minus padding) misses its ancestors' clip —
                                         * LVGL's label draws nothing then, even where its
                                         * glyphs' anti-aliasing would reach into the clip */
#define VYR_EXTF2_RTL            0x08u  /* base direction right-to-left: as a grid container its
                                         * columns run from the right, as a grid item its
                                         * START/END cell alignment swaps (lv_grid.c) */
/* How a flex container's TRACKS share its cross extent (a VYR_JUSTIFY_* value;
 * 0 = START, every track packed at the start). With it set, items are aligned
 * within their track and the tracks are placed like LVGL's track_place; see
 * solve_node. */
#define VYR_EXTF2_TRACK_SHIFT    4
#define VYR_EXTF2_TRACK_MASK     0x70u
#define VYR_EXTF2_LAYER          0x80u  /* subtree composited as a layer (layer_opa/layer_blend) */

/* pct bits — the field named holds a percent (0..1000) of the parent content. */
#define VYR_PCT_W      0x0001u
#define VYR_PCT_H      0x0002u
#define VYR_PCT_MIN_W  0x0004u
#define VYR_PCT_MAX_W  0x0008u
#define VYR_PCT_MIN_H  0x0010u
#define VYR_PCT_MAX_H  0x0020u
#define VYR_PCT_X      0x0040u
#define VYR_PCT_Y      0x0080u
#define VYR_PCT_MAX    1000      /* clamp; 100 = "100%" in LVGL's LV_PCT scale */

/* How a container places its children. */
enum {
  VYR_EXT_LAYOUT_FLEX = 0,   /* vyr's own flex (the default, = legacy behaviour) */
  VYR_EXT_LAYOUT_NONE,       /* absolute: every child placed by x/y/align */
  VYR_EXT_LAYOUT_PINNED,     /* the CLIENT solved them: boxes taken verbatim */
  VYR_EXT_LAYOUT_GRID,       /* LVGL's grid: tracks from the grid pool, children by cell */
};

/* vyr_ctx_t.ext_sparse: what the context's ext array is (0: a record a node, every node's read). */
#define VYR_EXT_SPARSE_RECS  1u   /* a record a node; only a node whose record has VYR_EXTF_SLICE has one */
#define VYR_EXT_SPARSE_FLAGS 2u   /* a BYTE a node (its low VYR_EXTF_* bits); only a node with VYR_EXTF_SLICE has a record */
#define VYR_EXT_FLAGS_MASK   0x07u   /* the bits a flags byte carries: SLICE | HAS_POST | COVERS */
/* The host reads a flags-byte array (CMake option VY_VYR_EXT_FLAGS). Off: compiled out, and a context that has
 * one has no ext array at all as far as the host goes (its slice-painted nodes draw nothing). */
#ifndef VY_VYR_EXT_FLAGS
#define VY_VYR_EXT_FLAGS 1
#endif

/* Per-node booleans. */
#define VYR_EXTF_SLICE            0x01u  /* paint comes from a registered slice */
#define VYR_EXTF_HAS_POST         0x02u  /* ... and also has an after-children slice */
#define VYR_EXTF_COVERS           0x04u  /* the slice paints its whole box opaquely */
#define VYR_EXTF_OVERFLOW_VISIBLE 0x08u  /* children are NOT clipped to this box */
#define VYR_EXTF_ABS_POS          0x10u  /* this child is out of the parent's flow */
#define VYR_EXTF_SCROLLS          0x20u  /* ... but still moves with parent scroll */
#define VYR_EXTF_IN_CONTENT       0x40u  /* ... and counts toward parent content size */
#define VYR_EXTF_NO_SCROLL_CLAMP  0x80u  /* client owns the scroll bounds; don't re-clamp */
_Static_assert(VYR_EXTF_SLICE == 0x01u && (VYR_EXTF_SLICE | VYR_EXTF_HAS_POST | VYR_EXTF_COVERS) == VYR_EXT_FLAGS_MASK, "a flags byte's bits");

/* Align anchors — numbering matches LVGL's LV_ALIGN_* so a client can pass the
 * value through untranslated. Values above OUT_RIGHT_BOTTOM fall back to
 * DEFAULT (the host clamps; a guest can never index out of the table). */
enum {
  VYR_EXT_ALIGN_DEFAULT = 0, VYR_EXT_ALIGN_TOP_LEFT, VYR_EXT_ALIGN_TOP_MID,
  VYR_EXT_ALIGN_TOP_RIGHT, VYR_EXT_ALIGN_BOTTOM_LEFT, VYR_EXT_ALIGN_BOTTOM_MID,
  VYR_EXT_ALIGN_BOTTOM_RIGHT, VYR_EXT_ALIGN_LEFT_MID, VYR_EXT_ALIGN_RIGHT_MID,
  VYR_EXT_ALIGN_CENTER,
  VYR_EXT_ALIGN_OUT_TOP_LEFT, VYR_EXT_ALIGN_OUT_TOP_MID, VYR_EXT_ALIGN_OUT_TOP_RIGHT,
  VYR_EXT_ALIGN_OUT_BOTTOM_LEFT, VYR_EXT_ALIGN_OUT_BOTTOM_MID, VYR_EXT_ALIGN_OUT_BOTTOM_RIGHT,
  VYR_EXT_ALIGN_OUT_LEFT_TOP, VYR_EXT_ALIGN_OUT_LEFT_MID, VYR_EXT_ALIGN_OUT_LEFT_BOTTOM,
  VYR_EXT_ALIGN_OUT_RIGHT_TOP, VYR_EXT_ALIGN_OUT_RIGHT_MID, VYR_EXT_ALIGN_OUT_RIGHT_BOTTOM,
  VYR_EXT_ALIGN_MAX_
};

/* Hard clamp on ext_draw: a slice can never dirty (or paint) further than this
 * outside its box, so one bad guest value cannot turn every frame full-screen. */
#ifndef VYR_EXT_DRAW_MAX
#define VYR_EXT_DRAW_MAX 1024
#endif

/* Changed-node list capacity (ctx tail). A solve that moves more nodes than
 * this sets changed_overflow and the client re-scans; 256 keeps the ctx growth
 * at ~0.5 KB while covering every incremental frame we have measured. */
#ifndef VYR_CHANGED_CAP
#define VYR_CHANGED_CAP 256
#endif
/* Slot ceiling the changed-list dedupe bitmap covers. Matches the handoff's
 * own node ceiling; a slot above it is recorded as an overflow rather than
 * indexing off the end of the bitmap. */
#ifndef VYR_CHANGED_BITMAP_NODES
#define VYR_CHANGED_BITMAP_NODES 4096
#endif

/* ── Tree descriptors — the "XML resource" plane ────────────────────────────
 * A retained tree is static data; vy_gui_tdesc_t encodes one node in 12 bytes
 * of const table instead of ~50 bytes of one-shot construction code (which
 * the safe tier taxes per instruction; data is free). Tables are FRAGMENTS:
 * reusable by instantiating the same table N times under different parents,
 * parameterized per instance via an args array — a descriptor whose
 * VYR_TF_TEXT_ARG / VYR_TF_STYLE_ARG flag is set holds an args INDEX in that
 * field instead of a literal value.
 *
 * Cross-boundary ABI: pointer-free on the wire (fixed 12B/8B both archs);
 * the text union lets 32-bit guests author with string literals in static
 * initializers while the host reads a u32 guest offset. Nesting is
 * depth-encoded: a node's parent is the most recent preceding entry one
 * level shallower (depth 0 = child of the build parent). The HOST builds the
 * nodes (VY_SC_GUI_TREE_BUILD) — a guest ships neither construction code nor
 * table RAM when the table is a .vyasset-stripped blob asset. */
typedef struct {
  union { uint32_t off;
#if UINTPTR_MAX == 0xFFFFFFFFu
    const char* ptr;            /* guest-side authoring convenience */
#endif
  } text;                       /* .off 0 = no text; TEXT_ARG: args index */
  uint16_t style;               /* style handle; STYLE_ARG: args index */
  uint16_t text_len;            /* 0 = bounded strlen at build */
  uint8_t  depth;               /* 0 = child of the build parent */
  uint8_t  lay;                 /* index into the layout table */
  uint8_t  font;                /* font size when text present */
  uint8_t  flags;               /* VYR_TF_* */
} vy_gui_tdesc_t;
_Static_assert(sizeof(vy_gui_tdesc_t) == 12, "tdesc is cross-boundary ABI");

typedef struct {                /* one fragment-instantiation argument */
  union { uint32_t off;
#if UINTPTR_MAX == 0xFFFFFFFFu
    const char* ptr;
#endif
  } text;
  uint16_t style;
  uint16_t _rsvd;
} vy_gui_targ_t;
_Static_assert(sizeof(vy_gui_targ_t) == 8, "targ is cross-boundary ABI");

#define VYR_TF_FLOATING    0x01u
#define VYR_TF_SCROLL_CLIP 0x02u
#define VYR_TF_HIDDEN      0x04u
#define VYR_TF_TEXT_ARG    0x08u   /* text.off is an args[] index */
#define VYR_TF_STYLE_ARG   0x10u   /* style is an args[] index */
#define VYR_TREE_MAX_DEPTH 16

/* ── Descriptor-row constructors — the fragment-authoring counterpart of the
 * vyr_widgets.h building blocks (vyr_panel/vyr_label by hand → VYR_TD_PANEL/
 * VYR_TD_LABEL in a table). d = depth, l = layout-pool index. The *_ARG forms
 * take an args[] INDEX resolved at instantiation; the literal-text forms are
 * 32-bit-guest-only (a u32 field cannot carry a 64-bit host pointer — native
 * callers reference text through their resolver via VYR_TD_LABEL_ID). ────── */
#define VYR_TD_PANEL(d, l, style)            { { .off = 0 }, (style), 0, (d), (l), 0, 0 }
#define VYR_TD_PANEL_F(d, l, style, fl)      { { .off = 0 }, (style), 0, (d), (l), 0, (fl) }
#define VYR_TD_PANEL_SARG(d, l, sarg)        { { .off = 0 }, (sarg),  0, (d), (l), 0, VYR_TF_STYLE_ARG }
#define VYR_TD_LABEL_ID(d, l, style, id, fnt){ { .off = (id) }, (style), 0, (d), (l), (fnt), 0 }
#define VYR_TD_LABEL_ARG(d, l, style, ta, fnt) \
                                             { { .off = (ta) }, (style), 0, (d), (l), (fnt), VYR_TF_TEXT_ARG }
#define VYR_TD_BADGE_ARG(d, l, sarg, ta, fnt) /* style AND text from args */ \
                                             { { .off = (ta) }, (sarg), 0, (d), (l), (fnt), \
                                               VYR_TF_TEXT_ARG | VYR_TF_STYLE_ARG }
#if UINTPTR_MAX == 0xFFFFFFFFu
#define VYR_TD_LABEL(d, l, style, txt, fnt)  { { .ptr = (txt) }, (style), 0, (d), (l), (fnt), 0 }
/* Instantiation-arg constructors (guest-side). */
#define VYR_TARG_TEXT(s)                     { { .ptr = (s) }, 0, 0 }
#define VYR_TARG_STYLE(st)                   { { .off = 0 }, (st), 0 }
#define VYR_TARG(s, st)                      { { .ptr = (s) }, (st), 0 }
#endif

/* ── Style pool — shared, handle-indexed, immutable, PAINT-ONLY ─────────── */
typedef struct {
  uint32_t background_color, border_color, text_color;   /* ARGB8888 */
  int16_t  corner_radius, border_thickness;              /* paint-only */
#if VYR_RICH_STYLE
  uint8_t  grad_dir, grad_stop_count;
  uint32_t grad_stops[4];                                /* packed ARGB stops */
  int16_t  shadow_offset_x, shadow_offset_y, shadow_blur, shadow_spread;
  uint32_t shadow_color;
#endif
} vyr_style_t;

typedef struct {
  vyr_style_t entries[VYR_MAX_STYLES];
  uint16_t    count;
} vyr_style_pool_t;

/* Does a style paint its node's whole box -- a background, or a border? (If not, a node of it inks its text alone.)
 * The region builder asks it of a node's style (how much to repaint), vyr_set_style of the style a node leaves
 * (what is stale). */
static inline bool vyr__style_fills(const vyr_style_pool_t* sp, uint16_t style) {
  if (!sp || style >= sp->count) return false;
  const vyr_style_t* s = &sp->entries[style];
  return (s->background_color >> 24) != 0 || (s->border_thickness > 0 && (s->border_color >> 24) != 0);
}

/* ── Color authoring ───────────────────────────────────────────────────────
 * vyr stores colors in the drawing layer's native byte order — the same value
 * gui_color_t.full holds (0xAARRGGBB on little-endian) — so a stored color
 * blits with no channel swap (vyr_renderer's unpack is the inverse of this).
 * Spelled out here, not via GUI_COLOR_ARGB, so color literals don't depend on
 * gui_types. VYR_RGB is VYR_ARGB with full alpha. */
#define VYR_ARGB(a, r, g, b) ( ((uint32_t)(uint8_t)(a) << 24) | ((uint32_t)(uint8_t)(r) << 16) \
                             | ((uint32_t)(uint8_t)(g) <<  8) |  (uint32_t)(uint8_t)(b) )
#define VYR_RGB(r, g, b)     VYR_ARGB(0xFF, (r), (g), (b))

/* Text-measure injection: keeps the solver host-side but testable headless.
 * The default (vyr_use_font) wraps gui_font_ttf_measure_utf8; tests inject a
 * fake. out_w/out_h are the single-line pixel extents of the run. */
typedef void (*vyr_measure_fn)(void* font, const char* text, uint16_t len,
                               uint8_t size, int16_t* out_w, int16_t* out_h);

/* Resolve a borrowed-text guest offset to a host pointer (the host bridge sets
 * it; NULL ⇒ text is already a host pointer, e.g. native demos/tests). Keeps
 * node->text a stable guest offset so the whole-pool handoff round-trip — which
 * dominated frontend-bound frames on in-order targets — is gone. */
typedef const char* (*vyr_resolve_fn)(void* ud, uint32_t off, uint32_t len);

/* ── Command IR (host-internal; emit → renderer) ────────────────────────── */
typedef enum {
  VYR_CMD_FILL_RECT = 1,   /* bg + border from style, + per-node override/alpha */
  VYR_CMD_DRAW_TEXT,
  VYR_CMD_PUSH_CLIP,       /* scissor push (scroll-clip viewport) */
  VYR_CMD_POP_CLIP,
  VYR_CMD_ERROR,           /* out-of-band overflow sentinel (not a drawing primitive) */
  VYR_CMD_SLICE,           /* foreign paint: replay a registered draw-IR slice */
  VYR_CMD_LAYER_BEGIN,     /* following commands draw into a layer over the box */
  VYR_CMD_LAYER_END,       /* composite it (the BEGIN carries opacity + blend mode) */
  VYR_CMD_SUB_PUSH,        /* a scroll's sub-unit residual: what follows moves (dx, dy) surface px */
  VYR_CMD_SUB_POP,         /* ... until here */
} vyr_cmd_type_t;

/* Slice phases — MAIN paints before the node's children, POST after them
 * (inside the same clip), which is the ordering every retained UI needs for
 * scrollbars/overlays drawn by the owning node on top of its own content.
 * HOST_MAIN / HOST_POST are the store's slots for a native painter's own part of
 * a node whose client records the rest in MAIN / POST (vyr_slice_put only: a
 * client's record can name MAIN or POST, nothing else). */
enum { VYR_SLICE_MAIN = 0, VYR_SLICE_POST = 1, VYR_SLICE_HOST_MAIN = 2, VYR_SLICE_HOST_POST = 3,
       VYR_SLICE_PHASES = 4 };

typedef struct { uint8_t type; uint8_t len_words; uint16_t id; } vyr_cmd_hdr_t;

typedef struct {
  vyr_cmd_hdr_t hdr;
  int16_t  x, y, w, h;
  uint16_t style;            /* index into the style pool */
  uint8_t  opacity;          /* 255 = opaque */
  uint8_t  _pad;
  uint32_t color_override;   /* 0 = use the style background color */
} vyr_cmd_rect_t;

typedef struct {
  vyr_cmd_hdr_t hdr;
  int16_t  x, y, w, h;       /* text box (screen) */
  uint16_t style;
  uint8_t  font_size;
  uint8_t  opacity;
  uint16_t text_len;
  uint16_t _pad;             /* VYR_TEXT_* bits */
  uint32_t color_override;   /* 0 = use the style text color */
  const char* text;          /* borrowed (host-internal stream) */
} vyr_cmd_text_t;
#define VYR_TEXT_ICON      0x1u   /* icon glyphs only: drawn with their ink in the middle of the box, both ways  */
#define VYR_TEXT_ON_CIRCLE 0x2u   /* ... the box a circle's (the renderer draws it 2r+1 across: an even side less one) */
#define VYR_TEXT_ELLIPSIS  0x4u   /* wider than its box: cut where "..." still fits, and that drawn after it (VYR_TXF_ELLIPSIS) */

/* Icons centred (VY_UI_ICON_CENTER): a label that is only icon glyphs (the face's FontAwesome symbols, U+F000..U+F8FF)
 * is drawn with its ink in the middle of its box both ways (vyr_renderer.h), not on the text baseline from the box's
 * left -- the box its parent's content when it is a button's only child (vyr__icon_centre_box). The icons' ink sits
 * off their line's middle (a minus all above the baseline) and off their advance, and the layout centres in whole
 * dp, which put them up to 2-3 px off the middle of a button on scaled glass. Off: every label on the baseline. */
#ifndef VY_UI_ICON_CENTER
#define VY_UI_ICON_CENTER 1
#endif
#if VY_UI_ICON_CENTER
/* The text is one or more icon glyphs and nothing else: each a 3-byte UTF-8 U+F000..U+F8FF (EF 80..A3 xx). */
static inline bool vyr_text_icons_only(const char* t, uint32_t n) {
  if (!t || !n || n % 3u) return false;
  for (uint32_t i = 0; i < n; i += 3u) {
    const uint8_t a = (uint8_t)t[i], b = (uint8_t)t[i + 1], c = (uint8_t)t[i + 2];
    if (a != 0xEFu || b < 0x80u || b > 0xA3u || (c & 0xC0u) != 0x80u) return false;
  }
  return true;
}
#endif

typedef struct {
  vyr_cmd_hdr_t hdr;
  int16_t x, y, w, h;        /* clip rect (screen) */
} vyr_cmd_clip_t;

/* SUB_PUSH (VY_UI_GUEST_SCALE): a scroll-clip node's children, inside its PUSH_CLIP, drawn (dx, dy)
 * surface pixels from their boxes' images -- the part of a scroll offset finer than a unit (a guest
 * in dp at a scale of 2 or more). Nests: the shifts add. SUB_POP carries no payload. */
typedef struct {
  vyr_cmd_hdr_t hdr;
  int16_t dx, dy;
} vyr_cmd_sub_t;

typedef struct {
  vyr_cmd_hdr_t hdr;
  int16_t x, y, w, h;        /* layer area (screen): the node's box grown by its overhang */
  uint8_t opa;               /* composite opacity */
  uint8_t blend_mode;        /* GUI_BLEND_* */
  uint16_t _pad;
} vyr_cmd_layer_t;

/* Foreign-paint command: the renderer looks the slice up in the host-owned
 * store by (id, generation, phase) and replays its ops with (x,y) as the
 * origin, clipped to the node box grown by ext_draw. Carrying the generation
 * means a slice registered for a since-recycled slot can never paint. */
typedef struct {
  vyr_cmd_hdr_t hdr;
  int16_t  x, y, w, h;       /* node box (screen) — the replay origin is (x,y) */
  uint8_t  phase;            /* VYR_SLICE_MAIN | VYR_SLICE_POST */
  uint8_t  opacity;          /* carried for parity; slices bake their own alpha */
  uint16_t generation;       /* node generation at emit time */
  uint16_t ext_draw;         /* paint overhang, already clamped */
  uint16_t _pad;
} vyr_cmd_slice_t;

/* A scroll's sub-unit residual (ctx v3 tail): node `id`'s children are drawn
 * rx / ry device pixels right / down of their unit places -- its in-flow
 * children; its floating ones stay with the viewport (vyr_set_scroll's rule)
 * unless VYR_SUBF_FLOATING says they move too, all but `pin` (a list whose
 * items are floating slots, and its thumb). Guest-written, host READ-only and
 * validated. */
typedef struct { vyr_id_t id; uint8_t rx, ry; vyr_id_t pin; uint8_t flags; uint8_t _pad; } vyr_sub_t;
#define VYR_SUBF_FLOATING 0x01u
#ifndef VYR_SUB_CAP
#define VYR_SUB_CAP 8             /* scrolls with a residual at once (one per gesture; nesting) */
#endif

/* ── Context — bundles the pool, free list, roots, and dirty lists ──────────
 * Every pointer is a {ptr,u32,u64} union so the struct is layout-identical on
 * wasm32 (guest) and host64; the handoff (vyr_handoff.c) resolves pool/styles
 * to host pointers and the host overrides measure/font/cmd_buf with its own. */
typedef struct vyr_ctx {
  /* The layout's name, first: VYR_CTX_ABI, and this struct's size as the client was built with it. The host reads
   * these two before anything else of a client's context and takes no context that says otherwise (a client built
   * for another layout is refused when it registers -- vyr_handoff_abi_ok). Set by vyr_init. */
  uint32_t    abi;
  uint32_t    ctx_bytes;
  union { vyr_node_t* pool; uint32_t pool_u32; uint64_t pool_u64; };
  vyr_id_t    cap;
  vyr_id_t    free_head;
  vyr_id_t    live_count;
  vyr_id_t    roots[VYR_MAX_ROOTS];
  uint8_t     root_count;
  /* dual dirty lists (host consumes them in vyr_tick) */
  vyr_id_t    dirty_layout[VYR_MAX_DIRTY];
  uint16_t    dirty_layout_n;
  vyr_id_t    dirty_paint[VYR_MAX_DIRTY];
  uint16_t    dirty_paint_n;
  bool        all_dirty;
  /* dirty region — shared across the seam (guest set_offset + host build) */
  vyr_region_t region;
  /* config consumed by later phases */
  union { vyr_style_pool_t* styles; uint32_t styles_u32; uint64_t styles_u64; };
  int16_t     screen_w, screen_h;
  union { vyr_measure_fn measure; uint32_t measure_u32; uint64_t measure_u64; };  /* host-owned */
  union { void* font; uint32_t font_u32; uint64_t font_u64; };                    /* host-owned */
  /* command IR buffer (emit writes; renderer consumes) — host-owned */
  union { uint8_t* cmd_buf; uint32_t cmd_buf_u32; uint64_t cmd_buf_u64; };
  uint32_t    cmd_cap;
  uint32_t    cmd_len;
  /* Borrowed text stays a guest offset in each TEXT ENTRY (vyr_set_text writes
   * it); a host pass that derefs text resolves it on demand via this hook.
   * Host-set, never written back, so geometry-only frames (scroll/balls)
   * touch no text. */
  union { vyr_resolve_fn resolve_text; uint32_t resolve_text_u32; uint64_t resolve_text_u64; };
  union { void* resolve_ud; uint32_t resolve_ud_u32; uint64_t resolve_ud_u64; };
  /* Slab byte size + the two watermarks of the runtime carve. `cap` (above)
   * is the NODE high-water count; text entries grow down from the tail —
   * entry j lives at offset (buf_bytes & ~7) - (j+1)*sizeof(vyr_text_t).
   * No cached text pointer: both sides derive addresses from pool+buf_bytes,
   * so the handoff resolves exactly one span. */
  uint32_t    buf_bytes;
  uint16_t    text_hi;        /* text bump watermark (entries ever allocated) */
  vyr_id_t    text_free;      /* free-list head; VYR_NONE = none freed yet */
  uint8_t     oom;            /* set when an alloc failed (buffer full) — clay parity */
  /* Widget back-refs (vyr_set_user): the CLIENT's own array, `users_cap` entries of it, given to vyr_init -- a
   * node carries an index into it (user_idx; 0 = none, so the array holds users_cap - 1 widgets). Client-side input
   * dispatch only. The host has no use for it and NEVER follows the pointer: it is not resolved at the handoff, and
   * while the host owns a client's context `users` and `users_cap` are zero -- vyr_handoff_resolve parks the
   * client's two values in the fields beside them (plain numbers nothing reads as an address) and
   * vyr_handoff_unresolve puts them back -- so no code that runs then can reach through a value the client chose.
   * Freed slots chain through the entries (the next index, as a pointer's bits). */
  union { void** users; uint32_t users_u32; uint64_t users_u64; };
  uint64_t    users_parked;      /* the host's: `users` while it owns the context (0 otherwise) */
  uint16_t    users_cap;         /* entries in `users` (0: no table -- every attach fails and sets oom) */
  uint16_t    users_cap_parked;  /* the host's: `users_cap` while it owns the context */
  uint16_t    user_n;            /* bump watermark (starts at 1; 0 = none) */
  uint16_t    user_free;         /* free-list head; 0 = none freed yet */

  /* ── ABI v2 tail — APPEND ONLY ────────────────────────────────────────────
   * Everything below is optional: a guest built against v1 leaves it zeroed
   * and every host path falls back to the v1 behaviour. Fields the host WRITES
   * (the changed list, the solved flag) are outputs of the mid-tick solve; the
   * host never reads them back for control, so a guest scribbling on them can
   * only confuse itself. */
  /* Set by vyr_init to VYR_CTX_TAIL_MAGIC, and the ONLY way the host can tell
   * that this tail exists at all.
   *
   * A guest built against the v1 layout has a ctx that simply ENDS here, and
   * everything below is other guest data. The host resolves the full v2 span
   * (it has no idea which it is given), so reading past a v1 ctx is harmless —
   * but WRITING past it is not: resolving the ext pointer alone stores eight
   * bytes over whatever the guest keeps after its ctx, every frame. When that
   * happened to be the node pool, the links went wild, handoff validation
   * rejected the tree, and the guest rendered nothing while the log said only
   * "validate FAILED". So the host reads this first and leaves the whole tail
   * alone unless the guest put it there. */
  uint32_t    tail_magic;
  /* Nonzero: the ext array is SPARSE -- only a node whose record has VYR_EXTF_SLICE
   * set has an ext record at all; every other node is laid out and painted as
   * in a context without the array. For a plain vyr client that wants one or
   * two slice-painted nodes (a picture) without the rest of its tree moving to
   * the ext rules (a zeroed record is not "no record": hidden nodes keep their
   * boxes, cross gaps and content sizes are the client's). 0 (every guest that
   * predates the field: it was padding): every node has its record.
   * VYR_EXT_SPARSE_FLAGS (VY_VYR_EXT_FLAGS): sparse, and `ext` is not records at all but ONE BYTE a node -- its
   * VYR_EXTF_SLICE / _HAS_POST / _COVERS bits, which is all a client that only marks slice-painted nodes ever
   * writes (56 bytes a node become one). A marked node reads as a record of those flags and nothing else. */
  uint32_t    ext_sparse;     /* (also keeps the union below 8-aligned) */
  union { vyr_node_ext_t* ext; uint32_t ext_u32; uint64_t ext_u64; };
  /* Nodes whose box changed in the last host solve — the client mirrors just
   * these instead of walking its whole tree. Overflow is not an error: the
   * flag says "list truncated, re-scan". */
  vyr_id_t    changed[VYR_CHANGED_CAP];
  uint16_t    changed_n;
  uint8_t     changed_overflow;
  uint8_t     layout_solved;  /* set by a mid-tick solve; the post-tick pipeline
                               * then skips its own layout pass. Cleared at commit. */
  uint16_t    solve_calls;    /* solves consumed this tick (budget diagnostics) */
  uint16_t    oracle;         /* host-set diagnostics request (VYR_ORACLE_*);
                               * 0 in normal operation, so a client never pays */
  /* Grid track templates (VYR_GRID_* encoding), shared by every grid
   * container; each container's ext names its slices. Host READ-only,
   * resolved and bounds-checked like the ext array. */
  uint16_t    grid_pool_n;    /* entries in grid_pool (<= VYR_GRID_POOL_MAX) */
  uint16_t    _tail_pad2;
  /* VYR_CTX_TAIL3_MAGIC when this context holds the v3 block (vyr_init sets
   * it); 0 in a guest built before it (it was padding, zeroed by vyr_init).
   * (Also keeps the union below 8-aligned.) */
  uint32_t    tail3_at;
  union { int16_t* grid_pool; uint32_t grid_pool_u32; uint64_t grid_pool_u64; };
} vyr_ctx_t;

/* ── The v3 block (sub-unit scroll, VY_UI_GUEST_SCALE) ────────────────────────
 * A guest drawing in dp at a scale of 2 or more has two or more device pixels
 * per unit, so a drag of one pixel would move its content by none or by a
 * whole unit. The host says how many pixels a unit has and where in its unit
 * the pointer is; a scroll keeps its offset in those pixels and tells the host
 * the part finer than a unit, which the renderer applies to its children.
 *
 * The context does not grow for it: vyr_ctx_t is embedded first in other
 * guest structures the host reads past it (vlv_ctx_t, test probes), so a
 * bigger one would move their fields under every guest built before. The
 * block lives in the last entries of a v3 context's changed list instead, and
 * the host's list then stops short of them (vyr__changed_cap) -- a list cut
 * short is already a state the client handles (changed_overflow). */
typedef struct {
  uint8_t   sub_steps;        /* host-written: device pixels per unit of scroll (>= 2); else whole units */
  uint8_t   ptr_sub_x, ptr_sub_y; /* host-written: the pointer's pixel within its unit (< sub_steps) */
  uint8_t   sub_n;            /* guest: entries in sub[] */
  vyr_sub_t sub[VYR_SUB_CAP]; /* guest: residuals, host READ-only (vyr__sub_of validates) */
} vyr_tail3_t;
#define VYR_TAIL3_IDS ((uint16_t)((sizeof(vyr_tail3_t) + sizeof(vyr_id_t) - 1u) / sizeof(vyr_id_t)))
_Static_assert(_Alignof(vyr_tail3_t) <= _Alignof(vyr_id_t), "the v3 block sits in the changed list");
_Static_assert(VYR_TAIL3_IDS * 4 <= VYR_CHANGED_CAP, "the v3 block leaves most of the changed list");

/* Bits of ctx->oracle. Set by a host running a correctness harness; a client
 * that understands one runs the corresponding self-check after each frame. */
#define VYR_ORACLE_MIRROR 0x0001u  /* client coords must equal node boxes */
#define VYR_ORACLE_CAPLOG 0x0002u  /* client logs every paint capture (node, phase, box) */

/* The context's layout, in its first word: 'VYR4'. (Layouts before it had the pool's address there, and their widget
 * back-refs in a fixed array inside the context.) Any change to what the host reads or writes of vyr_ctx_t, or to
 * where it lies, gets a new value here -- and clients built before it are refused when they register. The build holds
 * every shared field to its place under one value: vyr_abi_table.h. */
#define VYR_CTX_ABI 0x56595234u
/* 'VYR2' — a value the bytes after a v1 ctx are overwhelmingly unlikely to hold. */
#define VYR_CTX_TAIL_MAGIC 0x56595232u
/* 'VYR3' — the v3 tail (sub-unit scroll). */
#define VYR_CTX_TAIL3_MAGIC 0x56595233u

/* The context is shared memory: one size on wasm32 and host64 -- and a change of it is a change of VYR_CTX_ABI. */
_Static_assert(sizeof(vyr_ctx_t) == 1080, "vyr_ctx_t must be 1080B on wasm32 AND host64 (a new size: a new VYR_CTX_ABI)");
/* Is this context of the layout this build knows? The host asks before anything else of a client's context. */
static inline bool vyr_ctx_abi_ok(const vyr_ctx_t* c) {
  return c && c->abi == VYR_CTX_ABI && c->ctx_bytes == (uint32_t)sizeof(vyr_ctx_t);
}
/* Does this ctx carry the v2 tail? Every host read AND write below the magic
 * must be guarded by this; a guest that predates the tail has other data there. */
static inline bool vyr_ctx_has_tail(const vyr_ctx_t* c) {
  return c && c->tail_magic == VYR_CTX_TAIL_MAGIC;
}
/* The v3 block: every read and write of it goes behind this. */
static inline bool vyr_ctx_has_tail3(const vyr_ctx_t* c) {
  return vyr_ctx_has_tail(c) && c->tail3_at == VYR_CTX_TAIL3_MAGIC;
}
/* The v3 block (the changed list's last VYR_TAIL3_IDS entries), or NULL. */
static inline vyr_tail3_t* vyr__tail3(const vyr_ctx_t* c) {
  return vyr_ctx_has_tail3(c) ? (vyr_tail3_t*)(void*)&((vyr_ctx_t*)c)->changed[VYR_CHANGED_CAP - VYR_TAIL3_IDS] : 0;
}
/* How many entries the host's changed list may take (short of the v3 block). */
static inline uint16_t vyr__changed_cap(const vyr_ctx_t* c) {
  return (uint16_t)(vyr_ctx_has_tail3(c) ? VYR_CHANGED_CAP - VYR_TAIL3_IDS : VYR_CHANGED_CAP);
}
/* Device pixels per unit of scroll (2 or more), or 1: whole units (no v3 tail,
 * a scale under 2, a host without VY_UI_GUEST_SCALE). */
static inline uint8_t vyr_sub_steps(const vyr_ctx_t* c) {
  const vyr_tail3_t* t = vyr__tail3(c);
  return (t && t->sub_steps >= 2) ? t->sub_steps : (uint8_t)1;
}
/* Forget node `id`'s residual (guest side: its node freed, or back to whole units). */
static inline void vyr__sub_drop(vyr_ctx_t* c, vyr_id_t id) {
  vyr_tail3_t* t = vyr__tail3(c);
  if (!t) return;
  uint8_t n = t->sub_n < VYR_SUB_CAP ? t->sub_n : (uint8_t)VYR_SUB_CAP;
  for (uint8_t i = 0; i < n; i++)
    if (t->sub[i].id == id) { t->sub[i] = t->sub[n - 1]; t->sub_n = (uint8_t)(n - 1); return; }
}
/* Node `id`'s residual entry, or NULL (none, or whole units). */
static inline const vyr_sub_t* vyr__sub_entry(const vyr_ctx_t* c, vyr_id_t id) {
  if (vyr_sub_steps(c) < 2) return 0;
  const vyr_tail3_t* t = vyr__tail3(c);
  const uint8_t n = t->sub_n < VYR_SUB_CAP ? t->sub_n : (uint8_t)VYR_SUB_CAP;
  for (uint8_t i = 0; i < n; i++)
    if (t->sub[i].id == id) return &t->sub[i];
  return 0;
}
/* Node `id`'s residual, each below vyr_sub_steps (a larger value is cut to the
 * largest valid one); false when it has none. The host reads it at emit, after
 * rewriting sub_steps itself, so a guest's scribble cannot move content further
 * than a unit. */
static inline bool vyr__sub_of(const vyr_ctx_t* c, vyr_id_t id, int16_t* rx, int16_t* ry) {
  const vyr_sub_t* e = vyr__sub_entry(c, id);
  if (!e) return false;
  const uint8_t k = vyr_sub_steps(c);
  *rx = (int16_t)(e->rx < k ? e->rx : k - 1);
  *ry = (int16_t)(e->ry < k ? e->ry : k - 1);
  return *rx || *ry;
}
/* Does scroll `id`'s residual move its direct child `ch`? An in-flow child
 * always; a floating one only when the scroll asked (VYR_SUBF_FLOATING) and it
 * is not the pin. (Whether there is a residual at all: vyr__sub_of.) */
static inline bool vyr__sub_moves(const vyr_ctx_t* c, vyr_id_t id, vyr_id_t ch) {
  if (ch >= c->cap || !c->pool[ch].flags.floating) return true;
  const vyr_sub_t* e = vyr__sub_entry(c, id);
  return e && (e->flags & VYR_SUBF_FLOATING) && e->pin != ch;
}

/* Node i's ext record, or NULL when the client did not opt in. Every solver
 * call site is `const vyr_node_ext_t* e = vyr__ext(c, id); if (e) {...} else
 * {legacy}` so the no-ext path stays byte-identical. */
static inline const vyr_node_ext_t* vyr__ext(const vyr_ctx_t* c, vyr_id_t id) {
  if (!vyr_ctx_has_tail(c)) return 0;
  if (!(c && c->ext && id < c->cap)) return 0;
#if VY_VYR_EXT_FLAGS
  if (c->ext_sparse == VYR_EXT_SPARSE_FLAGS) {   /* a byte a node: the record its flags stand for */
    static const vyr_node_ext_t k_rec[(VYR_EXT_FLAGS_MASK + 1u) / 2u] = {   /* (SLICE is bit 0, and set in each) */
      { .flags = 1 }, { .flags = 3 }, { .flags = 5 }, { .flags = 7 },
    };
    const uint8_t f = (uint8_t)(((const uint8_t*)(const void*)c->ext)[id] & VYR_EXT_FLAGS_MASK);
    return (f & VYR_EXTF_SLICE) ? &k_rec[f >> 1] : 0;
  }
#endif
  const vyr_node_ext_t* e = &c->ext[id];
  if (c->ext_sparse && !(e->flags & VYR_EXTF_SLICE)) return 0;
  return e;
}
/* A grid container's track template slice, or NULL when it is not usable
 * (no pool, out of the pool's bounds, more tracks than the solver handles). */
static inline const int16_t* vyr__grid_tracks(const vyr_ctx_t* c, uint16_t at, uint8_t n) {
  if (!vyr_ctx_has_tail(c) || !c->grid_pool || n == 0 || n > VYR_GRID_TRACKS_MAX) return 0;
  if (c->grid_pool_n > VYR_GRID_POOL_MAX || (uint32_t)at + n > c->grid_pool_n) return 0;
  return c->grid_pool + at;
}
/* Clamped paint overhang for a node (0 when there is no ext). */
static inline int16_t vyr__ext_draw(const vyr_ctx_t* c, vyr_id_t id) {
  const vyr_node_ext_t* e = vyr__ext(c, id);
  if (!e) return 0;
  return (int16_t)(e->ext_draw > VYR_EXT_DRAW_MAX ? VYR_EXT_DRAW_MAX : e->ext_draw);
}
/* The rectangle a node confines its children's paint to, when it clips them
 * (scroll_clip or clip_kids): its box — grown by its own overhang when it lets
 * its children overflow. LVGL's OVERFLOW_VISIBLE is not "unclipped": children
 * are clipped to the parent's box plus the parent's ext_draw (and whatever its
 * ancestors clip to), so a label's descender row sitting below an overflow-
 * visible column with no overhang is cut off there, as stock draws it. */
static inline void vyr__kids_clip(const vyr_ctx_t* c, vyr_id_t id,
                                  int16_t* x1, int16_t* y1, int16_t* x2, int16_t* y2) {
  const vyr_node_t* n = &c->pool[id];
  const vyr_node_ext_t* e = vyr__ext(c, id);
  const int16_t g = (e && (e->flags & VYR_EXTF_OVERFLOW_VISIBLE)) ? vyr__ext_draw(c, id) : 0;
  *x1 = (int16_t)(n->x - g);              *y1 = (int16_t)(n->y - g);
  *x2 = (int16_t)(n->x + n->w - 1 + g);   *y2 = (int16_t)(n->y + n->h - 1 + g);
}

/* Text entry j's address: offset-anchored at the slab's 8-aligned tail so the
 * guest and host compute the SAME offset from their own base pointers. */
static inline vyr_text_t* vyr__text_at(const vyr_ctx_t* c, vyr_id_t j) {
  return (vyr_text_t*)((uint8_t*)c->pool + (c->buf_bytes & ~7u)) - 1 - (uint32_t)j;
}
/* Node's text entry (NULL when the node has none / index OOR). */
static inline vyr_text_t* vyr__text(const vyr_ctx_t* c, const vyr_node_t* nd) {
  if (nd->text == VYR_NONE || !c->pool || nd->text >= c->text_hi) return 0;
  return vyr__text_at(c, nd->text);
}

/* Resolve a node's borrowed text to a host pointer (NULL if absent / OOB). The
 * entry field is never overwritten — the bulk handoff text pass is gone. */
static inline const char* vyr__text_ptr(const vyr_ctx_t* c, const vyr_node_t* nd) {
  const vyr_text_t* t = vyr__text(c, nd);
  if (!t || !t->str_u64) return 0;
  if (c->resolve_text)
    return c->resolve_text(c->resolve_ud, (uint32_t)t->str_u64, t->len ? t->len : 1u);
  return t->str;     /* native: already a host pointer */
}

/* A text's single-line ink width, measured here when it is not known yet and kept on its entry. A guest measures
 * nothing (vyr_set_text leaves w 0 for the host), and a label whose box does not come from its text (a set width, a
 * flex share) is never measured by the layout: emit measures what it draws, so the width of the text on the glass is
 * known when the text changes (the region repaints the old ink by it), and the region builder measures a new text it
 * repaints for. No measure function (a guest): 0 stays. */
static inline int16_t vyr__text_w(const vyr_ctx_t* c, const vyr_node_t* nd) {
  vyr_text_t* tx = vyr__text(c, nd);
  if (!tx) return 0;
  if (!tx->w && tx->len && c->measure) {
    const char* t = vyr__text_ptr(c, nd);
    int16_t tw = 0, th = 0;
    if (t) c->measure(c->font, t, tx->len, tx->font, &tw, &th);
    tx->w = tw;
  }
  return tx->w;
}

#if VY_UI_ICON_CENTER
/* An icon label (vyr_text_icons_only) that is the only child of a parent centring it both ways -- a button, an app's
 * icon square: the parent's content box (screen), where the renderer puts the icon's ink, so it lies in the middle of
 * what the parent paints whatever the whole-dp layout and its rounding to pixels did to the label's own box. The
 * emit pass draws it there and the region builder repaints there when the label changes. False: anything else. */
static inline bool vyr__icon_centre_box(const vyr_ctx_t* c, vyr_id_t id, const vyr_node_t* nd, int16_t out[4]) {
  if (nd->parent == VYR_NONE) return false;
  const vyr_node_t* p = &c->pool[nd->parent];
  if (p->first_child != id || p->last_child != id) return false;
  if (p->layout.align != VYR_ALIGN_CENTER || p->layout.justify != VYR_JUSTIFY_CENTER) return false;
  const vyr_text_t* tx = vyr__text(c, nd);
  if (!tx || !tx->len || !vyr_text_icons_only(vyr__text_ptr(c, nd), tx->len)) return false;
  out[0] = (int16_t)(p->x + p->layout.padding.left);
  out[1] = (int16_t)(p->y + p->layout.padding.top);
  out[2] = (int16_t)(p->w - p->layout.padding.left - p->layout.padding.right);
  out[3] = (int16_t)(p->h - p->layout.padding.top - p->layout.padding.bottom);
  return out[2] > 0 && out[3] > 0;
}
#endif

/* Allocate / free a text entry (engine-internal; free chains through .len).
 * A fresh entry comes off the tail bump — fails (oom) if it would collide
 * with the node watermark growing up from the base. */
static inline vyr_id_t vyr__text_alloc(vyr_ctx_t* c) {
  if (!c->pool) return VYR_NONE;
  vyr_id_t i;
  if (c->text_free != VYR_NONE) {
    /* Chained through client-writable entries: past the watermark is not an
     * entry, and following it would write one anywhere below the pool. */
    if (c->text_free >= c->text_hi) { c->text_free = VYR_NONE; c->oom = 1; return VYR_NONE; }
    i = c->text_free; c->text_free = vyr__text_at(c, i)->len;
  }
  else if ((uint32_t)c->cap * sizeof(vyr_node_t)
         + ((uint32_t)c->text_hi + 1u) * sizeof(vyr_text_t) <= (c->buf_bytes & ~7u))
    i = c->text_hi++;
  else { c->oom = 1; return VYR_NONE; }       /* buffer full → node stays textless */
  *vyr__text_at(c, i) = (vyr_text_t){ .str_u64 = 0 };
  return i;
}
static inline void vyr__text_release(vyr_ctx_t* c, vyr_node_t* nd) {
  if (nd->text == VYR_NONE || !c->pool || nd->text >= c->text_hi) { nd->text = VYR_NONE; return; }
  vyr_text_t* t = vyr__text_at(c, nd->text);
  t->str_u64 = 0;                             /* marks free */
  t->len = c->text_free;                      /* chain */
  c->text_free = nd->text;
  nd->text = VYR_NONE;
}

#endif /* VYR_TYPES_H */
