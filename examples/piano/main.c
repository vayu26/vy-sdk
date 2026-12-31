/* piano -- eight keys that sound where they are touched.
 *
 * Shows: drawing by hand only what changed, and sound from the system's synthesizer: a note is a few bytes, not samples. */
#include "vy/draw.h"
#include "vy/sfx.h"

#define KEYS 8
static const uint16_t k_hz[KEYS] = { 262, 294, 330, 349, 392, 440, 494, 523 };       /* C to C */
static const uint32_t k_colour[KEYS] = { 0xE5484D, 0xF76B15, 0xFFB224, 0x46A758, 0x12A594, 0x0091FF, 0x6E56CF, 0xE93D82 };
static int s_down = -1, s_was = -2;    /* the key touched now, and the one drawn so (-2: none drawn yet) */

static void play(int k) {
  vy_synth_voice_params_t v = SFX_SOFT;
  v.freq_hz = k_hz[k];
  v.dur_ms = 400;
  sfx_play(&v);
}

static void key(int k, int down) {
  const int x0 = vyd_w * k / KEYS, x1 = vyd_w * (k + 1) / KEYS;
  vyd_fill(x0, 0, x1 - x0, vyd_h, 0x111113, 255);
  vyd_fill_r(x0 + 2, 4, x1 - x0 - 4, vyd_h - 8, 8, down ? 0xFFFFFF : k_colour[k], 255);
}

static void frame(const ev_gui_frame_tick_t* t) {
  if (t->screen_w != vyd_w || t->screen_h != vyd_h) { vyd_w = t->screen_w; vyd_h = t->screen_h; s_was = -2; }
  if (t->full_redraw) s_was = -2;
  const int k = t->pointer_down && t->pointer_x >= 0 && t->pointer_x < vyd_w ? t->pointer_x * KEYS / vyd_w : -1;
  if (k >= 0 && k != s_down) play(k);                  /* touched, or slid on to */
  s_down = k;
  if (s_down == s_was) return;                         /* nothing changed: nothing is drawn, nothing is spent */
  vyd_frame_begin();
  if (s_was == -2) for (int i = 0; i < KEYS; i++) key(i, i == s_down);
  else {
    if (s_was >= 0) key(s_was, 0);
    if (s_down >= 0) key(s_down, 1);
  }
  vyd_frame_end(t->frame_index);
  s_was = s_down;
}

void guest_entry(void) {
  vyd_register();
  sfx_init();                          /* no sound here, or not allowed: every note is silent, the app goes on */
}

void event_handler(void) {
  ev_gui_frame_tick_t t;
  if (vyd_event(&t)) frame(&t);
}
