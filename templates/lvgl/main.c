/* @NAME@ -- an LVGL 9.3 app: a slider and what it says. The system draws; LVGL lays out and answers the touch. */
#define VY_LVGL_GUEST_HEAP_SIZE (64u * 1024u)     /* LVGL's own memory */
#include "vy/lvgl.h"

static lv_obj_t* s_says;

static void moved(lv_event_t* e) {
  lv_label_set_text_fmt(s_says, "%d %%", (int)lv_slider_get_value(lv_event_get_target_obj(e)));
}

static void build(void) {
  lv_obj_t* page = lv_screen_active();
  lv_obj_set_flex_flow(page, LV_FLEX_FLOW_COLUMN);
  lv_obj_set_flex_align(page, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
  lv_obj_set_style_pad_row(page, 24, 0);
  s_says = lv_label_create(page);
  lv_label_set_text(s_says, "50 %");
  lv_obj_t* slider = lv_slider_create(page);
  lv_obj_set_width(slider, lv_pct(70));
  lv_slider_set_value(slider, 50, LV_ANIM_OFF);
  lv_obj_add_event_cb(slider, moved, LV_EVENT_VALUE_CHANGED, NULL);
}

void guest_entry(void) {
  int16_t w = 0, h = 0;
  if (vy_lvgl_guest_setup(VY_GUI_GUEST_DRAW, &w, &h)) build();
}
void event_handler(void) { vy_lvgl_guest_event_dispatch(); }
