#ifndef VY_GUEST_GUI_H
#define VY_GUEST_GUI_H

/* vy_guest_gui.h — guest-side helpers for shell-level GUI control.
 *
 * VY_SC_GUI_VIEWPORT wrapper: ask the shell for a viewport-mode change
 * (fullscreen takeover vs the assigned content region). The shell grants
 * only to the foreground app; on grant a VY_EV_GUI_RESIZE arrives before
 * the next FRAME_TICK, and the reply already carries the new dimensions
 * so the guest can resize immediately.
 *
 * Include after vy_guest.h (vy_syscall_buf / vy_syscall); the ABI header comes
 * with it.
 */
#include "sys/syscall/os_syscall.h"
#include "kernel/gui/core/gui_stick.h"   /* gui_atan2_d10 */

/* Where the glass's circle lies in the app's viewport (its units): 1 and *g filled -- dia 0 when the glass is not
 * round. Only of a shell that said VY_GUI_VPF_GLASS (vp_flags: the flags of the app's last viewport info): 0, and
 * nothing is asked, of one that did not. Ask again at each VY_EV_GUI_RESIZE. */
static inline int vy_gui_glass(uint8_t vp_flags, vy_gui_glass_t* g) {
  g->cx = g->cy = 0; g->dia = 0; g->_rsvd = 0;
  if (!(vp_flags & VY_GUI_VPF_VALID) || !(vp_flags & VY_GUI_VPF_GLASS)) return 0;
  os_syscall_t* sc = (os_syscall_t*)vy_syscall_buf();
  sc->hdr.group_id = VY_SYSCALL_GROUP_GUI;
  sc->hdr.oper_id  = VY_SC_GUI_VIEWPORT;
  sc_gui_viewport_t* req = (sc_gui_viewport_t*)sc->arg_buff;
  __builtin_memset(req, 0, sizeof *req);
  req->mode   = VY_GUI_VIEWPORT_GLASS;
  req->result = -1;
  vy_syscall();
  if (req->result != 0) return 0;
  *g = req->glass;
  return 1;
}
static inline int32_t vy_gui_set_fullscreen_ex(int on, int16_t* w_out, int16_t* h_out,
                                               vy_gui_vp_info_t* vp_out) {
  os_syscall_t* sc = (os_syscall_t*)vy_syscall_buf();
  sc->hdr.group_id = VY_SYSCALL_GROUP_GUI;
  sc->hdr.oper_id  = VY_SC_GUI_VIEWPORT;
  sc_gui_viewport_t* req = (sc_gui_viewport_t*)sc->arg_buff;
  req->mode   = on ? VY_GUI_VIEWPORT_FULLSCREEN : VY_GUI_VIEWPORT_CONTENT;
  req->result = -1;
  req->viewport_w = 0;
  req->viewport_h = 0;
  vy_syscall();
  if (w_out) *w_out = req->viewport_w;
  if (h_out) *h_out = req->viewport_h;
  if (vp_out) *vp_out = req->vp;   /* ABI 4: flags & VY_GUI_VPF_VALID when the host filled it */
  return req->result;
}

static inline int32_t vy_gui_set_fullscreen(int on, int16_t* w_out, int16_t* h_out) {
  return vy_gui_set_fullscreen_ex(on, w_out, h_out, 0);
}

/* ABI 4: the contacts a FRAME_TICK carries -- out[0] the pointer (the app's
 * primary contact, with its id and flags: PRESS / RELEASE / CANCEL frames),
 * out[1] the second when there is one. Returns how many of the app's contacts
 * are down (0..5); beyond two they arrive as VY_EV_GUI_TOUCH, for a guest that
 * registered with VY_GUI_REGF_WANT_MULTITOUCH. */
static inline int vy_gui_tick_touches(const ev_gui_frame_tick_t* t, vy_gui_touch_pt_t out[2]) {
  out[0].id = t->pointer_id;
  out[0].flags = t->pointer_flags ? t->pointer_flags : (uint8_t)(t->pointer_down ? VY_GUI_TOUCHF_DOWN : 0);
  out[0].x = t->pointer_x;
  out[0].y = t->pointer_y;
  out[1].id = t->touch2_id;
  out[1].flags = t->touch2_flags;
  out[1].x = t->touch2_x;
  out[1].y = t->touch2_y;
  return t->touch_n;
}

/* ABI 4: the contacts of a VY_EV_GUI_TOUCH event -- every finger in the
 * viewport, down or just lifted (flags), for a guest that registered with
 * VY_GUI_REGF_WANT_MULTITOUCH; it arrives before FRAME_TICK on frames where
 * they changed. Copies at most `cap` into out; returns how many it holds. */
static inline int vy_gui_touches(const ev_gui_touch_t* ev, vy_gui_touch_pt_t* out, int cap) {
  int n = ev->count < 5 ? ev->count : 5;
  for (int i = 0; i < n && i < cap; i++) out[i] = ev->pt[i];
  return n;
}

/* Two-finger pinch, fed every FRAME_TICK's first two contacts
 * (vy_gui_tick_touches). While both are down it returns 1 with scale_q8 their
 * distance now over their distance when the second came down (256 = 1.0,
 * more apart = larger) and cx, cy their midpoint; otherwise 0. A new second
 * finger starts a new pinch. Zero the tracker before its first use. */
typedef struct {
  int32_t d0;       /* the distance when this pinch began */
  uint8_t active;
  uint8_t id1;      /* the second finger's id */
} vy_gui_pinch_t;

static inline int32_t vy_gui__isqrt(uint32_t v) {
  uint32_t r = 0, b = 1u << 30;
  while (b > v) b >>= 2;
  while (b) {
    if (v >= r + b) { v -= r + b; r = (r >> 1) + b; }
    else r >>= 1;
    b >>= 2;
  }
  return (int32_t)r;
}

static inline int vy_gui_pinch(vy_gui_pinch_t* p, const vy_gui_touch_pt_t pt[2], int n, int32_t* scale_q8,
                               int16_t* cx, int16_t* cy) {
  if (n < 2 || !(pt[0].flags & VY_GUI_TOUCHF_DOWN) || !(pt[1].flags & VY_GUI_TOUCHF_DOWN)) {
    p->active = 0;
    return 0;
  }
  const int32_t dx = pt[1].x - pt[0].x, dy = pt[1].y - pt[0].y;
  const int32_t d = vy_gui__isqrt((uint32_t)(dx * dx + dy * dy));
  if (!p->active || p->id1 != pt[1].id) {
    p->active = 1;
    p->id1 = pt[1].id;
    p->d0 = d > 0 ? d : 1;
  }
  *scale_q8 = (d * 256 + p->d0 / 2) / p->d0;
  *cx = (int16_t)((pt[0].x + pt[1].x) / 2);
  *cy = (int16_t)((pt[0].y + pt[1].y) / 2);
  return 1;
}

/* ── Multi-touch in a guest (ABI 4) ──────────────────────────────────────────
 * What arrives: every FRAME_TICK carries the app's primary contact (pointer_*,
 * with pointer_id / pointer_flags) and its second (touch2_*); an app that opted
 * in (VY_GUI_REGF_WANT_MULTITOUCH at registration -- or, before an engine's
 * setup header, `#define VY_GUI_WANT_MULTITOUCH 1`) also gets VY_EV_GUI_TOUCH
 * with all of its contacts, on the frames they change. Ids are the app's own,
 * stable from PRESS to RELEASE; RELEASE|CANCEL means the shell took the finger
 * (an alert opened, a slide began, the app left the front): end the gesture,
 * do not act on it.
 *
 * vy_gui_contacts_t folds both into one picture: feed it every TOUCH event
 * (vy_gui_contacts_touch) and every tick (vy_gui_contacts_tick -- the tick
 * alone is enough for an app that did not opt in: it sees two contacts), then
 * read vy_gui_contacts_t.c[] -- each with its id, point and this frame's edges
 * -- and n, the contacts down. */
#define VY_GUI_CONTACTS_MAX 5
typedef struct {
  uint8_t id;        /* the app's id for it (0: an empty slot)                    */
  uint8_t flags;     /* VY_GUI_TOUCHF_*: DOWN while held; PRESS / RELEASE / CANCEL the frame they happen */
  int16_t x, y;      /* viewport-local, not clamped                                */
  int16_t x0, y0;    /* where it landed                                            */
} vy_gui_contact_t;
typedef struct {
  vy_gui_contact_t c[VY_GUI_CONTACTS_MAX];   /* by press order, the contacts down or just lifted */
  uint8_t n;         /* down after this frame's edges                              */
  uint8_t had_touch; /* a TOUCH event came this frame: the tick adds nothing       */
  uint8_t begun;     /* this frame's first event cleared last frame's edges        */
} vy_gui_contacts_t;

static inline vy_gui_contact_t* vy_gui__contact(vy_gui_contacts_t* cs, uint8_t id, int16_t x, int16_t y, uint8_t flags) {
  int k;
  for (k = 0; k < VY_GUI_CONTACTS_MAX; k++) if (cs->c[k].id == id) break;
  if (k == VY_GUI_CONTACTS_MAX) {
    for (k = 0; k < VY_GUI_CONTACTS_MAX; k++) if (!cs->c[k].id) break;
    if (k == VY_GUI_CONTACTS_MAX) return 0;
    cs->c[k].id = id;
    cs->c[k].x0 = x;
    cs->c[k].y0 = y;
    cs->c[k].flags = 0;
  }
  if (flags & VY_GUI_TOUCHF_PRESS) { cs->c[k].x0 = x; cs->c[k].y0 = y; }
  cs->c[k].x = x;
  cs->c[k].y = y;
  cs->c[k].flags = flags;
  return &cs->c[k];
}
/* A frame's first event (the TOUCH that precedes the tick, else the tick):
 * last frame's lifts are gone, last frame's edges cleared. */
static inline void vy_gui__contacts_begin(vy_gui_contacts_t* cs) {
  if (cs->begun) return;
  for (int k = 0; k < VY_GUI_CONTACTS_MAX; k++) {
    if (!cs->c[k].id) continue;
    if (cs->c[k].flags & VY_GUI_TOUCHF_RELEASE) { cs->c[k].id = 0; cs->c[k].flags = 0; continue; }
    cs->c[k].flags &= VY_GUI_TOUCHF_DOWN;
  }
  cs->had_touch = 0;
  cs->begun = 1;
}
static inline void vy_gui__contacts_count(vy_gui_contacts_t* cs) {
  cs->n = 0;
  for (int k = 0; k < VY_GUI_CONTACTS_MAX; k++) if (cs->c[k].id && (cs->c[k].flags & VY_GUI_TOUCHF_DOWN)) cs->n++;
}
/* A VY_EV_GUI_TOUCH event (an app that opted in): every contact of the app's. */
static inline void vy_gui_contacts_touch(vy_gui_contacts_t* cs, const ev_gui_touch_t* ev) {
  vy_gui__contacts_begin(cs);
  const int n = ev->count < 5 ? ev->count : 5;
  for (int i = 0; i < n; i++) vy_gui__contact(cs, ev->pt[i].id, ev->pt[i].x, ev->pt[i].y, ev->pt[i].flags);
  cs->had_touch = 1;
  vy_gui__contacts_count(cs);
}
/* The FRAME_TICK, after any TOUCH of the frame: its two contacts when no TOUCH
 * came (an app that did not opt in). Ends the frame. */
static inline void vy_gui_contacts_tick(vy_gui_contacts_t* cs, const ev_gui_frame_tick_t* t) {
  vy_gui__contacts_begin(cs);
  if (!cs->had_touch) {
    if (t->pointer_id) vy_gui__contact(cs, t->pointer_id, t->pointer_x, t->pointer_y, t->pointer_flags);
    if (t->touch2_id && (t->touch_n >= 2 || (t->touch2_flags & VY_GUI_TOUCHF_RELEASE)))
      vy_gui__contact(cs, t->touch2_id, t->touch2_x, t->touch2_y, t->touch2_flags);
  }
  vy_gui__contacts_count(cs);
  cs->begun = 0;
}

/* Integer atan2: the angle of (y, x) in tenths of a degree, -1800..1800,
 * counter-clockwise positive in screen coordinates taken as given (y down:
 * a finger moving down reads as a positive angle). 32-bit integers only (no
 * int64 in a guest); within 0.3 degrees: for t in 0..1,
 * atan(t) = 45 t - t (t - 1) (14.02 + 3.80 t) degrees. */
static inline int32_t vy_gui_atan2_d10(int32_t y, int32_t x) { return gui_atan2_d10(y, x); }   /* kernel/gui/core/gui_stick.h */

/* Two-finger gestures from the contacts: a pan (the midpoint's travel), a
 * pinch (the distance now over the distance at the start, q8), a rotation
 * (tenths of a degree, the turn since the start) -- begin / update / end --
 * and a two-finger tap (both down and up again within VY_GUI_TAP_MS, under the
 * slop). Nothing starts until the fingers moved VY_GUI_GESTURE_SLOP px (the
 * midpoint, the distance or the angle's arc), so a two-finger tap is not a
 * zero pan. Feed it after vy_gui_contacts_tick each frame. */
#define VY_GUI_GESTURE_SLOP 6
#define VY_GUI_TAP_MS       300
enum { VY_GUI_G_NONE = 0, VY_GUI_G_BEGIN, VY_GUI_G_UPDATE, VY_GUI_G_END, VY_GUI_G_TAP2 };
typedef struct {
  uint8_t  on;           /* two fingers held                                      */
  uint8_t  active;       /* past the slop: pan / scale / angle are live            */
  uint8_t  id_a, id_b;   /* the two                                                */
  int16_t  mx0, my0;     /* the midpoint at the start, and now                     */
  int16_t  mx, my;
  int16_t  pan_dx, pan_dy;      /* the midpoint's travel since the start           */
  int16_t  step_dx, step_dy;    /* ... since the previous frame                    */
  int32_t  d0, d;        /* the distance at the start, and now                     */
  int32_t  scale_q8;     /* d / d0, 256 = 1.0                                      */
  int32_t  a0_d10, rot_d10;     /* the angle at the start; the turn since (tenths of a degree) */
  uint32_t t0_ms;        /* when the second finger landed                          */
  uint8_t  moved;        /* either finger left the slop (no tap)                   */
} vy_gui_gesture_t;

static inline int32_t vy_gui__wrap_d10(int32_t a) {
  while (a > 1800) a -= 3600;
  while (a < -1800) a += 3600;
  return a;
}

/* Returns VY_GUI_G_* for this frame; on VY_GUI_G_BEGIN / _UPDATE the fields are
 * live; VY_GUI_G_END closes a gesture (one finger lifted or was taken); a
 * two-finger tap reports VY_GUI_G_TAP2 instead of an END. */
static inline int vy_gui_gesture(vy_gui_gesture_t* g, const vy_gui_contacts_t* cs, uint32_t now_ms) {
  const vy_gui_contact_t* a = 0;
  const vy_gui_contact_t* b = 0;
  for (int k = 0; k < VY_GUI_CONTACTS_MAX; k++) {   /* the first two by press order that are down */
    const vy_gui_contact_t* c = &cs->c[k];
    if (!c->id || !(c->flags & VY_GUI_TOUCHF_DOWN)) continue;
    if (!a) a = c; else if (!b) b = c;
  }
  if (g->on) {   /* the same two still down? */
    const vy_gui_contact_t* ca = 0;
    const vy_gui_contact_t* cb = 0;
    for (int k = 0; k < VY_GUI_CONTACTS_MAX; k++) {
      if (cs->c[k].id == g->id_a) ca = &cs->c[k];
      if (cs->c[k].id == g->id_b) cb = &cs->c[k];
    }
    const int gone = !ca || !cb || !(ca->flags & VY_GUI_TOUCHF_DOWN) || !(cb->flags & VY_GUI_TOUCHF_DOWN);
    if (gone) {
      const int was_active = g->active;
      const int cancelled = (ca && (ca->flags & VY_GUI_TOUCHF_CANCEL)) || (cb && (cb->flags & VY_GUI_TOUCHF_CANCEL));
      const int tap = !was_active && !g->moved && !cancelled && now_ms - g->t0_ms <= VY_GUI_TAP_MS;
      g->on = 0;
      g->active = 0;
      return tap ? VY_GUI_G_TAP2 : (was_active ? VY_GUI_G_END : VY_GUI_G_NONE);
    }
    a = ca; b = cb;
  } else {
    if (!a || !b) return VY_GUI_G_NONE;
    g->on = 1;
    g->active = 0;
    g->moved = 0;
    g->id_a = a->id;
    g->id_b = b->id;
    g->mx0 = g->mx = (int16_t)((a->x + b->x) / 2);
    g->my0 = g->my = (int16_t)((a->y + b->y) / 2);
    const int32_t dx = b->x - a->x, dy = b->y - a->y;
    g->d0 = g->d = vy_gui__isqrt((uint32_t)(dx * dx + dy * dy));
    if (g->d0 < 1) g->d0 = 1;
    g->a0_d10 = vy_gui_atan2_d10(dy, dx);
    g->scale_q8 = 256;
    g->rot_d10 = 0;
    g->pan_dx = g->pan_dy = g->step_dx = g->step_dy = 0;
    g->t0_ms = now_ms;
    return VY_GUI_G_NONE;
  }
  const int16_t mx = (int16_t)((a->x + b->x) / 2), my = (int16_t)((a->y + b->y) / 2);
  const int32_t dx = b->x - a->x, dy = b->y - a->y;
  const int32_t d = vy_gui__isqrt((uint32_t)(dx * dx + dy * dy));
  const int32_t rot = vy_gui__wrap_d10(vy_gui_atan2_d10(dy, dx) - g->a0_d10);
  if (!g->active) {
    const int32_t pdx = mx - g->mx0, pdy = my - g->my0;
    const int32_t dd = d - g->d0;
    const int32_t arc = (d * (rot < 0 ? -rot : rot)) / 573;   /* the arc one finger drew, px (angle in tenths of a degree) */
    const int32_t s2 = VY_GUI_GESTURE_SLOP * VY_GUI_GESTURE_SLOP;
    if (pdx * pdx + pdy * pdy >= s2 || dd * dd >= s2 || arc >= VY_GUI_GESTURE_SLOP) { g->active = 1; g->moved = 1; }
    else {
      int32_t ma = (a->x - a->x0) * (a->x - a->x0) + (a->y - a->y0) * (a->y - a->y0);
      int32_t mb = (b->x - b->x0) * (b->x - b->x0) + (b->y - b->y0) * (b->y - b->y0);
      if (ma >= s2 || mb >= s2) g->moved = 1;
      g->mx = mx; g->my = my; g->d = d;
      return VY_GUI_G_NONE;
    }
    /* the gesture starts here: its origin is where the fingers are now */
    g->mx0 = mx; g->my0 = my; g->d0 = d > 0 ? d : 1; g->a0_d10 = vy_gui_atan2_d10(dy, dx);
    g->mx = mx; g->my = my; g->d = d;
    g->pan_dx = g->pan_dy = g->step_dx = g->step_dy = 0;
    g->scale_q8 = 256;
    g->rot_d10 = 0;
    return VY_GUI_G_BEGIN;
  }
  g->step_dx = (int16_t)(mx - g->mx);
  g->step_dy = (int16_t)(my - g->my);
  g->mx = mx; g->my = my;
  g->pan_dx = (int16_t)(mx - g->mx0);
  g->pan_dy = (int16_t)(my - g->my0);
  g->d = d;
  g->scale_q8 = (d * 256 + g->d0 / 2) / g->d0;
  g->rot_d10 = vy_gui__wrap_d10(vy_gui_atan2_d10(dy, dx) - g->a0_d10);
  return VY_GUI_G_UPDATE;
}

/* Two fingers for an engine that routes ONE pointer and a wheel (vyr_input_ex,
 * clay_lite_route_input): fold the tick, then route what it says. One finger:
 * the pointer as today. Two: on the frame the second lands the first's press
 * is released AWAY (`away`: route the pointer up at (-1, -1) first -- a release
 * off the element is a cancel in both engines, no click; vyr guests may call
 * vyr_input_cancel() instead), then while two are held the pointer is up at
 * their midpoint and the midpoint's travel comes as wheel deltas (px: the
 * content follows the fingers; clv3 takes px / 15 in its wheel units), and
 * nothing presses again until every finger is up (the shell's chrome rule).
 * A pinch or a rotation is the caller's: `gesture` is VY_GUI_G_* this frame
 * and `two.g` holds scale_q8 / rot_d10. */
typedef struct { vy_gui_contacts_t cs; vy_gui_gesture_t g; uint8_t was_on, block; } vy_gui_two_t;
typedef struct {
  int16_t x, y;                 /* the pointer to route                         */
  uint8_t down;
  uint8_t away;                 /* first, this frame: the pointer up at (-1, -1) */
  int16_t wheel_dx, wheel_dy;   /* px, at (x, y)                                */
  int     gesture;              /* VY_GUI_G_* this frame                        */
} vy_gui_two_out_t;
static inline void vy_gui_two_tick(vy_gui_two_t* s, const ev_gui_frame_tick_t* t, vy_gui_two_out_t* o) {
  vy_gui_contacts_tick(&s->cs, t);
  o->gesture = vy_gui_gesture(&s->g, &s->cs, t->now_ms);
  o->away = 0;
  o->wheel_dx = o->wheel_dy = 0;
  if (s->g.on && !s->was_on) o->away = 1;   /* the second finger landed: the press lets go, off the element */
  if (s->g.on || s->block) {
    s->block = 1;
    o->x = s->g.on ? s->g.mx : t->pointer_x;
    o->y = s->g.on ? s->g.my : t->pointer_y;
    o->down = 0;
    if (o->gesture == VY_GUI_G_UPDATE) { o->wheel_dx = s->g.step_dx; o->wheel_dy = s->g.step_dy; }
    if (s->cs.n == 0) s->block = 0;
  } else {
    o->x = t->pointer_x;
    o->y = t->pointer_y;
    o->down = t->pointer_down ? 1 : 0;
  }
  s->was_on = s->g.on;
}

/* VY_SC_GUI_IME wrapper: summon (on=1) or dismiss (on=0) the system IME —
 * call on text-field focus/blur. Granted only to the foreground app; the
 * shrunken/restored content viewport arrives via VY_EV_GUI_RESIZE. Returns
 * 0 on grant, negative when denied or no IME is available. */
static inline int32_t vy_gui_ime_open(int on) {
  os_syscall_t* sc = (os_syscall_t*)vy_syscall_buf();
  sc->hdr.group_id = VY_SYSCALL_GROUP_GUI;
  sc->hdr.oper_id  = VY_SC_GUI_IME;
  sc_gui_ime_t* req = (sc_gui_ime_t*)sc->arg_buff;
  req->open   = (uint8_t)(on ? 1 : 0);
  req->result = -1;
  req->ime_h  = 0;
  vy_syscall();
  return req->result;
}

/* VY_SC_GUI_ASSET_READ wrapper: copy `len` bytes from this guest's OWN v7 blob
 * asset (asset_id, from the generated VY_ASSET_* header) at byte offset src_off
 * into guest linear memory at `dst`. This is the STREAMING primitive for data
 * the guest's own CPU parses — level geometry, meshes, animation, collision —
 * that is too large to keep in the ≤1 MiB linear memory: page in a slice, parse
 * it, reuse the buffer. Render resources (textures/PCM) must NOT come through
 * here — reference them by asset ID in the draw/synth op so the host samples
 * them in place (zero-copy). Returns bytes copied (== len) or <0 on error. */
static inline int32_t vy_asset_read(uint32_t asset_id, uint32_t src_off,
                                    void* dst, uint32_t len) {
  os_syscall_t* sc = (os_syscall_t*)vy_syscall_buf();
  sc->hdr.group_id = VY_SYSCALL_GROUP_GUI;
  sc->hdr.oper_id  = VY_SC_GUI_ASSET_READ;
  sc_gui_asset_read_t* req = (sc_gui_asset_read_t*)sc->arg_buff;
  req->asset_id = asset_id;
  req->src_off  = src_off;
  req->len      = len;
  req->dst_off  = (uint32_t)(uintptr_t)dst;
  req->result   = -1;
  vy_syscall();
  return req->result;
}

#endif /* VY_GUEST_GUI_H */
