# Drawing by hand

```c
#include "vy/draw.h"

static void frame(const ev_gui_frame_tick_t* t) {
  vyd_frame_begin();
  vyd_fill(0, 0, vyd_w, vyd_h, 0x101820, 255);
  vyd_circle(vyd_w / 2, vyd_h / 2, 40, 0xFF9F0A, 255);
  vyd_frame_end(t->frame_index);
}
void guest_entry(void) { vyd_register(); }
void event_handler(void) { ev_gui_frame_tick_t t; if (vyd_event(&t)) frame(&t); }
```

What you draw stays until something is drawn over it. So draw what **changed**, over its own ground, and nothing in a frame in
which nothing changed: that costs nothing, and the battery is thankful. `t->full_redraw` says that everything is wanted again;
another `t->screen_w` or `t->screen_h` means the same.

Colours are `0xRRGGBB`, the last argument is how opaque (255: fully). The touch is in the tick: `pointer_down`, `pointer_x`,
`pointer_y`. Several fingers, a stick and buttons for games: `vy/gui.h`, `vy/controls.h`. Triangles, pictures and text are in the
[reference](reference.md#draw).
