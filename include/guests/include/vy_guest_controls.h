#ifndef VY_GUEST_CONTROLS_H
#define VY_GUEST_CONTROLS_H

/* vy_guest_controls.h — a game's touch controls over the SDK's contacts
 * (vy_guest_gui.h): a floating stick and up to VY_GUI_CTL_BUTTONS round
 * buttons, each contact owning what it pressed until it lifts -- the rules of
 * the shell's game pad (sys/ui/docs/vy_ui_gamepad.md): a finger that lands
 * in the stick's zone is the stick's, its centre where it landed (dragged
 * along past full deflection), kept wherever it goes; a finger on a button
 * presses it, a slide from button to button hands the press over; the
 * stick's and a button's fingers act at once. Outputs: the stick as
 * -127..127 on each axis and as eight-way bits (VY_KEYBIT_LEFT/RIGHT/UP/DOWN's
 * values), the buttons held as a bit each, with this frame's press and lift
 * edges. The stick math is kernel/gui/core/gui_stick.h (the shell's pad's).
 *
 * Include after vy_guest.h / vy_guest_gui.h. Per frame:
 *   vy_gui_contacts_tick(&cs, tick);         (and _touch for an app that opted in)
 *   vy_gui_controls_tick(&ctl, &cs);
 * Two contacts (the tick's) are enough for a stick and a button. */

#include "guests/include/vy_guest_gui.h"   /* vy_gui_contacts_t */
#include "kernel/gui/core/gui_stick.h"

#ifndef VY_GUI_CTL_BUTTONS
#define VY_GUI_CTL_BUTTONS 4
#endif

typedef struct { int16_t x, y, r; } vy_gui_ctl_zone_t;   /* a circle, viewport coordinates */

typedef struct {
  vy_gui_ctl_zone_t zone;                 /* where a landing finger takes the stick (its drawn circle, or wider) */
  vy_gui_ctl_zone_t btn[VY_GUI_CTL_BUTTONS];
  uint8_t           nbtn;
  gui_stick_t       stick;
  uint8_t           stick_id;             /* the finger holding the stick, 0 none          */
  uint8_t           btn_id[VY_GUI_CTL_BUTTONS];   /* the finger holding each button, 0 none  */
  /* outputs, after vy_gui_controls_tick */
  int8_t            ax, ay;               /* the stick, -127..127 (y down)                 */
  uint8_t           dirs;                 /* GUI_STICK_* held                              */
  uint32_t          held, pressed, released;   /* buttons: a bit each; the edges this frame */
} vy_gui_controls_t;

/* The stick's zone and its full deflection (px; the shell uses 5 mm). */
static inline void vy_gui_controls_init(vy_gui_controls_t* c, int16_t x, int16_t y, int16_t r, int16_t full) {
  for (unsigned i = 0; i < sizeof *c; i++) ((uint8_t*)c)[i] = 0;
  c->zone.x = x; c->zone.y = y; c->zone.r = r;
  c->stick.full = full;
}
/* Button i: a circle. */
static inline void vy_gui_controls_button(vy_gui_controls_t* c, int i, int16_t x, int16_t y, int16_t r) {
  if (i < 0 || i >= VY_GUI_CTL_BUTTONS) return;
  c->btn[i].x = x; c->btn[i].y = y; c->btn[i].r = r;
  if (i + 1 > c->nbtn) c->nbtn = (uint8_t)(i + 1);
}
/* The zones moved (a resize): the fingers keep what they hold. */
static inline void vy_gui_controls_place(vy_gui_controls_t* c, int16_t x, int16_t y, int16_t r) {
  c->zone.x = x; c->zone.y = y; c->zone.r = r;
}

static inline int vy_gui__in_zone(const vy_gui_ctl_zone_t* z, int16_t x, int16_t y) {
  const int32_t dx = x - z->x, dy = y - z->y;
  return z->r > 0 && dx * dx + dy * dy <= (int32_t)z->r * z->r;
}
static inline int vy_gui__button_at(const vy_gui_controls_t* c, int16_t x, int16_t y) {
  for (int i = 0; i < c->nbtn; i++) if (vy_gui__in_zone(&c->btn[i], x, y)) return i;
  return -1;
}
static inline const vy_gui_contact_t* vy_gui__by_id(const vy_gui_contacts_t* cs, uint8_t id) {
  if (!id) return 0;
  for (int k = 0; k < VY_GUI_CONTACTS_MAX; k++) if (cs->c[k].id == id) return &cs->c[k];
  return 0;
}

static inline void vy_gui_controls_tick(vy_gui_controls_t* c, const vy_gui_contacts_t* cs) {
  const uint32_t was = c->held;
  /* What each held finger does now; one that lifted (or was taken) lets go. */
  if (c->stick_id) {
    const vy_gui_contact_t* f = vy_gui__by_id(cs, c->stick_id);
    if (!f || !(f->flags & VY_GUI_TOUCHF_DOWN)) { c->stick_id = 0; gui_stick_lift(&c->stick); }
    else gui_stick_move(&c->stick, f->x, f->y);
  }
  for (int i = 0; i < c->nbtn; i++) {
    if (!c->btn_id[i]) continue;
    const vy_gui_contact_t* f = vy_gui__by_id(cs, c->btn_id[i]);
    if (!f || !(f->flags & VY_GUI_TOUCHF_DOWN)) { c->btn_id[i] = 0; continue; }
    const int at = vy_gui__button_at(c, f->x, f->y);
    if (at >= 0 && at != i && !c->btn_id[at]) { c->btn_id[at] = c->btn_id[i]; c->btn_id[i] = 0; }   /* slid to another button */
  }
  /* New fingers: the stick's zone, else a button. */
  for (int k = 0; k < VY_GUI_CONTACTS_MAX; k++) {
    const vy_gui_contact_t* f = &cs->c[k];
    if (!f->id || !(f->flags & VY_GUI_TOUCHF_PRESS) || !(f->flags & VY_GUI_TOUCHF_DOWN)) continue;
    if (f->id == c->stick_id) continue;
    int held_btn = 0;
    for (int i = 0; i < c->nbtn; i++) held_btn = held_btn || c->btn_id[i] == f->id;
    if (held_btn) continue;
    const int at = vy_gui__button_at(c, f->x, f->y);
    if (at >= 0 && !c->btn_id[at]) { c->btn_id[at] = f->id; continue; }
    if (!c->stick_id && vy_gui__in_zone(&c->zone, f->x, f->y)) {
      c->stick_id = f->id;
      gui_stick_land(&c->stick, f->x, f->y);
      gui_stick_move(&c->stick, f->x, f->y);
    }
  }
  c->held = 0;
  for (int i = 0; i < c->nbtn; i++) if (c->btn_id[i]) c->held |= 1u << i;
  c->pressed = c->held & ~was;
  c->released = was & ~c->held;
  c->ax = c->stick_id ? gui_stick_axis(&c->stick, c->stick.dx) : 0;
  c->ay = c->stick_id ? gui_stick_axis(&c->stick, c->stick.dy) : 0;
  c->dirs = c->stick_id ? c->stick.dirs : 0;
}

#endif /* VY_GUEST_CONTROLS_H */
