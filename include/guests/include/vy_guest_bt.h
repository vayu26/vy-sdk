/* vy_guest_bt.h -- Bluetooth from an app (the BT syscalls, sys/syscall/os_syscall_bt.h): a remote control or keyboard
 * of another screen, the client of an LE device, an LE device itself, a serial link.
 *
 *   #define VY_APP_CAPS (VY_CAP_BASELINE | VY_CAP_BT)      // before vy_guest.h: ask for the permission
 *   ...
 *   sc_bt_info_t in;
 *   if (vy_gbt_info(&in) != VY_BTA_OK) ...                 // no Bluetooth here: say so, work without it
 *   if (in.state == VY_BTA_ST_OFF) vy_gbt_enable();        // the user is asked; a STATE event answers
 *
 *   int32_t h = vy_gbt_hid_open(VY_BTA_HID_KEYBOARD | VY_BTA_HID_CONSUMER);
 *   vy_gbt_hid_pair(h, 120);                               // "find me": then LINK, state UP
 *   vy_gbt_hid_key(h, 0, 0x28); vy_gbt_hid_key(h, 0, 0);   // Enter down, everything up
 *
 * Events arrive in event_handler with group VY_SYSCALL_GROUP_BT and op VY_EV_BT_*: vy_gbt_ev(ev, VY_EV_BT_LINK) gives
 * the structure or NULL. Every call returns VY_BTA_OK (or a handle, a count) or a VY_BTA_E_*; none waits. The calls
 * clobber the shared syscall buffer, as every syscall does -- the event lies there too: a peer out of it may be handed
 * to a call (vy_gbt_gatt_open(&picked->peer, 0)), but take what is still needed after the call out of it first.
 *
 * What an app has to follow:
 *   - DATA comes once: read (vy_gbt_recv) until VY_BTA_E_AGAIN, then the next one is told.
 *   - LINK, state UP, may come again for the same link: value_max grew, or the device changed its services. It is no
 *     second device, and what a FIND brought is void: find again after every UP. In between every op answers
 *     VY_BTA_E_BUSY.
 *   - Bluetooth goes off (STATE): what is not read yet goes with it, soon. The handle of a GATT client, a server or a
 *     serial link answers VY_BTA_E_STATE from then on; close it, and open a new one once a STATE event says on. A HID
 *     handle is good again by itself.
 *   - A handle whose device is gone (LINK, state DOWN) stays until it is closed, but for the server's, a listening
 *     serial port's and the HID role's, which wait for the next one.
 *
 * Names: vy_gbt_* here, VY_BTA_* and sc_bt_* / ev_bt_* in the ABI.
 */
#ifndef VY_GUEST_BT_H
#define VY_GUEST_BT_H

#include "sys/syscall/os_syscall.h"   /* first: VY_APP_CAPS is spelled with its names */
#include "guests/include/vy_guest.h"

static inline void* vy_gbt__sc(uint16_t op) {
  os_syscall_t* sc = (os_syscall_t*)vy_syscall_buf();
  __builtin_memset(sc, 0, sizeof *sc);
  sc->hdr.group_id = VY_SYSCALL_GROUP_BT;
  sc->hdr.oper_id = op;
  return sc->arg_buff;
}
static inline uint32_t vy_gbt__off(const void* p) { return (uint32_t)(uintptr_t)p; }

/* The structure of a BT event of this kind, or NULL (another group's or op's). */
static inline const void* vy_gbt_ev(const os_syscall_t* ev, uint16_t op) {
  return ev->hdr.group_id == VY_SYSCALL_GROUP_BT && ev->hdr.oper_id == op ? (const void*)ev->arg_buff : (const void*)0;
}
static inline int vy_gbt_same(const vy_bta_peer_t* a, const vy_bta_peer_t* b) {
  return a->type == b->type && __builtin_memcmp(a->addr, b->addr, 6) == 0;
}

/* ── the adapter, devices ──────────────────────────────────────────────── */

static inline int32_t vy_gbt_info(sc_bt_info_t* out) {
  sc_bt_info_t* r = (sc_bt_info_t*)vy_gbt__sc(VY_SC_BT_INFO);
  r->result = VY_BTA_E_NODEV;
  vy_syscall();
  if (out) __builtin_memcpy(out, r, sizeof *out);
  return r->result;
}
/* Asks the user to turn Bluetooth on. VY_BTA_OK: a STATE event with `asked` set answers, with VY_BTA_OK, _DENIED or
 * _FAIL. At once: VY_BTA_E_DENIED (the user said no since the app came in front), _FAIL (it is switched on and does
 * not work here now: not worth another try by itself), _PAUSED (behind). */
static inline int32_t vy_gbt_enable(void) {
  sc_bt_enable_t* r = (sc_bt_enable_t*)vy_gbt__sc(VY_SC_BT_ENABLE);
  r->result = VY_BTA_E_NODEV;
  vy_syscall();
  return r->result;
}
/* Look for LE devices for ms (0: a minute); uuid16 0 and uuid128 NULL: every one. */
static inline int32_t vy_gbt_scan(uint16_t ms, uint16_t uuid16, const uint8_t* uuid128) {
  sc_bt_scan_t* r = (sc_bt_scan_t*)vy_gbt__sc(VY_SC_BT_SCAN);
  r->on = 1; r->ms = ms; r->uuid16 = uuid16; r->uuid128_off = vy_gbt__off(uuid128);
  r->result = VY_BTA_E_NODEV;
  vy_syscall();
  return r->result;
}
static inline int32_t vy_gbt_scan_stop(void) {
  sc_bt_scan_t* r = (sc_bt_scan_t*)vy_gbt__sc(VY_SC_BT_SCAN);
  r->result = VY_BTA_E_NODEV;
  vy_syscall();
  return r->result;
}
/* The index-th device of a list (VY_BTA_LIST_*); data (cap bytes, or NULL) gets what it advertised. */
static inline int32_t vy_gbt_device(uint8_t list, uint8_t index, sc_bt_device_t* out, uint8_t* data, uint8_t cap) {
  sc_bt_device_t* r = (sc_bt_device_t*)vy_gbt__sc(VY_SC_BT_DEVICE);
  r->list = list; r->index = index; r->data_off = vy_gbt__off(data); r->data_cap = data ? cap : 0;
  r->result = VY_BTA_E_NODEV;
  vy_syscall();
  if (out) __builtin_memcpy(out, r, sizeof *out);
  return r->result;
}
/* The shell's list: the user picks a device; a PICKED event answers. */
static inline int32_t vy_gbt_pick(uint8_t what, uint16_t uuid16, const uint8_t* uuid128) {
  sc_bt_pick_t* r = (sc_bt_pick_t*)vy_gbt__sc(VY_SC_BT_PICK);
  r->what = what; r->uuid16 = uuid16; r->uuid128_off = vy_gbt__off(uuid128);
  r->result = VY_BTA_E_NODEV;
  vy_syscall();
  return r->result;
}
static inline int32_t vy_gbt_forget(const vy_bta_peer_t* peer) {
  const vy_bta_peer_t p = *peer;   /* (before the buffer it may lie in is cleared) */
  sc_bt_forget_t* r = (sc_bt_forget_t*)vy_gbt__sc(VY_SC_BT_FORGET);
  r->peer = p;
  r->result = VY_BTA_E_NODEV;
  vy_syscall();
  return r->result;
}
static inline int32_t vy_gbt_close(int32_t h) {
  sc_bt_close_t* r = (sc_bt_close_t*)vy_gbt__sc(VY_SC_BT_CLOSE);
  r->handle = h;
  r->result = VY_BTA_E_NODEV;
  vy_syscall();
  return r->result;
}
/* The next record into buf (a serial link: the bytes that wait, as many as fit): its length (0 is a length too), or a
 * VY_BTA_E_* (_AGAIN: nothing waits). info: may be NULL. */
static inline int32_t vy_gbt_recv(int32_t h, void* buf, uint16_t cap, sc_bt_recv_t* info) {
  sc_bt_recv_t* r = (sc_bt_recv_t*)vy_gbt__sc(VY_SC_BT_RECV);
  r->handle = h; r->buf_off = vy_gbt__off(buf); r->cap = cap;
  r->result = VY_BTA_E_NODEV;
  vy_syscall();
  if (info) __builtin_memcpy(info, r, sizeof *info);
  return r->result < 0 ? r->result : (int32_t)r->len;
}

/* ── HID: a remote, a keyboard, a mouse, a pad ─────────────────────────── */

static inline int32_t vy_gbt_hid_open(uint32_t parts) {
  sc_bt_hid_open_t* r = (sc_bt_hid_open_t*)vy_gbt__sc(VY_SC_BT_HID_OPEN);
  r->parts = parts;
  r->result = VY_BTA_E_NODEV;
  vy_syscall();
  return r->result;
}
/* New hosts may find it for secs; 0: no longer. */
static inline int32_t vy_gbt_hid_pair(int32_t h, uint16_t secs) {
  sc_bt_hid_pair_t* r = (sc_bt_hid_pair_t*)vy_gbt__sc(VY_SC_BT_HID_PAIR);
  r->handle = h; r->on = secs != 0; r->secs = secs;
  r->result = VY_BTA_E_NODEV;
  vy_syscall();
  return r->result;
}
static inline int32_t vy_gbt_hid_link(int32_t h, const vy_bta_peer_t* host, int up) {
  const vy_bta_peer_t p = *host;
  sc_bt_hid_link_t* r = (sc_bt_hid_link_t*)vy_gbt__sc(VY_SC_BT_HID_LINK);
  r->handle = h; r->peer = p; r->up = up != 0;
  r->result = VY_BTA_E_NODEV;
  vy_syscall();
  return r->result;
}
/* One report of a part: rep is that part's structure (vy_bta_keys_t, ...), len its size. */
static inline int32_t vy_gbt_hid_send(int32_t h, uint8_t part, const void* rep, uint32_t len) {
  sc_bt_hid_send_t* r = (sc_bt_hid_send_t*)vy_gbt__sc(VY_SC_BT_HID_SEND);
  if (len > sizeof r->u) return VY_BTA_E_ARG;
  r->handle = h; r->part = part;
  __builtin_memcpy(&r->u, rep, len);
  r->result = VY_BTA_E_NODEV;
  vy_syscall();
  return r->result;
}
/* One key with its modifiers down and nothing else; usage 0 and mods 0: all up. */
static inline int32_t vy_gbt_hid_key(int32_t h, uint8_t mods, uint8_t usage) {
  vy_bta_keys_t k = { mods, { usage, 0, 0, 0, 0, 0 }, 0 };
  return vy_gbt_hid_send(h, VY_BTA_HID_KEYBOARD, &k, sizeof k);
}
static inline int32_t vy_gbt_hid_consumer(int32_t h, uint16_t usage) {
  vy_bta_consumer_t c = { { usage, 0 } };
  return vy_gbt_hid_send(h, VY_BTA_HID_CONSUMER, &c, sizeof c);
}
static inline int32_t vy_gbt_hid_mouse(int32_t h, uint8_t buttons, int16_t dx, int16_t dy, int8_t wheel, int8_t pan) {
  vy_bta_mouse_t m = { buttons, wheel, pan, 0, dx, dy };
  return vy_gbt_hid_send(h, VY_BTA_HID_MOUSE, &m, sizeof m);
}

/* ── GATT: the client of an LE device ──────────────────────────────────── */

static inline int32_t vy_gbt_gatt_open(const vy_bta_peer_t* peer, int secure) {
  const vy_bta_peer_t p = *peer;
  sc_bt_gatt_open_t* r = (sc_bt_gatt_open_t*)vy_gbt__sc(VY_SC_BT_GATT_OPEN);
  r->peer = p; r->secure = secure != 0;
  r->result = VY_BTA_E_NODEV;
  vy_syscall();
  return r->result;
}
/* VY_BTA_FIND_*, between two handles (0, 0: all), one UUID or any (0, NULL); DONE, then vy_gbt_gatt_found. */
static inline int32_t vy_gbt_gatt_find(int32_t h, uint8_t what, uint16_t start, uint16_t end, uint16_t uuid16,
                                       const uint8_t* uuid128) {
  sc_bt_gatt_find_t* r = (sc_bt_gatt_find_t*)vy_gbt__sc(VY_SC_BT_GATT_FIND);
  r->handle = h; r->what = what; r->start = start; r->end = end; r->uuid16 = uuid16;
  r->uuid128_off = vy_gbt__off(uuid128);
  r->result = VY_BTA_E_NODEV;
  vy_syscall();
  return r->result;
}
static inline int32_t vy_gbt_gatt_read(int32_t h, uint16_t attr) {
  sc_bt_gatt_read_t* r = (sc_bt_gatt_read_t*)vy_gbt__sc(VY_SC_BT_GATT_READ);
  r->handle = h; r->attr = attr;
  r->result = VY_BTA_E_NODEV;
  vy_syscall();
  return r->result;
}
/* cmd: without a response (no DONE). */
static inline int32_t vy_gbt_gatt_write(int32_t h, uint16_t attr, const void* data, uint16_t len, int cmd) {
  sc_bt_gatt_write_t* r = (sc_bt_gatt_write_t*)vy_gbt__sc(VY_SC_BT_GATT_WRITE);
  r->handle = h; r->attr = attr; r->len = len; r->data_off = vy_gbt__off(data); r->cmd = cmd != 0;
  r->result = VY_BTA_E_NODEV;
  vy_syscall();
  return r->result;
}
static inline int32_t vy_gbt_gatt_sub(int32_t h, uint16_t value, uint16_t cccd, uint8_t bits) {
  sc_bt_gatt_sub_t* r = (sc_bt_gatt_sub_t*)vy_gbt__sc(VY_SC_BT_GATT_SUB);
  r->handle = h; r->value = value; r->cccd = cccd; r->bits = bits;
  r->result = VY_BTA_E_NODEV;
  vy_syscall();
  return r->result;
}
/* Bytes of the last answer from offset on: how many were copied, or a VY_BTA_E_*. */
static inline int32_t vy_gbt_gatt_get(int32_t h, uint16_t offset, void* buf, uint16_t cap) {
  sc_bt_gatt_get_t* r = (sc_bt_gatt_get_t*)vy_gbt__sc(VY_SC_BT_GATT_GET);
  r->handle = h; r->buf_off = vy_gbt__off(buf); r->offset = offset; r->cap = cap;
  r->result = VY_BTA_E_NODEV;
  vy_syscall();
  return r->result < 0 ? r->result : (int32_t)r->len;
}
/* The i-th thing a FIND brought: 1, or 0 past the last. */
static inline int vy_gbt_gatt_found(int32_t h, uint16_t i, vy_bta_found_t* out) {
  return vy_gbt_gatt_get(h, (uint16_t)(i * sizeof *out), out, sizeof *out) == (int32_t)sizeof *out;
}

/* ── SERVER: an LE device of the app's own ─────────────────────────────── */

/* A table's entries: VY_GBT_SERVICE(0x180D), VY_GBT_VALUE(0x2A37, VY_BTA_P_NOTIFY, 20), ... (128-bit ones, first
 * values and flags: fill vy_bta_srv_t in directly). */
#define VY_GBT_SERVICE(u16) { .kind = VY_BTA_SRV_SERVICE, .uuid16 = (u16) }
#define VY_GBT_VALUE(u16, p, max) { .kind = VY_BTA_SRV_VALUE, .props = (p), .uuid16 = (u16), .max_len = (max) }

static inline int32_t vy_gbt_srv_open(const vy_bta_srv_t* table, uint8_t n) {
  sc_bt_srv_open_t* r = (sc_bt_srv_open_t*)vy_gbt__sc(VY_SC_BT_SRV_OPEN);
  r->table_off = vy_gbt__off(table); r->n = n;
  r->result = VY_BTA_E_NODEV;
  vy_syscall();
  return r->result;
}
/* Advertise with these AD structures (no Flags) and the device's name; ad NULL: stop. */
static inline int32_t vy_gbt_srv_adv(int32_t h, const uint8_t* ad, uint8_t len, int connectable, uint16_t interval_ms) {
  sc_bt_srv_adv_t* r = (sc_bt_srv_adv_t*)vy_gbt__sc(VY_SC_BT_SRV_ADV);
  r->handle = h; r->on = ad != 0; r->connectable = connectable != 0; r->name = 1; r->ad_len = len;
  r->ad_off = vy_gbt__off(ad); r->interval_ms = interval_ms;
  r->result = VY_BTA_E_NODEV;
  vy_syscall();
  return r->result;
}
/* An entry's value; tell: whoever subscribed to it gets it. (A client writes at most 250 bytes at once: its records
 * come with vy_gbt_recv, info.attr the entry.) */
static inline int32_t vy_gbt_srv_set(int32_t h, uint8_t entry, const void* data, uint16_t len, int tell) {
  sc_bt_srv_set_t* r = (sc_bt_srv_set_t*)vy_gbt__sc(VY_SC_BT_SRV_SET);
  r->handle = h; r->entry = entry; r->tell = tell != 0; r->len = len; r->data_off = vy_gbt__off(data);
  r->result = VY_BTA_E_NODEV;
  vy_syscall();
  return r->result;
}

/* ── SERIAL ────────────────────────────────────────────────────────────── */

/* To a device (saved, or picked with vy_gbt_pick(VY_BTA_PICK_SERIAL, 0, NULL)); peer NULL: listen, called name (at most
 * 15 bytes; NULL or "": the app's own). One app listens at a time (VY_BTA_E_BUSY). INFO's feats say whether there are
 * serial links at all (VY_BTA_FEAT_SERIAL: a controller with Bluetooth classic). */
static inline int32_t vy_gbt_ser_open(const vy_bta_peer_t* peer, const char* name) {
  const vy_bta_peer_t p = peer ? *peer : (vy_bta_peer_t){ 0 };
  sc_bt_ser_open_t* r = (sc_bt_ser_open_t*)vy_gbt__sc(VY_SC_BT_SER_OPEN);
  r->peer = p; r->listen = !peer;
  for (int i = 0; name && name[i] && i < (int)sizeof r->name - 1; i++) r->name[i] = name[i];
  r->result = VY_BTA_E_NODEV;
  vy_syscall();
  return r->result;
}
/* How many of the bytes were taken, or a VY_BTA_E_*. Fewer than len, or 0: there is no room for the rest now; keep it
 * and send it after a READY event. */
static inline int32_t vy_gbt_ser_send(int32_t h, const void* data, uint16_t len) {
  sc_bt_ser_send_t* r = (sc_bt_ser_send_t*)vy_gbt__sc(VY_SC_BT_SER_SEND);
  r->handle = h; r->data_off = vy_gbt__off(data); r->len = len;
  r->result = VY_BTA_E_NODEV;
  vy_syscall();
  return r->result;
}

#endif /* VY_GUEST_BT_H */
