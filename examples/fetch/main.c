/* fetch -- something from the network: a button asks a server what address this device has, and shows the answer.
 *
 * Shows: the "net" permission (the user may say no), a request that never makes the app wait, and what an app looks like
 * while it waits and when it fails. */
#define VK_NODES  24
#define VK_TEXTS  12
#define VK_ACCENT 0xFF17A2B8u
#include "vy/kit.h"
#define VK_NET_BODY 1024u              /* the longest answer it keeps */
#include "vk_net.h"

static vyr_handle_t s_page, s_says, s_small;
static vyr_button_t s_ask;

static void ask(void* ud) {
  (void)ud;
  if (vk_net.state == VK_NET_BUSY) return;
  if (vk_get("https://api.ipify.org") != 0) { vyr_set_text(s_small, "The address is not one", 0, 14); return; }
  vyr_set_text(s_small, "Asking ...", 0, 14);
}

/* Each time the request moved on (vk_get_event, vk_get_tick). */
static void answered(void) {
  static char text[48];
  if (vk_net.state == VK_NET_DONE) {
    uint32_t n = vk_net.n < sizeof text - 1u ? vk_net.n : (uint32_t)sizeof text - 1u;
    __builtin_memcpy(text, vk_net.body, n);
    text[n] = 0;
    vyr_set_text(s_says, text, 0, 28);
    vyr_set_text(s_small, "This is how the network sees you", 0, 14);
    vk_get_taken();
  } else if (vk_net.state == VK_NET_FAILED) {
    if (vk_net.err == VK_NET_E_HTTP) snprintf(text, sizeof text, "The server says %d", vk_net.status);
    else snprintf(text, sizeof text, "No answer: is there a network?");
    vyr_set_text(s_small, text, 0, 14);
    vk_get_taken();
  }
}

static void relayout(void) {
  vyr_layout_t l = vk_root_layout();
  l.flex_dir = VYR_COL; l.justify = VYR_JUSTIFY_CENTER; l.align = VYR_ALIGN_CENTER; l.gap = 14;
  vyr_set_layout(s_page, l);
}

void guest_entry(void) {
  vk_start(VY_GUI_REGF_WANT_FULL_SHAPE);
  s_page = vk_root_panel(vk_root_layout());
  s_says = vyr_label(s_page, "-", VK_ST_TEXT, 28);
  s_small = vyr_label(s_page, "Your address on the network", VK_ST_DIM, 14);
  vyr_button_init(&s_ask, s_page, "Ask", &vk_theme);
  vyr_set_layout(s_ask.root, VYR_LAYOUT(.align = VYR_ALIGN_CENTER, .justify = VYR_JUSTIFY_CENTER, .width = 160, .height = 44));
  s_ask.on_click = ask;
  vk_measure_on();
  relayout();
}

void event_handler(void) {
  ev_gui_frame_tick_t t;
  if (vk_env.started) { vk_get_event(); answered(); }        /* the network's own events come here too */
  switch (vk_event(&t)) {
    case VK_EV_FRAME:
      vk_get_tick();
      answered();
      vk_input(&t);
      break;
    case VK_EV_RESIZE: relayout(); break;
    default: break;
  }
}
