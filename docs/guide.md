# The guide

From nothing to an app on a device.

## 1. Set up

```
git clone https://github.com/vayu26/vy-sdk        # or unpack the archive
cd vy-sdk
./vy setup --publisher "Your name"
```

`setup` fetches the compiler, always the same version, and makes your **key**: `~/.config/vy/app_signing.key`. Every app you
build is signed with it, and people see the name you give here. Keep a copy of that file somewhere safe. A signed app can
only ever be replaced by one of the same key: whoever has the key can publish as you, and without it you cannot update
your own apps.

## 2. An app that works

```
./vy new hello
./vy build hello
```

```
hello: Hello (com.example.hello), kit
Hello 1.0.0: 33.0 KB, 5.3 KB of memory and its stack
  hello/build/hello.wasm
```

Three files: `vy.json` says what the app is, `main.c` is the app, `.gitignore` keeps `build/` out of git. Change the package
to one of your own before anybody installs it (`com.yourname.hello`): it is how a device knows the app, for good.

`vy new` makes other kinds with `--ui`:

| | for |
|---|---|
| `kit` | most apps: a tree of widgets with a look, light and dark, right on every display ([kit](kit.md)) |
| `lvgl` | you know LVGL, or have an LVGL app ([lvgl](lvgl.md)) |
| `draw` | games, instruments: you draw ([draw](draw.md)) |
| `vyr` | the toolkit under the kit, without its look ([vyr](vyr.md)) |
| `none` | a command of the device's shell, without a screen ([command](command.md)) |

## 3. On a device

Plug the board into this computer.

```
./vy devices            # is it there?
./vy run hello          # try it: only in the board's memory, gone when it restarts
./vy logcat             # what it, and the system, say meanwhile (Ctrl-C ends it)
./vy install hello      # into the board's store: it stays
```

## 4. How an app works

The system calls two functions of yours, and yours return:

```c
void guest_entry(void)    /* once: say who you are, build what you show */
void event_handler(void)  /* each time something happened */
```

Nothing in an app waits. There is no `sleep`, no reading that blocks: you ask for something, return, and `event_handler` is
called when the answer is there. An app that does not return is stopped by the system after a while, and the user is told.

What happened stands in a small buffer the app and the system share. The kit, `vy/draw.h` and the others read it for you:

```c
void event_handler(void) {
  ev_gui_frame_tick_t t;
  switch (vk_event(&t)) {
    case VK_EV_FRAME:  vk_input(&t); break;      /* your turn: up to 60 times a second while you are on the screen */
    case VK_EV_RESIZE: relayout();   break;      /* another size, another shape, dark instead of light */
    default: break;
  }
}
```

A call to the system uses the same buffer. Copy what you still need from an event before you call anything (the helpers do).

Memory is what you declare: arrays, static variables. There is no `malloc` (LVGL brings one of its own). What an app takes is
what `vy build` prints, and small is kind: some devices have a few hundred KB for all apps together.

## 5. Every display

Sizes are in **dp**: a length that looks the same on every display. The system scales; you never see a pixel. Displays go
from 172 to 800 dp in width, high and wide ones, rectangles, rounded ones and full circles. So:

- lay out from the size you are given, not from the one on your desk;
- keep what matters inside `vk_env.safe_l`, `safe_t`, `safe_r`, `safe_b`: on a round display the corners are not there;
- nothing a finger has to hit is less than 32 dp high.

## 6. Asking the user

An app starts with a screen, timers, the time and random numbers. Anything else stands in `vy.json`:

```json
"permissions": ["net", "sensors"]
```

The user is asked, and may say no, now or later. A call without its permission does not end the app: it answers with an error.
Show what is missing and go on with the rest (`examples/level` does).

## 7. A new version

Raise `version` in `vy.json` and build again. A device takes it over the old one, with what the app had stored, when it is
signed with the same key and the number is not lower.

To have it on other people's devices, [hand it in to the store](publish.md): `./vy publish`.

## 8. Examples

`examples/fetch` (the network), `examples/piano` (sound), `examples/level` (a sensor). Copy one, change its package, build.

## When something goes wrong

| it says | |
|---|---|
| `it calls env.foo, which no device has` | `foo` is declared and nowhere defined: is its file in `sources`? Is it a function of the C library? Only `memset`, `memcpy`, `strlen` and their like, and `snprintf`, are there |
| `no vy_scbuf_off` | one of `vy/app.h`, `vy/kit.h`, `vy/draw.h`, `vy/lvgl.h` has to be included, in one file only |
| `duplicate symbol` | two files include one of those: only one may; the others are plain C with a header of your own |
| `a device refuses it: ... SIMD` | a flag in `cflags` turned something on that devices do not run |
| the app opens and shows nothing | was the root built before `vk_measure_on()` / `vyr_app_register()`? Does `event_handler` handle the frame? |
| it was stopped | `./vy logcat -d` says why, and where |
| `stack overflow` | functions that call each other through pointers went deeper than `vy build` could see: ask for more with `stack` in `vy.json` |
| `call depth exceeded` | calls within calls end at 64: a loop with a list of its own goes deeper than functions that call themselves |
