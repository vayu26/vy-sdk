/* @NAME@ -- the vyr toolkit by itself: nodes in a tree, laid out and drawn by the system. (The kit, `vy new --ui kit`,
 * is this with a look, light and dark, round glass and the usual parts done.) */
#include "vy/vyr.h"

enum { ST_PAGE, ST_TEXT, ST_KEY, ST_KEY_P, ST_N };
static vyr_ctx_t        s_ctx;
static vyr_node_t       s_pool[VYR_POOL_SLOTS(16, 8)];   /* 16 nodes, 8 of them with text */
static void*            s_users[VYR_USERS_DEFAULT];
static vyr_style_pool_t s_styles;
static const vyr_theme_t k_theme = { .btn_default = ST_KEY, .btn_hover = ST_KEY, .btn_pressed = ST_KEY_P, .btn_text = ST_TEXT, .font_size = 18 };

static vyr_button_t s_button;
static vyr_handle_t s_label;
static uint8_t s_on;

static void toggled(void* ud) {
  (void)ud;
  s_on = !s_on;
  vyr_set_text(s_label, s_on ? "It is on" : "It is off", 0, 28);
}

static void style(int i, uint32_t ground, uint32_t text, int16_t radius) {
  s_styles.entries[i] = (vyr_style_t){ .background_color = ground, .text_color = text, .corner_radius = radius };
  if (s_styles.count <= i) s_styles.count = (uint16_t)(i + 1);
}

void guest_entry(void) {
  vyr_init(&s_ctx, s_pool, sizeof s_pool, s_users, VYR_USERS_DEFAULT);
  vyr_set_styles(&s_styles);
  style(ST_PAGE, 0xFF14181F, 0, 0);
  style(ST_TEXT, 0, 0xFFF2F5F8, 0);
  style(ST_KEY, 0xFF2A3341, 0, 12);
  style(ST_KEY_P, 0xFF3B4759, 0, 12);
  vyr_handle_t page = vyr_panel(VYR_NULL_HANDLE, ST_PAGE, VYR_LAYOUT(.flex_dir = VYR_COL, .align = VYR_ALIGN_CENTER,
                                                                     .justify = VYR_JUSTIFY_CENTER, .gap = 20));
  s_label = vyr_label(page, "It is off", ST_TEXT, 28);
  vyr_button_init(&s_button, page, "Change it", &k_theme);
  s_button.on_click = toggled;

  vyr_app_register(&s_ctx);
}

void event_handler(void) {
  const os_syscall_t* sc = (const os_syscall_t*)vy_syscall_buf();
  if (sc->hdr.group_id != VY_SYSCALL_GROUP_GUI || sc->hdr.oper_id != VY_EV_GUI_FRAME_TICK) return;
  const ev_gui_frame_tick_t t = *(const ev_gui_frame_tick_t*)sc->arg_buff;
  vyr_input_ex(t.pointer_x, t.pointer_y, t.pointer_down != 0, 0, 0);      /* the touch, to what is under it */
}
