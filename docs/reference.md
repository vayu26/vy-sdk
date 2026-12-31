# Reference

Made from the headers themselves. `#include "vy/<name>.h"`; a permission in quotes is one for `permissions` in vy.json.

[app](#app) · [audio](#audio) · [bt](#bt) · [command](#command) · [controls](#controls) · [draw](#draw) · [file](#file) · [gui](#gui) · [http](#http) · [kit](#kit) · [loc](#loc) · [log](#log) · [lvgl](#lvgl) · [mic](#mic) · [music](#music) · [net](#net) · [pix](#pix) · [power](#power) · [rtc](#rtc) · [sensor](#sensor) · [sfx](#sfx) · [speech](#speech) · [store](#store) · [sysinfo](#sysinfo) · [time](#time) · [vyr](#vyr)

## app

what every app is made with: its two entries, the calls of the system, its events (docs/guide.md).

  void guest_entry(void)     once, when the app starts
  void event_handler(void)   each time something happened: the frame's turn, a touch, a timer, an answer

In one file of the app only (it holds the buffer the system and the app talk through).

## audio

sound: a ring of samples the system plays ("audio").

```c
Guest-side audio SDK — zero-syscall steady state.

Usage:
  static uint8_t ring[8192];                       // static! see below
  uint32_t rate = vy_ga_init(48000, 1, ring, sizeof ring);
  ...per frame: synth `vy_ga_writable()` bytes at `rate`, vy_ga_write()...

Contract:
 - Ring and mailbox MUST be statically allocated (BSS): the host fill
   callback reads them directly from guest linear memory; memory.grow is
   not supported for audio storage — never memory.grow in an audio guest
   (wasm3's memory relocates on grow and would race the host fill).
 - Synthesize at the RETURNED rate, not the requested one — the platform
   may round (browser AudioContext) or divide (I2S clock) differently.
 - PCM is s16; mono (channels=1) is expanded to stereo by the host.
 - Writing nothing is fine: the host plays silence and counts
   __vy_ga_shm.underruns (a diagnostic, not an error).
 - Ordering caveat: wr is published with a plain volatile store. Through
   lean-AOT transpilation this may not be a true release barrier; the
   worst case is a one-block click on a racing fill — never unsafe.
 - vy_ga_* calls that issue syscalls (init/ctrl/unregister) clobber the
   shared syscall buffer — copy anything you need out of an in-flight
   event payload first.
```

| | |
|---|---|
| `uint32_t vy_ga_init(uint32_t rate, uint8_t channels, void* ring, uint32_t ring_bytes)` |  |
| `uint32_t vy_ga_init_ex(uint32_t rate, uint8_t channels, void* ring, uint32_t ring_bytes, uint8_t flags)` |  |
| `void vy_ga_set_low_mark(uint32_t bytes)` | The mark for VY_EV_AUDIO_LOW (a stream registered with VY_AUDIO_REGF_LOW_EV): the event comes once each time the unplayed bytes fall under `bytes`; top the ring up in the event handler. 0: no event. Set it after vy_ga_init_ex (the host clears the mailbox at registration). |
| `uint32_t vy_ga_writable(void)` | Bytes currently writable without overwriting unplayed samples. |
| `uint32_t vy_ga_write(const void* pcm, uint32_t bytes)` | Non-blocking write; returns bytes accepted (whole frames only). |
| `void vy_ga_ctrl(uint8_t volume, uint8_t mute)` | Volume 0..100 (75 = hardware 0 dB) and mute. Rare control-plane call. |
| `void vy_ga_unregister(void)` |  |
| `void vy_ga_synth_square(int16_t* dst, uint32_t n, uint32_t* phase, uint32_t freq_hz, uint32_t rate_hz, int16_t amp)` | Tiny square-wave synth for sfx/demos: writes n mono s16 samples. `phase` is a caller-owned Q16 phase accumulator. |
| `uint32_t vy_ga_init_synth(void* ring, uint32_t ring_bytes)` |  |
| `uint32_t vy_ga_init_synth_ex(void* ring, uint32_t ring_bytes, uint8_t flags)` | The same with VY_AUDIO_REGF_* flags: VY_AUDIO_REGF_SLEEP for a timeline the app keeps scheduling from a timer (BASIC.timer_sub), not from frame ticks -- without it the stream is paused while the display sleeps. |
| `uint32_t vy_ga_now(void)` | Current host synth sample clock (block granularity, ~10-43 ms). |
| `uint32_t vy_ga_emit(const void* op, uint32_t len)` | Copy one op into the timeline with wrap-PAD framing (mirror of the host rule: ops never straddle the wrap). Returns len, or 0 if the ring lacks space — retry next frame; nothing was written. |
| `uint32_t vy_ga_voice_on(uint8_t voice, const vy_synth_voice_params_t* p, uint32_t when)` |  |
| `uint32_t vy_ga_voice_set(uint8_t voice, uint16_t mask, uint16_t freq_hz, uint8_t vol, uint8_t duty, uint32_t when)` |  |
| `uint32_t vy_ga_voice_off(uint8_t voice, uint32_t when)` |  |
| `uint32_t vy_ga_sample_play(uint8_t voice, uint32_t asset_id, uint16_t rate_hz, uint8_t vol, uint8_t flags, uint32_t when)` | Trigger a PCM one-shot from the blob's v7 asset directory (ids from the generated VY_ASSET_* header; files via the cmake ASSETS arg). The sample is raw mono s16le at rate_hz; the host streams it from flash — the guest ships ZERO sample bytes in linear memory. flags: VY_SYNTH_SMPF_LOOP. Stop early with vy_ga_voice_off (click-free release). Returns op len, 0 = ring full (retry next frame). |
| `uint32_t vy_ga_wave_load(uint8_t slot, const int8_t samples[VY_SYNTH_WAVE_LEN])` |  |

## bt

Bluetooth: devices near by, being a keyboard or a remote control ("bt").

```c
vy_guest_bt.h -- Bluetooth from an app (the BT syscalls, sys/syscall/os_syscall_bt.h): a remote control or keyboard
of another screen, the client of an LE device, an LE device itself, a serial link.

  #define VY_APP_CAPS (VY_CAP_BASELINE | VY_CAP_BT)      // before vy_guest.h: ask for the permission
  ...
  sc_bt_info_t in;
  if (vy_gbt_info(&in) != VY_BTA_OK) ...                 // no Bluetooth here: say so, work without it
  if (in.state == VY_BTA_ST_OFF) vy_gbt_enable();        // the user is asked; a STATE event answers

  int32_t h = vy_gbt_hid_open(VY_BTA_HID_KEYBOARD | VY_BTA_HID_CONSUMER);
  vy_gbt_hid_pair(h, 120);                               // "find me": then LINK, state UP
  vy_gbt_hid_key(h, 0, 0x28); vy_gbt_hid_key(h, 0, 0);   // Enter down, everything up

Events arrive in event_handler with group VY_SYSCALL_GROUP_BT and op VY_EV_BT_*: vy_gbt_ev(ev, VY_EV_BT_LINK) gives
the structure or NULL. Every call returns VY_BTA_OK (or a handle, a count) or a VY_BTA_E_*; none waits. The calls
clobber the shared syscall buffer, as every syscall does -- the event lies there too: a peer out of it may be handed
to a call (vy_gbt_gatt_open(&picked->peer, 0)), but take what is still needed after the call out of it first.

What an app has to follow:
  - DATA comes once: read (vy_gbt_recv) until VY_BTA_E_AGAIN, then the next one is told.
  - LINK, state UP, may come again for the same link: value_max grew, or the device changed its services. It is no
    second device, and what a FIND brought is void: find again after every UP. In between every op answers
    VY_BTA_E_BUSY.
  - Bluetooth goes off (STATE): what is not read yet goes with it, soon. The handle of a GATT client, a server or a
    serial link answers VY_BTA_E_STATE from then on; close it, and open a new one once a STATE event says on. A HID
    handle is good again by itself.
  - A handle whose device is gone (LINK, state DOWN) stays until it is closed, but for the server's, a listening
    serial port's and the HID role's, which wait for the next one.

Names: vy_gbt_* here, VY_BTA_* and sc_bt_* / ev_bt_* in the ABI.
```

| | |
|---|---|
| `const void* vy_gbt_ev(const os_syscall_t* ev, uint16_t op)` | The structure of a BT event of this kind, or NULL (another group's or op's). |
| `int vy_gbt_same(const vy_bta_peer_t* a, const vy_bta_peer_t* b)` |  |
| `int32_t vy_gbt_info(sc_bt_info_t* out)` |  |
| `int32_t vy_gbt_enable(void)` | Asks the user to turn Bluetooth on. VY_BTA_OK: a STATE event with `asked` set answers, with VY_BTA_OK, _DENIED or _FAIL. At once: VY_BTA_E_DENIED (the user said no since the app came in front), _FAIL (it is switched on and does not work here now: not worth another try by itself), _PAUSED (behind). |
| `int32_t vy_gbt_scan(uint16_t ms, uint16_t uuid16, const uint8_t* uuid128)` | Look for LE devices for ms (0: a minute); uuid16 0 and uuid128 NULL: every one. |
| `int32_t vy_gbt_scan_stop(void)` |  |
| `int32_t vy_gbt_device(uint8_t list, uint8_t index, sc_bt_device_t* out, uint8_t* data, uint8_t cap)` | The index-th device of a list (VY_BTA_LIST_*); data (cap bytes, or NULL) gets what it advertised. |
| `int32_t vy_gbt_pick(uint8_t what, uint16_t uuid16, const uint8_t* uuid128)` | The shell's list: the user picks a device; a PICKED event answers. |
| `int32_t vy_gbt_forget(const vy_bta_peer_t* peer)` |  |
| `int32_t vy_gbt_close(int32_t h)` |  |
| `int32_t vy_gbt_recv(int32_t h, void* buf, uint16_t cap, sc_bt_recv_t* info)` | The next record into buf (a serial link: the bytes that wait, as many as fit): its length (0 is a length too), or a VY_BTA_E_* (_AGAIN: nothing waits). info: may be NULL. |
| `int32_t vy_gbt_hid_open(uint32_t parts)` |  |
| `int32_t vy_gbt_hid_pair(int32_t h, uint16_t secs)` | New hosts may find it for secs; 0: no longer. |
| `int32_t vy_gbt_hid_link(int32_t h, const vy_bta_peer_t* host, int up)` |  |
| `int32_t vy_gbt_hid_send(int32_t h, uint8_t part, const void* rep, uint32_t len)` | One report of a part: rep is that part's structure (vy_bta_keys_t, ...), len its size. |
| `int32_t vy_gbt_hid_key(int32_t h, uint8_t mods, uint8_t usage)` | One key with its modifiers down and nothing else; usage 0 and mods 0: all up. |
| `int32_t vy_gbt_hid_consumer(int32_t h, uint16_t usage)` |  |
| `int32_t vy_gbt_hid_mouse(int32_t h, uint8_t buttons, int16_t dx, int16_t dy, int8_t wheel, int8_t pan)` |  |
| `int32_t vy_gbt_gatt_open(const vy_bta_peer_t* peer, int secure)` |  |
| `int32_t vy_gbt_gatt_find(int32_t h, uint8_t what, uint16_t start, uint16_t end, uint16_t uuid16, const uint8_t* uuid128)` | VY_BTA_FIND_*, between two handles (0, 0: all), one UUID or any (0, NULL); DONE, then vy_gbt_gatt_found. |
| `int32_t vy_gbt_gatt_read(int32_t h, uint16_t attr)` |  |
| `int32_t vy_gbt_gatt_write(int32_t h, uint16_t attr, const void* data, uint16_t len, int cmd)` | cmd: without a response (no DONE). |
| `int32_t vy_gbt_gatt_sub(int32_t h, uint16_t value, uint16_t cccd, uint8_t bits)` |  |
| `int32_t vy_gbt_gatt_get(int32_t h, uint16_t offset, void* buf, uint16_t cap)` | Bytes of the last answer from offset on: how many were copied, or a VY_BTA_E_*. |
| `int vy_gbt_gatt_found(int32_t h, uint16_t i, vy_bta_found_t* out)` | The i-th thing a FIND brought: 1, or 0 past the last. |
| `int32_t vy_gbt_srv_open(const vy_bta_srv_t* table, uint8_t n)` |  |
| `int32_t vy_gbt_srv_adv(int32_t h, const uint8_t* ad, uint8_t len, int connectable, uint16_t interval_ms)` | Advertise with these AD structures (no Flags) and the device's name; ad NULL: stop. |
| `int32_t vy_gbt_srv_set(int32_t h, uint8_t entry, const void* data, uint16_t len, int tell)` | An entry's value; tell: whoever subscribed to it gets it. (A client writes at most 250 bytes at once: its records come with vy_gbt_recv, info.attr the entry.) |
| `int32_t vy_gbt_ser_open(const vy_bta_peer_t* peer, const char* name)` | To a device (saved, or picked with vy_gbt_pick(VY_BTA_PICK_SERIAL, 0, NULL)); peer NULL: listen, called name (at most 15 bytes; NULL or "": the app's own). One app listens at a time (VY_BTA_E_BUSY). INFO's feats say whether there are serial links at all (VY_BTA_FEAT_SERIAL: a controller with Bluetooth classic). |
| `int32_t vy_gbt_ser_send(int32_t h, const void* data, uint16_t len)` | How many of the bytes were taken, or a VY_BTA_E_*. Fewer than len, or 0: there is no room for the rest now; keep it and send it after a READY event. |

## command

a command of the device's text shell: vy_main(argc, argv), its input and output (docs/command.md). In one file of the
app only, the first include; SH_ON_* before it.

```c
vy_guest_shell.h -- an app without a screen, run as a command of the text shell (the SHELL syscalls,
sys/syscall/os_syscall_shell.h): `hello world`, `sort < names.txt`, `snake`.

  #include "guests/include/vy_guest_shell.h"
  int vy_main(int argc, char** argv) {
    sh_printf("hello %s\n", argc > 1 ? argv[1] : "world");
    return 0;                                  // over, with this status (0: it did what was asked)
  }

This is the app's first include; it brings vy_guest.h. Before it, where wanted: VY_APP_NAME, and VY_APP_CAPS for what
it needs beyond log, timers, time and random numbers (VY_CAP_HEADLESS | VY_CAP_NET; never VY_CAP_GUI).

Nothing waits, as nothing does in an app: there is no reading a line or sleeping. vy_main starts things and returns
SH_RUNS; the app goes on in its handlers and ends with sh_exit(status). A handler is a function named before the
include, all of them void:

  #define SH_ON_LINE  on_line      on_line(char* line)   the input, line by line, without the line's end (one longer
                                                         than SH_LINE_MAX comes in pieces); NULL: that was the end
  #define SH_ON_KEY   on_key       on_key(int key)       the input key by key (after sh_screen(1), or it comes at
                                                         Enter): a character, or SH_KEY_*
  #define SH_ON_INPUT on_input     on_input(void)        bytes wait: sh_read them until it says 0 or VY_SH_E_END
  #define SH_ON_ROOM  on_room      on_room(void)         the output takes more, after sh_room() was 0
  #define SH_ON_AGAIN on_again     on_again(void)        asked for with sh_again(): a long computation in pieces
  #define SH_ON_TIMER on_timer     on_timer(uint32_t h)  a timer of sh_timer()
  #define SH_ON_INT   on_int       on_int(void)          Ctrl-C; without it Ctrl-C ends the app
  #define SH_ON_SIZE  on_size      on_size(void)         the terminal's size changed: draw again (sh_info)
  #define SH_ON_EVENT on_event     on_event(os_syscall_t* sc)   any other: the network's, files', sound's

One of LINE, KEY, INPUT. With LINE and KEY the input stops by itself while the output takes no more, so a filter
needs no thought: `cat big.log | myfilter | tail` holds a few KB at a time, whoever is slow.

Printing: sh_printf (no floating point; SH_PRINT_MAX bytes a call), sh_puts, sh_write; sh_eprintf for errors, which
reach the terminal also where the output goes into a file. An app that prints more than some 8 KB in one go looks at
sh_room() and goes on in ON_ROOM: what the output does not take is lost (sh_write says how much it took).

One event has a budget (some milliseconds of computing): what takes longer is cut into pieces with sh_again().

An app with a screen that wants its arguments only (`open maps 48.2 16.4`): #define SH_CALLS_ONLY 1, then sh_args().
```

| | |
|---|---|
| `sc_sh_info_t sh_info(void)` |  |
| `uint32_t sh_room(void)` | What the output takes gladly now, as the last write said; 0: ON_ROOM comes. |
| `int32_t sh_write(const void* p, uint32_t n)` |  |
| `int32_t sh_puts(const char* s)` | the bytes it took |
| `int32_t sh_eputs(const char* s)` | (no line end of its own) |
| `int32_t sh_read(void* p, uint32_t n)` |  |
| `int32_t sh_mode(uint32_t mode)` |  |
| `void sh_again(void)` |  |
| `void sh_exit(int status)` |  |
| `int32_t sh_cwd(char* buf, uint32_t n)` | The shell's directory; one of its variables. The bytes there are, the NUL counted, or VY_SH_E_* (E_NONE: not set). |
| `int32_t sh_var(const char* name, char* buf, uint32_t n)` |  |
| `int sh_args(char*** argv)` |  |
| `int sh_vformat(char* buf, uint32_t cap, const char* fmt, va_list ap)` |  |
| `uint32_t sh_timer(uint32_t ms, int repeat)` | A timer: ON_TIMER with its handle every `ms`, or once. 0: none to be had. |
| `void sh_timer_stop(uint32_t h)` |  |
| `void sh_screen(int on)` |  |
| `void sh_at(int row, int col)` |  |
| `void sh_color(int c)` | 1, 1: the top left |
| `void sh_clear(void)` | 30..37, 90..97; 40..: behind; -1: as it was |

## controls

a game's touch controls: a floating stick and buttons.

```c
vy_guest_controls.h — a game's touch controls over the SDK's contacts
(vy_guest_gui.h): a floating stick and up to VY_GUI_CTL_BUTTONS round
buttons, each contact owning what it pressed until it lifts -- the rules of
the shell's game pad (sys/ui/docs/vy_ui_gamepad.md): a finger that lands
in the stick's zone is the stick's, its centre where it landed (dragged
along past full deflection), kept wherever it goes; a finger on a button
presses it, a slide from button to button hands the press over; the
stick's and a button's fingers act at once. Outputs: the stick as
-127..127 on each axis and as eight-way bits (VY_KEYBIT_LEFT/RIGHT/UP/DOWN's
values), the buttons held as a bit each, with this frame's press and lift
edges. The stick math is kernel/gui/core/gui_stick.h (the shell's pad's).

Include after vy_guest.h / vy_guest_gui.h. Per frame:
  vy_gui_contacts_tick(&cs, tick);         (and _touch for an app that opted in)
  vy_gui_controls_tick(&ctl, &cs);
Two contacts (the tick's) are enough for a stick and a button.
```

| | |
|---|---|
| `void vy_gui_controls_init(vy_gui_controls_t* c, int16_t x, int16_t y, int16_t r, int16_t full)` | The stick's zone and its full deflection (px; the shell uses 5 mm). |
| `void vy_gui_controls_button(vy_gui_controls_t* c, int i, int16_t x, int16_t y, int16_t r)` | Button i: a circle. |
| `void vy_gui_controls_place(vy_gui_controls_t* c, int16_t x, int16_t y, int16_t r)` | The zones moved (a resize): the fingers keep what they hold. |
| `void vy_gui_controls_tick(vy_gui_controls_t* c, const vy_gui_contacts_t* cs)` |  |

## draw

drawing by hand: shapes, text and pictures, only where something changed (docs/draw.md). In one file of the app only.

```c
vy_guest_draw.h -- immediate drawing for draw-IR guests (VY_GUI_GUEST_DRAW):
a ring of draw ops in guest memory, submitted to the host each frame.

  vyd_frame_begin(clip)   start a frame's ops (the clip in force);
  vyd_fill / vyd_vgrad / vyd_tri / vyd_circle / vyd_arc / vyd_line / vyd_text
                          primitives, culled against the clip (a culled op
                          costs nothing on the host);
  vyd_frame_end(index)    the FRAME_END op and the submit.
A full ring is submitted mid-frame; the next stream restates the clip.

The host repaints only what the ops cover (each op adds its own bounds to the
damage), so a frame that draws nothing costs nothing, and an app that redraws
just the parts that changed pays only for those. Draw a changed part over its
own background: the host does not erase anything for you.

Text uses the host's font (vyd_font_open; px sizes), with a 5x7 fallback
from fills when the host has none. Colours are 0xRRGGBB.

One translation unit per guest: the ring and the state are static here.
```

| | |
|---|---|
| `void vyd_clip(int x1, int y1, int x2, int y2)` | The clip (inclusive corners), clamped to the viewport. |
| `void vyd_clip_all(void)` |  |
| `int vyd_culled(int x0, int y0, int x1, int y1)` |  |
| `void vyd_frame_begin(void)` |  |
| `void vyd_frame_end(uint32_t index)` | The FRAME_END and the submit; a frame that drew nothing submits nothing. |
| `void vyd_fill_r(int x, int y, int w, int h, int radius, uint32_t rgb, uint8_t opa)` | A rectangle (radius > 0: rounded), clamped to the clip when square. |
| `void vyd_fill(int x, int y, int w, int h, uint32_t rgb, uint8_t opa)` |  |
| `void vyd_grad(int x, int y, int w, int h, uint32_t c0, uint32_t c1, uint8_t dir)` | A gradient, top to bottom (dir 2) or left to right (dir 1). |
| `void vyd_vgrad(int x, int y, int w, int h, uint32_t c0, uint32_t c1)` |  |
| `void vyd_tri(int x0, int y0, int x1, int y1, int x2, int y2, uint32_t rgb, uint8_t opa)` |  |
| `void vyd_quad(int x0, int y0, int x1, int y1, int x2, int y2, int x3, int y3, uint32_t rgb, uint8_t opa)` | A convex quad as two triangles (corners in order). |
| `void vyd_circle(int cx, int cy, int r, uint32_t rgb, uint8_t alpha)` |  |
| `void vyd_arc(int cx, int cy, int r, int th, int start_deg, int end_deg, uint32_t rgb, uint8_t opa)` | An arc of thickness th inside radius r, degrees clockwise from 3 o'clock. |
| `void vyd_blit(int x, int y, const void* px, int w, int h, int stride, uint8_t cf, int scale_q8)` | Pixels from guest memory (w x h, rows `stride` bytes apart, cf VY_DRAW_IMG_CF_*) with their top-left at (x, y): 1:1, or scaled by scale_q8 (256 = 1.0) about that corner. Clipped by the clip in force. |
| `void vyd_line(int x0, int y0, int x1, int y1, int width, uint32_t rgb, uint8_t opa)` |  |
| `void vyd_font_open(vyd_font_t* f, int px)` |  |
| `int vyd_strlen(const char* s)` |  |
| `void vyd_text_n(int x1, int y1, int x2, int y2, const vyd_font_t* f, const char* s, int n, uint32_t rgb, uint8_t align)` | n bytes of UTF-8 in the box (x1,y1)-(x2,y2): align 0 left, 1 centre, 2 right; vertically centred. Clipped to the box: text too long for it wraps, and a second line must not land outside what the caller erases. |
| `void vyd_text(int x1, int y1, int x2, int y2, const vyd_font_t* f, const char* s, uint32_t rgb, uint8_t align)` |  |
| `void vyd_text_scroll(int x1, int y1, int x2, int y2, const vyd_font_t* f, const char* s, uint32_t rgb, int scroll)` | One line, left aligned, never wrapped, shifted left by `scroll` px and clipped to the box: a marquee. (The host's no-wrap layout measures against an unbounded width, so only left alignment means anything here.) |
| `int vyd_sin16(uint16_t a)` | sine of a 16-bit angle (65536 = a turn), in Q14 |
| `float vyd_frac(float x)` |  |
| `float vyd_sinT(float t)` | sine and cosine of an angle in turns (1.0 = 360 degrees) |
| `float vyd_cosT(float t)` |  |
| `float vyd_clampf(float v, float lo, float hi)` |  |
| `float vyd_sat(float v)` |  |
| `float vyd_smooth(float v)` |  |
| `uint32_t vyd_hash(uint32_t x)` |  |
| `float vyd_h01(uint32_t x)` |  |
| `uint32_t vyd_mix(uint32_t a, uint32_t b, float t)` |  |
| `uint32_t vyd_scale(uint32_t c, float s)` |  |
| `int vyd_put_int(char* o, int n, int32_t v)` | ── number formatting ────────────────────────────────────────────────────── |
| `int vyd_put_fix(char* o, int n, float v, int dec)` | v with `dec` decimals (0..3), rounded |
| `int vyd_put_str(char* o, int n, const char* s)` |  |
| `int vyd_clamp(int v, int lo, int hi)` | ── the app's side of the shell ── |
| `void vyd_register(void)` | In guest_entry, once: the app draws by hand. vyd_w and vyd_h hold the size of its part of the display from here on. |
| `int vyd_event(ev_gui_frame_tick_t* t)` | In event_handler: 1 and *t filled when the event is the app's turn to draw (t->screen_w, t->screen_h: how large it is now; t->full_redraw: something was over it, all of it is to be drawn). *t is a copy: any call reuses the buffer. |

## file

files on the memory card: the app's own ("fs"), the whole card ("fs_read", "fs_card").

```c
vy_guest_file.h -- an app's own files on the memory card (the FS syscalls, os_syscall.h): a directory the system
keeps for the app, which no other app's calls reach.

  #define VY_APP_CAPS (VY_CAP_BASELINE | VY_CAP_FS)       // before vy_guest.h
  vy_file_open("b1661.txt", VY_FS_O_WRITE, 601234);        // begun: the outcome comes as an event
  ...in event_handler: ev_fs_t ev; if (vy_file_event(sc, &ev)) -- ev.op says which call, ev.result its outcome
       OPEN: ev.result is the handle (0 ..) or a VY_FS_E_*; reading: ev.size is the file's length
  vy_file_write(h, bytes, n);   -> event: ev.result = n      vy_file_read(h, off, buf, n);  -> event: bytes in buf
  vy_file_close(h);             -> event: VY_FS_OK: a file written is the card's from here
  vy_file_drop(h);              a file being written, not kept
  vy_file_remove("b1661.txt");  vy_file_list(1) / vy_file_list(0): a name and a size an event, result 0: no more
  vy_file_info();               -> event: ev.size KiB the app's files take, ev.count files, ev.aux KiB free on the card

Every call answers at once: VY_FS_OK means begun, and exactly one VY_EV_FS_DONE follows; anything else is the
refusal and nothing follows. Contract:
 - one call at a time: while one is in flight on the card another answers VY_FS_E_BUSY -- wait for its event (a
   call that needs nothing of the card is over when it returns; its event comes all the same, in its turn);
 - names: up to 8 of a-z 0-9 _ - and an extension of up to 3 ("b1661.txt"); a name is open once at a time;
 - a file opened for writing is new: bytes are added at its end, and it replaces one of the same name only when
   it is closed. Until then nothing of it is on the card: if the app closes, traps or the power goes, it is as if
   it was never begun, and the file it would have replaced is still there. Say its length at the open if it is
   known: room for all of it is found then, in one piece if there is one;
 - a READ or WRITE carries at most vy_file_max() bytes (4096; 0 on a system without the service). A WRITE's bytes
   are copied before the call returns; a READ's buffer is filled before its event -- keep it until then;
 - VY_FS_E_NOSPC: the card is full or the app has what it may have -- what was written so far can still be closed
   (kept) or dropped. VY_FS_E_IO: the card failed or was taken out; a file being written is lost;
 - VY_FS_E_NODEV: no card; VY_FS_E_NOSYS: a system without the service (offer no "save");
   VY_FS_E_PERM: the user declined storage; VY_FS_E_BUSY also while something else has the card to itself (a game
   playing from it): try later.

By path (where vy_file_feat() has VY_FS_FEAT_PATHS, after a vy_file_info()): long names, folders, and with
VY_CAP_FS_READ (the user is asked) the whole card:
  vy_file_stat(VY_FS_SCOPE_CARD, "/Music/01 Song.mp3")   -> event: ev.size bytes, ev.aux mtime, ev.count attr | flags << 8
  vy_file_readdir(VY_FS_SCOPE_CARD, "/Music", buf, sizeof buf, cursor)
       -> event: ev.result records in buf (walk them with vy_file_dirent_next), ev.aux the next cursor, ev.count 1 at the end
  vy_file_openp(VY_FS_SCOPE_CARD, "/Music/01 Song.mp3")  -> event: as vy_file_open's; then vy_file_read / vy_file_close
  vy_file_card()                                          -> event: ev.size MiB, ev.aux MiB free, ev.name the card's label
```

| | |
|---|---|
| `int32_t vy_file_open(const char* name, uint8_t flags, uint32_t size_hint)` | A file opened to read (VY_FS_O_READ), or begun (VY_FS_O_WRITE; size_hint: its length if known, else 0). |
| `int32_t vy_file_read(int32_t handle, uint32_t off, void* buf, uint32_t len)` | len bytes from the file's byte `off` into buf (the event: how many, fewer at the file's end). |
| `int32_t vy_file_write(int32_t handle, const void* buf, uint32_t len)` | len bytes added at the file's end. |
| `int32_t vy_file_close(int32_t handle)` | Let go; a file being written is made the card's (the event says whether it was). |
| `int32_t vy_file_drop(int32_t handle)` | A file being written, not kept. |
| `int32_t vy_file_sync(int32_t handle)` | ── long writes ── (where vy_file_feat() & VY_FS_FEAT_SYNC: a system before them traps on these) A file being written made the card's as far as it is, kept open for more: a recording survives a cut from here (the event: VY_FS_OK). Its close later is a last sync. |
| `int32_t vy_file_pwrite(int32_t handle, uint32_t off, const void* buf, uint32_t len)` | len bytes a file being written already has, changed from its byte `off` (a header filled in at the end; the event: len). |
| `int32_t vy_file_remove(const char* name)` |  |
| `int32_t vy_file_list(int first)` | The next file's name and size (first: from the first again). The event's result: 1 a file, 0 no more. |
| `int32_t vy_file_info(void)` | What the app's files take and the card's room (by event); also learns vy_file_max(). |
| `uint32_t vy_file_max(void)` | The bytes a read or a write carries at most: known after a vy_file_info() (0: none made, or no service). |
| `uint32_t vy_file_feat(void)` | What the system's file service has: VY_FS_FEAT_*, known after a vy_file_info() or a vy_file_feat_query() (0 before). |
| `uint32_t vy_file_feat_query(void)` | What the service has, asked at once (VY_FS_FEAT_*; also learns vy_file_max()): nothing begun, nothing made on the card. A system that predates the question begins an INFO -- its event comes, and makes the app's directory. |
| `int32_t vy_file_stat(uint8_t scope, const char* path)` | What a path is (the event: size, mtime, attr \| flags << 8). |
| `int32_t vy_file_readdir(uint8_t scope, const char* path, void* buf, uint32_t len, uint32_t cursor)` | A directory's entries from `cursor` (0: the first) into buf: records of vy_fs_dirent_t (the event: how many, ev.aux the cursor to go on from, ev.count 1 when there are no more). |
| `int32_t vy_file_openp(uint8_t scope, const char* path)` | A file opened to read by its path (the event: the handle, ev.size its length). |
| `int32_t vy_file_card(void)` | The card: its size, its room, its label. |
| `int32_t vy_file_mkdir(uint8_t scope, const char* path)` | A directory made. |
| `int32_t vy_file_unlink(uint8_t scope, const char* path)` | A file, or a directory with nothing in it, removed. |
| `int32_t vy_file_rename(uint8_t scope, const char* from, const char* to)` | Moved to `to` (the same directory: renamed). |
| `int32_t vy_file_create(uint8_t scope, const char* path, uint32_t size_hint)` | A file begun by its path (size_hint: its length if known): the event's handle takes vy_file_write, then vy_file_close makes it the card's (replacing one of its name). |
| `const vy_fs_dirent_t* vy_file_dirent_next(const void* buf, uint32_t bytes, uint32_t* off)` | The record at *off of a READDIR's `bytes` (the event's ev.size), *off moved to the next; 0 after the last. |
| `int32_t vy_file_send(uint8_t scope, const char* path)` | ── open with ── (where vy_file_feat() & VY_FS_FEAT_OPEN: a system before it traps on these) The file at `path` (VY_FS_SCOPE_CARD, or the app's VY_FS_SCOPE_DOCS) handed to the app that opens its kind, which the system launches or brings to the front (the event: VY_FS_OK; VY_FS_E_NOAPP: no app opens it). |
| `int32_t vy_file_arg(char* buf, uint32_t cap, uint32_t* size)` | The file handed to this app, once (at its start, and when it comes to the front): its card path into buf (cap bytes, NUL-terminated), *size its length. VY_FS_OK, or VY_FS_E_NOENT: none. At once, no event. Then vy_file_openp(VY_FS_SCOPE_GRANT, "/") reads it (the path not looked at). |
| `int vy_file_event(const os_syscall_t* sc, ev_fs_t* out)` | In event_handler: is the event in the syscall buffer a file call's outcome? Copies it out (the buffer is the one every syscall uses: read it before making one). |

## gui

the whole screen, several fingers at once, where a round glass lies.

```c
vy_guest_gui.h — guest-side helpers for shell-level GUI control.

VY_SC_GUI_VIEWPORT wrapper: ask the shell for a viewport-mode change
(fullscreen takeover vs the assigned content region). The shell grants
only to the foreground app; on grant a VY_EV_GUI_RESIZE arrives before
the next FRAME_TICK, and the reply already carries the new dimensions
so the guest can resize immediately.

Include after vy_guest.h (vy_syscall_buf / vy_syscall); the ABI header comes
with it.
```

| | |
|---|---|
| `int vy_gui_glass(uint8_t vp_flags, vy_gui_glass_t* g)` | Where the glass's circle lies in the app's viewport (its units): 1 and *g filled -- dia 0 when the glass is not round. Only of a shell that said VY_GUI_VPF_GLASS (vp_flags: the flags of the app's last viewport info): 0, and nothing is asked, of one that did not. Ask again at each VY_EV_GUI_RESIZE. |
| `int32_t vy_gui_set_fullscreen_ex(int on, int16_t* w_out, int16_t* h_out, vy_gui_vp_info_t* vp_out)` |  |
| `int32_t vy_gui_set_fullscreen(int on, int16_t* w_out, int16_t* h_out)` |  |
| `int vy_gui_tick_touches(const ev_gui_frame_tick_t* t, vy_gui_touch_pt_t out[2])` | ABI 4: the contacts a FRAME_TICK carries -- out[0] the pointer (the app's primary contact, with its id and flags: PRESS / RELEASE / CANCEL frames), out[1] the second when there is one. Returns how many of the app's contacts are down (0..5); beyond two they arrive as VY_EV_GUI_TOUCH, for a guest that registered with VY_GUI_REGF_WANT_MULTITOUCH. |
| `int vy_gui_touches(const ev_gui_touch_t* ev, vy_gui_touch_pt_t* out, int cap)` | ABI 4: the contacts of a VY_EV_GUI_TOUCH event -- every finger in the viewport, down or just lifted (flags), for a guest that registered with VY_GUI_REGF_WANT_MULTITOUCH; it arrives before FRAME_TICK on frames where they changed. Copies at most `cap` into out; returns how many it holds. |
| `int vy_gui_pinch(vy_gui_pinch_t* p, const vy_gui_touch_pt_t pt[2], int n, int32_t* scale_q8, int16_t* cx, int16_t* cy)` |  |
| `void vy_gui_contacts_touch(vy_gui_contacts_t* cs, const ev_gui_touch_t* ev)` | A VY_EV_GUI_TOUCH event (an app that opted in): every contact of the app's. |
| `void vy_gui_contacts_tick(vy_gui_contacts_t* cs, const ev_gui_frame_tick_t* t)` | The FRAME_TICK, after any TOUCH of the frame: its two contacts when no TOUCH came (an app that did not opt in). Ends the frame. |
| `int32_t vy_gui_atan2_d10(int32_t y, int32_t x)` | Integer atan2: the angle of (y, x) in tenths of a degree, -1800..1800, counter-clockwise positive in screen coordinates taken as given (y down: a finger moving down reads as a positive angle). 32-bit integers only (no int64 in a guest); within 0.3 degrees: for t in 0..1, atan(t) = 45 t - t (t - 1) (14.02 + 3.80 t) degrees. |
| `int vy_gui_gesture(vy_gui_gesture_t* g, const vy_gui_contacts_t* cs, uint32_t now_ms)` | Returns VY_GUI_G_* for this frame; on VY_GUI_G_BEGIN / _UPDATE the fields are live; VY_GUI_G_END closes a gesture (one finger lifted or was taken); a two-finger tap reports VY_GUI_G_TAP2 instead of an END. |
| `void vy_gui_two_tick(vy_gui_two_t* s, const ev_gui_frame_tick_t* t, vy_gui_two_out_t* o)` |  |
| `int32_t vy_gui_ime_open(int on)` | VY_SC_GUI_IME wrapper: summon (on=1) or dismiss (on=0) the system IME — call on text-field focus/blur. Granted only to the foreground app; the shrunken/restored content viewport arrives via VY_EV_GUI_RESIZE. Returns 0 on grant, negative when denied or no IME is available. |
| `int32_t vy_asset_read(uint32_t asset_id, uint32_t src_off, void* dst, uint32_t len)` | VY_SC_GUI_ASSET_READ wrapper: copy `len` bytes from this guest's OWN v7 blob asset (asset_id, from the generated VY_ASSET_* header) at byte offset src_off into guest linear memory at `dst`. This is the STREAMING primitive for data the guest's own CPU parses — level geometry, meshes, animation, collision — that is too large to keep in the ≤1 MiB linear memory: page in a slice, parse it, reuse the buffer. Render resources (textures/PCM) must NOT come through here — reference them by asset ID in the draw/synth op so the host samples them in place (zero-copy). Returns bytes copied (== len) or <0 on error. |

## http

a small HTTP and HTTPS client ("net").

```c
vy_guest_http.h — a small HTTP/1.1 client for guests, on the socket SDK
(vy_guest_net.h): http:// over a TCP socket, https:// over the kernel's TLS
(SNI sent, no certificate check). One request at a time per vy_http_t.

Event-driven, never blocking:
  vy_http_get / vy_http_post   start a request (a name lookup first);
  vy_http_event(h)             call from event_handler on EVERY event: it takes
                               the lookup's answer, then moves the request on
                               (connect, send, the status line and headers,
                               the body). Several requests at once: copy a
                               VY_EV_NET_RESOLVED payload out first and hand it
                               to each with vy_http_resolved, then vy_http_pump
                               each (a request's syscalls reuse the buffer the
                               event came in);
  vy_http_tick(h, now_ms)      call on each frame tick: times out a stalled
                               request (VY_HTTP_TIMEOUT_MS without progress).
A WebSocket (or other Upgrade): pass its headers, "Connection: Upgrade" among
them, in `extra`; a 101 answer goes to the BODY state, the stream after it
reaching on_body (or counted, as any body) until the server closes, and the
caller writes its own frames to h->sock.
Headers reach on_header (name lower-cased); body bytes reach on_body as they
arrive, chunked encoding decoded; Content-Length, the last chunk or the
server's close ends the body (state VY_HTTP_DONE). Redirects (301, 302, 303,
307, 308) are followed up to four times, http -> https included when a TLS
buffer was given.

A consumer that falls behind sets h->hold: the body waits in the socket
ring, the TCP window closes and the server waits (a stream player whose
buffer is full); clearing it resumes.

Two fast paths for bulk transfers (a speed test):
  - on_body NULL on a plain-TCP response without chunking: the bytes are
    counted (body_n) and dropped from the ring without being copied;
  - a POST with on_fill NULL: the body's up_len bytes are whatever the send
    ring holds (no byte is written; only the producer index advances).

Keep-alive (opt-in, h->keep_alive = 1): a response whose end is known
(Content-Length, chunked, or no body) from a server that did not say
"Connection: close" leaves the connection open in state DONE; the next
request on the same vy_http_t to the same host, port and scheme goes out on
it with no lookup, connect or TLS handshake (a map's tiles over HTTPS). A
server that had dropped the idle connection costs one fresh connect,
transparently (no lookup again). vy_http_close drops a kept connection.

Buffers are the caller's and must be static (BSS): the TCP rings (powers of
two, 256..32768 bytes) and, for https, one TLS buffer [ctxt_rx | ctxt_tx |
rx_aux] (vy_gn_tls_open_ex). Times come from the monotonic clock syscall.
```

| | |
|---|---|
| `uint32_t vy_http_now(void)` |  |
| `int vy_http_get(vy_http_t* h, const char* url, const char* extra)` | extra: header lines each ending "\r\n" (NULL: none). Returns 0 if refused at once. |
| `int vy_http_post(vy_http_t* h, const char* url, const char* extra, uint32_t up_len)` |  |
| `int vy_http_head(vy_http_t* h, const char* url, const char* extra)` | The headers only (DONE once they are in): a cheap request to a big file. |
| `void vy_http_close(vy_http_t* h)` | Drop the request (its socket closed, a kept connection too); the state goes IDLE. |
| `int vy_http_busy(const vy_http_t* h)` |  |
| `void vy_http_resolved(vy_http_t* h, const ev_net_resolved_t* ev)` | A lookup's answer (a copy of the VY_EV_NET_RESOLVED payload): connects the request it belongs to (its tag), ignored by the others. |
| `void vy_http_pump(vy_http_t* h)` | Socket readiness: move the request on. |
| `void vy_http_event(vy_http_t* h)` | Every event through here, for a guest with one request at a time. |
| `void vy_http_tick(vy_http_t* h, uint32_t now_ms)` | Each frame tick: progress that needs no event (a literal address, a send that waited for room), and the stall timeout. |

## kit

the widget kit: vyr with a look, light and dark, round glass, and the parts most apps are made of
(docs/kit.md). Before it: VK_NODES, VK_TEXTS, VK_ACCENT. In one file of the app only.

```c
vk_app.h -- what every Essentials app (guests/essentials/<app>) starts from: the vyr toolkit built into the app's
one translation unit, the app's pool and context, the suite's one look, and the handful of calls every vyr app
otherwise types again (registering with the shell, the glass's safe insets, measuring text, timers, the clock).

An app is one .c file. Before this header it says what it is and what it needs:

  #include "sys/syscall/os_syscall.h"            // VY_CAP_*
  #define VY_APP_NAME    "Calculator"            // the manifest (guests/include/vy_guest.h)
  #define VY_APP_PACKAGE "com.vy.calculator"
  #define VK_NODES  120                         // the pool: nodes ...
  #define VK_TEXTS  64                          // ... and nodes that carry text
  #define VK_ACCENT 0xFFFF9F0Au                 // the app's own colour (the look's one variable)
  #define VK_APP_LOOK calc_look                 // optional: the app's own styles, filled after the suite's
  #define VK_RES_H  "ess_calc.h"                // optional: a record kept right after the vyr context, which a
  #define VK_RES_T  calc_res_t                  // host test reads and writes (ess.res): its header and its type
  #include "vk_app.h"

and then:

  guest_entry():   vk_start(flags);  vk_root_panel(...) and the tree under it, in the ESS_ST_* styles;
                   vk_measure_on();
  event_handler(): switch (vk_event(&tick)) { case VK_EV_FRAME: ...; vk_input(&tick); ...  case VK_EV_RESIZE: ... }

The look follows the shell's theme, light or dark, where the shell says which (vk_env.dark; a change arrives as
VK_EV_RESIZE, the styles already refilled).

Sizes are in dp (a vyr app's unit: the shell scales them to the glass). vk_env says how large the app's part of
the glass is and how far in from each edge its content has to stay to be seen whole (round glass).
```

| | |
|---|---|
| `uint32_t vk_mix(uint32_t a, uint32_t b, int pct)` | b laid over a at pct percent, opaque. |
| `void vk_style(int i, uint32_t bg, uint32_t text, int16_t radius)` |  |
| `void vk_look(uint32_t accent, int dark)` |  |
| `void vk_start(uint8_t req_flags)` | The app's start: the toolkit, the look, and the app made known to the shell. req_flags: VY_GUI_REGF_* (an app that keeps its content inside vk_env's insets asks for VY_GUI_REGF_WANT_FULL_SHAPE and gets the whole of a round glass). |
| `void vk_measure_on(void)` | From here on a text set on a node is measured through the shell's font, so its box follows it. Called once the tree is built: the build's own texts are measured by the shell, at no call each. |
| `int16_t vk_text_w(const char* text, uint8_t size)` | A text's width in the shell's font, dp. |
| `int vk_event(ev_gui_frame_tick_t* tick)` |  |
| `bool vk_input(const ev_gui_frame_tick_t* t)` |  |
| `uint64_t vk_now_ms(void)` |  |
| `uint64_t vk_wall_ms(void)` | since the system started |
| `void vk_timer(uint32_t ms)` |  |
| `void vk_save_init(vk_put_fn put)` |  |
| `void vk_save(void)` |  |
| `vyr_layout_t vk_root_layout(void)` | The root's layout: a column the whole width of the glass, inside its top and bottom insets. |
| `int vk_tabs_inset(void)` | dp along the top and bottom edge of a round glass the shell's own swipes begin in |
| `vyr_layout_t vk_root_layout_tabs(void)` |  |
| `int16_t vk_rim_half(int y, int inset)` | Half the glass's width at row y of the app's part, `inset` dp in from its edge (0: the row is outside that). |
| `void vk_rim_span(int y0, int y1, int inset, int16_t* x, int16_t* w)` | What rows y0..y1 all show of the glass, `inset` in from its edge: from *x, *w wide (the narrower of the two rows'). |
| `int vk_rim_top(int want, int inset)` | Where a page's first row may stand on a round glass, above the square: the highest row (dp, the app's part) under the shell's band at which the glass is `want` dp wide, `inset` in from its edge -- the square's top at most, and on any other glass. A row of controls or a title stands there, its sides by vk_rim_span; what is under it has the height won. |
| `void vk_rim_point(int deg, int inset, int16_t* x, int16_t* y)` | The point `inset` dp in from the edge at `deg` degrees round from the top, clockwise (90: the right, 270: the left). |
| `void vk_recycler_rim(vyr_recycler_t* r, int margin)` |  |
| `void vk_scroll_rim(vyr_scroll_t* sv, int margin)` |  |
| `void vk_text_cut(vyr_handle_t label)` | A label's one line cut with an ellipsis where its box ends (on a round glass, where rows follow the glass). |
| `void vk_rim_text(vyr_handle_t label)` |  |
| `void vk_scroll_pad(vyr_scroll_t* sv, int margin, int gap)` | A list (a scroll view laid across the whole width): its rows `margin` dp in from the sides (at least the thumb's track, which lies in that margin on the screen's edge), `gap` between them. |
| `void vk_scroll_pad_end(vyr_scroll_t* sv, int margin, int gap, int end)` | ... for a list that ends its screen or sheet, laid to the bottom edge: `end` (plus the glass's bottom inset) is room under the last row, inside the list, so the rows scroll to the edge and the last one still stops clear of it. |
| `void vk_recycler_pad(vyr_recycler_t* r, int pad_main, int pad_cross)` | A recycler list's padding, with the kit's thumb (vyr_recycler_set_pad, then the bead on a round glass). |
| `void vk_button(vyr_button_t* b, vyr_handle_t parent, const char* text, uint16_t st, uint16_t st_pressed, uint16_t st_text, uint8_t font)` | A button in the look's colours: its ground idle and pressed, and its text's style and size. |
| `vyr_handle_t vk_root_panel(vyr_layout_t layout)` | The tree's root: the app's ground, the whole of its part of the glass. |
| `void vk_box(vyr_handle_t h, int16_t out[4])` | A node's box as the shell last laid it out (x, y, w, h in the app's dp), for a record a test reads. |

## loc

where the device is ("location").

```c
vy_guest_loc.h -- where the device is (os_syscall.h's LOC group): the system's latest fix, for an app with
VY_CAP_LOCATION (the user is asked).

  #define VY_APP_CAPS (VY_CAP_BASELINE | VY_CAP_LOCATION)   // before vy_guest.h
  sc_loc_t l;
  if (vy_loc_get(&l) == VY_LOC_OK) ... l.lat_e7, l.lon_e7 (degrees x 10^7), within l.acc_m metres, l.age_ms old

VY_LOC_E_NONE: no fix yet (ask again later: the network may not be up); VY_LOC_E_PERM: declined;
VY_LOC_E_NOSYS: a system without the service. The call is cheap: nothing leaves the device for it.
```

| | |
|---|---|
| `int32_t vy_loc_get(sc_loc_t* out)` |  |

## log

printf to the device's log (`vy logcat`).

```c
vy_guest_log.h — printf-style console logging for guests, via the
VY_SC_BASIC_LOG_WRITE syscall. Opt-in so shipping guests pay nothing:

  #define VY_GUEST_LOG 1            // BEFORE this include (0/absent = off)
  #include "guests/include/vy_guest_log.h"
  ...
  VY_LOG("spawned car lane=%d v*100=%d", lane, (int)(v * 100));

Notes:
 - include AFTER vy_guest.h + os_syscall.h (uses vy_syscall_buf/vy_syscall).
 - vendors deps/printf (float-free printf) into the single guest TU; adds
   a few KB of code — that's why it's compile-time gated.
 - vy_log() CLOBBERS the shared 32-byte syscall buffer: snapshot the tick
   before logging mid-frame (see the draw-IR submission-boundary notes).
 - the format buffer is static (the host reads it from guest memory by
   offset after the syscall returns — a stack buffer would be stale).
```

| | |
|---|---|
| `void vy_log(const char* fmt, ...)` |  |

## lvgl

LVGL 9.3, drawn by the system (docs/lvgl.md). Before it, where wanted: VY_LVGL_GUEST_HEAP_SIZE (LVGL's own memory).
In one file of the app only; the others include "lvgl.h".

## mic

the microphone ("mic").

```c
vy_guest_mic.h -- the microphone from an app (the MIC syscalls, os_syscall.h): no syscall in steady state.

  #define VY_APP_CAPS (VY_CAP_BASELINE | VY_CAP_MIC)   // before vy_guest.h: the shell asks the user first
  static uint8_t ring[8192];                         // static (BSS): the host writes it at each frame edge
  uint32_t rate = 0;
  int32_t r = vy_mic_open(16000, ring, sizeof ring, &rate);
  ...each frame: int16_t pcm[256]; uint32_t n = vy_mic_read(pcm, sizeof pcm);   // bytes of s16 mono at rate
  vy_mic_close();                                     // given back (also when the app closes)

Results: VY_MIC_OK; VY_MIC_E_PERM (the user declined the microphone: work without it), VY_MIC_E_NODEV (no
microphone on this device), VY_MIC_E_BUSY (in use: the shell's tester, or another app), VY_MIC_E_ARG (a bad rate
or ring). Contract:
 - the ring and the mailbox must be static: the host writes them from the main loop between the app's turns;
   never memory.grow in a capturing app;
 - mono s16 at the RETURNED rate (the hardware may divide it differently from the one asked);
 - the capture runs only while the app is in front with the display awake: in the background it pauses
   (vy_mic_state() PAUSED, nothing written) and resumes by itself; each gap steps vy_mic_gen();
 - read at least the frame's worth each frame: a full ring drops what the microphone hears next (vy_mic_overruns);
 - the permission revoked on the app's page: STOPPED, nothing more is written (vy_mic_open again to ask).
```

| | |
|---|---|
| `int32_t vy_mic_open_ex(uint32_t rate, void* ring, uint32_t ring_bytes, uint32_t* actual, uint8_t flags)` | Open the microphone at rate (8000..48000) into ring (static, a power of two of 256..65536 bytes); *actual (may be NULL): the frames a second it will hold; flags: VY_MIC_F_* (VY_MIC_F_AEC: echo cancellation where the system has it -- vy_mic_aec() says whether it runs). VY_MIC_OK or a VY_MIC_E_*. |
| `int32_t vy_mic_open(uint32_t rate, void* ring, uint32_t ring_bytes, uint32_t* actual)` |  |
| `uint32_t vy_mic_readable(void)` | Bytes waiting (whole s16 frames). |
| `uint32_t vy_mic_read(void* pcm, uint32_t bytes)` | Up to bytes of s16 mono into pcm; returns the bytes copied (even). |
| `uint32_t vy_mic_state(void)` |  |
| `uint32_t vy_mic_gen(void)` | VY_MIC_ST_*, 0 not open |
| `uint32_t vy_mic_overruns(void)` | steps at every gap |
| `uint16_t vy_mic_peak(void)` | frames dropped (ring full) |
| `uint16_t vy_mic_rms(void)` | the last frame's level |
| `uint32_t vy_mic_aec(void)` |  |
| `int32_t vy_mic_close(void)` | Give the microphone back. VY_MIC_OK (also when nothing was open). |

## music

a small step sequencer over the synthesizer ("audio").

```c
vy_guest_music.h — looping background music over the synth IR.

A tiny step-sequenced player. A song is a grid of steps (melody Hz +
optional bass Hz + duration); music_tick() — called once per frame —
enqueues upcoming steps onto the dedicated music voices a short lead ahead
of the synth clock, and loops at the end. The ring IS the timeline (see
vy_synth_ir.h), so cost is O(notes enqueued), not per-sample, on any
executor.

  #include "guests/include/vy_guest_music.h"
  void guest_entry(void){ ...register...; sfx_init(); music_play(&MUSIC_CALM); }
  ... once per frame:        music_tick();
  ... on game over / pause:  music_stop();   (music_play() to resume)

Latency contract: the player keeps a small lead (VY_MUSIC_LEAD_MS) of
future-stamped notes queued. Because the host drains the ring in timestamp
order, a "now" sfx_play() shares the ring and can apply up to that lead
late. That is inaudible for the calm games music suits — but DO NOT put
music in twitch games (shooters, fast racers) that need frame-tight sfx.

Voices VY_MUSIC_MEL_VOICE / VY_MUSIC_BASS_VOICE are reserved for music; the
sfx one-shot pool (0..3) and jingle voice (7) stay free for sfx_play().
```

| | |
|---|---|
| `void music_play(const vy_song_t* s)` | Start (or restart) a song from its first step. No-op if audio is off. |
| `void music_stop(void)` | Stop the bed. Releases the live notes; up to VY_MUSIC_LEAD_MS of already queued notes may still tail off (a gentle fade, not a hard cut). |
| `int music_playing(void)` |  |
| `void music_tick(void)` | Enqueue every step now within the lead window; loops at the song end. Call once per frame while music is active (cheap — usually 0..1 steps per call). |

## net

sockets: UDP and TCP, TLS, names looked up ("net").

```c
Guest-side socket SDK — zero-syscall steady state for data.

Ownership contract: the rx/tx datagram-slot rings and the vy_net_shm_t live
in the GUEST's own (static BSS) memory. The host resolves these offsets and
moves bytes between them and the wire; the guest never hands the host a copy.
Control ops (open/bind/connect/close) are syscalls; send/recv are pure ring
operations (no syscall). Readiness arrives as a VY_EV_NET_EVENT in the
guest's event_handler — the guest then drains its rx ring.

Rules (mirror the audio SDK):
 - Rings + shm MUST be static (BSS): never memory.grow after open.
 - Guest owns shm.tx_wr (producer) + shm.rx_rd (consumer); the host owns
   shm.tx_rd + shm.rx_wr (read them to size writes / find new data).
 - vy_gn_* control calls clobber the shared syscall buffer.

UDP uses datagram-slot rings; TCP uses byte rings (vy_gn_tcp_*).
```

| | |
|---|---|
| `int32_t vy_gn_udp_open(vy_gn_sock_t* s, uint8_t family, vy_net_dgram_slot_t* rx, uint32_t rx_slots, vy_net_dgram_slot_t* tx, uint32_t tx_slots)` | Open a UDP socket bound to the given rings (static arrays in guest memory). Returns the handle (>0) or <=0 on failure. |
| `int vy_gn_bind(vy_gn_sock_t* s, uint8_t family, const uint8_t addr[16], uint16_t port)` |  |
| `int vy_gn_sendto(vy_gn_sock_t* s, const void* data, uint16_t len, uint8_t family, const uint8_t addr[16], uint16_t port)` | Queue a datagram (zero-syscall): write the next tx slot + publish tx_wr. Returns bytes queued, or 0 if the ring is full. The host pump sends it. |
| `int vy_gn_udp_send(vy_gn_sock_t* s, const void* data, uint16_t len, uint8_t family, const uint8_t addr[16], uint16_t port)` | Plain UDP: send a datagram to addr/port (mirrors vy_gn_sendto, but via syscall — no tx ring). |
| `int vy_gn_recvfrom(vy_gn_sock_t* s, void* out, uint16_t max, uint8_t* family, uint8_t addr[16], uint16_t* port)` | Dequeue one received datagram (zero-syscall). Returns payload bytes copied, or 0 if none pending. Optional out-params receive the peer addr/port. |
| `int vy_gn_close(vy_gn_sock_t* s)` |  |
| `int32_t vy_gn_dtls_open_ex(vy_gn_sock_t* s, uint8_t family, uint8_t* buf, uint32_t size, uint16_t rx_rec, uint16_t tx_rec, const vy_gn_tls_cfg_t* cfg)` | ONE plaintext buffer of `size` bytes — the kernel carves the handshake scratch + the compact app rings from it (no separate slot rings, no dedicated scratch). rx_rec / tx_rec are the app record sizes and are INDEPENDENT: rx_rec>0 ⇒ a compact rx ring (recv via vy_gn_dtls_recv); rx_rec==0 ⇒ the guest can't receive in-band (kernel sink/poll only). tx_rec>0 ⇒ a compact tx ring (zero-copy vy_gn_dtls_send); tx_rec==0 ⇒ tx-less (vy_gn_dtls_send falls back to one syscall per datagram). `size` must be >= the carve floor (vy_net_dtls_carve returns 0 → open fails). Keys stay kernel-only. |
| `int32_t vy_gn_dtls_open(vy_gn_sock_t* s, uint8_t family, uint8_t* buf, uint32_t size, uint16_t rx_rec, uint16_t tx_rec)` | cfg-less convenience (no peer verification — dev default). |
| `int vy_gn_dtls_recv(vy_gn_sock_t* s, void* out, uint16_t max)` | Receive one decrypted app record from the compact rx ring (zero-syscall). Returns bytes copied, or 0 if none pending. |
| `int vy_gn_dtls_connect(vy_gn_sock_t* s, uint8_t family, const uint8_t addr[16], uint16_t port)` | Connect a DTLS socket to a peer (kicks off the handshake; CONNECTED via an event). |
| `int vy_gn_dtls_send(vy_gn_sock_t* s, const void* data, uint16_t len)` | DTLS: send plaintext to the connected peer. With a tx ring (tx_rec>0) this is zero-copy — write the next compact tx record (plaintext past the reserved framing) + publish tx_wr; the kernel seals in place + sends. Returns bytes queued, or 0 if the ring is full. tx-less (tx_rec==0) falls back to one NET.send syscall per datagram. |
| `int32_t vy_gn_tcp_open(vy_gn_tcp_sock_t* s, uint8_t family, uint8_t* rx, uint32_t rx_size, uint8_t* tx, uint32_t tx_size)` | Open a TCP socket bound to two byte rings (static guest arrays). rx_size/tx_size MUST be exact powers of two — a non-pow2 size fails the open (returns <=0) rather than being rounded. |
| `uint32_t vy_gn_tls_record_size(uint32_t body, int tls12)` | shm.tx_cfg: max record body |
| `int32_t vy_gn_tls_open_ex(vy_gn_tcp_sock_t* s, uint8_t family, uint8_t* buf, uint32_t ctxt_rx_cap, uint32_t ctxt_tx_cap, uint32_t rx_aux_cap, const vy_gn_tls_cfg_t* cfg)` | Open a transparent TLS 1.3 client over ONE guest buffer carved by the kernel into [ctxt_rx \| ctxt_tx \| rx_aux] (each pow2-floored): the inner-TCP CIPHERTEXT rings (wire) + a handshake-reassembly / rx-descriptor scratch. The guest reads plaintext IN PLACE from ctxt_rx (vy_gn_tcp_recv → descriptors) and writes plaintext IN PLACE into ctxt_tx (vy_gn_tcp_send → vy_gn_tls_write); keys + handshake + the wrapped TCP stay kernel-only. `rx_aux` must hold a TLS record AND the handshake reassembly (>= VY_TLS_HS_MAX+VY_TLS_LEAF_MAX, i.e. 16384 floored), and ctxt_tx must hold at least one max record. The buffer must be >= crx + ctx + rx_aux. cfg pins/verifies the peer + sends SNI (NULL = dev default). The CONNECTED event fires post-handshake. |
| `int32_t vy_gn_tls_open(vy_gn_tcp_sock_t* s, uint8_t family, uint8_t* buf, uint32_t ctxt_rx_cap, uint32_t ctxt_tx_cap, uint32_t rx_aux_cap)` | cfg-less convenience: no peer verification (dev default). |
| `uint32_t vy_gn_tls_write(vy_gn_tcp_sock_t* s, const void* data, uint32_t len)` | In-place coalescing TLS write — see the framing block above. Appends `len` plaintext bytes as TLS record bodies straight into ctxt_tx (filling the open record to the max body, then opening the next, up to the ring free space); the kernel seals every framed record at the loop edge. Returns plaintext bytes accepted (< len under ring backpressure; 0 if not yet CONNECTED). No syscall. The per-byte loop keeps it simple; bursts are bounded by the ring. |
| `int vy_gn_tcp_connect(vy_gn_tcp_sock_t* s, uint8_t family, const uint8_t addr[16], uint16_t port)` | Start a connect (control syscall). The result is just acceptance of the request; the actual CONNECTED / ERROR edge arrives as a VY_EV_NET_EVENT. |
| `uint32_t vy_gn_tcp_send(vy_gn_tcp_sock_t* s, const void* data, uint32_t len)` | Append bytes to the tx byte ring (zero-syscall); the host pump streams them. Returns bytes queued (may be < len if the ring is near full — the unsent tail is the caller's to retry). For a TLS socket this transparently routes to the in-place record write (vy_gn_tls_write) — same plaintext-in/ciphertext-on-wire contract. |
| `uint32_t vy_gn_tls_recv(vy_gn_tcp_sock_t* s, void* out, uint32_t max)` | TLS in-place recv: walk the plaintext-span descriptor ring, copying spans straight out of ctxt_rx (decrypted IN PLACE by the host — zero copy on the wire side). A span larger than `max` is drained across calls via desc_consumed. Advancing desc_rd lets the host free ctxt_rx + reopen the receive window. Spans may wrap the ctxt_rx ring (rx_mask handles it). |
| `uint32_t vy_gn_tcp_recv(vy_gn_tcp_sock_t* s, void* out, uint32_t max)` | Drain up to `max` received bytes (zero-syscall). For a transparent TLS socket the rx side is the plaintext-span descriptor ring (read in place from ctxt_rx); for plain TCP it's the rx byte ring. Advancing the consumer reopens the host's receive window. |
| `int vy_gn_tcp_close(vy_gn_tcp_sock_t* s)` |  |
| `int vy_gn_parse_ipv4(const char* s, uint32_t n, uint8_t out[4])` | ── name lookups ────────────────────────────────────────────────────────── vy_gn_resolve starts a lookup; the answer arrives in event_handler as (VY_SYSCALL_GROUP_NET, VY_EV_NET_RESOLVED) with an ev_net_resolved_t whose tag is the one given here. A dotted-quad literal is answered at once: returns 1 and fills `addr` (no event). Returns 0 when the lookup started, <0 refused. |
| `int vy_gn_resolve(const char* name, uint32_t len, uint8_t family, uint32_t tag, uint8_t addr[16])` |  |

## pix

pictures the system holds for the app, drawn at the display's own pixels.

```c
vy_guest_pix.h -- pictures the system holds for the app, drawn at the glass's own pixels (GUI.image's PIX ops and
draw-IR OP_BLIT_VIEW: os_syscall.h, VY_DRAW_VIEW). A photo viewer's whole path: a file on the card decoded into a
picture at the size it is wanted, drawn 1:1 or zoomed, without its pixels ever crossing into the app.

  int32_t fh = ...;                              // vy_file_openp(VY_FS_SCOPE_CARD, "/DCIM/IMG_0001.JPG") -> its event
  uint32_t pic = (uint32_t)vy_pix_decode(fh, 480, 320, VY_DRAW_IMG_CF_RGB565, 0);   // > 0: begun
  ...in event_handler: ev_gui_image_t ev; if (vy_pix_event(sc, &ev)) { ev.pix ready, ev.w x ev.h (or ev.result < 0) }
  vy_pix_batch_begin(&b);
  vy_pix_batch_node(&b, node_handle, VY_GUI_SLICEF_COVERS, w, h);       // a vyr node marked as painted by a slice
  vy_pix_batch_view(&b, 0, 0, w, h, pic, sx, sy, 65536, 0xFF000000u);    // 1:1 from (sx, sy), 16.16
  vy_pix_batch_submit(&b);

A node a slice paints is marked in the vyr context's sparse ext array: vy_pix_ext_init(ctx, ext, cap) once, then
vy_pix_ext_mark(ctx, node, covers) for each such node. The steps of a view are in surface pixels: 65536 is exactly
one picture pixel a glass pixel on any glass, whatever the app's dp scale -- vy_pix_scale_q8() tells the scale,
so a "fit" step is the picture's size over the node's size in glass pixels. A system without pictures answers
VY_GUI_IMAGE_E_ARG to every call (never traps): vy_pix_supported() asks once.
```

| | |
|---|---|
| `int32_t vy_pix_new(uint16_t w, uint16_t h, uint8_t cf)` | A blank picture w x h of cf (VY_DRAW_IMG_CF_RGB565 / _ARGB8888): its handle (> 0), or VY_GUI_IMAGE_E_*. |
| `int32_t vy_pix_decode_mem(const void* bytes, uint32_t n, uint8_t cf, uint32_t bg, uint32_t max_bytes, uint16_t* w, uint16_t* h)` | A picture file's bytes (PNG / JPEG) in the app's memory decoded, in the call, into a new picture of cf, `bg` (0xRRGGBB) under what is transparent: its handle (> 0), *w x *h its size -- or VY_GUI_IMAGE_E_* (_ARG: a system without the op). max_bytes (0: none): the most bytes of pixels it may hold -- a row wider fails (_SIZE), the rows past it are cut. None of its pixels are in the app's memory. |
| `int32_t vy_pix_free(uint32_t pix)` |  |
| `int32_t vy_pix_write(uint32_t pix, int16_t x, int16_t y, const void* src, uint16_t w, uint16_t h, uint32_t stride, uint8_t cf)` | w x h of the app's pixels (rows `stride` bytes apart, the picture's cf) into the picture at (x, y). |
| `int32_t vy_pix_decode(int32_t fs_handle, uint16_t min_w, uint16_t min_h, uint8_t cf, uint32_t bg)` | The file open on fs_handle decoded into a new picture, at the smallest reduction still at least min_w x min_h (0 0: its size): the picture's handle at once (> 0), VY_EV_GUI_IMAGE when it is ready; or VY_GUI_IMAGE_E_*. bg: under transparent pixels (RGB565). |
| `int32_t vy_pix_decode_fit(int32_t fs_handle, uint16_t box_w, uint16_t box_h, uint8_t cf, uint32_t bg)` | ... at the smallest reduction that still covers the picture fitted in box_w x box_h (as a viewer shows it whole: one side reaching the box is enough) -- a picture of another shape than the box is not decoded larger than it is shown. An older system takes it as vy_pix_decode (both sides at least the box). |
| `int32_t vy_pix_decode_into(int32_t fs_handle, uint32_t pix, int16_t x, int16_t y, uint16_t w, uint16_t h, uint8_t mode, uint32_t bg)` | The file decoded into a box (x, y, w x h) of the app's picture `pix` (a grid's thumbnails in one picture): mode VY_GUI_PIX_INTO_FILL (the box filled, the picture cropped to its shape) or VY_GUI_PIX_INTO_FIT (all of it inside, bg around). A ticket at once (> 0: it counts among the app's pictures until its event), VY_EV_GUI_IMAGE with it as `pix` when the box is painted; or VY_GUI_IMAGE_E_*. |
| `int32_t vy_pix_info(uint32_t pix, uint16_t* w, uint16_t* h)` | 0 ready (*w x *h), 1 being decoded, or the decode's VY_GUI_IMAGE_E_*. |
| `uint16_t vy_pix_scale_q8(void)` | The glass pixels one of the app's units covers, q8 (256: one): a node w units wide is about w * q8 / 256 glass pixels, so a picture that size shows 1:1 (step 65536). Answered with or without pictures (256 from an older shell without them). |
| `uint16_t vy_pix_ppi(void)` | The glass's pixels per inch (0: not known, or a system without pictures): with vy_pix_scale_q8, a length on the glass -- an app unit is q8 / 256 / ppi inches. |
| `int vy_pix_devpx(void)` | The shell shows a BLIT_IMG source at the glass's own pixels (draw-IR VY_DRAW_BLIT_FLAG_DEVICE_PX): an app in dp can draw an image at vy_pix_scale_q8()'s resolution and have it 1:1. 0 on a shell without it (the source is the app's units, scaled). |
| `int vy_pix_supported(void)` | The system holds pictures for apps. |
| `int vy_pix_event(const os_syscall_t* sc, ev_gui_image_t* out)` | In event_handler: is the event a picture's decode ending? Copied out (the buffer is every syscall's). |
| `void vy_pix_ext_init(vyr_ctx_t* ctx, vyr_node_ext_t* ext, uint32_t cap)` |  |
| `void vy_pix_flags_init(vyr_ctx_t* ctx, uint8_t* flags, uint32_t cap)` | The same with a BYTE a node in place of a 56-byte record (VYR_EXT_SPARSE_FLAGS): for a client that only marks the nodes its slices paint -- `flags`, one byte for each slot of its pool. A host built without VY_VYR_EXT_FLAGS draws none of its slices. |
| `void vy_pix_ext_mark(vyr_ctx_t* ctx, vyr_handle_t node, int covers)` |  |
| `void vy_pix_batch_begin(vy_pix_batch_t* b)` |  |
| `int vy_pix_batch_node(vy_pix_batch_t* b, vyr_handle_t node, uint8_t flags, int16_t w, int16_t h)` | A record for the node (its box w x h, dp): the ops added after it paint it. flags: VY_GUI_SLICEF_COVERS (it paints its whole box opaquely: nothing is drawn under it). 0; -1 when the batch is full (submit, then begin again); -2 for no node. |
| `int vy_pix_batch_view(vy_pix_batch_t* b, int16_t x, int16_t y, int16_t w, int16_t h, uint32_t pix, int32_t sx, int32_t sy, int32_t step, uint32_t bg)` | The picture in an area of the node (dp), from the 16.16 source point (sx, sy) at `step` source pixels a glass pixel (65536: 1:1); bg outside the picture (alpha 0: nothing there). |
| `int vy_pix_batch_view_ex(vy_pix_batch_t* b, int16_t x, int16_t y, int16_t w, int16_t h, uint32_t pix, int32_t sx, int32_t sy, int32_t step, uint32_t bg, uint8_t flags)` | ... with VY_DRAW_VIEW_FLAG_* flags: VY_DRAW_VIEW_FLAG_WRAP shows a picture kept as a torus (the source point taken modulo its size, bg never painted) by one view, its seams at any glass pixel. |
| `int vy_pix_batch_fill(vy_pix_batch_t* b, int16_t x, int16_t y, int16_t w, int16_t h, uint32_t argb)` | A solid area of the node (dp): a frame's ground around a picture. |
| `int vy_pix_batch_line(vy_pix_batch_t* b, int16_t x0, int16_t y0, int16_t x1, int16_t y1, int16_t w, uint32_t argb)` | A line from (x0, y0) to (x1, y1) of the node, w wide (dp), argb. |
| `int vy_pix_batch_arc(vy_pix_batch_t* b, int16_t cx, int16_t cy, int16_t r, int16_t w, int16_t start, int16_t end, uint32_t argb)` | A ring (or a part of one): outer radius r about (cx, cy), w wide, from start to end degrees (0 at 3 o'clock, clockwise; 0 360: all of it). |
| `int vy_pix_batch_circle(vy_pix_batch_t* b, int16_t cx, int16_t cy, int16_t r, uint32_t fill, uint16_t ring, uint32_t ring_argb)` | A disc of radius r about (cx, cy) in fill, its edge `ring` wide in ring_argb (0: none). (A ring alone: the arc -- the shell paints the ring's colour under the whole disc.) |
| `int vy_pix_batch_triangle(vy_pix_batch_t* b, int16_t x0, int16_t y0, int16_t x1, int16_t y1, int16_t x2, int16_t y2, uint32_t argb)` | A filled triangle. |
| `int32_t vy_pix_batch_submit(vy_pix_batch_t* b)` | The batch to the system: records accepted, or < 0. In a vyr app (vyr's headers before this one) each node a record names is marked to be painted again. |

## power

the battery, and keeping the display on ("power").

```c
vy_guest_power.h -- the battery's state and wake locks from an app (the PWR syscalls, os_syscall.h).

  #define VY_APP_CAPS (VY_CAP_BASELINE | VY_CAP_POWER)   // before vy_guest.h: ask for the permission
  ...
  sc_pwr_info_t b;
  if (vy_power_info(&b) == VY_PWR_OK && (b.flags & VY_PWR_INFO_F_BATTERY)) ... b.pct, b.mv, b.charge ...
  vy_power_wakelock(VY_PWR_LOCK_SCREEN, 1);              // a video, a map: the screen stays on while in front
  vy_power_wakelock(VY_PWR_LOCK_SCREEN, 0);              // given back (also when the app closes)

Results: VY_PWR_OK; VY_PWR_E_PERM (the user declined Power: work without it), VY_PWR_E_NODEV (a system without
the power service), VY_PWR_E_ARG (a bad lock kind). Without a battery INFO answers OK with VY_PWR_INFO_F_BATTERY
clear. A SCREEN lock counts only while the app is in front, and not at all while the battery is critical
(VY_PWR_INFO_F_CRITICAL). A SYSTEM lock is for background work: it holds off light sleep while the display is
off, in front or behind, and not while the battery is critical; it never keeps the display on, and an app needs
none to play audio or to run a transfer (the system holds its own lock for those). Apps get no power actions.
A CALL lock (VY_PWR_LOCK_CALL; also needs VY_CAP_MIC) is for a call ringing or under way: the app runs behind as in
front, its microphone keeps capturing behind and with the display asleep, the system stays awake enough for the
call, and taking it wakes the display and brings the app to the front. Take it when a call starts or rings, give
it back when the call ends; a system without it answers VY_PWR_E_ARG (keep the screen on with SCREEN instead).
```

| | |
|---|---|
| `int32_t vy_power_info(sc_pwr_info_t* out)` | The battery's state into *out; VY_PWR_OK or a VY_PWR_E_* (out's fields "not known" then). |
| `int32_t vy_power_wakelock(uint8_t kind, int on, uint8_t* held)` | Take (on 1) or give back (on 0) a lock of a kind (VY_PWR_LOCK_SCREEN / _SYSTEM); VY_PWR_OK or a VY_PWR_E_*. *held (may be NULL): the app's locks after the call, a bit (1 << kind) each. |

## rtc

calls over WebRTC ("net", "mic", "audio").

```c
vy_guest_rtc.h -- WebRTC calls from an app (the RTC syscalls, os_syscall.h): no syscall in steady state.

  #define VY_APP_CAPS (VY_CAP_BASELINE | VY_CAP_NET | VY_CAP_AUDIO | VY_CAP_MIC)   // before vy_guest.h
  static vy_rtc_shm_t shm;                                // all static (BSS): the host writes them between turns
  static uint8_t tx[16 * 256], rx[32 * 256];              // slot rings: 16 / 32 slots of 256 bytes
  static char desc[4096];                                 // the local description goes here
  static vy_rtc_t c;
  vy_rtc_open(&c, &shm, tx, 16, rx, 32, 256, desc, sizeof desc, VY_RTC_CODEC_PCMU | VY_RTC_CODEC_PCMA,
              "stun:stun.l.google.com:19302");
  vy_rtc_offer(&c);                 // ... VY_EV_RTC_DESC: send desc[0 .. shm.desc_len) to the peer ...
  vy_rtc_remote(&c, answer, n);     // the peer's answer (or: vy_rtc_remote(offer) then vy_rtc_answer)
  ... VY_EV_RTC_STATE CONNECTED: shm.codec / shm.send_pt / shm.clock say what was agreed ...
  vy_rtc_send(&c, ts, marker, frame, n);           // an encoded frame out (each 20 ms)
  while ((n = vy_rtc_recv(&c, &hdr, buf, sizeof buf)) >= 0) ...   // frames in (on VY_EV_RTC_MEDIA, or each frame)
  vy_rtc_close(&c);

The kernel keeps ICE, DTLS, the SRTP keys, the RTP header and RTCP; the codec, the jitter buffer and playout are the
app's. Signaling is the app's too (any channel); vy_rtc_sig_* seal and open its messages with a key derived from a
secret both ends share, kept in the kernel: a public relay then carries only ciphertext.
Results: VY_RTC_OK / a handle, or VY_RTC_E_* (NOSYS: a system built without calls -- run without them). The
vy_rtc_* calls that make syscalls clobber the shared syscall buffer: copy an event's payload out first.
```

| | |
|---|---|
| `int32_t vy_rtc_open_ex(vy_rtc_t* c, vy_rtc_shm_t* shm, void* tx, uint16_t tx_slots, void* rx, uint16_t rx_slots, uint16_t slot_bytes, char* desc, uint32_t desc_cap, uint8_t codecs, const char* ice, uint8_t flags)` | A connection on the app's rings (static; slot_bytes = 16 + the largest frame, a multiple of 4). ice: the servers, "stun:host[:port]" and/or "turn:user:pass@host[:port]" (',' between), or NULL; flags: VY_RTC_F_* (RELAY_ONLY needs a "turn:" server). The handle (> 0, also kept in c->h) or a VY_RTC_E_*. |
| `int32_t vy_rtc_open(vy_rtc_t* c, vy_rtc_shm_t* shm, void* tx, uint16_t tx_slots, void* rx, uint16_t rx_slots, uint16_t slot_bytes, char* desc, uint32_t desc_cap, uint8_t codecs, const char* ice)` |  |
| `int32_t vy_rtc_offer(vy_rtc_t* c)` | Gather candidates, then write our offer into desc (VY_EV_RTC_DESC). |
| `int32_t vy_rtc_answer(vy_rtc_t* c)` | After vy_rtc_remote took the peer's offer: gather, then write our answer into desc (VY_EV_RTC_DESC). |
| `int32_t vy_rtc_remote(vy_rtc_t* c, const char* sdp, uint32_t len)` | The peer's description (offer or answer). VY_RTC_E_REFUSED: nothing in it this side can take. |
| `int32_t vy_rtc_close(vy_rtc_t* c)` |  |
| `int vy_rtc_send(vy_rtc_t* c, uint32_t ts, int marker, const void* pay, uint32_t len)` | One encoded frame out, stamped ts (the codec's clock); marker: the first of a talk spurt. 0, or -1 (the ring is full: the host has not caught up -- the frame is dropped). No syscall. |
| `int vy_rtc_recv(vy_rtc_t* c, vy_rtc_slot_t* hdr, void* pay, uint32_t cap)` | The next received frame: its header into *hdr, its payload into pay (cap bytes); returns the payload's length, or -1 when the ring is empty. No syscall. |
| `int32_t vy_rtc_sig_key(const char* secret, uint32_t len, char topic[40])` | The signaling key from a secret both ends share (the kernel keeps it); topic: "vycall-" + 32 hex, NUL-ended (40). |
| `int32_t vy_rtc_sig_seal(const void* in, uint32_t len, void* out, uint32_t cap, uint32_t* out_len)` | in -> out = 12-byte nonce \| ciphertext \| 16-byte tag (len + 28 bytes). |
| `int32_t vy_rtc_sig_open(const void* in, uint32_t len, void* out, uint32_t cap, uint32_t* out_len)` | Sealed -> the message; VY_RTC_E_AUTH: not sealed with this key, or altered (nothing written). |

## sensor

acceleration, rotation, compass, temperature, light and what else the device has ("sensors").

```c
vy_guest_sensor.h -- the device's sensors from an app (the SNS syscalls, os_syscall.h), and tilt as a stick.

  #define VY_APP_CAPS (VY_CAP_BASELINE | VY_CAP_SENSORS)   // before vy_guest.h: ask for the permission
  ...
  vy_sensor_enable(VY_SNS_ACCEL, 60);                       // once; 0 hz turns it off
  vy_sns_sample_t s;
  if (vy_sensor_read(VY_SNS_ACCEL, &s) == VY_SNS_OK) ...    // each frame: s.v[] in mg, s.seq new or not

Units and axes (VY_SNS_TYPE_LIST): ACCEL mg, GYRO milli-degrees a second, MAG nT, TEMP milli-degrees C, HUMIDITY thousandths of a percent,
PRESSURE milli-pascals, GAS ohms, LIGHT milli-lux, PROXIMITY the chip's counts (more = nearer), in
the frame of the picture the app draws -- X right, Y up, Z out of the glass; flat, face up, ACCEL reads
z = +1000. Results: VY_SNS_OK; VY_SNS_E_NODEV (no such sensor: the app should work without it), _PERM (the
user declined Sensors), _PAUSED (the app is not in front), _WARMING (starting; try next frame), _STALE (the
last good values; the sensor stopped answering), _OFF (read before enable).

Tilt: vy_tilt_t turns the accelerometer into a stick -- the device's attitude when the game started (or when
vy_tilt_neutral is called) is the centre, tilting the right edge down pushes right, the top edge down
(away from you) pushes up. x, y in -127..127 with y down, as vy_guest_controls.h's stick. Integers only.
```

| | |
|---|---|
| `int32_t vy_sensor_info(uint8_t index, sc_sns_info_t* out)` | The index-th sensor (0, 1, ...) into *out; VY_SNS_OK, or VY_SNS_E_NODEV past the last. No permission needed. |
| `int vy_sensor_has(uint8_t type)` | Does the device have a sensor of this type? |
| `int32_t vy_sensor_enable(uint8_t type, uint16_t hz)` | A type on at hz (0 = off): the rate it will run at (> 0), 0 for off, or a VY_SNS_E_* (< 0). |
| `int32_t vy_sensor_read(uint8_t type, vy_sns_sample_t* out)` | The latest sample of a type into *out; returns its status (VY_SNS_OK or a VY_SNS_E_*). |
| `int32_t vy_sensor_enable_at(uint8_t index, uint16_t hz)` | The index-th sensor on at hz (0 = off): the rate it will run at (> 0), 0 for off, or a VY_SNS_E_* (< 0). |
| `int32_t vy_sensor_read_at(uint8_t index, vy_sns_sample_t* out)` | Its latest sample into *out; returns its status (VY_SNS_OK or a VY_SNS_E_*). |
| `int32_t vy_sensor_chip(uint8_t index, sc_sns_chip_t* out)` | The chip the index-th sensor is one of -- its whole name, its bus and address, what it measures, how it is doing -- into *out; VY_SNS_OK, or VY_SNS_E_NODEV (past the last sensor, or a system without the call). No permission needed. |
| `void vy_tilt_init(vy_tilt_t* t, int16_t full_d10, int16_t dead_d10)` | full_d10 / dead_d10: 0 for the defaults. The first sample is the centre. |
| `void vy_tilt_neutral(vy_tilt_t* t)` | The attitude at the next sample becomes the centre (a game's start, its return to the front). |
| `int vy_tilt_update(vy_tilt_t* t, const vy_sns_sample_t* s)` | Feed one ACCEL sample (a new one or not: an unchanged seq does nothing). 1 = the stick is live. |

## sfx

short sounds made by the system's synthesizer ("audio").

```c
vy_guest_sfx.h — drop-in 8-bit SFX palette over the synth IR (VSIR).

One include + sfx_init() in guest_entry, then sfx_play(&SFX_*) on game
events. Built on vy_guest_audio.h's SYNTH-mode timeline: each effect is a
one-shot VOICE_ON (sfxr-shaped envelope, auto note-off via dur_ms) fired at
the current synth clock, round-robined across voices so effects overlap.

    #include "guests/include/vy_guest_sfx.h"
    void guest_entry(void){ ...register GUI...; sfx_init(); }
    ... on a brick hit:  sfx_play(&SFX_HIT);
    ... on a clear:      sfx_win();

The ring is static BSS (the host fill path reads it directly from guest
linear memory — see vy_guest_audio.h; never memory.grow an audio guest). If
sfx_init() fails (no audio backend on this target), every call is a silent
no-op, so guests can wire SFX unconditionally.

Cost is O(events): a few ops enqueued per trigger, the host does the DSP —
affordable from any executor, AOT or interpreter.
```

| | |
|---|---|
| `int sfx_init(void)` | Register the SFX timeline. Call once in guest_entry. Idempotent; returns 1 when audio is live (0 = no backend → all SFX become silent no-ops). |
| `void sfx_play(const vy_synth_voice_params_t* p)` | Fire a one-shot effect NOW on the next round-robin voice (effects overlap). |
| `void sfx_jingle(const uint16_t* notes, uint8_t n, uint16_t step_ms, uint8_t wave, uint8_t vol)` | Fire a melodic line: `n` note frequencies (Hz), one every `step_ms`, on the dedicated jingle voice. Used by sfx_win()/sfx_gameover() below; call directly for custom jingles. |
| `void sfx_win(void)` | Stock jingles: a rising fanfare and a sad descent. |
| `void sfx_gameover(void)` |  |
| `void sfx_chime_up(void)` | Gentle rising chime — a soothing alternative to sfx_win() for calm games. |
| `void engine_start(uint16_t idle_hz)` | ── Engine drone (racing) ──────────────────────────────────────────────── A sustained, gated saw voice on VY_ENGINE_VOICE whose pitch + volume track the car. engine_start() once when the car comes alive, then engine_update() as speed changes: accel raises the pitch, braking lowers it. Pair a hard brake with sfx_play(&SFX_SKID). engine_stop() on crash/idle/over. Each update is ONE cheap VOICE_SET op — but gate it on a real change so you don't enqueue an identical set every frame. engine_start(70); // idle Hz uint16_t hz = 70 + (uint16_t)(speed01 * 230.0f); // 70..300 Hz engine_update(hz, (uint8_t)(40 + speed01 * 50)); // a touch louder fast |
| `void engine_update(uint16_t hz, uint8_t vol)` |  |
| `void engine_stop(void)` |  |

## speech

text read aloud by the system's voice ("audio").

```c
vy_guest_speech.h -- text read aloud by the system's voice, from an app (the SPEECH syscalls, os_syscall.h). The
host has the engine and the voice: the app hands text over and reads a mailbox.

  #define VY_APP_CAPS (VY_CAP_BASELINE | VY_CAP_AUDIO)   // before vy_guest.h
  if (vy_speech_open(256) == VY_SPEECH_OK) ...            // 256: the voice's own pace
  uint32_t taken;
  vy_speech_say(text, len, 1, 0, &taken);                 // a chunk, named 1; taken < len: hand the rest over next
  ...in event_handler: if (vy_speech_event(sc, &ev) && (ev.why & VY_SPEECH_WHY_ROOM)) -- hand the next chunk over
  ...any time: vy_speech_cur_id(), vy_speech_cur_off(), vy_speech_cur_len(): the sentence being said
  vy_speech_pause(); vy_speech_resume(0); vy_speech_stop(); vy_speech_set_speed(384); vy_speech_close();

Results: VY_SPEECH_OK; VY_SPEECH_E_NOSYS (a system without the voice: offer no "listen"); VY_SPEECH_E_PERM (the user
declined sound); VY_SPEECH_E_BUSY (another app is having something read, and this one is not in front);
VY_SPEECH_E_FULL (a chunk is being said and one waits: wait for ROOM); VY_SPEECH_E_STATE (not open, or the voice
was taken: VY_SPEECH_ST_LOST -- open again); VY_SPEECH_E_ARG; VY_SPEECH_E_NOMEM. Contract:
 - text is UTF-8, English; a chunk is at most vy_speech_text_max() bytes (2047). The host copies it before the
   call returns and says it a sentence at a time; cut chunks where sentences end (a paragraph each is natural). A
   longer text is cut by the host after its last whole sentence: `taken` says where;
 - two chunks at most are held: the one being said and one waiting, which begins with no gap. Hand the next over
   on VY_SPEECH_WHY_ROOM -- from the event, not from a frame tick: events come behind other apps and with the
   display asleep, frame ticks do not;
 - an id names a chunk (not 0): vy_speech_cur_id() is the one being said, vy_speech_done_id() the last one said
   to its end; vy_speech_cur_off() / _len() are the sentence's bytes within the chunk -- for a highlight;
 - the shell's own read aloud comes first: VY_SPEECH_ST_HELD meanwhile, then the sentence begins again
   (vy_speech_restarts() steps);
 - the mailbox must be static (it is, here): the host writes it between the app's turns; never memory.grow.
```

| | |
|---|---|
| `int32_t vy_speech_open(uint16_t speed_q8)` | Take the voice at a pace (256 the voice's own, VY_SPEECH_SPEED_MIN .. _MAX; 0: its own). VY_SPEECH_OK or a VY_SPEECH_E_*. Opened again by the holder: from nothing. |
| `int32_t vy_speech_say(const char* text, uint32_t len, uint32_t id, uint8_t flags, uint32_t* taken)` | Hand a chunk over: len bytes of text, named id (not 0); flags: VY_SPEECH_SAY_F_FLUSH in place of everything handed over before. *taken (may be NULL): the bytes the host took. VY_SPEECH_OK or a VY_SPEECH_E_*. |
| `int32_t vy_speech_pause(void)` | Nothing more is said (what is queued, ~40 ms, plays out). |
| `int32_t vy_speech_resume(int from_sentence_start)` | On from where it stopped; from_sentence_start: the sentence again. |
| `int32_t vy_speech_stop(void)` | Everything handed over is dropped; quiet at once. |
| `int32_t vy_speech_set_speed(uint16_t speed_q8)` | The pace, from the next sentence. |
| `int32_t vy_speech_close(void)` | Give the voice back (also when the app closes). |
| `int vy_speech_event(const os_syscall_t* sc, ev_speech_t* out)` | In event_handler: is the event in the syscall buffer the voice's? Copies it out (the buffer is the one every syscall uses: read it before making one). |
| `uint32_t vy_speech_text_max(void)` |  |
| `int vy_speech_trained(void)` | a chunk's bytes at most; 0 not open |
| `uint32_t vy_speech_state(void)` | the trained voice speaks |
| `uint32_t vy_speech_seq(void)` | VY_SPEECH_ST_*, 0 not open |
| `uint32_t vy_speech_cur_id(void)` | steps at every change |
| `uint32_t vy_speech_cur_off(void)` | the chunk being said |
| `uint32_t vy_speech_cur_len(void)` | the sentence: bytes in the chunk |
| `uint32_t vy_speech_cur_ms(void)` |  |
| `uint32_t vy_speech_done_id(void)` | ms of the sentence rendered |
| `uint32_t vy_speech_queued(void)` | the last chunk said to its end |
| `uint32_t vy_speech_restarts(void)` | chunks the host holds: 0..2 |
| `int32_t vy_speech_error(void)` | sentences begun again |

## store

a few values kept between runs, up to 2040 bytes each ("fs").

```c
vy_guest_store.h — the app's own small key-value storage (VY_SC_BASIC_STORE_*).

  int n = vy_store_get("subs", buf, sizeof buf);   // the value's length, or < 0
  vy_store_put("subs", buf, len);                   // 0 ok; len 0 deletes

Kept by the shell under the app's identity (no app sees another's), on flash
where the device has it, else for the session. Keys: 1..15 printable ASCII
bytes, no spaces. A value: 1..2040 bytes. Each app may keep 16 keys and 8 KB,
and write about two values a second sustained (bursts of 32): batch what
changes often (a set of read marks) into one value written now and then.
Errors (os_syscall.h): VY_STORE_E_NONE (no such key), _PERM (the app did
not declare VY_CAP_FS, or the user said no), _INVAL, _FULL, _BUSY (later),
_NOSTORE (this host keeps none). The app declares VY_CAP_FS in VY_APP_CAPS.
```

| | |
|---|---|
| `int32_t vy_store_get(const char* key, void* buf, uint32_t cap)` | The value's whole length (at most cap bytes copied), or VY_STORE_E_*. |
| `int32_t vy_store_put(const char* key, const void* buf, uint32_t len)` | 0, or VY_STORE_E_*. len 0 deletes the key. |
| `int32_t vy_store_del(const char* key)` |  |

## sysinfo

what the system says of itself.

```c
vy_guest_sysinfo.h -- what the system says of itself, for an app that shows it (VY_SC_BASIC_SYS_LINE, os_syscall.h):
the lines of Settings > About, one at a time.

  char line[64];
  if (vy_sys_line(VY_SYS_SEC_DEVICE, 0, line, sizeof line) > 0) ...   // "Waveshare ESP32-S3-Touch-LCD-3.5"

VY_SYS_SEC_DEVICE: 0 the board, 1 the chip, 2 its memory. VY_SYS_SEC_SYSTEM: 0 the build. VY_SYS_SEC_NET (the app
declares VY_CAP_NET): 0 the link ("Connected to <name>", "Wi-Fi is off", "No Wi-Fi on this device"), 1 its
strength. The answer is the line's length -- 0: this device does not know it --, or VY_SYS_E_ARG past a section's
last line, VY_SYS_E_PERM, VY_SYS_E_NOSYS (a system without the call: show nothing).
```

| | |
|---|---|
| `int32_t vy_sys_line(uint8_t section, uint8_t index, char* out, uint16_t cap)` |  |

## time

the wall clock, the user's zone, 12 or 24 hours, alarms ("alarm").

```c
vy_guest_time.h -- the time for an app that shows it: the wall clock, the user's zone, 12 or 24 hours, and alarms
(BASIC.time_wall asked for more, and BASIC.alarm; sys/syscall/os_syscall.h).

  vy_time_t t;
  vy_time_get(&t);                 // every system answers: t.utc_ms; t.known says whether the rest is told
  if (t.set) ... t.utc_ms + (int64_t)t.tz_min * 60000 is the local time ...   // else the clock is not set yet
  t.h24                            // the user reads 24 hours
  t.gen                            // moves when the clock is set or corrected: compare to notice a jump

  #define VY_APP_CAPS (VY_CAP_BASELINE | VY_CAP_ALARM)        // before vy_guest.h
  if (t.alarms) vy_alarm_set(7, utc_ms, VY_ALARM_F_SHOW);     // 0, or VY_ALARM_E_*
  vy_alarm_cancel(7);  vy_alarm_clear();  vy_alarm_get(7, &utc_ms, &flags);
  ...in event_handler: ev_alarm_t ev; if (vy_alarm_event(sc, &ev)) -- alarm ev.id's time came (ev.flags has
       VY_ALARM_F_LATE when it comes more than a minute after it: the system was off, or the app could not be
       shown). The alarm is gone; one that repeats is set again.

Alarms are kept by the system through the app being closed and through a restart; with VY_ALARM_F_SHOW the
display is woken and the app opened and put in front first. The alarm calls exist only where vy_time_get says
t.alarms: on a system without them the call is unknown and stops the app, so they answer VY_ALARM_E_NOSYS here
without making it until a vy_time_get has said yes.
```

| | |
|---|---|
| `void vy_time_get(vy_time_t* t)` |  |
| `int32_t vy_alarm_set(uint16_t id, uint64_t at_ms, uint8_t flags)` | Alarm `id` at `at_ms` (UTC), replacing the one of the same id. flags: 0 or VY_ALARM_F_SHOW. |
| `int32_t vy_alarm_cancel(uint16_t id)` |  |
| `int32_t vy_alarm_clear(void)` | Every alarm of the app; how many there were. |
| `int32_t vy_alarm_get(uint16_t id, uint64_t* at_ms, uint8_t* flags)` |  |
| `int vy_alarm_event(const os_syscall_t* sc, ev_alarm_t* out)` | In event_handler: is the event in the syscall buffer an alarm's? Copies it out (read it before any call). |

## vyr

the vyr toolkit by itself: a tree of nodes the system lays out and draws (docs/vyr.md). It is compiled into the
file that includes this: one file of the app only.

```c
── Freestanding libc stubs ────────────────────────────────────────
```

| | |
|---|---|
| `int memcmp(const void* a, const void* b, unsigned long n)` | static inline so the header carries no external definitions: it can be unity-included by one guest TU (vy_os) OR compiled into several separate objects of the SDK static lib without multiple-definition clashes. Unused ones are DCE-dropped per TU. |
| `char* strcpy(char* dest, const char* src)` |  |
| `char* strchr(const char* s, int c)` |  |
| `int strcmp(const char* s1, const char* s2)` |  |
| `unsigned long strlen(const char* s)` |  |
| `int isfinite(double x)` |  |
| `float fminf(float a, float b)` |  |

