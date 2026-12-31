/* @NAME@ -- drawn by hand: a ball that bounces and goes where it is touched. Each frame draws only what changed. */
#include "vy/draw.h"

#define R 18
static float s_x, s_y, s_vx = 90.0f, s_vy = 60.0f;       /* where the ball is, how fast it goes (a second) */
static int   s_ox, s_oy, s_whole = 1;                    /* where it was drawn; the whole is to be drawn    */

void guest_entry(void) {
  vyd_register();
  s_x = (float)vyd_w / 2; s_y = (float)vyd_h / 3;
}

static void frame(const ev_gui_frame_tick_t* t) {
  if (t->screen_w != vyd_w || t->screen_h != vyd_h) { vyd_w = t->screen_w; vyd_h = t->screen_h; s_whole = 1; }
  if (t->full_redraw) s_whole = 1;                       /* something was over the app */
  if (t->pointer_down && t->pointer_x >= 0) { s_x = t->pointer_x; s_y = t->pointer_y; }
  else {
    const float dt = t->delta_time > 0.1f ? 0.1f : t->delta_time;
    s_x += s_vx * dt; s_y += s_vy * dt;
    if (s_x < R) { s_x = R; s_vx = -s_vx; } else if (s_x > (float)(vyd_w - R)) { s_x = (float)(vyd_w - R); s_vx = -s_vx; }
    if (s_y < R) { s_y = R; s_vy = -s_vy; } else if (s_y > (float)(vyd_h - R)) { s_y = (float)(vyd_h - R); s_vy = -s_vy; }
  }
  const int x = (int)s_x, y = (int)s_y;
  if (!s_whole && x == s_ox && y == s_oy) return;        /* nothing moved: nothing to draw */
  vyd_frame_begin();
  if (s_whole) vyd_fill(0, 0, vyd_w, vyd_h, 0x101820, 255);
  else vyd_fill(s_ox - R - 1, s_oy - R - 1, 2 * R + 3, 2 * R + 3, 0x101820, 255);   /* the ground over the old one */
  vyd_circle(x, y, R, 0xFF9F0A, 255);
  vyd_frame_end(t->frame_index);
  s_ox = x; s_oy = y; s_whole = 0;
}

void event_handler(void) {
  ev_gui_frame_tick_t t;
  if (vyd_event(&t)) frame(&t);
}
