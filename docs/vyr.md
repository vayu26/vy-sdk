# vyr by itself

The toolkit the kit is made of: nodes in a tree, each with a layout (rows, columns, gaps, padding, growing) and a style. The app
builds the tree once and changes nodes; the system lays it out and draws what changed. Use it by itself when you want a look
entirely of your own; else the [kit](kit.md) saves you the first hundred lines.

```c
#include "vy/vyr.h"

vyr_init(&s_ctx, s_pool, sizeof s_pool, s_users, VYR_USERS_DEFAULT);
vyr_set_styles(&s_styles);
vyr_handle_t page = vyr_panel(VYR_NULL_HANDLE, ST_PAGE, VYR_LAYOUT(.flex_dir = VYR_COL, .gap = 20));
vyr_label(page, "Hello", ST_TEXT, 28);
vyr_app_register(&s_ctx);
```

`./vy new mine --ui vyr` is a whole one. The nodes and texts there can be at once are what you declare
(`VYR_POOL_SLOTS(nodes, texts)`); a node made when the pool is full is `VYR_NULL_HANDLE`, and everything takes that quietly.

A text given to `vyr_set_text` is **not copied**: keep it where it is while it is shown.

The widgets (`kernel/gui/retained/vyr_widgets.h`): button, checkbox, switch, slider, range, stepper, tabs, radio, select, chips,
text input, scroll view, a list that holds thousands of rows with a few nodes (`vyr_recycler_t`), dialog, toast, calendar, time
wheel. `vyr_input_ex` gives the touch to the one under it.
