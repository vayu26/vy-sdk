/* vy_lvgl_draw_lower.h — LVGL draw tasks lowered to the neutral draw IR, moved
 * verbatim out of vy_lvgl_guest_setup.h (stock and bridge guests) so the vlv guest
 * library can record the drawing the host does not do with the same code.
 *
 * The includer provides vyl_ir_emit (where the bytes go), vyl_ir_flush_now and
 * g_vyl_ir_off (the stock frame ring, or nothing), vyl_font_size_px, vy_lvgl_disp,
 * and, when VYL_CAPTURE is set, vyl_slice_capturing: ops are being recorded into a
 * per-object slice (the bridge, vlv) rather than streamed (stock). Single-TU include. */
#ifndef VY_LVGL_DRAW_LOWER_H
#define VY_LVGL_DRAW_LOWER_H

#ifndef VYL_CAPTURE
#error "define VYL_CAPTURE (0 = stream, 1 = per-object slices) before including"
#endif

static uint32_t vyl_pack_color(lv_color_t c, uint8_t opa){
  return ((uint32_t)opa << 24) | ((uint32_t)c.red << 16)
       | ((uint32_t)c.green <<  8) | (uint32_t)c.blue;
}

/* ── Per-task lowering: LVGL draw_task -> IR opcode ──────────────────── */

/* A square box whose corner radius reaches the half-extent is a circle — emit
 * the dedicated CIRCLE op (clean AA + ring) instead of FILL/BORDER. */
static int vyl_is_circle(const lv_area_t* area, int32_t radius){
  int32_t w = area->x2 - area->x1 + 1;
  int32_t h = area->y2 - area->y1 + 1;
  return w == h && w > 0 && radius * 2 >= w;
}
static void vyl_emit_circle(const lv_area_t* area, vy_draw_color_t fill,
                            vy_draw_color_t border, uint16_t border_w){
  vy_draw_op_circle_t* op = vyl_ir_emit(sizeof(*op));
  if(!op) return;
  op->hdr.length_words = sizeof(*op) / 4;
  op->hdr.opcode = VY_DRAW_OP_CIRCLE;
  op->hdr.flags = 0;
  int16_t w  = (int16_t)(area->x2 - area->x1 + 1);
  int16_t cr = (int16_t)((w - 1) / 2);
  op->cx = (int16_t)(area->x1 + cr);
  op->cy = (int16_t)(area->y1 + cr);
  op->radius = cr;
  op->border_thickness = border_w;
  op->fill_color = fill;
  op->border_color = border;
}

static void vyl_emit_fill(const lv_draw_fill_dsc_t* dsc, const lv_area_t* area,
                          uint8_t opa){
  /* solid circle (no gradient) → dedicated CIRCLE op */
  if(vyl_is_circle(area, dsc->radius) &&
     !(dsc->grad.dir != LV_GRAD_DIR_NONE && dsc->grad.stops_count >= 2)){
    vyl_emit_circle(area, vyl_pack_color(dsc->color, dsc->opa), 0u, 0u);
    return;
  }
  vy_draw_op_fill_t* op = vyl_ir_emit(sizeof(*op));
  if(!op) return;
  op->hdr.length_words = sizeof(*op) / 4;
  op->hdr.opcode = VY_DRAW_OP_FILL;
  op->hdr.flags = 0;
  op->x = area->x1;
  op->y = area->y1;
  op->w = area->x2 - area->x1 + 1;
  op->h = area->y2 - area->y1 + 1;
  op->radius = (int16_t)dsc->radius;
  op->opa = opa;
  uint8_t grad_dir = 0;
  vy_draw_color_t color0, color1 = 0;
  if(dsc->grad.dir != LV_GRAD_DIR_NONE && dsc->grad.stops_count >= 2){
    grad_dir = (dsc->grad.dir == LV_GRAD_DIR_HOR) ? 1u : 2u;
    const lv_grad_stop_t* s0 = &dsc->grad.stops[0];
    const lv_grad_stop_t* s1 = &dsc->grad.stops[dsc->grad.stops_count - 1];
    uint8_t a0 = (uint8_t)(((uint16_t)dsc->opa * (uint16_t)s0->opa) / 255u);
    uint8_t a1 = (uint8_t)(((uint16_t)dsc->opa * (uint16_t)s1->opa) / 255u);
    color0 = vyl_pack_color(s0->color, a0);
    color1 = vyl_pack_color(s1->color, a1);
  } else {
    color0 = vyl_pack_color(dsc->color, dsc->opa);
  }
  op->grad_dir    = grad_dir;
  op->color       = color0;
  op->color_stop1 = color1;
}

static void vyl_emit_border(const lv_draw_border_dsc_t* dsc, const lv_area_t* area,
                             uint8_t opa){
  /* circular ring → dedicated CIRCLE op (fill alpha 0 ⇒ ring only) */
  if(vyl_is_circle(area, dsc->radius)){
    vyl_emit_circle(area, 0u, vyl_pack_color(dsc->color, dsc->opa),
                    (uint16_t)dsc->width);
    return;
  }
  vy_draw_op_border_t* op = vyl_ir_emit(sizeof(*op));
  if(!op) return;
  op->hdr.length_words = sizeof(*op) / 4;
  op->hdr.opcode = VY_DRAW_OP_BORDER;
  op->hdr.flags = 0;
  op->x = area->x1;
  op->y = area->y1;
  op->w = area->x2 - area->x1 + 1;
  op->h = area->y2 - area->y1 + 1;
  op->radius = (int16_t)dsc->radius;
  op->width = (int16_t)dsc->width;
  op->side_mask = (uint8_t)dsc->side;  /* lv_border_side_t values coincide with VY_DRAW_SIDE_* */
  op->opa = opa;
  op->color = vyl_pack_color(dsc->color, dsc->opa);
}

static void vyl_emit_glyph_from_dsc(const lv_draw_glyph_dsc_t* dsc){
  vy_draw_op_glyph_t* op = vyl_ir_emit(sizeof(*op));
  if(!op) return;
  op->hdr.length_words = sizeof(*op) / 4;
  op->hdr.opcode = VY_DRAW_OP_GLYPH;
  op->hdr.flags = 0;
  op->x = dsc->letter_coords ? (int16_t)dsc->letter_coords->x1 : 0;
  op->y = dsc->letter_coords ? (int16_t)dsc->letter_coords->y1 : 0;
  op->font_id = 0;
  op->size_px = 0;
  op->codepoint = dsc->g ? dsc->g->gid.index : 0;
  op->opa = dsc->opa;
  op->color = vyl_pack_color(dsc->color, dsc->opa);
}

static void vyl_emit_image_one(const lv_draw_image_dsc_t* dsc, const lv_area_t* area,
                               uint8_t opa){
  vy_draw_op_blit_img_t* op = vyl_ir_emit(sizeof(*op));
  if(!op) return;
  op->hdr.length_words = sizeof(*op) / 4;
  op->hdr.opcode = VY_DRAW_OP_BLIT_IMG;
  op->hdr.flags = 0;
  op->flags = 0;     /* body flags — the host reads THIS (not hdr.flags) */
  op->src_off = 0; op->src_w = 0; op->src_h = 0; op->src_stride = 0;
  op->src_cf = VY_DRAW_IMG_CF_NONE;
  op->rotation = 0; op->scale_x = 256; op->scale_y = 256;
  op->pivot_x = 0; op->pivot_y = 0;
  /* Rotation/scale → forward the affine so the host samples a transformed blit
   * (e.g. lv_demo_widgets' scale3 needle, rotated via lv_image_set_rotation).
   * The dest origin becomes the UNTRANSFORMED image_area top-left so the host
   * can anchor the pivot; it derives the dest bbox itself. */
  int32_t scx = dsc->scale_x ? dsc->scale_x : 256;
  int32_t scy = dsc->scale_y ? dsc->scale_y : 256;
  if(dsc->rotation != 0 || scx != 256 || scy != 256){
    op->flags |= VY_DRAW_BLIT_FLAG_AFFINE;
    op->x = (int16_t)dsc->image_area.x1;
    op->y = (int16_t)dsc->image_area.y1;
    op->w = (int16_t)(dsc->image_area.x2 - dsc->image_area.x1 + 1);
    op->h = (int16_t)(dsc->image_area.y2 - dsc->image_area.y1 + 1);
    op->rotation = (int16_t)dsc->rotation;
    op->scale_x  = (int16_t)scx;
    op->scale_y  = (int16_t)scy;
    op->pivot_x  = (int16_t)dsc->pivot.x;
    op->pivot_y  = (int16_t)dsc->pivot.y;
  } else {
    op->x = area->x1;
    op->y = area->y1;
    op->w = area->x2 - area->x1 + 1;
    op->h = area->y2 - area->y1 + 1;
  }
  /* Resolve a variable (in-memory) image to its guest pixel buffer + format so
   * the host can blit it.  File/symbol sources are left as NONE (host skips).
   * Scaling/rotation isn't forwarded yet — 1:1 axis-aligned only. */
  if(dsc->src && lv_image_src_get_type(dsc->src) == LV_IMAGE_SRC_VARIABLE){
    const lv_image_dsc_t* img = (const lv_image_dsc_t*)dsc->src;
    uint8_t cf = VY_DRAW_IMG_CF_NONE;
    switch(img->header.cf){
      case LV_COLOR_FORMAT_ARGB8888: cf = VY_DRAW_IMG_CF_ARGB8888; break;
      case LV_COLOR_FORMAT_XRGB8888: cf = VY_DRAW_IMG_CF_XRGB8888; break;
      case LV_COLOR_FORMAT_RGB565:   cf = VY_DRAW_IMG_CF_RGB565;   break;
      default: break;
    }
    if(cf != VY_DRAW_IMG_CF_NONE && img->data){
      uint16_t stride = (uint16_t)img->header.stride;
      if(stride == 0){
        uint16_t bpp = (cf == VY_DRAW_IMG_CF_RGB565) ? 2u : 4u;
        stride = (uint16_t)(img->header.w * bpp);
      }
      op->src_off    = (uint32_t)(uintptr_t)img->data;
      op->src_w      = (uint16_t)img->header.w;
      op->src_h      = (uint16_t)img->header.h;
      op->src_stride = stride;
      op->src_cf     = cf;
    }
  }
  op->opa = opa;
  op->blend_mode = (uint8_t)dsc->blend_mode;
  op->recolor = vyl_pack_color(dsc->recolor, dsc->recolor_opa);
}

/* A tiled image (LV_IMAGE_ALIGN_TILE) arrives as ONE task whose area is the
 * clipped region to cover and whose image_area is the first tile, already
 * aligned to sit at or before that region (lv_image.c draw_main). Blitting the
 * image once at the task area's corner is wrong twice over: only one tile is
 * drawn, and when the region is clipped (an object partly above the screen)
 * the image slides down to the clip edge, showing its top rows where its
 * bottom rows belong. One blit per tile, stepping from image_area over the
 * area exactly as lv_draw_image_tiled_helper does; the task clip trims them. */
static void vyl_emit_image(const lv_draw_image_dsc_t* dsc, const lv_area_t* area,
                           uint8_t opa){
  const int32_t iw = dsc->header.w, ih = dsc->header.h;
  const bool affine = dsc->rotation != 0 ||
                      (dsc->scale_x && dsc->scale_x != 256) || (dsc->scale_y && dsc->scale_y != 256);
  if(!dsc->tile || affine || iw <= 0 || ih <= 0){ vyl_emit_image_one(dsc, area, opa); return; }
  lv_area_t tile = (dsc->image_area.x2 != LV_COORD_MIN) ? dsc->image_area : *area;
  lv_area_set_width(&tile, iw);
  lv_area_set_height(&tile, ih);
  const int32_t x_start = tile.x1;
  for(; tile.y1 <= area->y2; tile.y1 += ih, tile.y2 += ih){
    for(tile.x1 = x_start, tile.x2 = x_start + iw - 1; tile.x1 <= area->x2; tile.x1 += iw, tile.x2 += iw){
      lv_area_t vis;
      if(lv_area_intersect(&vis, &tile, area)) vyl_emit_image_one(dsc, &tile, opa);
    }
  }
}

static void vyl_emit_set_clip(const lv_area_t* a){
  vy_draw_op_set_clip_t* op = vyl_ir_emit(sizeof(*op));
  if(!op) return;
  op->hdr.length_words = sizeof(*op) / 4;
  op->hdr.opcode = VY_DRAW_OP_SET_CLIP;
  op->hdr.flags = 0;
  op->x1 = a->x1; op->y1 = a->y1; op->x2 = a->x2; op->y2 = a->y2;
}

/* The LAYER task: BEGIN, the child layer's collected ops, END. Kept in one
 * submission — the replay needs a BEGIN and its END together — by flushing
 * first when it would straddle; a bracket larger than a whole submission is
 * emitted without it (the content still shows, without the effect). */
static void vyl_emit_layer(const lv_draw_image_dsc_t* dsc, const lv_area_t* area, const lv_area_t* clip){
  lv_layer_t* child = (lv_layer_t*)dsc->src;
  vyl_side_t* sd = child ? (vyl_side_t*)child->user_data : NULL;
  if(child) child->user_data = NULL;
  const uint32_t total = (uint32_t)sizeof(vy_draw_op_layer_begin_t) + (sd ? sd->total : 0u)
                       + (uint32_t)sizeof(vy_draw_op_layer_end_t);
  bool bracket = true;
  bool to_ring = !g_vyl_side;
#if VYL_CAPTURE
  /* Inside a slice capture, a layer a widget makes for itself (lv_bar draws a
   * short indicator into a masked layer) has already drawn its content
   * straight into the slice — capture takes every op first — and a slice may
   * not carry layer ops: the host rejects the whole record, and the object
   * keeps its previous drawing (the slider's first animation step never
   * showed). Such layers are emitted flat; the layers that matter for an
   * object's opacity or blend mode are composited by the host from the node. */
  if(vyl_slice_capturing()){ to_ring = false; bracket = false; }
#endif
  if(to_ring){
    if(total + (uint32_t)sizeof(vy_draw_stream_hdr_t) > VY_LVGL_GUEST_IR_RING_SIZE){
      bracket = false;
      static bool warned;
      if(!warned){ warned = true;
        vy_log("[lvgl] layer of %u bytes exceeds one IR submission — drawn without its effect", (unsigned)total); }
    } else if(g_vyl_ir_off + total + (uint32_t)sizeof(vy_draw_op_set_clip_t) > VY_LVGL_GUEST_IR_RING_SIZE){
      vyl_ir_flush_now();
      vyl_emit_set_clip(clip);   /* the task's clip went out with the last submission */
    }
  }
  if(bracket){
    vy_draw_op_layer_begin_t* b = vyl_ir_emit(sizeof(*b));
    if(b){
      b->hdr.length_words = sizeof(*b) / 4; b->hdr.opcode = VY_DRAW_OP_LAYER_BEGIN; b->hdr.flags = 0;
      b->x1 = (int16_t)area->x1; b->y1 = (int16_t)area->y1; b->x2 = (int16_t)area->x2; b->y2 = (int16_t)area->y2;
    }
  }
  if(sd){
    for(vyl_chunk_t* c = sd->head; c; c = c->next){
      uint32_t off = 0;
      while(off + sizeof(vy_draw_op_hdr_t) <= c->len){
        const vy_draw_op_hdr_t* h = (const vy_draw_op_hdr_t*)(c->data + off);
        const uint32_t step = (uint32_t)h->length_words * 4u;
        if(!step || off + step > c->len) break;
        void* p = vyl_ir_emit(step);
        if(p) lv_memcpy(p, h, step);
        off += step;
      }
    }
    vyl_side_free(sd);
  }
  if(bracket){
    vy_draw_op_layer_end_t* e = vyl_ir_emit(sizeof(*e));
    if(e){
      lv_memset(e, 0, sizeof(*e));
      e->hdr.length_words = sizeof(*e) / 4; e->hdr.opcode = VY_DRAW_OP_LAYER_END;
      e->x1 = (int16_t)area->x1; e->y1 = (int16_t)area->y1; e->x2 = (int16_t)area->x2; e->y2 = (int16_t)area->y2;
      e->opa = dsc->opa;
      e->blend_mode = (uint8_t)dsc->blend_mode;
      e->rotation = (int16_t)dsc->rotation;
      e->scale_x = (int16_t)dsc->scale_x; e->scale_y = (int16_t)dsc->scale_y;
      e->pivot_x = (int16_t)dsc->pivot.x; e->pivot_y = (int16_t)dsc->pivot.y;
    }
  }
}

static void vyl_emit_arc(const lv_draw_arc_dsc_t* dsc){
  if(dsc->img_src) return;
  vy_draw_op_arc_t* op = vyl_ir_emit(sizeof(*op));
  if(!op) return;
  op->hdr.length_words = sizeof(*op) / 4;
  op->hdr.opcode = VY_DRAW_OP_ARC;
  op->hdr.flags  = dsc->rounded ? 1u : 0u;
  op->cx = (int16_t)dsc->center.x;
  op->cy = (int16_t)dsc->center.y;
  op->r1 = (int16_t)dsc->radius;
  op->r2 = (int16_t)(dsc->radius - dsc->width);
  op->start_deg = (int16_t)dsc->start_angle;
  op->end_deg   = (int16_t)dsc->end_angle;
  op->width = (int16_t)dsc->width;
  op->opa   = dsc->opa;
  op->color = vyl_pack_color(dsc->color, dsc->opa);
}

static void vyl_emit_line(const lv_draw_line_dsc_t* dsc){
  if(dsc->width <= 0) return;
  vy_draw_op_line_t* op = vyl_ir_emit(sizeof(*op));
  if(!op) return;
  op->hdr.length_words = sizeof(*op) / 4;
  op->hdr.opcode = VY_DRAW_OP_LINE;
  op->hdr.flags  = (uint8_t)((dsc->round_start ? 1u : 0u) |
                              (dsc->round_end   ? 2u : 0u));
  op->x0 = (int16_t)dsc->p1.x;
  op->y0 = (int16_t)dsc->p1.y;
  op->x1 = (int16_t)dsc->p2.x;
  op->y1 = (int16_t)dsc->p2.y;
  op->width = (int16_t)dsc->width;
  op->opa   = dsc->opa;
  op->color = vyl_pack_color(dsc->color, dsc->opa);
}

static void vyl_emit_triangle(const lv_draw_triangle_dsc_t* dsc){
  vy_draw_op_triangle_t* op = vyl_ir_emit(sizeof(*op));
  if(!op) return;
  op->hdr.length_words = sizeof(*op) / 4;
  op->hdr.opcode = VY_DRAW_OP_TRIANGLE;
  op->hdr.flags  = 0;
  op->x0 = (int16_t)dsc->p[0].x;
  op->y0 = (int16_t)dsc->p[0].y;
  op->x1 = (int16_t)dsc->p[1].x;
  op->y1 = (int16_t)dsc->p[1].y;
  op->x2 = (int16_t)dsc->p[2].x;
  op->y2 = (int16_t)dsc->p[2].y;
  op->opa = dsc->opa;
  uint8_t grad_dir = 0;
  vy_draw_color_t color0, color1 = 0;
  if(dsc->grad.dir != LV_GRAD_DIR_NONE && dsc->grad.stops_count >= 2){
    grad_dir = (dsc->grad.dir == LV_GRAD_DIR_HOR) ? 1u : 2u;
    const lv_grad_stop_t* s0 = &dsc->grad.stops[0];
    const lv_grad_stop_t* s1 = &dsc->grad.stops[dsc->grad.stops_count - 1];
    uint8_t a0 = (uint8_t)(((uint16_t)dsc->opa * (uint16_t)s0->opa) / 255u);
    uint8_t a1 = (uint8_t)(((uint16_t)dsc->opa * (uint16_t)s1->opa) / 255u);
    color0 = vyl_pack_color(s0->color, a0);
    color1 = vyl_pack_color(s1->color, a1);
  } else {
    color0 = vyl_pack_color(dsc->color, dsc->opa);
  }
  op->grad_dir    = grad_dir;
  op->color       = color0;
  op->color_stop1 = color1;
}

static void vyl_emit_box_shadow(const lv_draw_box_shadow_dsc_t* dsc,
                                 const lv_area_t* area){
  vy_draw_op_box_shadow_t* op = vyl_ir_emit(sizeof(*op));
  if(!op) return;
  op->hdr.length_words = sizeof(*op) / 4;
  op->hdr.opcode = VY_DRAW_OP_BOX_SHADOW;
  op->hdr.flags  = dsc->bg_cover ? 1u : 0u;
  op->x = area->x1;
  op->y = area->y1;
  op->w = area->x2 - area->x1 + 1;
  op->h = area->y2 - area->y1 + 1;
  op->radius = (int16_t)dsc->radius;
  op->width  = (int16_t)dsc->width;
  op->spread = (int16_t)dsc->spread;
  op->ofs_x  = (int16_t)dsc->ofs_x;
  op->ofs_y  = (int16_t)dsc->ofs_y;
  op->opa    = dsc->opa;
  op->color  = vyl_pack_color(dsc->color, dsc->opa);
}

#if VYL_CAPTURE
/* A label goes to the host as its text and box (VY_DRAW_OP_TEXT_BOX): the host
 * breaks the lines and places every glyph with the same algorithm lv_text_*
 * asks it for, so a label is one op and no per-glyph work here. The op carries
 * the whole string — LVGL's line breaker reads past text_length to finish a
 * word — up to VY_DRAW_TEXT_BOX_MAX_TEXT bytes. Lines and glyphs are culled at
 * replay against the clip the host actually draws with. */
static void vyl_emit_label_real(const lv_draw_label_dsc_t* dsc,
                                 const lv_area_t* area,
                                 const lv_area_t* clip){
  (void)clip;
  if(!dsc->text || !dsc->font) return;
  const lv_font_t* font = dsc->font;
  uint32_t n = 0;
  while(n < VY_DRAW_TEXT_BOX_MAX_TEXT && dsc->text[n]) ++n;
  if(n == 0) return;
  const uint32_t bytes = ((uint32_t)sizeof(vy_draw_op_text_box_t) + n + 3u) & ~3u;
  vy_draw_op_text_box_t* op = vyl_ir_emit(bytes);
  if(!op) return;
  op->hdr.length_words = (uint16_t)(bytes / 4u);
  op->hdr.opcode = VY_DRAW_OP_TEXT_BOX;
  op->hdr.flags = 0;
  op->x1 = (int16_t)area->x1; op->y1 = (int16_t)area->y1;
  op->x2 = (int16_t)area->x2; op->y2 = (int16_t)area->y2;
  op->ofs_x = (int16_t)dsc->ofs_x;
  op->ofs_y = (int16_t)dsc->ofs_y;
  op->letter_space = (int16_t)dsc->letter_space;
  op->line_space   = (int16_t)dsc->line_space;
  op->line_height  = (int16_t)font->line_height;
  op->base_line    = (int16_t)font->base_line;
  op->size_px      = vyl_font_size_px(font);
  op->text_bytes   = (uint16_t)n;
  op->text_len     = (uint16_t)(dsc->text_length < n ? dsc->text_length : n);   /* 0 = all of it */
  op->align = dsc->align == LV_TEXT_ALIGN_CENTER ? 1u : dsc->align == LV_TEXT_ALIGN_RIGHT ? 2u : 0u;
  op->flags = (uint8_t)dsc->flag;
  op->opa   = dsc->opa;
  op->_pad[0] = op->_pad[1] = op->_pad[2] = 0;
  op->color = vyl_pack_color(dsc->color, dsc->opa);
  uint8_t* t = (uint8_t*)op + sizeof(*op);
  lv_memcpy(t, dsc->text, n);
  for(uint32_t k = n; k < bytes - (uint32_t)sizeof(*op); k++) t[k] = 0;
}
#else
/* Max glyphs batched per TEXT_RUN op; a longer line splits into several runs.
 * Built in a local buffer then emitted atomically (one vyl_ir_emit) so a
 * mid-frame ring flush can't split a run's header from its entries. */
#define VYL_TEXT_RUN_MAX 96
static void vyl_emit_text_run(int16_t base_x, int16_t base_y, uint16_t size_px,
                              vy_draw_color_t color, uint8_t opa,
                              const vy_draw_glyph_run_entry_t* run, uint16_t count){
  if(count == 0) return;
  uint32_t bytes = (uint32_t)sizeof(vy_draw_op_text_run_t)
                 + (uint32_t)count * (uint32_t)sizeof(vy_draw_glyph_run_entry_t);
  vy_draw_op_text_run_t* op = vyl_ir_emit(bytes);
  if(!op) return;
  op->hdr.length_words = (uint16_t)(bytes / 4);
  op->hdr.opcode = VY_DRAW_OP_TEXT_RUN;
  op->hdr.flags = 0;
  op->base_x = base_x;
  op->base_y = base_y;
  op->font_id = 1;
  op->size_px = size_px;
  op->count = count;
  op->opa = opa;
  op->_pad = 0;
  op->color = color;
  /* copy entries field-wise (guest is freestanding — no memcpy) */
  vy_draw_glyph_run_entry_t* dst = (vy_draw_glyph_run_entry_t*)((uint8_t*)op + sizeof(*op));
  for(uint16_t k = 0; k < count; k++){ dst[k].dx = run[k].dx; dst[k].codepoint = run[k].codepoint; }
}

static void vyl_emit_label_real(const lv_draw_label_dsc_t* dsc,
                                 const lv_area_t* area,
                                 const lv_area_t* clip){
  if(!dsc->text || !dsc->font) return;
  const lv_font_t* font = dsc->font;
  uint8_t opa = dsc->opa;
  vy_draw_color_t color = vyl_pack_color(dsc->color, dsc->opa);

  uint16_t size_px = vyl_font_size_px(font);
  int32_t letter_space = dsc->letter_space;
  int32_t line_space   = dsc->line_space;
  int32_t area_w       = area->x2 - area->x1 + 1;
  int32_t line_step    = font->line_height + line_space;
  int32_t ascent       = font->line_height - font->base_line;
  int32_t descent      = font->base_line;
  int32_t clip_y1      = clip ? clip->y1 : INT32_MIN;
  int32_t clip_y2      = clip ? clip->y2 : INT32_MAX;
  int32_t clip_x2      = clip ? clip->x2 : INT32_MAX;

  uint32_t text_len = dsc->text_length;
  if(text_len == 0){
    const char* s = dsc->text;
    while(s[text_len]) ++text_len;
  }

  uint32_t line_start = 0;
  int32_t  base_y     = area->y1 + ascent + dsc->ofs_y;

  /* Lines are culled against the clip with a margin: a glyph's ink, plus the
   * rasteriser's anti-aliasing fringe, can reach a row or two past the font's
   * ascent/descent metrics. Culling on the metrics alone dropped a label's last
   * row of ink when the clip edge landed exactly there — so whether that row
   * appeared depended on where the clip ended, and a partial repaint disagreed
   * with a full redraw. Same reason as the per-glyph horizontal cull below. */
  enum { VYL_TEXT_CULL_PAD = 2 };
  while(line_start < text_len){
    if(base_y - ascent - VYL_TEXT_CULL_PAD > clip_y2) return;
    uint32_t remaining = text_len - line_start;
    int32_t  used_w    = 0;
    uint32_t line_len  = lv_text_get_next_line(dsc->text + line_start,
                                                remaining, font, letter_space,
                                                area_w, &used_w, dsc->flag);
    bool line_visible = (base_y + descent + VYL_TEXT_CULL_PAD >= clip_y1);
    if(line_visible){
      int32_t pen_x = area->x1 + dsc->ofs_x;
      if(dsc->align == LV_TEXT_ALIGN_CENTER){
        pen_x += (area_w - used_w) / 2;
      } else if(dsc->align == LV_TEXT_ALIGN_RIGHT){
        pen_x += area_w - used_w;
      }
      int16_t  base_x = (int16_t)pen_x;
      vy_draw_glyph_run_entry_t run[VYL_TEXT_RUN_MAX];
      uint16_t rc = 0;
      uint32_t i = line_start;
      uint32_t end = line_start + line_len;
      while(i < end){
        uint32_t cp = lv_text_encoded_next(dsc->text, &i);
        if(cp == 0 || cp == '\n' || cp == '\r') break;
        lv_font_glyph_dsc_t g;
        if(!lv_font_get_glyph_dsc(font, &g, cp, '\0')){
          pen_x += letter_space;
          continue;
        }
        /* Cull on where the glyph's ink can START, not on the pen: a glyph whose
         * pen is past the clip can still reach back across it (negative left
         * bearing, plus the rasteriser's anti-aliasing fringe). Culling on the pen
         * dropped the last visible column of a label running off the right edge
         * of the screen — drawn or not depending on where the clip happened to
         * end, which is a repaint that disagrees with a full redraw. */
        if(g.box_w > 0 && g.box_h > 0 && pen_x + g.ofs_x - VYL_TEXT_CULL_PAD <= clip_x2){
          if(cp <= 0xFFFFu){
            /* batch BMP glyphs into one TEXT_RUN (dx relative to the line base) */
            run[rc].dx = (int16_t)(pen_x - base_x);
            run[rc].codepoint = (uint16_t)cp;
            if(++rc == VYL_TEXT_RUN_MAX){
              vyl_emit_text_run(base_x, (int16_t)base_y, size_px, color, opa, run, rc);
              rc = 0;
            }
          } else {
            /* non-BMP: flush the pending run (preserve order) + a single GLYPH */
            if(rc){ vyl_emit_text_run(base_x, (int16_t)base_y, size_px, color, opa, run, rc); rc = 0; }
            vy_draw_op_glyph_t* op = vyl_ir_emit(sizeof(*op));
            if(op){
              op->hdr.length_words = sizeof(*op) / 4;
              op->hdr.opcode = VY_DRAW_OP_GLYPH;
              op->hdr.flags = 0;
              op->x = (int16_t)pen_x;
              op->y = (int16_t)base_y;
              op->font_id = 1;
              op->size_px = size_px;
              op->codepoint = cp;
              op->opa = opa;
              op->color = color;
            }
          }
        }
        pen_x += g.adv_w + letter_space;
      }
      if(rc) vyl_emit_text_run(base_x, (int16_t)base_y, size_px, color, opa, run, rc);
    }
    line_start += line_len;
    base_y     += line_step;
    if(line_len == 0) break;
  }
}

#endif

#if VYL_CAPTURE
/* ── Draw tasks, lowered as LVGL creates them ──────────────────────────────
 * The vyr archive's lv_draw.c hands each task here the moment its creation is
 * finalized (after LV_EVENT_DRAW_TASK_ADDED), followed by the tasks that event's
 * handlers added; `batch_start` marks the first. They are the batches stock
 * LVGL dispatched to the draw unit below, one dispatch each, so a rectangle
 * mask reaches the tasks after it in its batch and no further. */
static bool      g_vyl_mask_active;
static lv_area_t g_vyl_mask_area;
void vyl_draw_task_emit(lv_draw_task_t* t, bool batch_start){
  if(batch_start) g_vyl_mask_active = false;
  /* A child layer's ops collect on its side buffer (see vyl_emit_layer). The
   * display's own layer, and layers outside the tree (a canvas's), go to the
   * stream as before. */
  lv_layer_t* const layer = t->target_layer;
  vyl_side_t* const side_before = g_vyl_side;
  if(layer->parent){
    if(!layer->user_data) layer->user_data = lv_calloc(1, sizeof(vyl_side_t));
    g_vyl_side = (vyl_side_t*)layer->user_data;
  } else if(vy_lvgl_disp && layer != vy_lvgl_disp->layer_head){
    g_vyl_side = &g_vyl_side_drop;
  } else {
    g_vyl_side = NULL;
  }
  if(t->type == LV_DRAW_TASK_TYPE_MASK_RECTANGLE){
    lv_draw_mask_rect_dsc_t* mdsc = (lv_draw_mask_rect_dsc_t*)t->draw_dsc;
    if(mdsc && mdsc->keep_outside == 0){
      g_vyl_mask_area   = mdsc->area;
      g_vyl_mask_active = true;
    }
    g_vyl_side = side_before;
    return;
  }
  lv_area_t clip = t->clip_area;
  if(g_vyl_mask_active && !lv_area_intersect(&clip, &clip, &g_vyl_mask_area)){
    g_vyl_side = side_before;
    return;
  }
  vyl_emit_set_clip(&clip);
  switch(t->type){
    case LV_DRAW_TASK_TYPE_FILL:
      vyl_emit_fill((lv_draw_fill_dsc_t*)t->draw_dsc, &t->area, ((lv_draw_fill_dsc_t*)t->draw_dsc)->opa);
      break;
    case LV_DRAW_TASK_TYPE_BORDER:
      vyl_emit_border((lv_draw_border_dsc_t*)t->draw_dsc, &t->area, ((lv_draw_border_dsc_t*)t->draw_dsc)->opa);
      break;
    case LV_DRAW_TASK_TYPE_LABEL:
      vyl_emit_label_real((lv_draw_label_dsc_t*)t->draw_dsc, &t->area, &t->clip_area);
      break;
    case LV_DRAW_TASK_TYPE_LETTER:
      vyl_emit_glyph_from_dsc((lv_draw_glyph_dsc_t*)t->draw_dsc);
      break;
    case LV_DRAW_TASK_TYPE_IMAGE:
      vyl_emit_image((lv_draw_image_dsc_t*)t->draw_dsc, &t->area, ((lv_draw_image_dsc_t*)t->draw_dsc)->opa);
      break;
    case LV_DRAW_TASK_TYPE_ARC:
      vyl_emit_arc((lv_draw_arc_dsc_t*)t->draw_dsc);
      break;
    case LV_DRAW_TASK_TYPE_LINE:
      vyl_emit_line((lv_draw_line_dsc_t*)t->draw_dsc);
      break;
    case LV_DRAW_TASK_TYPE_TRIANGLE:
      vyl_emit_triangle((lv_draw_triangle_dsc_t*)t->draw_dsc);
      break;
    case LV_DRAW_TASK_TYPE_BOX_SHADOW:
      vyl_emit_box_shadow((lv_draw_box_shadow_dsc_t*)t->draw_dsc, &t->area);
      break;
    case LV_DRAW_TASK_TYPE_LAYER:
      vyl_emit_layer((lv_draw_image_dsc_t*)t->draw_dsc, &t->area, &clip);
      break;
    default:
      break;
  }
  g_vyl_side = side_before;
}
#endif /* VYL_CAPTURE: vyl_draw_task_emit */

#endif /* VY_LVGL_DRAW_LOWER_H */
