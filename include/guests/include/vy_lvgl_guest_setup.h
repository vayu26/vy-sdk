/* vy_lvgl_guest_setup.h — single-header LVGL guest scaffolding.
 *
 * Bundles every piece of boilerplate an LVGL guest needs (heap shim,
 * host-mediated fonts, IR ring, custom draw_unit, indev callback,
 * tick/flush wiring) so an individual guest .c only has to write its
 * build_ui + event_handler.
 *
 * Usage (single translation unit per guest):
 *
 *   // optional tuning before include:
 *   #define VY_LVGL_GUEST_HEAP_SIZE     (96u * 1024u)
 *   #define VY_LVGL_GUEST_IR_RING_SIZE  (16u * 1024u)
 *   #define VY_LVGL_GUEST_IMPL          // materialise function bodies here
 *   #include "vy_lvgl_guest_setup.h"
 *
 *   static void build_ui(void){ ... }
 *   void guest_entry(void){
 *     int16_t vp_w, vp_h;
 *     vy_lvgl_guest_setup(VY_GUI_GUEST_DRAW, &vp_w, &vp_h);
 *     build_ui();
 *   }
 *   void event_handler(void){ vy_lvgl_guest_event_dispatch(...); }
 *
 * Exactly ONE .c per linked binary may define VY_LVGL_GUEST_IMPL; everything
 * else just declares the public API.  Each guest builds as a single TU
 * (wasi-sdk + liblvgl_guest.a per cmake/lvgl_guest.cmake) so the standard
 * "one impl per program" rule holds trivially.
 */

#ifndef VY_LVGL_GUEST_SETUP_H
#define VY_LVGL_GUEST_SETUP_H

/* ── Config defaults — override before #include if needed ───────────── */
#ifndef VY_LVGL_GUEST_HEAP_SIZE
#define VY_LVGL_GUEST_HEAP_SIZE (128u * 1024u)
#endif

#ifndef VY_LVGL_GUEST_IR_RING_SIZE
#define VY_LVGL_GUEST_IR_RING_SIZE (16u * 1024u)
#endif

#ifndef VY_LVGL_GUEST_FONT_SIZE_PX
#define VY_LVGL_GUEST_FONT_SIZE_PX 14
#endif

#ifndef VY_LVGL_GUEST_LOG_BUF_BYTES
#define VY_LVGL_GUEST_LOG_BUF_BYTES 192
#endif

/* ── Required headers (always pulled in — used by both decls + impl) ── */
#include <stdint.h>
#include <stdbool.h>
#include <stdarg.h>
#include <string.h>

#include "vy_guest.h"
#include "kernel/gui/vy_gui_abi.h"  /* SDK contract: control plane + neutral draw IR */
#include "kernel/peri/vy_input.h"   /* VY_KEY_* — used by translate_key */
#include "lvgl.h"

/* ── Public API ────────────────────────────────────────────────────── */

/* Wall-clock tick (ms).  Host writes ev->now_ms into this in the FRAME_TICK
 * event handler; lv_tick_get reads via tick_cb. */
extern uint32_t vy_lvgl_tick_ms;
/* Frame counter, incremented per FRAME_TICK.  Used by flush_cb for the
 * frame_index field of VY_DRAW_OP_FRAME_END. */
extern uint32_t vy_lvgl_frames;
/* Set to 1 by vy_lvgl_guest_setup once the display + draw_unit + fonts are
 * wired; guests can check before calling build_ui-dependent paths from a
 * resize / late event. */
extern uint32_t vy_lvgl_init_ok;
/* Last frame's IR word count (g_ir_off / 4 at flush time).  Exposed for
 * the host-side perf dashboard. */
extern uint32_t vy_lvgl_ops_this_frame;
/* IR mid-flush + overflow counters — bumped when ir_emit runs out of room.
 * Both exported so a host probe can verify the ring is sized correctly. */
extern uint32_t vy_lvgl_ir_overflow;
extern uint32_t vy_lvgl_ir_midflushes;
/* LVGL heap snapshot from the last vy_lvgl_guest_heap_report() call. */
extern uint32_t vy_lvgl_lv_mem_total;
extern uint32_t vy_lvgl_lv_mem_used;
extern uint32_t vy_lvgl_lv_mem_max_used;
extern uint32_t vy_lvgl_lv_mem_free_big;
extern uint8_t  vy_lvgl_lv_mem_frag_pct;
/* Display + pointer state — guests can read for hit-testing or pass to
 * indev / lv_indev_search_obj. */
extern lv_display_t* vy_lvgl_disp;
extern int16_t       vy_lvgl_pointer_x;
extern int16_t       vy_lvgl_pointer_y;
extern uint8_t       vy_lvgl_pointer_down;

#include "guests/include/vy_guest_gui.h"   /* vy_gui_contacts_t, vy_gui_gesture (two fingers) */

/* Multi-touch opt-in: `#define VY_GUI_WANT_MULTITOUCH 1` before this header
 * registers for VY_EV_GUI_TOUCH (every contact, on change; vy_guest_gui.h).
 * The two-finger recognizer below needs no more than the tick's two contacts,
 * so most apps leave it off (each event is a sandbox entry). */
#ifndef VY_GUI_WANT_MULTITOUCH
#define VY_GUI_WANT_MULTITOUCH 0
#endif

/* Two fingers (the shared event loop): the recognizer's state and the events
 * it sends -- VY_LVGL_EVENT_PINCH / _ROTATE (registered ids, 0 until the first
 * gesture) to the object under the midpoint, param a const vy_lvgl_gesture_t*;
 * a guest may define vy_lvgl_on_gesture() instead of listening. */
extern vy_gui_contacts_t vy_lvgl_contacts;
extern vy_gui_gesture_t  vy_lvgl_gesture;
extern uint32_t          VY_LVGL_EVENT_PINCH, VY_LVGL_EVENT_ROTATE;
struct vy_lvgl_gesture_s;

/* Keypad state — fed to LVGL's keypad indev each lv_timer_handler tick.
 * Guests write these directly OR call vy_lvgl_route_key_from_tick below
 * to translate ev_gui_frame_tick_t.key_code + .text into the LVGL form.
 * Once a key is set, the next call to route_key_from_tick with no new
 * key auto-emits the RELEASED state so widgets see a press→release
 * transition (matches LVGL's "click" detection). */
extern uint32_t      vy_lvgl_key;
extern uint8_t       vy_lvgl_key_state;  /* 0 = released, 1 = pressed */
extern lv_indev_t*   vy_lvgl_indev_keypad;

/* printf-style log writer fanning through VY_SC_BASIC_LOG_WRITE.
 * Truncates at VY_LVGL_GUEST_LOG_BUF_BYTES - 1; single-threaded. */
void vy_log(const char* fmt, ...) __attribute__((format(printf, 1, 2)));

/* One-shot setup: lv_init + register_draw_unit + init_host_fonts +
 * register_ctx syscall (to claim the GUI slot) + display + indev.
 *   guest_kind: VY_GUI_GUEST_DRAW most commonly; the host uses it to route
 *               flush / event traffic to the right backend.
 *   out_vp_w / out_vp_h: filled with the host-confirmed viewport after
 *                       register_ctx.  May be NULL if the caller doesn't
 *                       care (uses internal fallbacks 320x544).
 * Returns the created lv_display_t* (== vy_lvgl_disp), or NULL on failure.
 * After this returns the caller can build_ui() against the active screen. */
lv_display_t* vy_lvgl_guest_setup(uint8_t guest_kind,
                                   int16_t* out_vp_w, int16_t* out_vp_h);

/* Snapshot LVGL's heap stats into the exported globals.  Cheap; safe to
 * call after build_ui to log mem footprint, then again periodically. */
void vy_lvgl_guest_heap_report(const char* tag);

/* Forward a scroll delta (already converted to LVGL pixels) to whatever
 * scrollable lv_obj sits under the supplied point.  Returns true if it
 * routed a non-zero delta.  Use from event_handler when handling
 * ev_gui_frame_tick_t.scroll_x/scroll_y. */
bool vy_lvgl_guest_scroll_at_point(int16_t x, int16_t y, int32_t dx, int32_t dy);

/* Translate a host key event (VY_KEY_* code OR text bytes from
 * ev_gui_frame_tick_t) into the LVGL keypad form.  Special keys map via
 * the VY_KEY → LV_KEY table; otherwise the first byte of `text` becomes
 * the codepoint (matches LVGL's convention of feeding printable chars
 * as their own value).  Returns 0 if there's nothing to forward. */
uint32_t vy_lvgl_translate_key(uint32_t vy_key_code, const char* text, uint8_t text_len);

/* One-call key-routing helper for event_handler: copies the tick's key
 * fields into the keypad indev globals + auto-emits the release on the
 * frame after a press so LVGL widgets see a press→release transition
 * even though the host's IME emits are one-shot.  Pass tick->key_code,
 * tick->key_is_down (currently unused — every event is treated as a
 * one-frame press), tick->text, tick->text_len directly. */
void vy_lvgl_route_key_from_tick(uint32_t key_code, uint8_t key_is_down,
                                  const char* text, uint8_t text_len);

/* Reset the IR ring head — call once at the top of guest_entry before the
 * first build_ui draws.  Idempotent; safe across re-entries. */
void vy_lvgl_guest_ir_reset(void);

/* The event loop every LVGL guest shares: event_handler calls it. Per event:
 *   RESIZE      the display takes the new viewport (no refresh);
 *   DAMAGE      each rect the host painted over is invalidated; the frame
 *               tick that follows repaints it (no refresh, the clock stays);
 *   SLIDE_BEGIN / SLIDE_END / FOREGROUND / BACKGROUND / PAUSED
 *               the vy_lvgl_on_lifecycle hook, nothing else (no refresh, the
 *               clock stays): every LVGL guest registers for them; at
 *               SLIDE_BEGIN a press held is cancelled first (no click);
 *   FRAME_TICK  the pointer and its button, keys into the keypad indev, the
 *               clock (now_ms), a full redraw (the screen invalidated), the
 *               vy_lvgl_on_tick hook, then the wheel to the scrollable under
 *               the pointer (while vy_lvgl_wheel_scroll);
 *   any other   the clock moves on by a frame (16 ms);
 * and after FRAME_TICK and any other: the frame counter, the vy_lvgl_on_frame
 * hook, a refresh (lv_timer_handler). A stock guest registers for DAMAGE
 * (VY_GUI_REGF_WANT_DAMAGE); a vlv guest is repainted by the host itself. */
void vy_lvgl_guest_event_dispatch(void);
extern void (*vy_lvgl_on_tick)(const ev_gui_frame_tick_t* ev);   /* NULL: none */
extern void (*vy_lvgl_on_frame)(void);                             /* NULL: none */
extern bool   vy_lvgl_wheel_scroll;                                /* default true */
/* oper: VY_EV_GUI_SLIDE_BEGIN .. VY_EV_GUI_PAUSED; ev: role / dir / committed */
extern void (*vy_lvgl_on_lifecycle)(uint16_t oper, const ev_gui_slide_t* ev);   /* NULL: none */

#ifdef VY_LVGL_GUEST_IMPL

/* ── LVGL internals we need (only when IMPL is materialised) ─────────── */
#include "src/draw/lv_draw_private.h"
#include "src/display/lv_display_private.h"   /* layer_head: which layer is the screen's */
#include "src/draw/lv_draw_rect.h"
#include "src/draw/lv_draw_label.h"
#include "src/draw/lv_draw_label_private.h"
#include "src/draw/lv_draw_image.h"
#include "src/draw/lv_image_decoder.h"  /* lv_image_src_get_type for BLIT_IMG */
#include "src/draw/lv_draw_arc.h"
#include "src/draw/lv_draw_line.h"
#include "src/draw/lv_draw_triangle.h"
#include "src/draw/lv_draw_mask.h"
#include "src/draw/lv_draw_mask_private.h"
#include "src/misc/lv_area_private.h"
#include "src/misc/lv_text_private.h"
#include "src/indev/lv_indev.h"
#include "src/core/lv_group.h"     /* LV_KEY_* enum used by the keypad indev */
#include "src/core/lv_obj_scroll.h"
#include "src/libs/tiny_ttf/lv_tiny_ttf.h"
#include "src/stdlib/lv_mem.h"
#include "src/stdlib/builtin/lv_tlsf.h"

/* ── LVGL heap: CUSTOM allocator backed by a static pool ─────────────
 *
 * lv_conf.h selects LV_USE_STDLIB_MALLOC = LV_STDLIB_CUSTOM, which compiles
 * out LVGL's internal lv_mem_core_builtin.c.  We provide the lv_*_core
 * hooks lv_mem.c calls; all are thin passthroughs over lv_tlsf pointed at
 * our pool sized via VY_LVGL_GUEST_HEAP_SIZE.
 *
 * Don't grow the pool beyond `1 << log2_ceil(LV_MEM_SIZE)`: lv_tlsf_add_pool
 * silently rejects oversize regions and falls into wasi-sdk's printf, which
 * adds tens-of-millions of wasm ops to startup. */
static uint8_t  g_vyl_heap[VY_LVGL_GUEST_HEAP_SIZE] __attribute__((aligned(8)));
static lv_tlsf_t g_vyl_tlsf;
static size_t   g_vyl_cur_used;
static size_t   g_vyl_max_used;

void lv_mem_init(void){
  g_vyl_tlsf     = lv_tlsf_create_with_pool(g_vyl_heap, sizeof(g_vyl_heap));
  g_vyl_cur_used = 0;
  g_vyl_max_used = 0;
}

void lv_mem_deinit(void){
  lv_tlsf_destroy(g_vyl_tlsf);
  g_vyl_tlsf = NULL;
}

lv_mem_pool_t lv_mem_add_pool(void* mem, size_t bytes){
  return lv_tlsf_add_pool(g_vyl_tlsf, mem, bytes);
}

void lv_mem_remove_pool(lv_mem_pool_t pool){
  lv_tlsf_remove_pool(g_vyl_tlsf, pool);
}

void* lv_malloc_core(size_t size){
  void* p = lv_tlsf_malloc(g_vyl_tlsf, size);
  if(p){
    g_vyl_cur_used += lv_tlsf_block_size(p);
    if(g_vyl_cur_used > g_vyl_max_used) g_vyl_max_used = g_vyl_cur_used;
  }
  return p;
}

void* lv_realloc_core(void* p, size_t new_size){
  size_t old_size = p ? lv_tlsf_block_size(p) : 0;
  void* p_new = lv_tlsf_realloc(g_vyl_tlsf, p, new_size);
  if(p_new){
    g_vyl_cur_used = g_vyl_cur_used + lv_tlsf_block_size(p_new) - old_size;
    if(g_vyl_cur_used > g_vyl_max_used) g_vyl_max_used = g_vyl_cur_used;
  }
  return p_new;
}

void lv_free_core(void* p){
  if(!p) return;
  size_t size = lv_tlsf_block_size(p);
  lv_tlsf_free(g_vyl_tlsf, p);
  if(g_vyl_cur_used > size) g_vyl_cur_used -= size;
  else                      g_vyl_cur_used = 0;
}

static void vyl_mem_walker_cb(void* ptr, size_t size, int used, void* user){
  (void)ptr;
  lv_mem_monitor_t* mon = (lv_mem_monitor_t*)user;
  mon->total_size += size;
  if(used){
    mon->used_cnt++;
  } else {
    mon->free_cnt++;
    mon->free_size += size;
    if(size > mon->free_biggest_size) mon->free_biggest_size = size;
  }
}

void lv_mem_monitor_core(lv_mem_monitor_t* mon_p){
  lv_memzero(mon_p, sizeof(*mon_p));
  lv_tlsf_walk_pool(lv_tlsf_get_pool(g_vyl_tlsf), vyl_mem_walker_cb, mon_p);
  if(mon_p->total_size > 0){
    mon_p->used_pct = (uint8_t)(100u - (uint64_t)100u * mon_p->free_size / mon_p->total_size);
  }
  if(mon_p->free_size > 0){
    mon_p->frag_pct = (uint8_t)(100u - (uint64_t)100u * mon_p->free_biggest_size / mon_p->free_size);
  }
  mon_p->max_used = g_vyl_max_used;
}

/* ── Public-state definitions ────────────────────────────────────────── */

__attribute__((visibility("default"), used)) uint32_t vy_lvgl_tick_ms;
__attribute__((visibility("default"), used)) uint32_t vy_lvgl_frames;
__attribute__((visibility("default"), used)) uint32_t vy_lvgl_init_ok;
__attribute__((visibility("default"), used)) uint32_t vy_lvgl_ops_this_frame;
__attribute__((visibility("default"), used)) uint32_t vy_lvgl_ir_overflow;
__attribute__((visibility("default"), used)) uint32_t vy_lvgl_ir_midflushes;
__attribute__((visibility("default"), used)) uint32_t vy_lvgl_lv_mem_total;
__attribute__((visibility("default"), used)) uint32_t vy_lvgl_lv_mem_used;
__attribute__((visibility("default"), used)) uint32_t vy_lvgl_lv_mem_max_used;
__attribute__((visibility("default"), used)) uint32_t vy_lvgl_lv_mem_free_big;
__attribute__((visibility("default"), used)) uint8_t  vy_lvgl_lv_mem_frag_pct;

lv_display_t* vy_lvgl_disp;
int16_t       vy_lvgl_pointer_x = -1;
int16_t       vy_lvgl_pointer_y = -1;
uint8_t       vy_lvgl_pointer_down = 0;
uint32_t      vy_lvgl_key = 0;
uint8_t       vy_lvgl_key_state = 0;
lv_indev_t*   vy_lvgl_indev_keypad = NULL;

/* Key event queue.  One tick can produce up to TWO key inputs (T9
 * multitap: BACKSPACE to erase + replacement glyph in one syscall
 * batch) and a fast typer can produce more across consecutive ticks.
 * LVGL's keypad indev fires a NEW key event only on a
 * RELEASED→PRESSED transition (lv_indev.c:793), so each logical
 * keystroke must enqueue BOTH press and release; otherwise back-to-
 * back keys at the same state register as a long-press of one key.
 *
 * Capacity 16 = 8 keystrokes (press+release each).  Drained via
 * continue_reading in the read_cb so one lv_timer_handler pass can
 * consume the whole queue in a tick. */
#define VYL_KEYQ_CAP 16
typedef struct { uint32_t key; uint8_t state; } vyl_key_evt_t;
static vyl_key_evt_t vyl_key_q[VYL_KEYQ_CAP];
static uint8_t       vyl_key_q_head = 0;
static uint8_t       vyl_key_q_tail = 0;

static inline void vyl_key_q_push(uint32_t key, uint8_t state){
  uint8_t next = (uint8_t)((vyl_key_q_tail + 1) % VYL_KEYQ_CAP);
  if(next == vyl_key_q_head) return;  /* full — drop oldest by skipping push */
  vyl_key_q[vyl_key_q_tail].key   = key;
  vyl_key_q[vyl_key_q_tail].state = state;
  vyl_key_q_tail = next;
}

static inline bool vyl_key_q_pop(uint32_t* out_key, uint8_t* out_state){
  if(vyl_key_q_head == vyl_key_q_tail) return false;
  *out_key   = vyl_key_q[vyl_key_q_head].key;
  *out_state = vyl_key_q[vyl_key_q_head].state;
  vyl_key_q_head = (uint8_t)((vyl_key_q_head + 1) % VYL_KEYQ_CAP);
  return true;
}

/* ── Host log writer ──────────────────────────────────────────────────── */

void vy_log(const char* fmt, ...){
  static char buf[VY_LVGL_GUEST_LOG_BUF_BYTES];
  va_list ap;
  va_start(ap, fmt);
  int n = lv_vsnprintf(buf, sizeof(buf), fmt, ap);
  va_end(ap);
  if(n <= 0) return;
  if((size_t)n >= sizeof(buf)) n = (int)sizeof(buf) - 1;
  os_syscall_t* sc = (os_syscall_t*)vy_syscall_buf();
  sc->hdr.group_id = VY_SYSCALL_GROUP_BASIC;
  sc->hdr.oper_id  = VY_SC_BASIC_LOG_WRITE;
  sc_log_write_t* req = (sc_log_write_t*)sc->arg_buff;
  req->buf_off = (uint32_t)(uintptr_t)buf;
  req->len     = (uint32_t)n;
  req->result  = 0;
  vy_syscall();
}

/* ── indev callback ───────────────────────────────────────────────────── */

static void vyl_indev_read_cb(lv_indev_t* indev, lv_indev_data_t* data){
  (void)indev;
  data->point.x = vy_lvgl_pointer_x;
  data->point.y = vy_lvgl_pointer_y;
  data->state   = vy_lvgl_pointer_down ? LV_INDEV_STATE_PRESSED
                                       : LV_INDEV_STATE_RELEASED;
}

/* Keypad indev: drain one entry per call from the key queue.  Sets
 * continue_reading whenever the queue still has more so LVGL pulls
 * everything in a single lv_timer_handler tick — back-to-back press
 * and release events of the same keystroke land in the same frame and
 * a fast-typing burst doesn't have to wait one frame per key.
 * vy_lvgl_key / vy_lvgl_key_state are also updated for guests that
 * want to observe current state.  When the queue is empty we report
 * RELEASED with key=0, matching the steady-state. */
static void vyl_keypad_read_cb(lv_indev_t* indev, lv_indev_data_t* data){
  (void)indev;
  uint32_t key; uint8_t state;
  if(vyl_key_q_pop(&key, &state)){
    data->key   = key;
    data->state = state ? LV_INDEV_STATE_PRESSED : LV_INDEV_STATE_RELEASED;
    data->continue_reading = (vyl_key_q_head != vyl_key_q_tail);
    vy_lvgl_key       = key;
    vy_lvgl_key_state = state;
  } else {
    data->key   = 0;
    data->state = LV_INDEV_STATE_RELEASED;
    data->continue_reading = false;
    vy_lvgl_key       = 0;
    vy_lvgl_key_state = 0;
  }
}

/* ── Key translation + tick routing ───────────────────────────────────── */

uint32_t vy_lvgl_translate_key(uint32_t vy_key_code, const char* text, uint8_t text_len){
  /* If text bytes are present, use the first byte (UTF-8 lead byte —
   * multi-byte sequences truncate, acceptable for the ASCII-only IME
   * emit set).  Otherwise translate the VY_KEY_* special code.  Callers
   * dealing with simultaneous text + key_code (T9 multitap: BACKSPACE +
   * replacement glyph in one syscall batch) handle each separately so
   * BOTH land on the indev; see vy_lvgl_route_key_from_tick. */
  if(text_len > 0 && text && text[0] != 0){
    return (uint32_t)(uint8_t)text[0];
  }
  switch(vy_key_code){
    case VY_KEY_BACKSPACE: return LV_KEY_BACKSPACE;
    case VY_KEY_ENTER:     return LV_KEY_ENTER;
    case VY_KEY_ESCAPE:    return LV_KEY_ESC;
    case VY_KEY_LEFT:      return LV_KEY_LEFT;
    case VY_KEY_RIGHT:     return LV_KEY_RIGHT;
    case VY_KEY_UP:        return LV_KEY_UP;
    case VY_KEY_DOWN:      return LV_KEY_DOWN;
    case VY_KEY_TAB:       return LV_KEY_NEXT;   /* focus traversal, as in the vlv setup */
    case VY_KEY_BACKTAB:   return LV_KEY_PREV;
    default:               return 0;
  }
}

void vy_lvgl_route_key_from_tick(uint32_t key_code, uint8_t key_is_down,
                                  const char* text, uint8_t text_len){
  (void)key_is_down;  /* IME emits are one-shot; we enqueue the release */

  /* Push key_code FIRST so a T9 multitap (BACKSPACE + new glyph in the
   * same tick) deletes the old glyph before the replacement lands.
   * Each logical keystroke enqueues press+release as separate entries
   * so LVGL's RELEASED→PRESSED transition check (lv_indev.c:793)
   * actually fires for every key, even on the next tick's key.  Without
   * the explicit release, two ticks of state=PRESSED look like a long-
   * press of the FIRST key and the second one is dropped. */
  if(key_code){
    uint32_t k = vy_lvgl_translate_key(key_code, NULL, 0);
    if(k){
      vyl_key_q_push(k, 1);  /* press */
      vyl_key_q_push(k, 0);  /* release */
    }
  }
  if(text_len > 0 && text){
    /* Only the lead byte — see translate_key comment.  Could be
     * extended to push multi-byte UTF-8 codepoints by walking the
     * sequence, but the host's IME emits one byte per syscall today. */
    uint32_t k = (uint32_t)(uint8_t)text[0];
    if(k){
      vyl_key_q_push(k, 1);
      vyl_key_q_push(k, 0);
    }
  }
}

/* ── Host-mediated fonts ─────────────────────────────────────────────── */

static uint16_t vyl_font_size_px(const lv_font_t* f){
  return (uint16_t)(uintptr_t)f->user_data;
}

/* Glyph metrics cache: every text measurement and every label draw asks for
 * each glyph, and each answer is a host call — hundreds per frame on a busy
 * screen. Direct-mapped on (size, codepoint); 0 entries turns it off.
 *
 * A vyr guest measures and draws text on the host (lv_text_* and TEXT_BOX), so
 * what is left asking per glyph is lv_label's own glyph walks (dots, letter
 * positions for a textarea's cursor) — rare, and served from the host's cache.
 * The guest's copy would only cost 10 KB of RAM there. */
#ifndef VYL_GLYPH_CACHE
#define VYL_GLYPH_CACHE 512u      /* power of two; the hash below takes the top 9 bits */
#endif
#if VYL_GLYPH_CACHE
_Static_assert(VYL_GLYPH_CACHE == 512u, "the glyph-cache hash indexes 512 entries");
typedef struct {
  uint32_t cp;
  uint16_t size;
  int16_t  adv_w, box_w, box_h, ofs_x, ofs_y;
  uint8_t  found, valid;
} vyl_glyph_ent_t;
static vyl_glyph_ent_t g_vyl_glyphs[VYL_GLYPH_CACHE];
#endif
static bool vyl_host_get_glyph_dsc(const lv_font_t* font, lv_font_glyph_dsc_t* out,
                                    uint32_t letter, uint32_t letter_next){
  (void)letter_next;
  uint16_t internal_size = vyl_font_size_px(font);
#if VYL_GLYPH_CACHE
  /* A glyph's metrics at a given size never change — the host font is fixed for
   * the session — so each answer is kept, misses included. */
  vyl_glyph_ent_t* ge = &g_vyl_glyphs[((letter * 0x9E3779B1u) ^ (internal_size * 0x85EBCA77u)) >> 23];
  if(!(ge->valid && ge->cp == letter && ge->size == internal_size)){
    os_syscall_t* sc = (os_syscall_t*)vy_syscall_buf();
    sc->hdr.group_id = VY_SYSCALL_GROUP_GUI;
    sc->hdr.oper_id  = VY_SC_GUI_FONT_GLYPH_DSC;
    sc_gui_font_glyph_dsc_t* rq = (sc_gui_font_glyph_dsc_t*)sc->arg_buff;
    rq->internal_size_px = internal_size;
    rq->codepoint        = letter;
    rq->found            = 0;
    vy_syscall();
    ge->cp = letter; ge->size = internal_size; ge->valid = 1;
    ge->found = rq->found ? 1 : 0;
    ge->adv_w = rq->adv_w; ge->box_w = rq->box_w; ge->box_h = rq->box_h;
    ge->ofs_x = rq->ofs_x; ge->ofs_y = rq->ofs_y;
  }
  const vyl_glyph_ent_t* req = ge;
#else
  os_syscall_t* sc = (os_syscall_t*)vy_syscall_buf();
  sc->hdr.group_id = VY_SYSCALL_GROUP_GUI;
  sc->hdr.oper_id  = VY_SC_GUI_FONT_GLYPH_DSC;
  sc_gui_font_glyph_dsc_t* req = (sc_gui_font_glyph_dsc_t*)sc->arg_buff;
  req->internal_size_px = internal_size;
  req->codepoint        = letter;
  req->found            = 0;
  vy_syscall();
#endif
  if(!req->found){
    out->adv_w = 0; out->box_w = 0; out->box_h = 0;
    out->ofs_x = 0; out->ofs_y = 0;
    out->format = LV_FONT_GLYPH_FORMAT_A8;
    out->is_placeholder = 1;
    out->gid.index = letter;
    return false;
  }
  out->adv_w = (uint16_t)req->adv_w;
  out->box_w = (uint16_t)req->box_w;
  out->box_h = (uint16_t)req->box_h;
  out->ofs_x = req->ofs_x;
  out->ofs_y = req->ofs_y;
  out->format = LV_FONT_GLYPH_FORMAT_A8;
  out->is_placeholder = 0;
  out->gid.index = letter;
  return true;
}

static const void* vyl_host_get_glyph_bitmap(lv_font_glyph_dsc_t* dsc,
                                              lv_draw_buf_t* draw_buf){
  (void)dsc; (void)draw_buf;
  return NULL;
}

#define VY_LVGL_FONT_STORAGE __attribute__((section(".data")))

VY_LVGL_FONT_STORAGE const lv_font_t vy_host_default_font;
VY_LVGL_FONT_STORAGE const lv_font_t lv_font_montserrat_12;
VY_LVGL_FONT_STORAGE const lv_font_t lv_font_montserrat_14;
VY_LVGL_FONT_STORAGE const lv_font_t lv_font_montserrat_16;
VY_LVGL_FONT_STORAGE const lv_font_t lv_font_montserrat_18;
VY_LVGL_FONT_STORAGE const lv_font_t lv_font_montserrat_20;
VY_LVGL_FONT_STORAGE const lv_font_t lv_font_montserrat_24;
VY_LVGL_FONT_STORAGE const lv_font_t lv_font_montserrat_26;
VY_LVGL_FONT_STORAGE const lv_font_t lv_font_montserrat_28;
VY_LVGL_FONT_STORAGE const lv_font_t lv_font_montserrat_32;

static void vyl_init_host_font(const lv_font_t* cf, uint16_t sz){
  lv_font_t* f = (lv_font_t*)cf;
  f->get_glyph_dsc       = vyl_host_get_glyph_dsc;
  f->get_glyph_bitmap    = vyl_host_get_glyph_bitmap;
  f->release_glyph       = NULL;
  f->subpx               = 0;
  f->kerning             = 0;
  f->static_bitmap       = 0;
  f->underline_position  = -1;
  f->underline_thickness = 1;
  f->dsc                 = NULL;
  f->fallback            = NULL;
  os_syscall_t* sc = (os_syscall_t*)vy_syscall_buf();
  sc->hdr.group_id = VY_SYSCALL_GROUP_GUI;
  sc->hdr.oper_id  = VY_SC_GUI_FONT_OPEN;
  sc_gui_font_open_t* req = (sc_gui_font_open_t*)sc->arg_buff;
  req->name_off      = 0;
  req->name_len      = 0;
  req->size_px  = sz;
  req->ok            = 0;
  vy_syscall();
  if(!req->ok){
    f->line_height = sz;
    f->base_line   = sz / 4;
    f->user_data   = (void*)(uintptr_t)sz;
    return;
  }
  f->line_height = req->line_height;
  f->base_line   = req->base_line;
  f->user_data   = (void*)(uintptr_t)req->internal_size_px;
}

static void vyl_init_host_fonts(void){
  vyl_init_host_font(&vy_host_default_font, VY_LVGL_GUEST_FONT_SIZE_PX);
  vyl_init_host_font(&lv_font_montserrat_12, 12);
  vyl_init_host_font(&lv_font_montserrat_14, 14);
  vyl_init_host_font(&lv_font_montserrat_16, 16);
  vyl_init_host_font(&lv_font_montserrat_18, 18);
  vyl_init_host_font(&lv_font_montserrat_20, 20);
  vyl_init_host_font(&lv_font_montserrat_24, 24);
  vyl_init_host_font(&lv_font_montserrat_26, 26);
  vyl_init_host_font(&lv_font_montserrat_28, 28);
  vyl_init_host_font(&lv_font_montserrat_32, 32);
}

/* ── lv_tiny_ttf wrapper (host-mediated, no actual TTF parsing) ──────── */

const lv_font_class_t lv_tiny_ttf_font_class = {
  .create_cb   = NULL,
  .delete_cb   = NULL,
  .dup_src_cb  = NULL,
  .free_src_cb = NULL,
};

lv_font_t * lv_tiny_ttf_create_data_ex(const void * data, size_t data_size,
                                       int32_t font_size,
                                       lv_font_kerning_t kerning,
                                       size_t cache_size){
  (void)data; (void)data_size; (void)kerning; (void)cache_size;
  if(font_size <= 0) return NULL;
  lv_font_t * f = lv_malloc(sizeof(*f));
  if(!f) return NULL;
  vyl_init_host_font(f, (uint16_t)font_size);
  return f;
}

lv_font_t * lv_tiny_ttf_create_data(const void * data, size_t data_size,
                                    int32_t font_size){
  return lv_tiny_ttf_create_data_ex(data, data_size, font_size,
                                    LV_FONT_KERNING_NONE, 0);
}

void lv_tiny_ttf_set_size(lv_font_t * font, int32_t font_size){
  if(!font || font_size <= 0) return;
  vyl_init_host_font(font, (uint16_t)font_size);
}

void lv_tiny_ttf_destroy(lv_font_t * font){
  if(font) lv_free(font);
}

/* ── IR ring ─────────────────────────────────────────────────────────── */

/* A vyr guest has no frame stream: everything a widget draws lands in its
 * object's slice, or in a child layer's side buffer. The ring (16 KB of guest
 * RAM) and its submit exist only for the stock build and the bridge's
 * legacy-render diagnostic. */
#ifndef VYL_LEGACY_RENDER
#define VYL_LEGACY_RENDER 0
#endif
#define VYL_HAS_RING (!VYL_BRIDGE || VYL_LEGACY_RENDER)

#if VYL_HAS_RING
static uint8_t  g_vyl_ir_ring[VY_LVGL_GUEST_IR_RING_SIZE] __attribute__((aligned(4)));
static uint32_t g_vyl_ir_off;

void vy_lvgl_guest_ir_reset(void){ g_vyl_ir_off = 0; }

static void vyl_ir_flush_now(void){
  if(g_vyl_ir_off == 0) return;
  os_syscall_t* sc = (os_syscall_t*)vy_syscall_buf();
  sc->hdr.group_id = VY_SYSCALL_GROUP_GUI;
  sc->hdr.oper_id  = VY_SC_GUI_SUBMIT;
  sc_gui_submit_t* req = (sc_gui_submit_t*)sc->arg_buff;
  req->ring_off    = (uint32_t)(uintptr_t)g_vyl_ir_ring;
  req->ring_len    = g_vyl_ir_off;
  req->ops_decoded = 0;
  vy_syscall();
  g_vyl_ir_off = 0;
}
#else
#define g_vyl_ir_off 0u
void vy_lvgl_guest_ir_reset(void){}
static inline void vyl_ir_flush_now(void){}
#endif


#include "guests/include/vy_lvgl_draw_side.h"

static void* vyl_ir_emit(uint32_t bytes){
  if(g_vyl_side == &g_vyl_side_drop) return NULL;
  if(g_vyl_side) return vyl_side_alloc(g_vyl_side, bytes);
#if !VYL_HAS_RING
  ++vy_lvgl_ir_overflow;      /* drawn outside any capture: there is nowhere for it to go */
  return NULL;
#else
  if(g_vyl_ir_off + bytes > VY_LVGL_GUEST_IR_RING_SIZE){
    if(bytes > VY_LVGL_GUEST_IR_RING_SIZE){
      ++vy_lvgl_ir_overflow;
      return NULL;
    }
    vyl_ir_flush_now();
    ++vy_lvgl_ir_midflushes;
  }
  if(g_vyl_ir_off == 0){   /* stream preamble at the head of every flush buffer */
    vy_draw_stream_hdr_t* sh = (vy_draw_stream_hdr_t*)g_vyl_ir_ring;
    sh->magic = VY_DRAW_IR_MAGIC; sh->version = VY_DRAW_IR_VERSION; sh->flags = 0;
    g_vyl_ir_off = (uint32_t)sizeof(*sh);
  }
  void* p = g_vyl_ir_ring + g_vyl_ir_off;
  g_vyl_ir_off += bytes;
  return p;
#endif
}

#ifndef VYL_CAPTURE
#define VYL_CAPTURE VYL_BRIDGE
#endif
#include "guests/include/vy_lvgl_draw_lower.h"
/* ── Custom draw_unit ────────────────────────────────────────────────── */

typedef struct {
  lv_draw_unit_t base;
  uint32_t ops_this_dispatch;
} vyl_draw_unit_t;

static int32_t vyl_evaluate(lv_draw_unit_t* du, lv_draw_task_t* task){
  (void)du;
  if(task->preference_score > 80){
    task->preference_score = 80;
    task->preferred_draw_unit_id = du->idx;
  }
  return 1;
}

static int32_t vyl_dispatch(lv_draw_unit_t* du, lv_layer_t* layer){
  vyl_draw_unit_t* self = (vyl_draw_unit_t*)du;
  lv_draw_task_t* t = lv_draw_get_next_available_task(layer, NULL, du->idx);
  if(!t) return -1;

  /* A child layer's ops collect on its side buffer (see vyl_emit_layer). The
   * display's own layer, and layers outside the tree (a canvas's), go to the
   * stream as before. */
  vyl_side_t* const side_before = g_vyl_side;
  if(layer->parent){
    if(!layer->user_data) layer->user_data = lv_calloc(1, sizeof(vyl_side_t));
    g_vyl_side = (vyl_side_t*)layer->user_data;
  } else if(vy_lvgl_disp && layer != vy_lvgl_disp->layer_head){
    g_vyl_side = &g_vyl_side_drop;
  } else {
    g_vyl_side = NULL;
  }

  bool      mask_active = false;
  lv_area_t mask_area   = {0};
  uint32_t  taken = 0;
  while(t){
    if(t->type == LV_DRAW_TASK_TYPE_MASK_RECTANGLE){
      lv_draw_mask_rect_dsc_t* mdsc = (lv_draw_mask_rect_dsc_t*)t->draw_dsc;
      if(mdsc && mdsc->keep_outside == 0){
        mask_area   = mdsc->area;
        mask_active = true;
      }
      t->state = LV_DRAW_TASK_STATE_READY;
      ++taken;
      ++self->ops_this_dispatch;
      t = lv_draw_get_next_available_task(layer, NULL, du->idx);
      continue;
    }
    lv_area_t clip = t->clip_area;
    if(mask_active){
      if(!lv_area_intersect(&clip, &clip, &mask_area)){
        t->state = LV_DRAW_TASK_STATE_READY;
        ++taken;
        ++self->ops_this_dispatch;
        t = lv_draw_get_next_available_task(layer, NULL, du->idx);
        continue;
      }
    }
    vyl_emit_set_clip(&clip);
    switch(t->type){
      case LV_DRAW_TASK_TYPE_FILL:
        vyl_emit_fill((lv_draw_fill_dsc_t*)t->draw_dsc, &t->area,
                      ((lv_draw_fill_dsc_t*)t->draw_dsc)->opa);
        break;
      case LV_DRAW_TASK_TYPE_BORDER:
        vyl_emit_border((lv_draw_border_dsc_t*)t->draw_dsc, &t->area,
                        ((lv_draw_border_dsc_t*)t->draw_dsc)->opa);
        break;
      case LV_DRAW_TASK_TYPE_LABEL:
        vyl_emit_label_real((lv_draw_label_dsc_t*)t->draw_dsc, &t->area,
                            &t->clip_area);
        break;
      case LV_DRAW_TASK_TYPE_LETTER:
        vyl_emit_glyph_from_dsc((lv_draw_glyph_dsc_t*)t->draw_dsc);
        break;
      case LV_DRAW_TASK_TYPE_IMAGE:
        vyl_emit_image((lv_draw_image_dsc_t*)t->draw_dsc, &t->area,
                       ((lv_draw_image_dsc_t*)t->draw_dsc)->opa);
        break;
      case LV_DRAW_TASK_TYPE_ARC:
        vyl_emit_arc((lv_draw_arc_dsc_t*)t->draw_dsc);
        break;
      case LV_DRAW_TASK_TYPE_LINE:
        vyl_emit_line((lv_draw_line_dsc_t*)t->draw_dsc);
        break;
      case LV_DRAW_TASK_TYPE_TRIANGLE:
        vyl_emit_triangle((lv_draw_triangle_dsc_t*)t->draw_dsc);
        break;
      case LV_DRAW_TASK_TYPE_BOX_SHADOW:
        vyl_emit_box_shadow((lv_draw_box_shadow_dsc_t*)t->draw_dsc, &t->area);
        break;
      case LV_DRAW_TASK_TYPE_LAYER:
        vyl_emit_layer((lv_draw_image_dsc_t*)t->draw_dsc, &t->area, &clip);
        break;
      default:
        break;
    }
    t->state = LV_DRAW_TASK_STATE_READY;
    ++taken;
    ++self->ops_this_dispatch;
    t = lv_draw_get_next_available_task(layer, NULL, du->idx);
  }
  g_vyl_side = side_before;
  lv_draw_dispatch_request();
  return (int32_t)taken;
}

static int32_t vyl_delete(lv_draw_unit_t* du){ (void)du; return 0; }

static void vyl_register_draw_unit(void){
  vyl_draw_unit_t* u = lv_draw_create_unit(sizeof(*u));
  u->base.name = "vy_lvgl";
  u->base.evaluate_cb = vyl_evaluate;
  u->base.dispatch_cb = vyl_dispatch;
  u->base.delete_cb   = vyl_delete;
}

/* ── Tick + flush ────────────────────────────────────────────────────── */

static uint32_t vyl_tick_cb(void){ return vy_lvgl_tick_ms; }

__attribute__((visibility("default"), used)) uint32_t vy_lvgl_bridge_on = 0;

static void vyl_flush_cb(lv_display_t* disp, const lv_area_t* area, uint8_t* px){
  (void)area; (void)px;
  vy_draw_op_frame_end_t* fe = vyl_ir_emit(sizeof(*fe));
  if(fe){
    fe->hdr.length_words = sizeof(*fe) / 4;
    fe->hdr.opcode = VY_DRAW_OP_FRAME_END;
    fe->hdr.flags = 0;
    fe->frame_index = vy_lvgl_frames;
  }
  vy_lvgl_ops_this_frame = g_vyl_ir_off / 4;
  vyl_ir_flush_now();
  lv_display_flush_ready(disp);
}

/* ── High-level setup ─────────────────────────────────────────────── */

#define VY_LVGL_GUEST_VP_W_FALLBACK 320
#define VY_LVGL_GUEST_VP_H_FALLBACK 544


lv_display_t* vy_lvgl_guest_setup(uint8_t guest_kind,
                                   int16_t* out_vp_w, int16_t* out_vp_h){
  vy_lvgl_guest_ir_reset();
  vyl_init_host_fonts();
  lv_init();
  lv_tick_set_cb(vyl_tick_cb);
  vyl_register_draw_unit();   /* the vyr build lowers tasks as they are made (lv_draw.c) */

  int16_t vp_w = VY_LVGL_GUEST_VP_W_FALLBACK;
  int16_t vp_h = VY_LVGL_GUEST_VP_H_FALLBACK;
  {
    os_syscall_t* sc = (os_syscall_t*)vy_syscall_buf();
    sc->hdr.group_id = VY_SYSCALL_GROUP_GUI;
    sc->hdr.oper_id  = VY_SC_GUI_REGISTER_CTX;
    sc_gui_register_ctx_t* req = (sc_gui_register_ctx_t*)sc->arg_buff;
    req->ctx_off    = 0;
    req->guest_kind = guest_kind;
    /* A draw-stream guest repaints what the host painted over (the shared
     * event loop invalidates it); the flags are always written, never left
     * to what the previous syscall put there. */
    req->req_flags  = (uint8_t)(VY_GUI_REGF_WANT_LIFECYCLE |
                                ((req->guest_kind == VY_GUI_GUEST_DRAW) ? VY_GUI_REGF_WANT_DAMAGE : 0u) |
                                (VY_GUI_WANT_MULTITOUCH ? VY_GUI_REGF_WANT_MULTITOUCH : 0u));
    req->_pad[0]    = req->_pad[1] = 0;
    req->result     = 0;
    vy_syscall();
    if(req->viewport_w > 0) vp_w = req->viewport_w;
    if(req->viewport_h > 0) vp_h = req->viewport_h;
  }
  if(out_vp_w) *out_vp_w = vp_w;
  if(out_vp_h) *out_vp_h = vp_h;

  vy_lvgl_disp = lv_display_create(vp_w, vp_h);
  if(!vy_lvgl_disp) return NULL;
  lv_display_set_flush_cb(vy_lvgl_disp, vyl_flush_cb);
  lv_display_set_render_mode(vy_lvgl_disp, LV_DISPLAY_RENDER_MODE_REMOTE);
  /* Uncap the refresh rate.  LVGL's lv_display_create installs an
   * internal refresh timer with LV_DEF_REFR_PERIOD (33 ms ≈ 30 Hz) that
   * gates lv_display_refr_timer().  We want a frame produced on every
   * lv_timer_handler tick the host invokes — set the timer's period to
   * 1 ms so it's always due whenever lv_timer_handler runs. */
  {
    lv_timer_t* refr = lv_display_get_refr_timer(vy_lvgl_disp);
    if(refr) lv_timer_set_period(refr, 1);
  }

  lv_indev_t* indev = lv_indev_create();
  lv_indev_set_type(indev, LV_INDEV_TYPE_POINTER);
  lv_indev_set_read_cb(indev, vyl_indev_read_cb);

  /* Keypad indev: cheap to leave registered even when no group is
   * attached — read_cb just reports key=0 / RELEASED on idle frames.
   * Guests that want key routing call lv_indev_set_group on the
   * exported vy_lvgl_indev_keypad. */
  vy_lvgl_indev_keypad = lv_indev_create();
  lv_indev_set_type(vy_lvgl_indev_keypad, LV_INDEV_TYPE_KEYPAD);
  lv_indev_set_read_cb(vy_lvgl_indev_keypad, vyl_keypad_read_cb);

  vy_lvgl_init_ok = 1;
  return vy_lvgl_disp;
}

void vy_lvgl_guest_heap_report(const char* tag){
  lv_mem_monitor_t mon = {0};
  lv_mem_monitor(&mon);
  vy_lvgl_lv_mem_total    = (uint32_t)mon.total_size;
  vy_lvgl_lv_mem_used     = (uint32_t)(mon.total_size - mon.free_size);
  vy_lvgl_lv_mem_max_used = (uint32_t)mon.max_used;
  vy_lvgl_lv_mem_free_big = (uint32_t)mon.free_biggest_size;
  vy_lvgl_lv_mem_frag_pct = mon.frag_pct;
  vy_log("[%s] LVGL heap: total=%u used=%u max_used=%u free_biggest=%u "
         "frag=%u%% used_pct=%u%%",
         tag ? tag : "lvgl",
         (unsigned)mon.total_size,
         (unsigned)(mon.total_size - mon.free_size),
         (unsigned)mon.max_used,
         (unsigned)mon.free_biggest_size,
         (unsigned)mon.frag_pct,
         (unsigned)mon.used_pct);
}

bool vy_lvgl_guest_scroll_at_point(int16_t x, int16_t y, int32_t dx, int32_t dy){
  if(!dx && !dy) return false;
  lv_obj_t* scr = lv_screen_active();
  if(!scr) return false;
  lv_point_t pt = {x, y};
  lv_obj_t* hit = lv_indev_search_obj(scr, &pt);
  while(hit && lv_obj_get_scroll_dir(hit) == LV_DIR_NONE){
    hit = lv_obj_get_parent(hit);
  }
  if(!hit) return false;
  lv_obj_scroll_by_bounded(hit, dx, dy, LV_ANIM_OFF);
  return true;
}


/* ── the shared event loop (after the vlv include: there lv_timer_handler is
 *    vlv_timer_handler, which opens the frame) ───────────────────────────── */
void (*vy_lvgl_on_tick)(const ev_gui_frame_tick_t* ev);
void (*vy_lvgl_on_frame)(void);
bool   vy_lvgl_wheel_scroll = true;
void (*vy_lvgl_on_lifecycle)(uint16_t oper, const ev_gui_slide_t* ev);

/* ── two fingers (ABI 4) ──────────────────────────────────────────────────
 * The SDK's recognizer (vy_guest_gui.h) on the tick's two contacts -- no
 * opt-in needed; a guest that did opt in (VY_GUI_WANT_MULTITOUCH) feeds its
 * TOUCH events in too. When a two-finger gesture begins, the pointer indev's
 * press is let go (PRESS_LOST, held released until the physical lift: no
 * click, no drag) and any scroll it was throwing is stopped; then a pan
 * scrolls the scrollable under the midpoint by the midpoint's travel (no
 * throw, no elastic end), and a pinch or a rotation goes to the object under
 * the midpoint as VY_LVGL_EVENT_PINCH / VY_LVGL_EVENT_ROTATE (registered ids,
 * bubbling; the parameter a const vy_lvgl_gesture_t*) and to the weak
 * vy_lvgl_on_gesture(). With one finger nothing here runs. */
vy_gui_contacts_t vy_lvgl_contacts;
vy_gui_gesture_t  vy_lvgl_gesture;
uint32_t          VY_LVGL_EVENT_PINCH, VY_LVGL_EVENT_ROTATE;
typedef struct {
  uint8_t  kind;          /* VY_GUI_G_BEGIN / UPDATE / END */
  int16_t  mx, my;        /* the midpoint */
  int32_t  scale_q8;      /* the distance over its start's, 256 = 1.0 */
  int32_t  rot_d10;       /* the turn since the start, tenths of a degree */
  int16_t  pan_dx, pan_dy;
} vy_lvgl_gesture_t;
__attribute__((weak)) void vy_lvgl_on_gesture(const vy_lvgl_gesture_t* g) { (void)g; }

static void vyl_two_fingers(const ev_gui_frame_tick_t* ev){
  vy_gui_contacts_tick(&vy_lvgl_contacts, ev);
  const int r = vy_gui_gesture(&vy_lvgl_gesture, &vy_lvgl_contacts, ev->now_ms);
  if(r == VY_GUI_G_NONE) return;
  const vy_gui_gesture_t* g = &vy_lvgl_gesture;
  if(r == VY_GUI_G_BEGIN){
    for(lv_indev_t* i = lv_indev_get_next(NULL); i; i = lv_indev_get_next(i)){
      if(lv_indev_get_type(i) != LV_INDEV_TYPE_POINTER) continue;
      lv_obj_t* so = lv_indev_get_scroll_obj(i);
      if(so) lv_obj_stop_scroll_anim(so);
      if(lv_indev_get_state(i) == LV_INDEV_STATE_PRESSED) lv_indev_wait_release(i);
    }
  }
  if(r == VY_GUI_G_TAP2) return;
  if(r == VY_GUI_G_UPDATE && (g->step_dx || g->step_dy))
    vy_lvgl_guest_scroll_at_point(g->mx, g->my, g->step_dx, g->step_dy);   /* the content follows the fingers */
  if(!VY_LVGL_EVENT_PINCH){ VY_LVGL_EVENT_PINCH = lv_event_register_id(); VY_LVGL_EVENT_ROTATE = lv_event_register_id(); }
  vy_lvgl_gesture_t info = { (uint8_t)r, g->mx, g->my, g->scale_q8, g->rot_d10, g->pan_dx, g->pan_dy };
  lv_obj_t* scr = lv_screen_active();
  if(scr){
    lv_point_t pt = { g->mx, g->my };
    lv_obj_t* hit = lv_indev_search_obj(scr, &pt);
    if(!hit) hit = scr;
    if(r == VY_GUI_G_END || g->scale_q8 != 256) lv_obj_send_event(hit, (lv_event_code_t)VY_LVGL_EVENT_PINCH, &info);
    if(r == VY_GUI_G_END || g->rot_d10) lv_obj_send_event(hit, (lv_event_code_t)VY_LVGL_EVENT_ROTATE, &info);
  }
  vy_lvgl_on_gesture(&info);
}

void vy_lvgl_guest_event_dispatch(void){
  os_syscall_t* sc = (os_syscall_t*)vy_syscall_buf();
  const bool gui = sc->hdr.group_id == VY_SYSCALL_GROUP_GUI;
  if(gui && sc->hdr.oper_id == VY_EV_GUI_RESIZE){
    const ev_gui_resize_t* ev = (const ev_gui_resize_t*)sc->arg_buff;
    if(vy_lvgl_disp && ev->viewport_w > 0 && ev->viewport_h > 0)
      lv_display_set_resolution(vy_lvgl_disp, ev->viewport_w, ev->viewport_h);
    return;
  }
  if(gui && sc->hdr.oper_id == VY_EV_GUI_TOUCH){   /* a guest that opted in: its contacts, folded for the tick */
    vy_gui_contacts_touch(&vy_lvgl_contacts, (const ev_gui_touch_t*)sc->arg_buff);
    return;   /* not a frame: no clock step, no refresh */
  }
  if(gui && sc->hdr.oper_id == VY_EV_GUI_DAMAGE){
    const ev_gui_damage_t* ev = (const ev_gui_damage_t*)sc->arg_buff;
    lv_obj_t* scr = lv_screen_active();
    for(uint8_t i = 0; scr && i < ev->count && i < VY_GUI_DAMAGE_MAX; i++){
      const lv_area_t a = { ev->r[i].x, ev->r[i].y, ev->r[i].x + ev->r[i].w - 1, ev->r[i].y + ev->r[i].h - 1 };
      lv_obj_invalidate_area(scr, &a);
    }
    return;
  }
  if(gui && sc->hdr.oper_id >= VY_EV_GUI_SLIDE_BEGIN && sc->hdr.oper_id <= VY_EV_GUI_PAUSED){
    /* A slide the shell took from under a press (a swipe in from the side
     * edge, begun over a widget): the press is cancelled -- PRESS_LOST at the
     * release, no click (a pressed widget keeps its press when the pointer
     * leaves it, so the release would click it). Only a press held now: set
     * while released, it would swallow the next tap. */
    if(sc->hdr.oper_id == VY_EV_GUI_SLIDE_BEGIN)
      for(lv_indev_t* i = lv_indev_get_next(NULL); i; i = lv_indev_get_next(i))
        if(lv_indev_get_type(i) == LV_INDEV_TYPE_POINTER && lv_indev_get_state(i) == LV_INDEV_STATE_PRESSED)
          lv_indev_wait_release(i);
    if(vy_lvgl_on_lifecycle) vy_lvgl_on_lifecycle(sc->hdr.oper_id, (const ev_gui_slide_t*)sc->arg_buff);
    return;   /* not a frame: no refresh, the clock stays */
  }
  if(gui && sc->hdr.oper_id == VY_EV_GUI_FRAME_TICK){
    const ev_gui_frame_tick_t* ev = (const ev_gui_frame_tick_t*)sc->arg_buff;
    vy_lvgl_pointer_x    = ev->pointer_x;
    vy_lvgl_pointer_y    = ev->pointer_y;
    vy_lvgl_pointer_down = ev->pointer_down;
    if(ev->now_ms) vy_lvgl_tick_ms = ev->now_ms;
    vy_lvgl_route_key_from_tick(ev->key_code, ev->key_is_down, ev->text, ev->text_len);
    /* The pixel oracle redraws the stock reference from scratch every frame
     * (tools/lvgl_oracle.py): full_redraw on every tick. */
    if(ev->full_redraw){
      lv_obj_t* scr = lv_screen_active();
      if(scr) lv_obj_invalidate(scr);
    }
    if(ev->touch_n >= 2 || vy_lvgl_gesture.on || vy_lvgl_contacts.n) vyl_two_fingers(ev);   /* two fingers: the recognizer; one: nothing */
    if(vy_lvgl_on_tick) vy_lvgl_on_tick(ev);
    if(vy_lvgl_wheel_scroll && ev->did_interact && (ev->scroll_x != 0.0f || ev->scroll_y != 0.0f))
      vy_lvgl_guest_scroll_at_point(vy_lvgl_pointer_x, vy_lvgl_pointer_y,
                                    (int32_t)(ev->scroll_x * 30.0f), (int32_t)(ev->scroll_y * 30.0f));
  } else {
    vy_lvgl_tick_ms += 16;
  }
  ++vy_lvgl_frames;
  if(vy_lvgl_on_frame) vy_lvgl_on_frame();
  lv_timer_handler();
}
#endif /* VY_LVGL_GUEST_IMPL */
#endif /* VY_LVGL_GUEST_SETUP_H */
