/* vyr_abi_table.h -- made by tools/vyr_abi_table.py: what an app and the system share through a vyr context, of layout
 * 'VYR4' (VYR_CTX_ABI). An app is built once and runs on systems built years later, so nothing here moves under one
 * layout number. A check that fails: either the change is wrong, or it is a new layout -- a new VYR_CTX_ABI
 * (vyr_types.h), and this file made again. A build option that changes one of these (VYR_MAX_STYLES ..) is a change too. */
#ifndef VYR_ABI_TABLE_H
#define VYR_ABI_TABLE_H
#include <stddef.h>
#include "vyr_types.h"
#define VYR_ABI__S(t, n)       _Static_assert(sizeof(t) == (n), #t ": another size, and VYR_CTX_ABI is the same")
#define VYR_ABI__F(t, f, o, n) _Static_assert(offsetof(t, f) == (o) && sizeof(((t*)0)->f) == (n), #t "." #f " moved, and VYR_CTX_ABI is the same")
#define VYR_ABI__V(v, n)       _Static_assert((unsigned)(v) == (n), #v ": another value, and VYR_CTX_ABI is the same")
_Static_assert(VYR_CTX_ABI == 0x56595234u, "a new layout: run tools/vyr_abi_table.py");

VYR_ABI__S(vyr_ctx_t, 1080u);
VYR_ABI__F(vyr_ctx_t, abi, 0u, 4u);
VYR_ABI__F(vyr_ctx_t, ctx_bytes, 4u, 4u);
VYR_ABI__F(vyr_ctx_t, pool_u64, 8u, 8u);
VYR_ABI__F(vyr_ctx_t, cap, 16u, 2u);
VYR_ABI__F(vyr_ctx_t, free_head, 18u, 2u);
VYR_ABI__F(vyr_ctx_t, live_count, 20u, 2u);
VYR_ABI__F(vyr_ctx_t, roots, 22u, 8u);
VYR_ABI__F(vyr_ctx_t, root_count, 30u, 1u);
VYR_ABI__F(vyr_ctx_t, dirty_layout, 32u, 128u);
VYR_ABI__F(vyr_ctx_t, dirty_layout_n, 160u, 2u);
VYR_ABI__F(vyr_ctx_t, dirty_paint, 162u, 128u);
VYR_ABI__F(vyr_ctx_t, dirty_paint_n, 290u, 2u);
VYR_ABI__F(vyr_ctx_t, all_dirty, 292u, 1u);
VYR_ABI__F(vyr_ctx_t, region, 294u, 130u);
VYR_ABI__F(vyr_ctx_t, styles_u64, 424u, 8u);
VYR_ABI__F(vyr_ctx_t, screen_w, 432u, 2u);
VYR_ABI__F(vyr_ctx_t, screen_h, 434u, 2u);
VYR_ABI__F(vyr_ctx_t, measure_u64, 440u, 8u);
VYR_ABI__F(vyr_ctx_t, font_u64, 448u, 8u);
VYR_ABI__F(vyr_ctx_t, cmd_buf_u64, 456u, 8u);
VYR_ABI__F(vyr_ctx_t, cmd_cap, 464u, 4u);
VYR_ABI__F(vyr_ctx_t, cmd_len, 468u, 4u);
VYR_ABI__F(vyr_ctx_t, resolve_text_u64, 472u, 8u);
VYR_ABI__F(vyr_ctx_t, resolve_ud_u64, 480u, 8u);
VYR_ABI__F(vyr_ctx_t, buf_bytes, 488u, 4u);
VYR_ABI__F(vyr_ctx_t, text_hi, 492u, 2u);
VYR_ABI__F(vyr_ctx_t, text_free, 494u, 2u);
VYR_ABI__F(vyr_ctx_t, oom, 496u, 1u);
VYR_ABI__F(vyr_ctx_t, users_u64, 504u, 8u);
VYR_ABI__F(vyr_ctx_t, users_parked, 512u, 8u);
VYR_ABI__F(vyr_ctx_t, users_cap, 520u, 2u);
VYR_ABI__F(vyr_ctx_t, users_cap_parked, 522u, 2u);
VYR_ABI__F(vyr_ctx_t, user_n, 524u, 2u);
VYR_ABI__F(vyr_ctx_t, user_free, 526u, 2u);
VYR_ABI__F(vyr_ctx_t, tail_magic, 528u, 4u);
VYR_ABI__F(vyr_ctx_t, ext_sparse, 532u, 4u);
VYR_ABI__F(vyr_ctx_t, ext_u64, 536u, 8u);
VYR_ABI__F(vyr_ctx_t, changed, 544u, 512u);
VYR_ABI__F(vyr_ctx_t, changed_n, 1056u, 2u);
VYR_ABI__F(vyr_ctx_t, changed_overflow, 1058u, 1u);
VYR_ABI__F(vyr_ctx_t, layout_solved, 1059u, 1u);
VYR_ABI__F(vyr_ctx_t, solve_calls, 1060u, 2u);
VYR_ABI__F(vyr_ctx_t, oracle, 1062u, 2u);
VYR_ABI__F(vyr_ctx_t, grid_pool_n, 1064u, 2u);
VYR_ABI__F(vyr_ctx_t, tail3_at, 1068u, 4u);
VYR_ABI__F(vyr_ctx_t, grid_pool_u64, 1072u, 8u);

VYR_ABI__S(vyr_node_t, 72u);
VYR_ABI__F(vyr_node_t, parent, 0u, 2u);
VYR_ABI__F(vyr_node_t, first_child, 2u, 2u);
VYR_ABI__F(vyr_node_t, last_child, 4u, 2u);
VYR_ABI__F(vyr_node_t, prev_sibling, 6u, 2u);
VYR_ABI__F(vyr_node_t, next_sibling, 8u, 2u);
VYR_ABI__F(vyr_node_t, text, 10u, 2u);
VYR_ABI__F(vyr_node_t, layout, 12u, 26u);
VYR_ABI__F(vyr_node_t, scroll_x, 38u, 2u);
VYR_ABI__F(vyr_node_t, scroll_y, 40u, 2u);
VYR_ABI__F(vyr_node_t, x, 42u, 2u);
VYR_ABI__F(vyr_node_t, y, 44u, 2u);
VYR_ABI__F(vyr_node_t, w, 46u, 2u);
VYR_ABI__F(vyr_node_t, h, 48u, 2u);
VYR_ABI__F(vyr_node_t, old_x, 50u, 2u);
VYR_ABI__F(vyr_node_t, old_y, 52u, 2u);
VYR_ABI__F(vyr_node_t, old_w, 54u, 2u);
VYR_ABI__F(vyr_node_t, old_h, 56u, 2u);
VYR_ABI__F(vyr_node_t, style, 58u, 2u);
VYR_ABI__F(vyr_node_t, user_idx, 60u, 2u);
VYR_ABI__F(vyr_node_t, generation, 62u, 2u);
VYR_ABI__F(vyr_node_t, color_override, 64u, 4u);
VYR_ABI__F(vyr_node_t, opacity, 68u, 1u);
VYR_ABI__F(vyr_node_t, flags, 69u, 1u);

VYR_ABI__S(vyr_layout_t, 26u);
VYR_ABI__F(vyr_layout_t, flex_dir, 0u, 1u);
VYR_ABI__F(vyr_layout_t, justify, 1u, 1u);
VYR_ABI__F(vyr_layout_t, align, 2u, 1u);
VYR_ABI__F(vyr_layout_t, wrap, 3u, 1u);
VYR_ABI__F(vyr_layout_t, flex_grow, 4u, 2u);
VYR_ABI__F(vyr_layout_t, flex_basis, 6u, 2u);
VYR_ABI__F(vyr_layout_t, width, 8u, 2u);
VYR_ABI__F(vyr_layout_t, height, 10u, 2u);
VYR_ABI__F(vyr_layout_t, gap, 12u, 2u);
VYR_ABI__F(vyr_layout_t, offset_x, 14u, 2u);
VYR_ABI__F(vyr_layout_t, offset_y, 16u, 2u);
VYR_ABI__F(vyr_layout_t, padding, 18u, 8u);

VYR_ABI__S(vyr_padding_t, 8u);
VYR_ABI__F(vyr_padding_t, left, 0u, 2u);
VYR_ABI__F(vyr_padding_t, right, 2u, 2u);
VYR_ABI__F(vyr_padding_t, top, 4u, 2u);
VYR_ABI__F(vyr_padding_t, bottom, 6u, 2u);

VYR_ABI__S(vyr_text_t, 24u);
VYR_ABI__F(vyr_text_t, str_u64, 0u, 8u);
VYR_ABI__F(vyr_text_t, hash, 8u, 4u);
VYR_ABI__F(vyr_text_t, w, 12u, 2u);
VYR_ABI__F(vyr_text_t, old_w, 14u, 2u);
VYR_ABI__F(vyr_text_t, len, 16u, 2u);
VYR_ABI__F(vyr_text_t, font, 18u, 1u);
VYR_ABI__F(vyr_text_t, _rsvd, 19u, 1u);

VYR_ABI__S(vyr_node_ext_t, 56u);
VYR_ABI__F(vyr_node_ext_t, x, 0u, 2u);
VYR_ABI__F(vyr_node_ext_t, y, 2u, 2u);
VYR_ABI__F(vyr_node_ext_t, min_w, 4u, 2u);
VYR_ABI__F(vyr_node_ext_t, max_w, 6u, 2u);
VYR_ABI__F(vyr_node_ext_t, min_h, 8u, 2u);
VYR_ABI__F(vyr_node_ext_t, max_h, 10u, 2u);
VYR_ABI__F(vyr_node_ext_t, margin_l, 12u, 2u);
VYR_ABI__F(vyr_node_ext_t, margin_r, 14u, 2u);
VYR_ABI__F(vyr_node_ext_t, margin_t, 16u, 2u);
VYR_ABI__F(vyr_node_ext_t, margin_b, 18u, 2u);
VYR_ABI__F(vyr_node_ext_t, intrinsic_w, 20u, 2u);
VYR_ABI__F(vyr_node_ext_t, intrinsic_h, 22u, 2u);
VYR_ABI__F(vyr_node_ext_t, ext_draw, 24u, 2u);
VYR_ABI__F(vyr_node_ext_t, pct, 26u, 2u);
VYR_ABI__F(vyr_node_ext_t, align, 28u, 1u);
VYR_ABI__F(vyr_node_ext_t, layout_kind, 29u, 1u);
VYR_ABI__F(vyr_node_ext_t, flags, 30u, 1u);
VYR_ABI__F(vyr_node_ext_t, flags2, 31u, 1u);
VYR_ABI__F(vyr_node_ext_t, paint_l, 32u, 2u);
VYR_ABI__F(vyr_node_ext_t, paint_t, 34u, 2u);
VYR_ABI__F(vyr_node_ext_t, paint_r, 36u, 2u);
VYR_ABI__F(vyr_node_ext_t, paint_b, 38u, 2u);
VYR_ABI__F(vyr_node_ext_t, gap_cross, 40u, 2u);
VYR_ABI__F(vyr_node_ext_t, layer_opa, 42u, 1u);
VYR_ABI__F(vyr_node_ext_t, layer_blend, 43u, 1u);
VYR_ABI__F(vyr_node_ext_t, grid_cols_at, 44u, 2u);
VYR_ABI__F(vyr_node_ext_t, grid_rows_at, 46u, 2u);
VYR_ABI__F(vyr_node_ext_t, grid_cols_n, 48u, 1u);
VYR_ABI__F(vyr_node_ext_t, grid_rows_n, 49u, 1u);
VYR_ABI__F(vyr_node_ext_t, grid_place, 50u, 1u);
VYR_ABI__F(vyr_node_ext_t, grid_cell_align, 51u, 1u);
VYR_ABI__F(vyr_node_ext_t, grid_col, 52u, 1u);
VYR_ABI__F(vyr_node_ext_t, grid_col_span, 53u, 1u);
VYR_ABI__F(vyr_node_ext_t, grid_row, 54u, 1u);
VYR_ABI__F(vyr_node_ext_t, grid_row_span, 55u, 1u);

VYR_ABI__S(vyr_style_t, 16u);
VYR_ABI__F(vyr_style_t, background_color, 0u, 4u);
VYR_ABI__F(vyr_style_t, border_color, 4u, 4u);
VYR_ABI__F(vyr_style_t, text_color, 8u, 4u);
VYR_ABI__F(vyr_style_t, corner_radius, 12u, 2u);
VYR_ABI__F(vyr_style_t, border_thickness, 14u, 2u);

VYR_ABI__S(vyr_style_pool_t, 1028u);
VYR_ABI__F(vyr_style_pool_t, entries, 0u, 1024u);
VYR_ABI__F(vyr_style_pool_t, count, 1024u, 2u);

VYR_ABI__S(vyr_region_t, 130u);
VYR_ABI__F(vyr_region_t, rects, 0u, 128u);
VYR_ABI__F(vyr_region_t, count, 128u, 1u);

VYR_ABI__S(vyr_rrect_t, 8u);
VYR_ABI__F(vyr_rrect_t, x1, 0u, 2u);
VYR_ABI__F(vyr_rrect_t, y1, 2u, 2u);
VYR_ABI__F(vyr_rrect_t, x2, 4u, 2u);
VYR_ABI__F(vyr_rrect_t, y2, 6u, 2u);

VYR_ABI__S(vyr_sub_t, 8u);
VYR_ABI__F(vyr_sub_t, id, 0u, 2u);
VYR_ABI__F(vyr_sub_t, rx, 2u, 1u);
VYR_ABI__F(vyr_sub_t, ry, 3u, 1u);
VYR_ABI__F(vyr_sub_t, pin, 4u, 2u);
VYR_ABI__F(vyr_sub_t, flags, 6u, 1u);

VYR_ABI__S(vyr_tail3_t, 68u);
VYR_ABI__F(vyr_tail3_t, sub_steps, 0u, 1u);
VYR_ABI__F(vyr_tail3_t, ptr_sub_x, 1u, 1u);
VYR_ABI__F(vyr_tail3_t, ptr_sub_y, 2u, 1u);
VYR_ABI__F(vyr_tail3_t, sub_n, 3u, 1u);
VYR_ABI__F(vyr_tail3_t, sub, 4u, 64u);

VYR_ABI__S(vy_gui_tdesc_t, 12u);
VYR_ABI__F(vy_gui_tdesc_t, text, 0u, 4u);
VYR_ABI__F(vy_gui_tdesc_t, style, 4u, 2u);
VYR_ABI__F(vy_gui_tdesc_t, text_len, 6u, 2u);
VYR_ABI__F(vy_gui_tdesc_t, depth, 8u, 1u);
VYR_ABI__F(vy_gui_tdesc_t, lay, 9u, 1u);
VYR_ABI__F(vy_gui_tdesc_t, font, 10u, 1u);
VYR_ABI__F(vy_gui_tdesc_t, flags, 11u, 1u);

VYR_ABI__S(vy_gui_targ_t, 8u);
VYR_ABI__F(vy_gui_targ_t, text, 0u, 4u);
VYR_ABI__F(vy_gui_targ_t, style, 4u, 2u);

VYR_ABI__V(VYR_NONE, 65535u);
VYR_ABI__V(VYR_STYLE_NONE, 65535u);
VYR_ABI__V(VYR_MAX_STYLES, 64u);
VYR_ABI__V(VYR_MAX_DIRTY, 64u);
VYR_ABI__V(VYR_MAX_ROOTS, 4u);
VYR_ABI__V(VYR_MAX_REGION, 16u);
VYR_ABI__V(VYR_CHANGED_CAP, 256u);
VYR_ABI__V(VYR_SUB_CAP, 8u);
VYR_ABI__V(VYR_TAIL3_IDS, 34u);
VYR_ABI__V(VYR_CTX_TAIL_MAGIC, 1448694322u);
VYR_ABI__V(VYR_CTX_TAIL3_MAGIC, 1448694323u);
VYR_ABI__V(VYR_ROW, 0u);
VYR_ABI__V(VYR_COL, 1u);
VYR_ABI__V(VYR_ALIGN_START, 0u);
VYR_ABI__V(VYR_ALIGN_CENTER, 1u);
VYR_ABI__V(VYR_ALIGN_END, 2u);
VYR_ABI__V(VYR_ALIGN_STRETCH, 3u);
VYR_ABI__V(VYR_JUSTIFY_START, 0u);
VYR_ABI__V(VYR_JUSTIFY_CENTER, 1u);
VYR_ABI__V(VYR_JUSTIFY_END, 2u);
VYR_ABI__V(VYR_JUSTIFY_BETWEEN, 3u);
VYR_ABI__V(VYR_JUSTIFY_AROUND, 4u);
VYR_ABI__V(VYR_JUSTIFY_EVENLY, 5u);
VYR_ABI__V(VYR_EXT_LAYOUT_FLEX, 0u);
VYR_ABI__V(VYR_EXT_LAYOUT_NONE, 1u);
VYR_ABI__V(VYR_EXT_LAYOUT_PINNED, 2u);
VYR_ABI__V(VYR_EXT_LAYOUT_GRID, 3u);
VYR_ABI__V(VYR_EXT_SPARSE_RECS, 1u);
VYR_ABI__V(VYR_EXT_SPARSE_FLAGS, 2u);
VYR_ABI__V(VYR_EXT_FLAGS_MASK, 7u);
VYR_ABI__V(VYR_EXTF_SLICE, 1u);
VYR_ABI__V(VYR_EXTF_HAS_POST, 2u);
VYR_ABI__V(VYR_EXTF_COVERS, 4u);
VYR_ABI__V(VYR_EXTF_OVERFLOW_VISIBLE, 8u);
VYR_ABI__V(VYR_EXTF_ABS_POS, 16u);
VYR_ABI__V(VYR_EXTF_SCROLLS, 32u);
VYR_ABI__V(VYR_EXTF_IN_CONTENT, 64u);
VYR_ABI__V(VYR_EXTF_NO_SCROLL_CLAMP, 128u);
VYR_ABI__V(VYR_EXTF2_FLEX_NEW_TRACK, 1u);
VYR_ABI__V(VYR_EXTF2_PARTIAL_PAINT, 2u);
VYR_ABI__V(VYR_EXTF2_CULL_CONTENT, 4u);
VYR_ABI__V(VYR_EXTF2_RTL, 8u);
VYR_ABI__V(VYR_EXTF2_TRACK_SHIFT, 4u);
VYR_ABI__V(VYR_EXTF2_TRACK_MASK, 112u);
VYR_ABI__V(VYR_EXTF2_LAYER, 128u);
VYR_ABI__V(VYR_PCT_W, 1u);
VYR_ABI__V(VYR_PCT_H, 2u);
VYR_ABI__V(VYR_PCT_MIN_W, 4u);
VYR_ABI__V(VYR_PCT_MAX_W, 8u);
VYR_ABI__V(VYR_PCT_MIN_H, 16u);
VYR_ABI__V(VYR_PCT_MAX_H, 32u);
VYR_ABI__V(VYR_PCT_X, 64u);
VYR_ABI__V(VYR_PCT_Y, 128u);
VYR_ABI__V(VYR_EXT_ALIGN_DEFAULT, 0u);
VYR_ABI__V(VYR_EXT_ALIGN_CENTER, 9u);
VYR_ABI__V(VYR_EXT_ALIGN_OUT_TOP_LEFT, 10u);
VYR_ABI__V(VYR_EXT_ALIGN_OUT_RIGHT_BOTTOM, 21u);
VYR_ABI__V(VYR_GRID_ALIGN_START, 0u);
VYR_ABI__V(VYR_GRID_ALIGN_SPACE_BETWEEN, 6u);
VYR_ABI__V(VYR_TXF_ELLIPSIS, 1u);
VYR_ABI__V(VYR_SUBF_FLOATING, 1u);
VYR_ABI__V(VYR_TF_FLOATING, 1u);
VYR_ABI__V(VYR_TF_SCROLL_CLIP, 2u);
VYR_ABI__V(VYR_TF_HIDDEN, 4u);
VYR_ABI__V(VYR_TF_TEXT_ARG, 8u);
VYR_ABI__V(VYR_TF_STYLE_ARG, 16u);
#endif /* VYR_ABI_TABLE_H */
