# LVGL

LVGL 9.3 as its own documentation describes it, with its default theme:

```c
#include "vy/lvgl.h"
void guest_entry(void) {
  int16_t w, h;
  if (!vy_lvgl_guest_setup(VY_GUI_GUEST_DRAW, &w, &h)) return;
  lv_obj_t* b = lv_button_create(lv_screen_active());
  lv_label_set_text(lv_label_create(b), "Hello");
  lv_obj_center(b);
}
void event_handler(void) { vy_lvgl_guest_event_dispatch(); }
```

The first `vy build` of an LVGL app fetches LVGL from [where it is made](https://github.com/lvgl/lvgl) (about 6 MB, with `git`), puts our
[changes](../lvgl/vayuos.patch) in and builds it: a few seconds, once. It stays in `~/.vy/lvgl`, and nothing is fetched after that. Without a
network, or with a copy of LVGL 9.3.0 of your own: `VY_LVGL=/path/to/lvgl ./vy build`. Another version does not work: the part that draws
relies on what is inside this one.

`vy_lvgl_guest_setup` makes the display, the pointer, the keyboard and the clock; do not call `lv_init` or create a display
yourself. The other files of the app include `"lvgl.h"`.

What differs from LVGL elsewhere:

- **The system draws.** There is no frame buffer in the app. Widgets, styles, images, animations and layers work; reading
  pixels back (`lv_snapshot`) does not. A canvas works in memory of your own.
- **The font is the system's**: `lv_font_montserrat_14` to `_28` are sizes of it. Compiled-in bitmap fonts of your own work.
- **Memory**: `#define VY_LVGL_GUEST_HEAP_SIZE (96u * 1024u)` before the include, when 128 KB is too much or too little.
- **Size**: the default theme names every widget, so even a small app is about 260 KB. The [kit](kit.md) starts at 33 KB.
