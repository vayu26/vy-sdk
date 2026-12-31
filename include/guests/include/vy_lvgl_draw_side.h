/* vy_lvgl_draw_side.h — child-layer side buffers for the LVGL draw lowering
 * (vy_lvgl_draw_lower.h). Moved verbatim out of vy_lvgl_guest_setup.h so the vlv
 * guest library records drawing with the same code the stock and bridge guests use.
 * Single-TU include, after vy_lvgl_ir_overflow and before vyl_ir_emit are defined. */
#ifndef VY_LVGL_DRAW_SIDE_H
#define VY_LVGL_DRAW_SIDE_H

/* ── Child layers ──────────────────────────────────────────────────────────
 * An object with opa_layered or a blend mode is drawn by LVGL into a layer of
 * its own (lv_draw_layer_create), whose tasks reach this unit BEFORE the
 * LAYER task that composites it — and other tasks of the parent can arrive in
 * between. So a child layer's ops collect on the side, in chunks that never
 * move (an op being filled in keeps its address), and the LAYER task emits
 * LAYER_BEGIN, the collected ops and LAYER_END as one unit. The side buffer
 * rides on the layer's user_data. */
#define VYL_LAYER_CHUNK (4u * 1024u)
typedef struct vyl_chunk { struct vyl_chunk* next; uint32_t len; uint32_t _pad; uint8_t data[]; } vyl_chunk_t;
typedef struct { vyl_chunk_t* head; vyl_chunk_t* tail; uint32_t total; } vyl_side_t;
static vyl_side_t* g_vyl_side;   /* where ops go while a child layer dispatches; NULL = the ring */
/* A layer outside the display's tree is a canvas drawing into its own pixel
 * buffer (lv_canvas_init_layer). Its ops have no place on screen and this
 * unit cannot rasterise into the canvas (LVGL's software renderer is compiled
 * out), so they are dropped rather than drawn at the canvas's local
 * coordinates on top of the UI. What the canvas API writes directly (fills,
 * pixels) still shows. */
static vyl_side_t g_vyl_side_drop;

static void* vyl_side_alloc(vyl_side_t* sd, uint32_t bytes){
  if(bytes > VYL_LAYER_CHUNK){ ++vy_lvgl_ir_overflow; return NULL; }
  if(!sd->tail || sd->tail->len + bytes > VYL_LAYER_CHUNK){
    vyl_chunk_t* c = (vyl_chunk_t*)lv_malloc(sizeof(vyl_chunk_t) + VYL_LAYER_CHUNK);
    if(!c){ ++vy_lvgl_ir_overflow; return NULL; }
    c->next = NULL; c->len = 0;
    if(sd->tail) sd->tail->next = c; else sd->head = c;
    sd->tail = c;
  }
  void* p = sd->tail->data + sd->tail->len;
  sd->tail->len += bytes;
  sd->total += bytes;
  return p;
}
static void vyl_side_free(vyl_side_t* sd){
  if(!sd) return;
  for(vyl_chunk_t* c = sd->head; c; ){ vyl_chunk_t* n = c->next; lv_free(c); c = n; }
  lv_free(sd);
}

#endif /* VY_LVGL_DRAW_SIDE_H */
