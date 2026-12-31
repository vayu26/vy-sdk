/* vk_app.h -- what every Essentials app (guests/essentials/<app>) starts from: the vyr toolkit built into the app's
 * one translation unit, the app's pool and context, the suite's one look, and the handful of calls every vyr app
 * otherwise types again (registering with the shell, the glass's safe insets, measuring text, timers, the clock).
 *
 * An app is one .c file. Before this header it says what it is and what it needs:
 *
 *   #include "sys/syscall/os_syscall.h"            // VY_CAP_*
 *   #define VY_APP_NAME    "Calculator"            // the manifest (guests/include/vy_guest.h)
 *   #define VY_APP_PACKAGE "com.vy.calculator"
 *   #define VK_NODES  120                         // the pool: nodes ...
 *   #define VK_TEXTS  64                          // ... and nodes that carry text
 *   #define VK_ACCENT 0xFFFF9F0Au                 // the app's own colour (the look's one variable)
 *   #define VK_APP_LOOK calc_look                 // optional: the app's own styles, filled after the suite's
 *   #define VK_RES_H  "ess_calc.h"                // optional: a record kept right after the vyr context, which a
 *   #define VK_RES_T  calc_res_t                  // host test reads and writes (ess.res): its header and its type
 *   #include "vk_app.h"
 *
 * and then:
 *
 *   guest_entry():   vk_start(flags);  vk_root_panel(...) and the tree under it, in the ESS_ST_* styles;
 *                    vk_measure_on();
 *   event_handler(): switch (vk_event(&tick)) { case VK_EV_FRAME: ...; vk_input(&tick); ...  case VK_EV_RESIZE: ... }
 *
 * The look follows the shell's theme, light or dark, where the shell says which (vk_env.dark; a change arrives as
 * VK_EV_RESIZE, the styles already refilled).
 *
 * Sizes are in dp (a vyr app's unit: the shell scales them to the glass). vk_env says how large the app's part of
 * the glass is and how far in from each edge its content has to stay to be seen whole (round glass). */
#ifndef VK_APP_H
#define VK_APP_H

#include <stddef.h>
#include <stdint.h>

#include "sys/syscall/os_syscall.h"
#include "guests/include/vy_guest.h"
#include "guests/include/libc_freestanding.h"
#include "kernel/peri/vy_input.h"   /* VY_KEY_* */
#include "guests/include/vy_guest_gui.h"   /* vy_gui_glass */

void _putchar(char c) { (void)c; }
#include "deps/printf/printf.c"

#define VYR_FREESTANDING 1
#define VYR_NO_STDIO     1
#define VYR_BUILD_ONLY   1   /* the app builds the tree and routes input; the shell lays it out and draws it */
#define VYR_LENS         1   /* a list's thumb placed by the kit: a bead on a round glass's edge (vk__rim_bead) */
#define VYR_LENS_ROWS    32
#include "kernel/gui/retained/vyr_node.c"
#include "kernel/gui/retained/vyr_dirty.c"
#include "kernel/gui/retained/vyr_region.c"
#include "kernel/gui/retained/vyr_input.c"
#include "kernel/gui/retained/vyr_layout.c"
#include "kernel/gui/retained/vyr_widgets.h"

#ifndef VK_NODES
#define VK_NODES 96
#endif
#ifndef VK_TEXTS
#define VK_TEXTS 48
#endif
#ifndef VK_USERS
#define VK_USERS VYR_USERS_DEFAULT
#endif
#ifndef VK_ACCENT
#define VK_ACCENT 0xFF4C8DF6u
#endif
#ifdef VK_RES_H
#include VK_RES_H              /* the header that declares VK_RES_T, shared with the app's host test */
#endif
#ifndef VK_RES_T
typedef struct { uint32_t magic; } vk_res0_t;
#define VK_RES_T vk_res0_t
#endif

/* The context the shell is given, and the app's record after it (a host test finds it at ctx_off + sizeof ctx). */
static struct { vyr_ctx_t ctx; VK_RES_T res; } ess;
static vyr_node_t       vk_pool[VYR_POOL_SLOTS(VK_NODES, VK_TEXTS)];
static void*            vk_users[VK_USERS];
static vyr_style_pool_t vk_styles;
static vyr_theme_t      vk_theme;

typedef struct {
  int16_t  vw, vh;                              /* the app's part of the glass, dp                              */
  int16_t  safe_l, safe_t, safe_r, safe_b;      /* insets to what the glass shows whole                         */
  uint8_t  round;                               /* the glass is a circle                                        */
  uint8_t  rim;                                 /* ... and the shell said where it lies: the rim layout is on   */
  int16_t  gx, gy, gd;                          /* the circle's centre in the app's part, its diameter (dp)     */
  uint8_t  dark;                                /* the look in effect is the dark one (the shell's theme; dark
                                                 * where the shell does not say)                                  */
  uint8_t  started;
} vk_env_t;
static vk_env_t vk_env;
static vyr_handle_t vk_root;                   /* the tree's root (vk_root_panel): repainted whole on a new theme */

/* ── the look ───────────────────────────────────────────────────────────────────────────────────────────────────── */
/* One look for the suite, in the shell's theme: its light or its dark grounds and text (sys/ui/vy_ui_theme.c's
 * palettes; dark where the shell does not say), and the app's accent. Styles are indexes (ESS_ST_*), so a change of
 * theme refills the pool and nothing in the tree changes; an app adds its own styles from VK_ST_N on in a function
 * it names before this header (#define VK_APP_LOOK my_look), which runs after every fill. */
enum {
  VK_ST_BG = 0,        /* the app's ground                                        */
  VK_ST_SURFACE,       /* a card, a field, a display                              */
  VK_ST_SURFACE_HI,    /* ... raised or pressed                                   */
  VK_ST_TEXT,          /* text styles: no ground                                  */
  VK_ST_DIM,
  VK_ST_FAINT,
  VK_ST_ACCENT_TEXT,
  VK_ST_ON_ACCENT,     /* text on the accent                                      */
  VK_ST_DANGER_TEXT,
  VK_ST_KEY,           /* a neutral button, and pressed                           */
  VK_ST_KEY_P,
  VK_ST_KEY2,          /* a quieter button (secondary functions), and pressed     */
  VK_ST_KEY2_P,
  VK_ST_TINT,          /* a button tinted with the accent, and pressed            */
  VK_ST_TINT_P,
  VK_ST_ACCENT,        /* the one button that matters, and pressed                */
  VK_ST_ACCENT_P,
  VK_ST_DANGER,
  VK_ST_DANGER_P,
  VK_ST_THUMB,         /* a scroll view's thumb                                   */
  VK_ST_BACKDROP,      /* behind a sheet                                          */
  VK_ST_SHEET,
  VK_ST_BAR,           /* a bar across the app (tabs), and one of its cells pressed */
  VK_ST_BAR_P,
  VK_ST_SW_OFF,        /* a switch: its track off and on, its thumb               */
  VK_ST_SW_ON,
  VK_ST_SW_THUMB,
  VK_ST_DIVIDER,       /* a hairline, a track                                     */
  VK_ST_INPUT,         /* a field to type in, and while it is typed in            */
  VK_ST_INPUT_FOCUS,
  VK_ST_CURSOR,
  VK_ST_N
};
#define VK_RADIUS 12              /* a button's and a card's corner, dp */
/* The least height of anything a finger is asked to hit, dp: 32, and 30 on a glass so small that every row counts
 * (under 220 dp of height). An app's layout gives its buttons, chips and rows at least this; its test checks. */
#define VK_TAP_MIN       32
#define VK_TAP_MIN_TIGHT 30

/* The colours in effect (ARGB), for an app's own styles. */
typedef struct {
  uint32_t bg, surface, text, dim, faint, danger;
  uint32_t accent;        /* the app's                                             */
  uint32_t accent_text;   /* ... as text on the ground (darker on a light ground)  */
  uint32_t on_accent;     /* text on the accent                                    */
  uint32_t ink;           /* what raises a surface: white on dark, black on light  */
  uint8_t  dark;
} vk_pal_t;
static vk_pal_t vk_pal;

/* b laid over a at pct percent, opaque. */
static uint32_t vk_mix(uint32_t a, uint32_t b, int pct) {
  uint32_t out = 0xFF000000u;
  for (int sh = 0; sh <= 16; sh += 8) {
    const int ca = (int)((a >> sh) & 0xFFu), cb = (int)((b >> sh) & 0xFFu);
    out |= (uint32_t)((ca * (100 - pct) + cb * pct + 50) / 100) << sh;
  }
  return out;
}
static void vk_style(int i, uint32_t bg, uint32_t text, int16_t radius) {
  if (i < 0 || i >= VYR_MAX_STYLES) return;
  vk_styles.entries[i].background_color = bg;
  vk_styles.entries[i].text_color = text;
  vk_styles.entries[i].corner_radius = radius;
  vk_styles.entries[i].border_color = 0;
  vk_styles.entries[i].border_thickness = 0;
  if (vk_styles.count <= i) vk_styles.count = (uint16_t)(i + 1);
}
#ifdef VK_APP_LOOK
static void VK_APP_LOOK(void);
#endif
static void vk_look(uint32_t accent, int dark) {
  vk_pal_t* p = &vk_pal;
  p->dark = (uint8_t)(dark != 0);
  p->accent = accent;
  if (dark) { p->bg = 0xFF000000u; p->surface = 0xFF15171Cu; p->text = 0xFFE8EAEFu; p->dim = 0xFF8D929Cu; p->faint = 0xFF5C616Bu; p->danger = 0xFFE45050u; }
  else      { p->bg = 0xFFEFEFF2u; p->surface = 0xFFFFFFFFu; p->text = 0xFF24262Bu; p->dim = 0xFF6E7380u; p->faint = 0xFF9EA3ADu; p->danger = 0xFFD04040u; }
  p->ink = dark ? 0xFFFFFFFFu : 0xFF000000u;
  /* A light accent (orange, amber) carries dark text and is darkened where it is itself text on a light ground. */
  const int lum = (int)(((accent >> 16) & 0xFFu) * 299u + ((accent >> 8) & 0xFFu) * 587u + (accent & 0xFFu) * 114u) / 1000;
  p->on_accent = lum > 150 ? 0xFF14161Au : 0xFFFFFFFFu;
  p->accent_text = dark ? accent : vk_mix(accent, 0xFF000000u, lum > 150 ? 36 : 8);
  const uint32_t key = dark ? vk_mix(p->bg, p->ink, 14) : p->surface, key2 = vk_mix(p->bg, p->ink, dark ? 8 : 6);
  vk_style(VK_ST_BG,          p->bg, p->text, 0);
  vk_style(VK_ST_SURFACE,     p->surface, p->text, VK_RADIUS);
  vk_style(VK_ST_SURFACE_HI,  vk_mix(p->surface, p->ink, 9), p->text, VK_RADIUS);
  vk_style(VK_ST_TEXT,        0, p->text, 0);
  vk_style(VK_ST_DIM,         0, p->dim, 0);
  vk_style(VK_ST_FAINT,       0, p->faint, 0);
  vk_style(VK_ST_ACCENT_TEXT, 0, p->accent_text, 0);
  vk_style(VK_ST_ON_ACCENT,   0, p->on_accent, 0);
  vk_style(VK_ST_DANGER_TEXT, 0, p->danger, 0);
  vk_style(VK_ST_KEY,         key, p->text, VK_RADIUS);
  vk_style(VK_ST_KEY_P,       vk_mix(key, p->ink, dark ? 14 : 10), p->text, VK_RADIUS);
  vk_style(VK_ST_KEY2,        key2, p->dim, VK_RADIUS);
  vk_style(VK_ST_KEY2_P,      vk_mix(key2, p->ink, 12), p->text, VK_RADIUS);
  vk_style(VK_ST_TINT,        vk_mix(p->bg, accent, dark ? 24 : 20), p->accent_text, VK_RADIUS);
  vk_style(VK_ST_TINT_P,      vk_mix(p->bg, accent, 40), p->accent_text, VK_RADIUS);
  vk_style(VK_ST_ACCENT,      accent, p->on_accent, VK_RADIUS);
  vk_style(VK_ST_ACCENT_P,    vk_mix(accent, 0xFF000000u, dark ? 22 : 14), p->on_accent, VK_RADIUS);
  vk_style(VK_ST_DANGER,      p->danger, 0xFFFFFFFFu, VK_RADIUS);
  vk_style(VK_ST_DANGER_P,    vk_mix(p->danger, 0xFF000000u, 22), 0xFFFFFFFFu, VK_RADIUS);
  vk_style(VK_ST_THUMB,       dark ? 0x55FFFFFFu : 0x55000000u, 0, 2);
  vk_style(VK_ST_BACKDROP,    dark ? 0xC0000000u : 0x99101216u, 0, 0);
  vk_style(VK_ST_SHEET,       dark ? vk_mix(p->surface, p->ink, 5) : p->surface, p->text, 16);
  vk_style(VK_ST_BAR,         dark ? vk_mix(p->bg, p->ink, 7) : p->surface, p->dim, 0);
  vk_style(VK_ST_BAR_P,       vk_mix(dark ? vk_mix(p->bg, p->ink, 7) : p->surface, p->ink, 10), p->dim, 0);
  vk_style(VK_ST_SW_OFF,      vk_mix(p->bg, p->ink, dark ? 24 : 20), 0, 12);
  vk_style(VK_ST_SW_ON,       accent, 0, 12);
  vk_style(VK_ST_SW_THUMB,    0xFFFFFFFFu, 0, 9);
  vk_style(VK_ST_DIVIDER,     vk_mix(p->bg, p->ink, dark ? 16 : 12), 0, 2);
  vk_style(VK_ST_INPUT,       dark ? vk_mix(p->bg, p->ink, 10) : p->surface, p->text, 10);
  vk_style(VK_ST_INPUT_FOCUS, vk_mix(dark ? vk_mix(p->bg, p->ink, 10) : p->surface, accent, 14), p->text, 10);
  vk_style(VK_ST_CURSOR,      accent, 0, 0);
  memset(&vk_theme, 0, sizeof vk_theme);
  vk_theme.btn_default = VK_ST_KEY; vk_theme.btn_hover = VK_ST_KEY; vk_theme.btn_pressed = VK_ST_KEY_P;
  vk_theme.btn_text = VK_ST_TEXT;
  vk_theme.text_dark = VK_ST_TEXT; vk_theme.text_light = VK_ST_TEXT;
  vk_theme.card_bg = VK_ST_BG; vk_theme.modal_card = VK_ST_SHEET;
  vk_theme.scrollbar_thumb = VK_ST_THUMB;
  vk_theme.sw_off = VK_ST_SW_OFF; vk_theme.sw_on = VK_ST_SW_ON; vk_theme.sw_hover = VK_ST_SW_OFF;
  vk_theme.sw_pressed = VK_ST_SW_OFF; vk_theme.sw_thumb = VK_ST_SW_THUMB;
  vk_theme.sl_track = VK_ST_DIVIDER; vk_theme.sl_fill = VK_ST_ACCENT; vk_theme.sl_thumb = VK_ST_SW_THUMB;
  vk_theme.input_box = VK_ST_INPUT; vk_theme.input_focus = VK_ST_INPUT_FOCUS; vk_theme.input_hover = VK_ST_INPUT;
  vk_theme.input_placeholder = VK_ST_FAINT; vk_theme.input_cursor = VK_ST_CURSOR;
  vk_theme.font_size = 15; vk_theme.small_font = 12;
  /* Scroll thumbs as the shell's: on the view's edge, shown while it moves and gone a second after (vk_start and
   * vk_input run their clock). A list is laid across the whole width (vk_scroll_pad), so that edge is the
   * screen's and the thumb lies in the side margin the rows have anyway: no room is set aside for it. */
  vk_theme.scrollbar_w = 3; vk_theme.scrollbar_margin = 2;
  vk_theme.scrollbar_hide_delay_ms = 1000;
  vk_theme.scrollbar_min_div = 10;   /* the shortest thumb a tenth of its view, as the shell's */
#ifdef VK_APP_LOOK
  VK_APP_LOOK();
#endif
}

/* ── the shell ──────────────────────────────────────────────────────────────────────────────────────────────────── */
static void vk__glass(int16_t vw, int16_t vh, const vy_gui_vp_info_t* vp) {
  const int ok = vp && (vp->flags & VY_GUI_VPF_VALID);
  if (vw > 0) vk_env.vw = vw;
  if (vh > 0) vk_env.vh = vh;
  vk_env.safe_l = ok ? vp->safe_l : 0; vk_env.safe_t = ok ? vp->safe_t : 0;
  vk_env.safe_r = ok ? vp->safe_r : 0; vk_env.safe_b = ok ? vp->safe_b : 0;
  vk_env.round = ok && vp->shape == VY_GUI_SHAPE_ROUND;
  {   /* where the circle lies (a shell that says: VY_GUI_VPF_GLASS): asked at the start and at every new size */
    vy_gui_glass_t g;
    const int have = ok && vk_env.round && vy_gui_glass(vp->flags, &g) && g.dia > 0;
    vk_env.gx = have ? g.cx : 0; vk_env.gy = have ? g.cy : 0; vk_env.gd = have ? (int16_t)g.dia : 0;
    vk_env.rim = (uint8_t)have;
  }
  /* The shell's theme, where it says (VY_GUI_VPF_THEME); a new one: the pool refilled, the whole tree repainted. */
  const uint8_t dark = (ok && (vp->flags & VY_GUI_VPF_THEME)) ? (uint8_t)((vp->flags & VY_GUI_VPF_DARK) != 0) : 1;
  if (dark != vk_env.dark || !vk_styles.count) {
    vk_env.dark = dark;
    vk_look(VK_ACCENT, dark);
    if (vk_env.started && vyr_valid(vk_root)) vyr_mark_paint_dirty(vk_root.id);
  }
}
/* The app's start: the toolkit, the look, and the app made known to the shell. req_flags: VY_GUI_REGF_* (an app
 * that keeps its content inside vk_env's insets asks for VY_GUI_REGF_WANT_FULL_SHAPE and gets the whole of a
 * round glass). */
static void vk_start(uint8_t req_flags) {
  vk_root = VYR_NULL_HANDLE;
  vyr_thumbs_tick(0);                             /* the thumbs' clock before any view is built: they start hidden */
  vyr_init(&ess.ctx, vk_pool, sizeof vk_pool, vk_users, VK_USERS);
  os_syscall_t* sc = (os_syscall_t*)vy_syscall_buf();
  sc->hdr.group_id = VY_SYSCALL_GROUP_GUI;
  sc->hdr.oper_id  = VY_SC_GUI_REGISTER_CTX;
  sc_gui_register_ctx_t* req = (sc_gui_register_ctx_t*)sc->arg_buff;
  req->ctx_off    = (uint32_t)(uintptr_t)&ess.ctx;
  req->guest_kind = VY_GUI_GUEST_VYR;
  req->req_flags  = req_flags;
  req->result     = 0;
  vy_syscall();
  const vy_gui_vp_info_t vp = req->vp;
  vk__glass(req->viewport_w, req->viewport_h, &vp);
  vyr_set_styles(&vk_styles);
  vk_env.started = 1;
}
static void vk__measure(void* font, const char* text, uint16_t len, uint8_t size, int16_t* out_w, int16_t* out_h) {
  (void)font;
  os_syscall_t* sc = (os_syscall_t*)vy_syscall_buf();
  sc->hdr.group_id = VY_SYSCALL_GROUP_GUI;
  sc->hdr.oper_id  = VY_SC_GUI_MEASURE_TEXT;
  sc_gui_measure_text_t* req = (sc_gui_measure_text_t*)sc->arg_buff;
  req->text_off  = (uint32_t)(uintptr_t)text;
  req->length    = len;
  req->font_size = size;
  if (out_w) { req->query = VY_GUI_MEASURE_WIDTH;  req->result = 0; vy_syscall(); *out_w = (int16_t)req->result; }
  if (out_h) { req->query = VY_GUI_MEASURE_HEIGHT; req->result = 0; vy_syscall(); *out_h = (int16_t)req->result; }
}
/* From here on a text set on a node is measured through the shell's font, so its box follows it. Called once the
 * tree is built: the build's own texts are measured by the shell, at no call each. */
static inline void vk_measure_on(void) { vyr_set_measure(vk__measure, 0); }
/* A text's width in the shell's font, dp. */
static int16_t vk_text_w(const char* text, uint8_t size) {
  int16_t w = 0;
  uint16_t n = 0;
  while (text[n]) n++;
  vk__measure(0, text, n, size, &w, 0);
  return w;
}

enum { VK_EV_OTHER = 0, VK_EV_FRAME, VK_EV_RESIZE, VK_EV_TIMER };
/* What the event in the syscall buffer is. VK_EV_FRAME: *tick is the frame tick (copied: any call reuses the
 * buffer). VK_EV_RESIZE: vk_env holds the new size and insets. */
static void vk__save_try(void);
static uint8_t vk__save_waits;
static int vk_event(ev_gui_frame_tick_t* tick) {
  const os_syscall_t* sc = (const os_syscall_t*)vy_syscall_buf();
  if (!vk_env.started) return VK_EV_OTHER;
  if (sc->hdr.group_id == VY_SYSCALL_GROUP_BASIC && sc->hdr.oper_id == VY_EV_BASIC_TIMER_FIRED) {
    if (vk__save_waits) vk__save_try();          /* a state the store refused for its rate: again */
    return VK_EV_TIMER;
  }
  if (sc->hdr.group_id != VY_SYSCALL_GROUP_GUI) return VK_EV_OTHER;
  if (sc->hdr.oper_id == VY_EV_GUI_FRAME_TICK) {
    *tick = *(const ev_gui_frame_tick_t*)sc->arg_buff;
    if (vk__save_waits && (tick->frame_index & 15u) == 0u) vk__save_try();
    return VK_EV_FRAME;
  }
  if (sc->hdr.oper_id == VY_EV_GUI_RESIZE) {
    const ev_gui_resize_t ev = *(const ev_gui_resize_t*)sc->arg_buff;
    vk__glass(ev.viewport_w, ev.viewport_h, &ev.vp);
    return VK_EV_RESIZE;
  }
  return VK_EV_OTHER;
}
/* A frame's pointer and wheel into the tree, and its scroll views moved on. True when something was touched. */
static void vk__rim_frame(void);
static bool vk_input(const ev_gui_frame_tick_t* t) {
  const bool hit = vyr_input_ex(t->pointer_x, t->pointer_y, t->pointer_down != 0, (int16_t)(t->scroll_x * 15.0f),
                                (int16_t)(t->scroll_y * 15.0f));
  vyr_scroll_animate();
  vk__rim_frame();                               /* a round glass: the scroll views' rows as wide as it is where they are */
  vyr_thumbs_tick(t->now_ms);                     /* thumbs still for a second hide */
  return hit;
}

/* ── time ───────────────────────────────────────────────────────────────────────────────────────────────────────── */
static uint64_t vk__time(uint16_t op) {
  os_syscall_t* sc = (os_syscall_t*)vy_syscall_buf();
  sc->hdr.group_id = VY_SYSCALL_GROUP_BASIC;
  sc->hdr.oper_id  = op;
  sc_time_t* r = (sc_time_t*)sc->arg_buff;
  r->time_ms = 0;
  vy_syscall();
  return r->time_ms;
}
static inline uint64_t vk_now_ms(void)  { return vk__time(VY_SC_BASIC_TIME_NOW); }    /* since the system started */
static inline uint64_t vk_wall_ms(void) { return vk__time(VY_SC_BASIC_TIME_WALL); }   /* UTC, since 1970          */

/* The app's timer: VK_EV_TIMER every `ms` (0: none). It runs behind other apps and through a sleeping display,
 * where there are no frames. (The kit keeps a timer of its own while a save waits to be tried again; the two share
 * one subscription, at the shorter period, and the app sees VK_EV_TIMER for either.) */
static int32_t  vk__timer;
static uint32_t vk__timer_ms, vk__timer_want[2];   /* [0] the app's, [1] the kit's */
static void vk__timer_apply(void) {
  uint32_t ms = vk__timer_want[0];
  if (vk__timer_want[1] && (!ms || vk__timer_want[1] < ms)) ms = vk__timer_want[1];
  if (vk__timer_ms == ms) return;
  os_syscall_t* sc = (os_syscall_t*)vy_syscall_buf();
  if (vk__timer > 0) {
    sc->hdr.group_id = VY_SYSCALL_GROUP_BASIC; sc->hdr.oper_id = VY_SC_BASIC_UNSUBSCRIBE;
    ((sc_unsubscribe_t*)sc->arg_buff)->sub_handle = vk__timer;
    vy_syscall();
    vk__timer = 0;
  }
  vk__timer_ms = ms;
  if (!ms) return;
  sc = (os_syscall_t*)vy_syscall_buf();
  sc->hdr.group_id = VY_SYSCALL_GROUP_BASIC; sc->hdr.oper_id = VY_SC_BASIC_TIMER_SUB;
  sc_timer_sub_t* ts = (sc_timer_sub_t*)sc->arg_buff;
  ts->period_ms = ms; ts->flags = VY_SUB_FLAG_REPEAT; ts->sub_handle = 0;
  vy_syscall();
  vk__timer = ts->sub_handle;
}
static void vk_timer(uint32_t ms) { vk__timer_want[0] = ms; vk__timer_apply(); }

/* ── the app's state, kept between runs ─────────────────────────────────────────────────────────────────────────── */
/* The app's store (guests/include/vy_guest_store.h) takes a burst of writes and then about two a second; a write
 * it refuses for that (VY_STORE_E_BUSY) is not lost here: it is tried again, from every event and from a timer of
 * the kit's own, until the store takes it. The app gives the write once (vk_save_init: a function that puts its
 * state and returns the store's answer) and calls vk_save() whenever its state changed. */
typedef int32_t (*vk_put_fn)(void);
static vk_put_fn vk__save_put;
static uint8_t    vk_saved;            /* the last write reached the store                           */
static void vk__save_try(void) {
  if (!vk__save_put) return;
  const int32_t r = vk__save_put();
  vk_saved = r == 0;
  vk__save_waits = r == VY_STORE_E_BUSY;                 /* (any other refusal -- no store, the user's "no" -- stands) */
  vk__timer_want[1] = vk__save_waits ? 300u : 0u;
  vk__timer_apply();
}
static inline void vk_save_init(vk_put_fn put) { vk__save_put = put; }
static inline void vk_save(void) { vk__save_try(); }

/* ── small parts ────────────────────────────────────────────────────────────────────────────────────────────────── */
/* How an app's content keeps clear of the glass's sides: `margin` dp in from what is seen whole, as a layout's
 * left and right padding. The app's root carries the top and bottom insets only (vk_root_layout), so that a list
 * can reach both sides of the screen. */
#define VK_SIDES(margin) (int16_t)(vk_env.safe_l + (margin)), (int16_t)(vk_env.safe_r + (margin))
/* The root's layout: a column the whole width of the glass, inside its top and bottom insets. */
static inline vyr_layout_t vk_root_layout(void) {
  return VYR_LAYOUT(.flex_dir = VYR_COL, .align = VYR_ALIGN_STRETCH, .padding = { 0, 0, vk_env.safe_t, vk_env.safe_b });
}
/* An app whose root ends in a bar of tabs (vk_tabs_size): on a round glass the bar lies on the bottom arc, under the
 * square the rest keeps to -- the root reaches down to the band the shell's own swipes begin in. How far the root's
 * bottom is in from the app's: vk_tabs_inset(). Any other glass: vk_root_layout's. */
#define VK_RIM_BAND 16      /* dp along the top and bottom edge of a round glass the shell's own swipes begin in */
static inline int vk_tabs_inset(void) { return vk_env.rim && vk_env.safe_b > VK_RIM_BAND ? VK_RIM_BAND : vk_env.safe_b; }
static inline vyr_layout_t vk_root_layout_tabs(void) {
  return VYR_LAYOUT(.flex_dir = VYR_COL, .align = VYR_ALIGN_STRETCH, .padding = { 0, 0, vk_env.safe_t, (int16_t)vk_tabs_inset() });
}
/* ── a round glass (vk_env.rim): its circle in the app's part ──────────────────────────────────────────────────── */
/* Half the glass's width at row y of the app's part, `inset` dp in from its edge (0: the row is outside that). */
static int16_t vk_rim_half(int y, int inset) {
  const int32_t r = vk_env.gd / 2 - inset, dy = y - vk_env.gy;
  return r > 0 && dy * dy < r * r ? (int16_t)gui_isqrt_i(r * r - dy * dy) : 0;
}
/* What rows y0..y1 all show of the glass, `inset` in from its edge: from *x, *w wide (the narrower of the two rows'). */
static void vk_rim_span(int y0, int y1, int inset, int16_t* x, int16_t* w) {
  const int16_t a = vk_rim_half(y0, inset), b = vk_rim_half(y1, inset), h = a < b ? a : b;
  *x = (int16_t)(vk_env.gx - h); *w = (int16_t)(2 * h);
}
/* Where a page's first row may stand on a round glass, above the square: the highest row (dp, the app's part) under
 * the shell's band at which the glass is `want` dp wide, `inset` in from its edge -- the square's top at most, and
 * on any other glass. A row of controls or a title stands there, its sides by vk_rim_span; what is under it has
 * the height won. */
static int vk_rim_top(int want, int inset) {
  if (!vk_env.rim) return vk_env.safe_t;
  int y = VK_RIM_BAND + 2;
  while (y < vk_env.safe_t && 2 * vk_rim_half(y, inset) < want) y++;
  return y < vk_env.safe_t ? y : vk_env.safe_t;
}
/* The point `inset` dp in from the edge at `deg` degrees round from the top, clockwise (90: the right, 270: the left). */
static void vk_rim_point(int deg, int inset, int16_t* x, int16_t* y) {
  static const uint16_t k_sin[91] = { 0, 286, 572, 857, 1143, 1428, 1713, 1997, 2280, 2563, 2845, 3126, 3406, 3686, 3964, 4240, 4516, 4790, 5063, 5334, 5604, 5872, 6138, 6402, 6664, 6924, 7182, 7438, 7692, 7943, 8192, 8438, 8682, 8923, 9162, 9397, 9630, 9860, 10087, 10311, 10531, 10749, 10963, 11174, 11381, 11585, 11786, 11982, 12176, 12365, 12551, 12733, 12911, 13085, 13255, 13421, 13583, 13741, 13894, 14044, 14189, 14330, 14466, 14598, 14726, 14849, 14968, 15082, 15191, 15296, 15396, 15491, 15582, 15668, 15749, 15826, 15897, 15964, 16026, 16083, 16135, 16182, 16225, 16262, 16294, 16322, 16344, 16362, 16374, 16382, 16384 };
  deg %= 360; if (deg < 0) deg += 360;
  const int q = deg / 90, a = deg % 90;
  const int32_t s = q == 0 ? k_sin[a] : q == 1 ? k_sin[90 - a] : q == 2 ? -(int32_t)k_sin[a] : -(int32_t)k_sin[90 - a];
  const int32_t c = q == 0 ? k_sin[90 - a] : q == 1 ? -(int32_t)k_sin[a] : q == 2 ? -(int32_t)k_sin[90 - a] : k_sin[a];
  const int32_t r = vk_env.gd / 2 - inset;
  *x = (int16_t)(vk_env.gx + (r * s + (s < 0 ? -8192 : 8192)) / 16384);
  *y = (int16_t)(vk_env.gy - (r * c + (c < 0 ? -8192 : 8192)) / 16384);
}
/* A list's thumb on a round glass: a bead in the lane along the glass's edge, at the right of the rows, travelling
 * down the edge as the bar would down its track -- over the view's rows, no further round than 3/5 of the radius
 * above and below the middle (37 degrees), as the shell's lists'. A view that does not reach the edge there (a list
 * in a card) keeps its bar. */
#define VK_RIM_BEAD 5
#define VK_RIM_LANE 8
static void vk__rim_bead(void* ud, int16_t vx, int16_t vy, int16_t vw, int16_t vh, int16_t pos, int16_t len,
                          int16_t* x, int16_t* y, int16_t* w, int16_t* h) {
  (void)ud;
  if (!vk_env.rim) return;
  const int32_t d = VK_RIM_BEAD, rho = vk_env.gd / 2 - VK_RIM_LANE / 2, lim = rho * 3 / 5, cy = vk_env.gy;
  int32_t ya = vy + d, yb = vy + vh - d;                 /* rows of the bead's centre */
  if (ya < cy - lim) ya = cy - lim;
  if (yb > cy + lim) yb = cy + lim;
  if (yb < ya) yb = ya;
  const int32_t travel = (int32_t)vh - len;
  const int32_t yc = ya + (travel > 0 ? (int32_t)pos * (yb - ya) / travel : 0);
  const int32_t dy = yc - cy;
  if (dy * dy >= rho * rho) return;
  const int32_t bx = vk_env.gx + gui_isqrt_i(rho * rho - dy * dy) - d / 2;
  if (bx + d > vx + vw || bx < vx) return;               /* the view does not reach the edge here: the bar */
  *x = (int16_t)bx; *y = (int16_t)(yc - d / 2); *w = *h = (int16_t)d;
}
/* A recycler list's rows on a round glass: as wide as the glass is at the rows each is shown on, `margin` dp in from
 * its edge a side (the bead's lane is in that) -- wider than the list makes them where the glass is wider, never
 * narrower (vyr_recycler_set_lens: as the list places them). Their height and their text's size do
 * not change: a title in such a row is one line whose box follows the row, cut with an ellipsis by the system where
 * it does not fit (vk_text_cut), not by the app for a width. On any other glass: nothing. */
static int16_t vk__rim_lens(void* ud, int16_t y0, int16_t y1) {
  int16_t x, w;
  vk_rim_span(y0, y1, (int)(intptr_t)ud, &x, &w);
  return (int16_t)(w & ~3);   /* (in steps of 4 dp: a row is laid out again a few times as it crosses the glass, not at every dp of it) */
}
static void vk_recycler_rim(vyr_recycler_t* r, int margin) {
  vyr_recycler_set_lens(r, vk_env.rim ? vk__rim_lens : 0, (void*)(intptr_t)margin);
}
/* ... and a scroll view's rows (each child that spans its content: a row, a card): the same, by vyr_scroll_lens each
 * frame from where the rows were last laid out (the shell lays an app's tree out after its turn: a row is a frame
 * behind a scroll, by a few dp of width at most, and the glass cuts what is over). A view not shown costs a walk of
 * its rows. */
#define VK_RIM_SCROLLS 10
static struct { vyr_scroll_t* sv; int16_t margin; } vk__rim_sv[VK_RIM_SCROLLS];
static uint8_t vk__rim_svs;
static void vk_scroll_rim(vyr_scroll_t* sv, int margin) {
  for (uint8_t i = 0; i < vk__rim_svs; i++) if (vk__rim_sv[i].sv == sv) { vk__rim_sv[i].margin = (int16_t)margin; return; }
  if (vk__rim_svs < VK_RIM_SCROLLS) { vk__rim_sv[vk__rim_svs].sv = sv; vk__rim_sv[vk__rim_svs].margin = (int16_t)margin; vk__rim_svs++; }
}
static void vk__rim_frame(void) {
  if (!vk_env.rim) return;
  for (uint8_t i = 0; i < vk__rim_svs; i++) {
    vyr_scroll_t* sv = vk__rim_sv[i].sv;
    const vyr_node_t* vp = vyr_resolve(sv->root);
    const vyr_node_t* ct = vyr_resolve(sv->content);
    if (!vp || !ct || vp->flags.hidden || vp->h <= 0 || vp->w <= 0) continue;
    const int16_t min_w = (int16_t)(vp->w - ct->layout.padding.left - ct->layout.padding.right);
    if (min_w >= 40) (void)vyr_scroll_lens(sv, vk__rim_lens, (void*)(intptr_t)vk__rim_sv[i].margin, min_w, min_w);
  }
}
/* A label's one line cut with an ellipsis where its box ends (on a round glass, where rows follow the glass). */
static inline void vk_text_cut(vyr_handle_t label) { vyr_set_text_cut(label, true); }
/* A row's line of text on a round glass (else nothing): its box follows the row -- in a column, the column's
 * children stretched across it; in a row, the label grown into the room there is -- and the line is cut where it is
 * drawn. Said after the label has its text; the caller gives the text whole (VK_RIM_FIT_W for a width it is cut to). */
#define VK_RIM_FIT_W 30000
static void vk_rim_text(vyr_handle_t label) {
  if (!vk_env.rim) return;
  vyr_ctx_t* c = vyr_context();
  const vyr_node_t* n = vyr_resolve(label);
  if (!c || !n) return;
  if (n->parent != VYR_NONE && c->pool[n->parent].layout.flex_dir == VYR_COL) {
    const vyr_node_t* p = &c->pool[n->parent];
    if (p->layout.align != VYR_ALIGN_STRETCH) { vyr_layout_t l = p->layout; l.align = VYR_ALIGN_STRETCH; vyr_set_layout((vyr_handle_t){ n->parent, p->generation }, l); }
  } else if (n->layout.flex_grow == 0) {
    vyr_layout_t l = n->layout; l.flex_grow = 1; l.flex_basis = 0;
    vyr_set_layout(label, l);
  }
  vyr_set_text_cut(label, true);
}
/* A list (a scroll view laid across the whole width): its rows `margin` dp in from the sides (at least the thumb's
 * track, which lies in that margin on the screen's edge), `gap` between them. */
static void vk_scroll_pad(vyr_scroll_t* sv, int margin, int gap) {
  const int16_t track = vyr_scroll_track(sv);
  const int16_t l = (int16_t)(vk_env.safe_l + margin), r = (int16_t)(vk_env.safe_r + margin);
  vyr_scroll_set_pad(sv, (vyr_padding_t){ l, r < track ? track : r, 0, 0 }, (int16_t)gap);
  vyr_scroll_set_thumb_fn(sv, vk_env.rim ? vk__rim_bead : 0, 0);
}
/* ... for a list that ends its screen or sheet, laid to the bottom edge: `end` (plus the glass's bottom inset) is
 * room under the last row, inside the list, so the rows scroll to the edge and the last one still stops clear of it. */
static void vk_scroll_pad_end(vyr_scroll_t* sv, int margin, int gap, int end) {
  const int16_t track = vyr_scroll_track(sv);
  const int16_t l = (int16_t)(vk_env.safe_l + margin), r = (int16_t)(vk_env.safe_r + margin);
  vyr_scroll_set_pad(sv, (vyr_padding_t){ l, r < track ? track : r, 0, (int16_t)(vk_env.safe_b + end) }, (int16_t)gap);
  vyr_scroll_set_thumb_fn(sv, vk_env.rim ? vk__rim_bead : 0, 0);
}
/* A recycler list's padding, with the kit's thumb (vyr_recycler_set_pad, then the bead on a round glass). */
static void vk_recycler_pad(vyr_recycler_t* r, int pad_main, int pad_cross) {
  vyr_recycler_set_pad(r, (int16_t)pad_main, (int16_t)pad_cross);
  vyr_recycler_set_thumb_fn(r, vk_env.rim ? vk__rim_bead : 0, 0);
}
/* A button in the look's colours: its ground idle and pressed, and its text's style and size. */
static void vk_button(vyr_button_t* b, vyr_handle_t parent, const char* text, uint16_t st, uint16_t st_pressed,
                       uint16_t st_text, uint8_t font) {
  vyr_theme_t th = vk_theme;
  th.btn_default = st; th.btn_hover = st; th.btn_pressed = st_pressed; th.btn_text = st_text; th.font_size = font;
  vyr_button_init(b, parent, text, &th);
}
/* The tree's root: the app's ground, the whole of its part of the glass. */
static vyr_handle_t vk_root_panel(vyr_layout_t layout) {
  vk_root = vyr_panel(VYR_NULL_HANDLE, VK_ST_BG, layout);
  return vk_root;
}
/* A node's box as the shell last laid it out (x, y, w, h in the app's dp), for a record a test reads. */
static inline void vk_box(vyr_handle_t h, int16_t out[4]) {
  const vyr_node_t* n = vyr_resolve(h);
  if (!n) { out[0] = out[1] = out[2] = out[3] = 0; return; }
  out[0] = n->x; out[1] = n->y; out[2] = n->w; out[3] = n->h;
}

#endif /* VK_APP_H */
