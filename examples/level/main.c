/* level -- a spirit level: a bubble that goes up the slope, green when the device lies flat.
 *
 * Shows: a sensor read each frame, and what to do where there is none. */
#include "vy/draw.h"
#include "vy/sensor.h"

#define R 22
static int32_t s_x, s_y;                /* the tilt, thousandths of the Earth's pull, smoothed */
static int s_state = -1, s_ox, s_oy, s_whole = 1;
static vyd_font_t s_font;

static void frame(const ev_gui_frame_tick_t* t) {
  if (t->screen_w != vyd_w || t->screen_h != vyd_h) { vyd_w = t->screen_w; vyd_h = t->screen_h; s_whole = 1; }
  if (t->full_redraw) s_whole = 1;
  vy_sns_sample_t v;
  const int32_t got = vy_sensor_read(VY_SNS_ACCEL, &v);
  if (got == VY_SNS_OK) { s_x += (v.v[0] - s_x) / 4; s_y += (v.v[1] - s_y) / 4; }
  const int flat = s_x > -20 && s_x < 20 && s_y > -20 && s_y < 20;
  const int state = got == VY_SNS_OK || got == VY_SNS_E_STALE || got == VY_SNS_E_WARMING ? flat : got == VY_SNS_E_PERM ? 2 : 3;
  if (state != s_state) s_whole = 1;
  s_state = state;
  const int reach = (vyd_w < vyd_h ? vyd_w : vyd_h) / 2 - R - 4;
  const int x = vyd_w / 2 - vyd_clamp(s_x, -500, 500) * reach / 500, y = vyd_h / 2 + vyd_clamp(s_y, -500, 500) * reach / 500;
  if (!s_whole && x == s_ox && y == s_oy) return;
  const uint32_t ground = state == 1 ? 0x1E5C36 : 0x20242B;
  vyd_frame_begin();
  if (s_whole) vyd_fill(0, 0, vyd_w, vyd_h, ground, 255);
  else vyd_fill(s_ox - R - 1, s_oy - R - 1, 2 * R + 3, 2 * R + 3, ground, 255);
  if (state >= 2) {
    vyd_text(0, vyd_h / 2 - 12, vyd_w - 1, vyd_h / 2 + 12, &s_font, state == 2 ? "Sensors are not allowed" : "No tilt sensor here", 0xD8DEE6, 1);
  } else {
    vyd_arc(vyd_w / 2, vyd_h / 2, R + 6, 2, 0, 360, 0xFFFFFF, 160);
    vyd_circle(x, y, R, 0xB7F05A, 255);
  }
  vyd_frame_end(t->frame_index);
  s_ox = x; s_oy = y; s_whole = 0;
}

void guest_entry(void) {
  vyd_register();
  vyd_font_open(&s_font, 16);
  vy_sensor_enable(VY_SNS_ACCEL, 60);
}

void event_handler(void) {
  ev_gui_frame_tick_t t;
  if (vyd_event(&t)) frame(&t);
}
