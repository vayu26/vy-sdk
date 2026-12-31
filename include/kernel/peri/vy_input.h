#ifndef VY_INPUT_H
#define VY_INPUT_H

#include <stdint.h>
#include <stdbool.h>

/* Non-printable key codes. Values match CLV3_KEY_* in clv3_widgets.h so they
 * can be forwarded directly to clay_demo_handle_key_input without mapping. */
#define VY_KEY_BACKSPACE  8u
#define VY_KEY_ENTER      13u
#define VY_KEY_ESCAPE     27u
#define VY_KEY_LEFT       0x25u
#define VY_KEY_RIGHT      0x27u
#define VY_KEY_UP         0x26u
#define VY_KEY_DOWN       0x28u
/* Navigation keys (Windows virtual-key values, like the arrows above). BACKTAB
 * is Shift+Tab, a private code: the key event carries no modifier state. */
#define VY_KEY_TAB        9u
#define VY_KEY_PGUP       0x21u
#define VY_KEY_PGDN       0x22u
#define VY_KEY_HOME       0x24u   /* the system home key / chord: back to the shell */
#define VY_KEY_MENU       0x5Du
#define VY_KEY_BACKTAB    0x109u

/* Held-key bitmap. The single key_code/text path above is edge/last-write-wins
 * and can't express simultaneous presses (e.g. rotate + thrust + fire). The
 * platform additionally maintains key_mask (set on key-down, clear on key-up)
 * and the host forwards it in ev_gui_frame_tick_t.key_mask so a guest can read
 * the full set of currently-held keys each frame. Guests mirror these bit
 * values locally (like they mirror VY_KEY_*). */
#define VY_KEYBIT_LEFT    (1u << 0)
#define VY_KEYBIT_RIGHT   (1u << 1)
#define VY_KEYBIT_UP      (1u << 2)
#define VY_KEYBIT_DOWN    (1u << 3)
#define VY_KEYBIT_SPACE   (1u << 4)
#define VY_KEYBIT_ENTER   (1u << 5)
#define VY_KEYBIT_ESCAPE  (1u << 6)
#define VY_KEYBIT_BACK    (1u << 7)
/* Generic game buttons (bits 8-13): mapped from Z/X (face), A/S (shoulder),
 * Enter/Tab (start/select) on keyboards.  First consumer: the GBA runtime
 * (A/B/L/R/Start/Select); any gamepad plumbing lands on the same bits. */
#define VY_KEYBIT_BTN_A      (1u << 8)
#define VY_KEYBIT_BTN_B      (1u << 9)
#define VY_KEYBIT_BTN_L      (1u << 10)
#define VY_KEYBIT_BTN_R      (1u << 11)
#define VY_KEYBIT_BTN_START  (1u << 12)
#define VY_KEYBIT_BTN_SELECT (1u << 13)
/* Map a key event (special code, else first text byte) to its held bit, 0 if none. */
static inline uint32_t vy_key_to_bit(uint32_t code, const char* text, uint8_t text_len) {
  switch (code) {
    case VY_KEY_LEFT:   return VY_KEYBIT_LEFT;
    case VY_KEY_RIGHT:  return VY_KEYBIT_RIGHT;
    case VY_KEY_UP:     return VY_KEYBIT_UP;
    case VY_KEY_DOWN:   return VY_KEYBIT_DOWN;
    case VY_KEY_ENTER:  return VY_KEYBIT_ENTER;
    case VY_KEY_ESCAPE: return VY_KEYBIT_ESCAPE;
    case VY_KEY_BACKSPACE: return VY_KEYBIT_BACK;
    default: break;
  }
  if (text_len) {
    switch (text[0]) {
      case ' ':           return VY_KEYBIT_SPACE;
      case 'z': case 'Z': return VY_KEYBIT_BTN_A;
      case 'x': case 'X': return VY_KEYBIT_BTN_B;
      case 'a': case 'A': return VY_KEYBIT_BTN_L;
      case 's': case 'S': return VY_KEYBIT_BTN_R;
      case '\t':          return VY_KEYBIT_BTN_SELECT;
    }
  }
  return 0;
}

/* With nothing down, x/y is a HOVER: where a mouse rests, which the shell
 * shows to what is under it. Negative = no hover: a mouse off the window, and
 * a platform whose pointer is only its contacts (a touch panel) between
 * touches (vy_touch_track_no_hover) -- the last lift's point is not a hover,
 * or whatever lies under where a finger left would act as if hovered. */
typedef struct {
  int16_t x, y;       /* Pointer position in framebuffer pixels (< 0: none, above) */
  bool    down;        /* Primary button / touch held */
  bool    did_press;   /* Edge: true for the one frame of press; cleared by vy_input_next_frame */
  float   scroll_x;   /* Accumulated scroll delta this frame; cleared by vy_input_next_frame */
  float   scroll_y;
} vy_pointer_t;

typedef struct {
  uint32_t key_code;  /* VY_KEY_* for special keys, 0 for printable text */
  char     text[5];   /* UTF-8 bytes (NUL-terminated); valid when key_code == 0 */
  uint8_t  text_len;
  bool     is_down;
} vy_key_event_t;

#define VY_INPUT_KEY_QUEUE 8

/* Multi-touch: up to VY_INPUT_MAX_TOUCH contacts, each keeping its slot while
 * pressed (matched by the controller's contact id). `pointer` stays the
 * PRIMARY contact -- the first finger down -- for every single-pointer
 * consumer; a second finger never moves it. Filled by the platform through
 * kernel/peri/vy_touch_track.h; a mouse fills slot 0 from the pointer. */
#define VY_INPUT_MAX_TOUCH 5

/* All-zero is an empty slot, so a zero-initialized vy_input_t needs no setup. */
typedef struct {
  uint8_t id;              /* controller contact id (valid while active)            */
  uint8_t active      : 1; /* slot holds a contact (down, or released this frame)   */
  uint8_t down        : 1; /* pressed this frame                                   */
  uint8_t did_press   : 1; /* edge: the contact's first frame                      */
  uint8_t did_release : 1; /* edge: the frame it lifted (down 0, x/y = last point)  */
  int16_t x, y;            /* framebuffer pixels                                    */
} vy_touch_t;

typedef struct {
  vy_pointer_t   pointer;
  vy_key_event_t keys[VY_INPUT_KEY_QUEUE];
  uint8_t        key_count;
  uint32_t       key_mask;     /* currently-held keys (VY_KEYBIT_*); persists across frames */
  vy_touch_t     touches[VY_INPUT_MAX_TOUCH];
  uint8_t        touch_count;   /* contacts down this frame                       */
  uint8_t        touch_primary; /* slot + 1 of the primary contact; 0 = none       */
  uint8_t        touch_wait_up; /* the primary lifted with fingers still down: no new
                                 * primary until every contact is up              */
} vy_input_t;

/* Clear per-frame edge-triggered state. Platform calls this after frame_cb returns. */
static inline void vy_input_next_frame(vy_input_t* in) {
  in->pointer.did_press = false;
  in->pointer.scroll_x  = 0.0f;
  in->pointer.scroll_y  = 0.0f;
  in->key_count         = 0;
  for (int i = 0; i < VY_INPUT_MAX_TOUCH; i++) {
    in->touches[i].did_press = 0;
    in->touches[i].did_release = 0;
  }
}

/* Push a key event into the queue. Silently drops when full. */
static inline void vy_input_push_key(vy_input_t* in, vy_key_event_t ev) {
  if (in->key_count < VY_INPUT_KEY_QUEUE)
    in->keys[in->key_count++] = ev;
}

#endif /* VY_INPUT_H */
