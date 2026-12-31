/* vk_rim.h -- an Essentials app on a round glass (vk_env.rim: the shell said where the circle lies), and controls
 * that are on the glass only while they are wanted. vk_app.h first (vk_rim_half / vk_rim_span / vk_rim_point and
 * the lists' bead are there, the kit's own).
 *
 * Along the edge. A round glass is widest across its middle and has no corners: what an app would put in a corner
 * of its rectangle goes on the edge instead, a round control at an hour of the clock --
 *
 *   vk_rim_place(h, deg, size, inset);      // h: a floating child of a node at the app's part's corner; a control
 *                                            // `size` dp across, `inset` dp in from the edge, at `deg` degrees
 *                                            // clockwise from the top (90: the right, 270: the left)
 *   step = vk_rim_step(size, inset, gap);   // the degrees from one such control to the next, `gap` dp between them
 *
 * -- and what lies across the glass (a card, a line of credit) is as wide as the glass is at its rows
 * (vk_rim_span). The shell keeps a band along the top and the bottom edge for its own swipes (VK_RIM_BAND dp):
 * nothing to tap is put there.
 *
 * On demand (any glass). A layer of controls over what the app shows -- a map, a picture -- that is there when the
 * user wants it:
 *
 *   static vk_peek_t pk;
 *   vk_peek_show(&pk, now, VK_PEEK_MS);    // at the start: seen once, so it is known to be there
 *   vk_peek_tap(&pk, now, wait);            // a tap on what lies under it: shown if it was not; if it was, hidden
 *                                            // `wait` ms on (a second tap in that time -- a double tap's -- keeps it:
 *                                            // vk_peek_keep)
 *   vk_peek_touch(&pk, now);                // one of its controls used: its time begins again
 *   vk_peek_hide(&pk);                      // what is under it is being moved: out of the way at once
 *   if (vk_peek_frame(&pk, now)) ...        // each frame: true when pk.on changed (the nodes shown or hidden)
 *
 * Times are compared by their difference (a clock that has wrapped, or stands past 2^31, is no trouble). */
#ifndef VK_RIM_H
#define VK_RIM_H

/* (VK_RIM_BAND: vk_app.h) */

static void vk_rim_place(vyr_handle_t h, int deg, int size, int inset) {
  int16_t x, y;
  vk_rim_point(deg, inset + size / 2, &x, &y);
  vyr_set_layout(h, VYR_LAYOUT(.width = (int16_t)size, .height = (int16_t)size, .offset_x = (int16_t)(x - size / 2), .offset_y = (int16_t)(y - size / 2),
                               .flex_dir = VYR_ROW, .align = VYR_ALIGN_CENTER, .justify = VYR_JUSTIFY_CENTER));
}
/* The box such a control takes (dp, the app's part): for what must keep clear of it. */
static void vk_rim_box(int deg, int size, int inset, int16_t out[4]) {
  int16_t x, y;
  vk_rim_point(deg, inset + size / 2, &x, &y);
  out[0] = (int16_t)(x - size / 2); out[1] = (int16_t)(y - size / 2); out[2] = out[3] = (int16_t)size;
}
static int vk_rim_step(int size, int inset, int gap) {
  const int r = vk_env.gd / 2 - inset - size / 2;
  return r > 0 ? ((size + gap) * 573 + r * 5) / (r * 10) + 1 : 90;   /* (an arc of size + gap at that radius, in degrees, rounded up) */
}

#define VK_PEEK_MS 4000u
typedef struct {
  uint8_t  on;               /* the layer is shown                                  */
  uint8_t  hide_due;         /* a tap asked for it to go, at hide_at                */
  uint8_t  held;             /* kept shown whatever (a test's, a sheet's): no time  */
  uint32_t until, hide_at;
} vk_peek_t;
static void vk_peek_show(vk_peek_t* p, uint32_t now, uint32_t ms) { p->on = 1; p->hide_due = 0; p->until = now + ms; }
static void vk_peek_hide(vk_peek_t* p) { if (!p->held) { p->on = 0; p->hide_due = 0; } }
static void vk_peek_touch(vk_peek_t* p, uint32_t now) { if (p->on) { p->hide_due = 0; p->until = now + VK_PEEK_MS; } }
static void vk_peek_keep(vk_peek_t* p, uint32_t now) { vk_peek_touch(p, now); }
static void vk_peek_tap(vk_peek_t* p, uint32_t now, uint32_t wait) {
  if (!p->on) vk_peek_show(p, now, VK_PEEK_MS);
  else { p->hide_due = 1; p->hide_at = now + wait; }
}
static int vk_peek_frame(vk_peek_t* p, uint32_t now) {
  const uint8_t was = p->on;
  if (p->held) p->on = 1;
  else if (p->on && ((p->hide_due && (int32_t)(now - p->hide_at) >= 0) || (int32_t)(now - p->until) >= 0)) { p->on = 0; p->hide_due = 0; }
  return was != p->on;
}

#endif /* VK_RIM_H */
