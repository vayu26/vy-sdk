/* vk_pic.h -- a picture the system holds for the app (guests/include/vy_guest_pix.h), shown fitted in a node (vk_app.h
 * and vk_busy.h first -- the ext array and the batch are the loader's, VK_EXT / VK_BATCH):
 *
 *   from memory   a picture file's bytes the app has (a thumbnail downloaded): decoded by the system into a picture
 *                 of its own (GUI.image PIX_DECODE_MEM; no pixels in the app's memory) -- vk_pic_mem;
 *   from a file   a file open on the card decoded by the system at the least reduction that still covers the box
 *                 (album art, a folder's cover; nothing of it crosses into the app) -- vk_pic_file, then its
 *                 event to vk_pic_event;
 *   shown         vk_pic_show(&p, node, bg): fitted inside the node's box, centred, the rest bg; a node without a
 *                 picture filled with bg. Sent again only when asked (a new picture, a new box).
 *
 * A system without pictures answers every call VY_GUI_IMAGE_E_ARG (vk_pic_ok() 0): the node shows bg. */
#ifndef VK_PIC_H
#define VK_PIC_H

typedef struct {
  uint32_t pix;           /* the system's picture (0: none)          */
  uint16_t w, h;          /* its size                                 */
  uint8_t  pending;       /* a file's decode under way                */
  uint8_t  failed;
} vk_pic_t;

static int8_t vk__pic_ok = -1;
static inline int vk_pic_ok(void) { if (vk__pic_ok < 0) vk__pic_ok = (int8_t)(vy_pix_supported() ? 1 : 0); return vk__pic_ok; }

static void vk_pic_free(vk_pic_t* p) {
  if (p->pix) vy_pix_free(p->pix);
  p->pix = 0; p->w = p->h = 0; p->pending = 0; p->failed = 0;
}
/* A picture file's bytes (PNG / JPEG) decoded by the system into a picture of its own (RGB565, white under what is
 * transparent) -- none of its pixels in the app's memory. max_bytes: the most the picture may hold (w x h x 2; a taller
 * one is cut at the bottom). 0, or a VY_GUI_IMAGE_E_* (_SIZE: too wide for max_bytes; _ARG: a system without
 * PIX_DECODE_MEM). */
static int32_t vk_pic_mem(vk_pic_t* p, const void* bytes, uint32_t n, uint32_t max_bytes) {
  vk_pic_free(p);
  if (!vk_pic_ok()) { p->failed = 1; return VY_GUI_IMAGE_E_ARG; }
  uint16_t w = 0, h = 0;
  const int32_t pix = vy_pix_decode_mem(bytes, n, VY_DRAW_IMG_CF_RGB565, 0xFFFFFFu, max_bytes, &w, &h);
  if (pix <= 0) { p->failed = 1; return pix ? pix : VY_GUI_IMAGE_E_ARG; }
  p->pix = (uint32_t)pix; p->w = w; p->h = h;
  return 0;
}
/* The file open on fs_handle decoded by the system to cover box_w x box_h (glass px): begun (1), or a refusal. Its end
 * comes as an event: vk_pic_event. */
static int32_t vk_pic_file(vk_pic_t* p, int32_t fs_handle, uint16_t box_w, uint16_t box_h) {
  vk_pic_free(p);
  if (!vk_pic_ok()) { p->failed = 1; return VY_GUI_IMAGE_E_ARG; }
  const int32_t pix = vy_pix_decode_fit(fs_handle, box_w, box_h, VY_DRAW_IMG_CF_RGB565, 0);
  if (pix <= 0) { p->failed = 1; return pix; }
  p->pix = (uint32_t)pix; p->pending = 1;
  return 1;
}
/* From event_handler: true when the event ended this picture's decode (ok: p->w x p->h; else p->failed). */
static bool vk_pic_event(vk_pic_t* p) {
  ev_gui_image_t ev;
  if (!p->pending || !vy_pix_event((const os_syscall_t*)vy_syscall_buf(), &ev) || ev.pix != p->pix) return false;
  p->pending = 0;
  if (ev.result < 0 && ev.result != VY_GUI_IMAGE_E_CORRUPT) { vy_pix_free(p->pix); p->pix = 0; p->failed = 1; return true; }
  p->w = ev.w; p->h = ev.h;
  return true;
}
/* The node painted with the picture fitted inside its box (centred, the rest bg), or bg alone without one. The node
 * must be marked a slice's (vk_pic_node, once). */
static void vk_pic_node(vyr_handle_t node) { vk__busy_ext(); vy_pix_ext_mark(&ess.ctx, node, 1); }
/* False when the node has no box yet (hidden, not laid out): ask again on a later frame. */
static bool vk_pic_show(const vk_pic_t* p, vyr_handle_t node, uint32_t bg) {
  int16_t b[4]; vk_box(node, b);
  if (b[2] <= 0 || b[3] <= 0) return false;
  vy_pix_batch_begin(&VK_BATCH);
  if (vy_pix_batch_node(&VK_BATCH, node, VY_GUI_SLICEF_COVERS, b[2], b[3]) < 0) return false;
  if (!p->pix || p->pending || !p->w || !p->h) {
    vy_pix_batch_fill(&VK_BATCH, 0, 0, b[2], b[3], bg);
  } else {
    const uint32_t q8 = vy_pix_scale_q8() ? vy_pix_scale_q8() : 256u;
    const uint32_t gw = ((uint32_t)b[2] * q8 + 128u) / 256u, gh = ((uint32_t)b[3] * q8 + 128u) / 256u;   /* the box, glass px */
    /* picture px a glass px: the larger of the two fits (the whole picture inside the box) */
    const uint32_t sx = (uint32_t)p->w * 65536u / (gw ? gw : 1u), sy = (uint32_t)p->h * 65536u / (gh ? gh : 1u);
    const uint32_t step = sx > sy ? sx : sy;
    const int32_t dw = (int32_t)((uint32_t)p->w * 65536u / step), dh = (int32_t)((uint32_t)p->h * 65536u / step);   /* glass px */
    const int16_t ww = (int16_t)((dw * 256 + (int32_t)q8 / 2) / (int32_t)q8), hh = (int16_t)((dh * 256 + (int32_t)q8 / 2) / (int32_t)q8);   /* dp */
    const int16_t x0 = (int16_t)((b[2] - ww) / 2), y0 = (int16_t)((b[3] - hh) / 2);
    /* the ground under all the box the picture leaves (at a scale that is not whole, its size back in dp can fall short
     * of the box with nothing to centre -- that edge would be painted by nothing, its pixels whatever were there) */
    if (x0 > 0 || y0 > 0 || ww < b[2] || hh < b[3]) vy_pix_batch_fill(&VK_BATCH, 0, 0, b[2], b[3], bg);
    vy_pix_batch_view(&VK_BATCH, x0, y0, ww, hh, p->pix, 0, 0, (int32_t)step, bg);
  }
  vy_pix_batch_submit(&VK_BATCH);
  return true;
}

#endif /* VK_PIC_H */
