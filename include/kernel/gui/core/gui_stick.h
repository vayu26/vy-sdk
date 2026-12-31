/* gui_stick.h — a floating stick's integer math, shared by the built-in
 * keyboard's game pad (sys/ui/ime/vy_ime.c) and the guest SDK's controls
 * (guests/include/vy_guest_controls.h): header-only, integers only.
 *
 * The stick floats: its centre is where its finger landed, full deflection
 * `full` px from there, and a finger pushed further drags the centre along
 * (so a reversal is a short move back). It keeps its finger wherever it goes.
 * Past the dead zone (a quarter of full; it lets go at three quarters of that)
 * the finger's direction holds up to two of four directions -- eight sectors
 * of 45 degrees, the diagonals between 22.5 and 67.5 degrees off an axis, with
 * 8 degrees of hysteresis at each border (a held axis stays to 75.5 degrees, a
 * new one needs 59.5), so a thumb on a border does not flicker. The direction
 * bits are VY_KEYBIT_LEFT / RIGHT / UP / DOWN's values. */
#ifndef GUI_STICK_H
#define GUI_STICK_H

#include <stdint.h>

#define GUI_STICK_LEFT  (1u << 0)
#define GUI_STICK_RIGHT (1u << 1)
#define GUI_STICK_UP    (1u << 2)
#define GUI_STICK_DOWN  (1u << 3)

typedef struct {
  int16_t ox, oy;    /* the floating centre                            */
  int16_t dx, dy;    /* the finger from it, |d| <= full                 */
  int16_t full;      /* full deflection, px (0: the caller's default)   */
  uint8_t dirs;      /* GUI_STICK_* held                                */
} gui_stick_t;

/* Integer atan2: the angle of (y, x) in tenths of a degree, -1800..1800, counter-clockwise positive with the
 * axes taken as given. 32-bit integers only (no int64 in a guest); within 0.3 degrees: for t in 0..1,
 * atan(t) = 45 t - t (t - 1) (14.02 + 3.80 t) degrees. Shared by the SDK (vy_gui_atan2_d10, the tilt stick) and
 * the shell (Settings > Tests > Sensors). */
static inline int32_t gui_atan2_d10(int32_t y, int32_t x) {
  if (!x && !y) return 0;
  const int32_t ax = x < 0 ? -x : x, ay = y < 0 ? -y : y;
  const int32_t tq = ay <= ax ? (ay * 1024) / ax : (ax * 1024) / ay;    /* t, q10: the smaller over the larger */
  const int32_t kq = 1402 + (380 * tq) / 1024;                           /* 14.02 + 3.80 t, hundredths of a degree */
  const int32_t corr = ((tq * (tq - 1024)) / 1024) * kq / (1024 * 10);   /* t (t - 1) (...), tenths: <= 0 */
  int32_t a = (450 * tq + 512) / 1024 - corr;
  if (ay > ax) a = 900 - a;
  if (x < 0) a = 1800 - a;
  return y < 0 ? -a : a;
}

static inline int32_t gui_isqrt_i(int32_t v) {
  if (v <= 0) return 0;
  int32_t x = v, y = (x + 1) / 2;
  while (y < x) { x = y; y = (x + v / x) / 2; }
  return x;
}

/* The finger landed at (x, y): the centre there, nothing held. */
static inline void gui_stick_land(gui_stick_t* s, int16_t x, int16_t y) {
  s->ox = x; s->oy = y;
  s->dx = s->dy = 0;
  s->dirs = 0;
}

/* The finger at (x, y) (landed or moved): the centre follows past full, the
 * deflection and the held directions. */
static inline void gui_stick_move(gui_stick_t* s, int16_t x, int16_t y) {
  const int32_t full = s->full > 0 ? s->full : 1;
  int32_t dx = x - s->ox, dy = y - s->oy, d2 = dx * dx + dy * dy;
  if (d2 > full * full) {   /* pushed further: the centre follows */
    const int32_t d = gui_isqrt_i(d2);
    s->ox = (int16_t)(x - dx * full / d);
    s->oy = (int16_t)(y - dy * full / d);
    dx = x - s->ox;
    dy = y - s->oy;
    d2 = dx * dx + dy * dy;
  }
  s->dx = (int16_t)dx;
  s->dy = (int16_t)dy;
  uint8_t dirs = 0;
  const int32_t dead = full / 4, dead_out = dead * 3 / 4;
  if (d2 > (s->dirs ? dead_out * dead_out : dead * dead)) {
    const int32_t ax = dx < 0 ? -dx : dx, ay = dy < 0 ? -dy : dy;
    const int had_h = (s->dirs & (GUI_STICK_LEFT | GUI_STICK_RIGHT)) != 0;
    const int had_v = (s->dirs & (GUI_STICK_UP | GUI_STICK_DOWN)) != 0;
    /* tan 75.5 = 3.867 (an axis held keeps it), tan 59.5 = 1.698 (a new one) */
    if (ay * 1000 < ax * (had_h ? 3867 : 1698)) dirs |= dx > 0 ? GUI_STICK_RIGHT : GUI_STICK_LEFT;
    if (ax * 1000 < ay * (had_v ? 3867 : 1698)) dirs |= dy > 0 ? GUI_STICK_DOWN : GUI_STICK_UP;
  }
  s->dirs = dirs;
}

/* The finger lifted: centred, nothing held. */
static inline void gui_stick_lift(gui_stick_t* s) { s->dx = s->dy = 0; s->dirs = 0; }

/* One axis of the deflection as -127..127 of full. */
static inline int8_t gui_stick_axis(const gui_stick_t* s, int16_t d) {
  const int32_t full = s->full > 0 ? s->full : 1;
  int32_t v = (int32_t)d * 127 / full;
  if (v > 127) v = 127;
  if (v < -127) v = -127;
  return (int8_t)v;
}

#endif /* GUI_STICK_H */
