# The widget kit

[vyr](vyr.md) with everything an app would otherwise type again: a look that follows the device's theme, light or dark; round
displays; tabs, sheets, busy signs, a text editor, the network and the memory card without waiting. The apps that come with
the system are made of it.

```c
#define VK_NODES  24                 /* the most nodes at once, and how many of them carry text */
#define VK_TEXTS  12
#define VK_ACCENT 0xFFFF9F0Au        /* the app's own colour */
#include "vy/kit.h"

void guest_entry(void) {
  vk_start(VY_GUI_REGF_WANT_FULL_SHAPE);
  /* build the tree under vk_root_panel(..) */
  vk_measure_on();
}
```

**Styles** are numbers, `VK_ST_*`: `BG` the ground, `SURFACE` a card, `TEXT` `DIM` `FAINT` for words, `KEY` a button, `ACCENT` the one
that matters, `DANGER` ... Each button style has its pressed one right after it (`VK_ST_KEY_P`). Your own start at `VK_ST_N`:
`#define VK_APP_LOOK my_look` before the include names a function that fills them, again at each change of theme.

**`vk_env`** is where the app is: `vw`, `vh` its size in dp; `safe_l` .. `safe_b` how far in from each edge everything is seen
whole; `round`, `dark`.

**Parts**, each a header of its own after `vy/kit.h`:

| | |
|---|---|
| `vk_ui.h` | tabs along the bottom, a sheet over the app, a number pad, a row with a switch |
| `vk_busy.h` | a spinner, a line of progress |
| `vk_net.h` | one answer from the network, kept whole |
| `vk_fetch.h` | answers read as they arrive, one after another |
| `vk_json.h` | a JSON answer read without a library |
| `vk_card.h` | the memory card's files, one call after another |
| `vk_pic.h` | a picture from memory or the card, decoded by the system |
| `vk_textarea.h`, `vk_wrap.h` | many lines to read and type in |
| `vk_html.h`, `vk_rtext.h`, `vk_rview.h` | a page of text with links |
| `vk_time.h` | dates, weekdays, how a time reads |
| `vk_rim.h` | controls along a round display's edge |

At the top of each stands how it is used, and what has to be included before it.

**Keeping things**: `vk_save_init(put)` names the function that stores the app's state, `vk_save()` asks for it: at once, or as soon
as the store takes it again (it allows a burst, then about two a second).
