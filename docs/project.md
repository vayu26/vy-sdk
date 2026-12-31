# vy.json

```json
{
  "name": "Weather",
  "package": "com.example.weather",
  "version": "1.2.0",
  "ui": "kit",
  "icon": { "symbol": "F743", "color": "white", "background": "blue" },
  "permissions": ["net", "location"],
  "sources": ["main.c", "forecast.c"]
}
```

| | |
|---|---|
| `name` | what people see, up to 31 bytes |
| `package` | what devices know it by, for good: small letters, digits and `_`, three parts or more, up to 47 bytes. `com.vy.*` is the system's |
| `version` | `major.minor.patch`; each update a higher one (up to 255.255.65535) |
| `ui` | `kit` (when nothing is said), `vyr`, `lvgl`, `draw`, `none` |
| `type` | `app` (when nothing is said), `keyboard`, `service`, `command` |
| `permissions` | see below |
| `icon` | `symbol`: the code of one of [the signs devices have](icons.md). `color`, `background`: red orange amber green teal cyan blue indigo purple pink brown grey slate black white. Without an icon: the name's first letter |
| `sources` | the `.c` files; `["main.c"]` when nothing is said |
| `include` | directories for `#include` |
| `defines` | `{ "LEVELS": 12, "TITLE": "Night" }`: as if `#define`d in every file |
| `cflags` | more flags for the compiler (clang) |
| `assets` | files carried in the app: read with `VY_SC_GUI_ASSET_READ` by their place in this list, from 0 |
| `api` | the API level it needs, 1 when nothing is said. A device with a lower one says it needs a newer system |
| `options` | `no_background`: stopped while it is not on the screen; `fullscreen`: opens over the shell's bars |
| `orientation` | `any`, `portrait`, `landscape` |
| `shapes` | the displays it is made for: `rect`, `rounded`, `round`; none named: all |
| `stack` | bytes of stack. Only for functions that call themselves through a pointer: every other need is worked out by `vy build` |
| `units` | `dp` (when nothing is said) or `px`: for `lvgl` and `draw`, the display's own pixels |

## Permissions

| | the app may | |
|---|---|---|
| `fs` | keep values and files of its own | granted |
| `net` | use the network | granted; the user can take it away |
| `audio` | play sound | granted; the user can take it away |
| `alarm` | be woken at a time | granted; the user can take it away |
| `power` | see the battery, keep the display on | granted; the user can take it away |
| `sensors` | read the sensors | the user is asked |
| `location` | know where the device is | the user is asked |
| `mic` | hear the microphone | the user is asked |
| `bt` | use Bluetooth | the user is asked |
| `fs_read` | read every file on the memory card | the user is asked |
| `fs_card` | change and delete files on the memory card | the user is asked |

## vy build

Compiles, takes out what a device does not need, checks what a device would check, signs. The same sources give the same
`.wasm` on every computer, apart from the signature's place in it being yours.
