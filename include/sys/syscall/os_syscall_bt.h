/* os_syscall_bt.h -- the BT group of the shared syscall ABI (included by os_syscall.h, never alone): Bluetooth for
 * apps. What an app can be, each with a handle of its own:
 *
 *   HID     a remote control, keyboard, mouse, game pad or touch pad of a computer, phone or television
 *   GATT    the client of a Bluetooth LE device near by (a heart rate belt, a light, a sensor)
 *   SERVER  a Bluetooth LE device itself: services of its own, advertising, answering whoever connects
 *   SERIAL  one end of a serial link (Classic Serial Port Profile; a controller with BR/EDR only)
 *
 * Every op but INFO needs VY_CAP_BT, a soft capability the user is asked for before the app's first launch (declined:
 * VY_BTA_E_PERM, the app keeps running). A system without Bluetooth answers VY_BTA_E_NODEV to every op, so one app
 * binary runs everywhere; what a controller cannot do is missing from INFO's feats and answers VY_BTA_E_UNSUPP.
 *
 * What stays the system's. The switch: an app asks for it with ENABLE and the user says yes or no. Pairing: its
 * questions are drawn by the shell over whatever is in front, an app only hears how it ended. The addresses, keys and
 * bonds: an app names a device by the vy_bta_peer_t it was given.
 *
 * In front and behind. A scan, being found (HID_PAIR, SRV_ADV) and HID reports are for the app in front with the
 * display awake: behind, HID_SEND answers VY_BTA_E_PAUSED (every key and button it held is released first), scanning
 * and advertising stop and come back with it. Links stay up behind for as long as the app runs.
 *
 * Nothing here waits. An op that takes time answers VY_BTA_OK at once and an event says how it ended; data comes as
 * records the app takes with RECV after a DATA event. Offsets (*_off) are guest memory, read or written during the
 * call and never kept. */
#ifndef OS_SYSCALL_BT_H
#define OS_SYSCALL_BT_H

/* --- Operations (BT group) ------------------------------------------------ */
#define VY_SC_BT_INFO               0x0001u  /* sc_bt_info_t: what there is; no permission needed */
#define VY_SC_BT_ENABLE             0x0002u  /* sc_bt_enable_t: ask the user to turn Bluetooth on */
#define VY_SC_BT_SCAN               0x0003u  /* sc_bt_scan_t: look for LE devices, or stop        */
#define VY_SC_BT_DEVICE             0x0004u  /* sc_bt_device_t: the index-th device found / saved */
#define VY_SC_BT_PICK               0x0005u  /* sc_bt_pick_t: the shell's list, the user picks    */
#define VY_SC_BT_FORGET             0x0006u  /* sc_bt_forget_t: a host this app was paired with   */
#define VY_SC_BT_CLOSE              0x0007u  /* sc_bt_close_t: any handle                         */
#define VY_SC_BT_RECV               0x0008u  /* sc_bt_recv_t: the next record of a handle         */
#define VY_SC_BT_HID_OPEN           0x0010u  /* sc_bt_hid_open_t */
#define VY_SC_BT_HID_PAIR           0x0011u  /* sc_bt_hid_pair_t: new hosts may find it, for a while */
#define VY_SC_BT_HID_LINK           0x0012u  /* sc_bt_hid_link_t: a saved host connected / let go    */
#define VY_SC_BT_HID_SEND           0x0013u  /* sc_bt_hid_send_t: one report */
#define VY_SC_BT_GATT_OPEN          0x0020u  /* sc_bt_gatt_open_t  */
#define VY_SC_BT_GATT_FIND          0x0021u  /* sc_bt_gatt_find_t: services, characteristics, descriptors -> DONE */
#define VY_SC_BT_GATT_READ          0x0022u  /* sc_bt_gatt_read_t  -> DONE */
#define VY_SC_BT_GATT_WRITE         0x0023u  /* sc_bt_gatt_write_t -> DONE (not without a response) */
#define VY_SC_BT_GATT_SUB           0x0024u  /* sc_bt_gatt_sub_t   -> DONE, then DATA */
#define VY_SC_BT_GATT_GET           0x0025u  /* sc_bt_gatt_get_t: what a FIND or READ brought */
#define VY_SC_BT_SRV_OPEN           0x0030u  /* sc_bt_srv_open_t: the app's services */
#define VY_SC_BT_SRV_ADV            0x0031u  /* sc_bt_srv_adv_t  */
#define VY_SC_BT_SRV_SET            0x0032u  /* sc_bt_srv_set_t: a value, and whoever subscribed told */
#define VY_SC_BT_SER_OPEN           0x0040u  /* sc_bt_ser_open_t */
#define VY_SC_BT_SER_SEND           0x0041u  /* sc_bt_ser_send_t */

/* Events (kernel -> guest event_handler). */
#define VY_EV_BT_STATE              0x1001u  /* ev_bt_state_t: Bluetooth went on or off, or the answer to ENABLE    */
#define VY_EV_BT_LIST               0x1002u  /* ev_bt_list_t: a list of DEVICE changed (at most a few a second)     */
#define VY_EV_BT_PICKED             0x1003u  /* ev_bt_picked_t: PICK's answer                                       */
#define VY_EV_BT_LINK               0x1004u  /* ev_bt_link_t: a handle's link changed                               */
#define VY_EV_BT_DONE               0x1005u  /* ev_bt_done_t: a GATT op ended                                       */
#define VY_EV_BT_DATA               0x1006u  /* ev_bt_handle_t: records wait; RECV until VY_BTA_E_AGAIN, then again */
#define VY_EV_BT_READY              0x1007u  /* ev_bt_handle_t: room again after a send answered VY_BTA_E_AGAIN     */
#define VY_EV_BT_LEDS               0x1008u  /* ev_bt_leds_t: a HID host set the keyboard's lights                  */
#define VY_EV_BT_SUB                0x1009u  /* ev_bt_sub_t: a client subscribed to one of the app's values         */

/* Results (int32). */
#define VY_BTA_OK           0
#define VY_BTA_E_NODEV    (-1)   /* no Bluetooth here                                                 */
#define VY_BTA_E_PERM     (-2)   /* the app may not: no VY_CAP_BT, or the user said no                */
#define VY_BTA_E_OFF      (-3)   /* Bluetooth is off (ENABLE asks the user)                           */
#define VY_BTA_E_PAUSED   (-4)   /* the app is not in front                                           */
#define VY_BTA_E_ARG      (-5)   /* a bad handle, index, length or offset                             */
#define VY_BTA_E_BUSY     (-6)   /* another app has it, or this handle's last op has not ended        */
#define VY_BTA_E_AGAIN    (-7)   /* no room now (READY follows); RECV: nothing waits                  */
#define VY_BTA_E_STATE    (-8)   /* not connected (yet)                                               */
#define VY_BTA_E_NOROOM   (-9)   /* no free link or handle, or the table does not fit                 */
#define VY_BTA_E_UNSUPP   (-10)  /* this controller or this system does not do that                   */
#define VY_BTA_E_FAIL     (-11)  /* it did not work (an event's `why` says more)                      */
#define VY_BTA_E_DENIED   (-12)  /* the user said no to this one question                             */

/* The state of Bluetooth (INFO, STATE). */
enum { VY_BTA_ST_NONE = 0, VY_BTA_ST_OFF = 1, VY_BTA_ST_STARTING = 2, VY_BTA_ST_ON = 3 };

/* INFO's feats. */
#define VY_BTA_FEAT_LE       0x0001u
#define VY_BTA_FEAT_CLASSIC  0x0002u
#define VY_BTA_FEAT_HID      0x0004u
#define VY_BTA_FEAT_GATT     0x0008u
#define VY_BTA_FEAT_SERVER   0x0010u
#define VY_BTA_FEAT_SERIAL   0x0020u

/* A device. type: 0 public, 1 random; all zero with type 0xFF: nobody. */
typedef struct{
  uint8_t  type;
  uint8_t  addr[6];        /* least significant byte first */
  uint8_t  _pad;
} __PACKED__ vy_bta_peer_t;

VY_ASSERT_STRUCT_SIZE(vy_bta_peer_t, 8);

/* BT.info */
typedef struct{
  uint8_t  state;          /* reply: VY_BTA_ST_*                                          */
  uint8_t  granted;        /* reply: 1 = the app has VY_CAP_BT now                        */
  uint16_t feats;          /* reply: VY_BTA_FEAT_*                                        */
  uint16_t value_max;      /* reply: the longest value or record                          */
  uint16_t _pad;
  char     name[32];       /* reply: the name others see ("" without the permission)      */
  int32_t  result;         /* VY_BTA_OK or VY_BTA_E_NODEV                                 */
} __PACKED__ sc_bt_info_t;

VY_ASSERT_STRUCT_SIZE_LTE(sc_bt_info_t, 60);

/* BT.enable: the shell asks the user; VY_BTA_OK = asked (or on already), a STATE event answers. */
typedef struct{
  int32_t  result;
} __PACKED__ sc_bt_enable_t;

VY_ASSERT_STRUCT_SIZE_LTE(sc_bt_enable_t, 60);

/* BT.scan: LE devices that advertise, into the FOUND list (emptied when a scan begins). One scan at a time. */
typedef struct{
  uint8_t  on;             /* 0 stops it                                                              */
  int8_t   rssi_min;       /* leave out what is weaker (dBm; 0: nothing)                              */
  uint16_t uuid16;         /* only devices that advertise this service (0: any)                       */
  uint32_t uuid128_off;    /* ... or this one: 16 bytes, least significant first (0: none)            */
  uint16_t ms;             /* how long (0, or more than 60000: 60000); a LIST event says when it ends */
  uint16_t _pad;
  int32_t  result;
} __PACKED__ sc_bt_scan_t;

VY_ASSERT_STRUCT_SIZE_LTE(sc_bt_scan_t, 60);

/* BT.device: one entry of a list. */
enum {
  VY_BTA_LIST_FOUND = 0,   /* the scan's                                              */
  VY_BTA_LIST_SAVED = 1,   /* devices the user paired: those this app has a use for   */
  VY_BTA_LIST_HOSTS = 2,   /* ... the computers, phones and TVs paired with this app's HID */
};
#define VY_BTA_DEVF_SAVED      0x01u
#define VY_BTA_DEVF_CONNECTED  0x02u
#define VY_BTA_DEVF_LE         0x04u   /* reachable over LE      */
#define VY_BTA_DEVF_CLASSIC    0x08u   /* ... over BR/EDR        */
#define VY_BTA_DEVF_NOCONN     0x10u   /* it only broadcasts     */

typedef struct{
  uint8_t  list;           /* request: VY_BTA_LIST_*                                                  */
  uint8_t  index;          /* request                                                                 */
  uint8_t  count;          /* reply: entries in the list                                              */
  uint8_t  flags;          /* reply: VY_BTA_DEVF_*                                                    */
  vy_bta_peer_t peer;      /* reply                                                                   */
  int8_t   rssi;           /* reply: dBm when last heard; 127: not known                              */
  uint8_t  seq;            /* reply: counts what it advertised anew (FOUND)                           */
  uint16_t appearance;     /* reply: GAP appearance (0: not known)                                    */
  uint32_t data_off;       /* request: where its advertising data goes, FOUND only (0: nowhere)       */
  uint8_t  data_cap;       /* request                                                                 */
  uint8_t  data_len;       /* reply: AD structures, as they came: advertising, then scan response     */
  uint8_t  _pad[2];
  char     name[28];       /* reply: UTF-8, NUL-terminated ("": not known)                            */
  int32_t  result;         /* VY_BTA_E_ARG past the last                                              */
} __PACKED__ sc_bt_device_t;

VY_ASSERT_STRUCT_SIZE_LTE(sc_bt_device_t, 60);

/* BT.pick: the shell shows saved and found devices of one kind and the user picks one (looking for them, and pairing
 * where it must be, are the shell's); a PICKED event answers. The only way to a serial device not saved yet. */
enum { VY_BTA_PICK_GATT = 0, VY_BTA_PICK_SERIAL = 1, VY_BTA_PICK_HOST = 2 };
typedef struct{
  uint8_t  what;           /* VY_BTA_PICK_*                                             */
  uint8_t  _pad;
  uint16_t uuid16;         /* GATT: only devices that advertise this service (0: any)   */
  uint32_t uuid128_off;    /* ... or this one (0: none)                                 */
  int32_t  result;         /* VY_BTA_OK: the list is up                                 */
} __PACKED__ sc_bt_pick_t;

VY_ASSERT_STRUCT_SIZE_LTE(sc_bt_pick_t, 60);

/* BT.forget: the bond with a host of VY_BTA_LIST_HOSTS (another device: VY_BTA_E_PERM -- that is Settings'). */
typedef struct{
  vy_bta_peer_t peer;
  int32_t  result;
} __PACKED__ sc_bt_forget_t;

VY_ASSERT_STRUCT_SIZE_LTE(sc_bt_forget_t, 60);

/* BT.close: the handle's links end, its services go, no event of it follows. */
typedef struct{
  int32_t  handle;
  int32_t  result;
} __PACKED__ sc_bt_close_t;

VY_ASSERT_STRUCT_SIZE_LTE(sc_bt_close_t, 60);

/* BT.recv: the next record -- GATT: a notification; SERVER: what a client wrote; SERIAL: bytes, as many as there are
 * and fit. A record longer than cap is cut (VY_BTA_RECF_CUT). Bytes of a SERIAL are not lost: while the app does not
 * read, the device is made to wait. One without RFCOMM's flow control that sends more than was read ends the link: DOWN
 * with VY_BTA_WHY_OVERRUN, what came before can still be read. */
#define VY_BTA_RECF_CUT       0x01u
#define VY_BTA_RECF_INDICATED 0x02u   /* GATT: it came as an indication */
typedef struct{
  int32_t  handle;
  uint32_t buf_off;
  uint16_t cap;
  uint16_t len;            /* reply                                                                  */
  uint16_t attr;           /* reply: GATT: the value's handle; SERVER: the entry of the app's table  */
  uint8_t  flags;          /* reply: VY_BTA_RECF_*                                                   */
  uint8_t  _pad;
  uint32_t lost;           /* reply: records that found no room since the last RECV (never SERIAL)   */
  vy_bta_peer_t peer;      /* reply: SERVER: who wrote                                               */
  int32_t  result;         /* VY_BTA_E_AGAIN: nothing waits                                          */
} __PACKED__ sc_bt_recv_t;

VY_ASSERT_STRUCT_SIZE_LTE(sc_bt_recv_t, 60);

/* --- HID: a keyboard, mouse, remote of someone else's screen --------------- */

#define VY_BTA_HID_KEYBOARD     0x01u
#define VY_BTA_HID_MOUSE        0x02u
#define VY_BTA_HID_CONSUMER     0x04u   /* volume, play, channel, home, back, ... */
#define VY_BTA_HID_PAD          0x08u
#define VY_BTA_HID_TOUCHSCREEN  0x10u
#define VY_BTA_HID_TOUCHPAD     0x20u

/* BT.hid_open: the app is a HID device with these parts. One app at a time (VY_BTA_E_BUSY). A host is paired with
 * the app that was open then: only that app sees it in VY_BTA_LIST_HOSTS and reaches it. While open and in front,
 * saved hosts may connect by themselves. */
typedef struct{
  uint32_t parts;          /* VY_BTA_HID_*  */
  int32_t  result;         /* the handle (> 0) */
} __PACKED__ sc_bt_hid_open_t;

VY_ASSERT_STRUCT_SIZE_LTE(sc_bt_hid_open_t, 60);

/* BT.hid_pair: hosts not paired yet can find it (the name of INFO, in the host's own Bluetooth settings). */
typedef struct{
  int32_t  handle;
  uint8_t  on;
  uint8_t  _pad;
  uint16_t secs;           /* 0, or more than 180: 120 */
  int32_t  result;
} __PACKED__ sc_bt_hid_pair_t;

VY_ASSERT_STRUCT_SIZE_LTE(sc_bt_hid_pair_t, 60);

/* BT.hid_link: up: call a saved host (over BR/EDR it is paged; over LE it is invited, and connects when it wants to);
 * down: let it go. One host at a time: another one's link ends first. LINK events tell. */
typedef struct{
  int32_t  handle;
  vy_bta_peer_t peer;
  uint8_t  up;
  uint8_t  _pad[3];
  int32_t  result;
} __PACKED__ sc_bt_hid_link_t;

VY_ASSERT_STRUCT_SIZE_LTE(sc_bt_hid_link_t, 60);

/* What is down now: a report holds the whole state of its part (a key let go is a report without it), but motion
 * (dx, dy, wheel, pan) is what happened since the last one. */
typedef struct{
  uint8_t  mods;           /* bits: L Ctrl, Shift, Alt, GUI, R Ctrl, Shift, Alt, GUI   */
  uint8_t  keys[6];        /* USB keyboard usages, 0: none                             */
  uint8_t  _pad;
} __PACKED__ vy_bta_keys_t;
typedef struct{
  uint8_t  buttons;        /* bits: left, right, middle, back, forward */
  int8_t   wheel, pan;
  uint8_t  _pad;
  int16_t  dx, dy;
} __PACKED__ vy_bta_mouse_t;
typedef struct{
  uint16_t usage[2];       /* USB consumer usages, 0: none */
} __PACKED__ vy_bta_consumer_t;
typedef struct{
  uint16_t buttons;
  uint8_t  hat;            /* 0..7: N, NE, ... clockwise; else centred */
  uint8_t  _pad;
  int16_t  x, y, z, rz;    /* the sticks: -32767..32767 */
  uint16_t accel, brake;   /* the triggers: 0..1023     */
} __PACKED__ vy_bta_pad_t;
typedef struct{
  uint8_t  id;             /* the same while the finger is down               */
  uint8_t  tip;            /* 1 down; report it once with 0 when it lifts     */
  uint16_t x, y;           /* 0..4095 across the surface                      */
} __PACKED__ vy_bta_contact_t;
typedef struct{
  uint8_t  count;          /* contacts in c[] */
  uint8_t  click;          /* TOUCHPAD: the pad is pressed */
  vy_bta_contact_t c[5];
} __PACKED__ vy_bta_touch_t;

/* BT.hid_send: one report of one part. VY_BTA_E_AGAIN: no room, enough are on their way (READY follows; the state
 * was not sent), VY_BTA_E_STATE: no host is connected. */
typedef struct{
  int32_t  handle;
  uint8_t  part;           /* one VY_BTA_HID_* bit */
  uint8_t  _pad[3];
  union{
    vy_bta_keys_t     keys;
    vy_bta_mouse_t    mouse;
    vy_bta_consumer_t consumer;
    vy_bta_pad_t      pad;
    vy_bta_touch_t    touch;
    uint8_t           raw[44];
  } __PACKED__ u;
  int32_t  result;
} __PACKED__ sc_bt_hid_send_t;

VY_ASSERT_STRUCT_SIZE_LTE(sc_bt_hid_send_t, 60);

/* --- GATT: the client of an LE device --------------------------------------- */

/* BT.gatt_open: connect to a device of a list or a PICK. LINK events tell; it is paired when a value asks for it. When
 * the device changes its services while it is connected, the running op fails, subscriptions to what changed end, every
 * op answers VY_BTA_E_BUSY, and LINK UP comes again: what was found before is void then, FIND anew. */
typedef struct{
  vy_bta_peer_t peer;
  uint8_t  secure;         /* 1: pair or encrypt before the first op */
  uint8_t  _pad[3];
  int32_t  result;         /* the handle (> 0) */
} __PACKED__ sc_bt_gatt_open_t;

VY_ASSERT_STRUCT_SIZE_LTE(sc_bt_gatt_open_t, 60);

/* One thing found (GATT_FIND), as GATT_GET hands them out, one after the other. */
typedef struct{
  uint16_t handle;         /* service: its first; characteristic: its declaration; descriptor: itself */
  uint16_t end;            /* service: its last; characteristic: its value's handle; descriptor: 0     */
  uint16_t uuid16;         /* 0: uuid128 */
  uint8_t  props;          /* characteristic: VY_BTA_P_* */
  uint8_t  _pad;
  uint8_t  uuid128[16];    /* least significant byte first */
} __PACKED__ vy_bta_found_t;

VY_ASSERT_STRUCT_SIZE(vy_bta_found_t, 24);

#define VY_BTA_P_READ       0x02u
#define VY_BTA_P_WRITE_CMD  0x04u   /* writable without a response */
#define VY_BTA_P_WRITE      0x08u
#define VY_BTA_P_NOTIFY     0x10u
#define VY_BTA_P_INDICATE   0x20u

/* BT.gatt_find: services of the device, or characteristics / descriptors between two handles. DONE says how many
 * (count) and whether there are more behind them (more: go on from after the last one's end). One op of a handle at
 * a time (VY_BTA_E_BUSY); its answer stays until the next one begins. */
enum { VY_BTA_FIND_SERVICES = 0, VY_BTA_FIND_CHRCS = 1, VY_BTA_FIND_DESCS = 2 };
typedef struct{
  int32_t  handle;
  uint8_t  what;           /* VY_BTA_FIND_*                                 */
  uint8_t  _pad;
  uint16_t start, end;     /* 0, 0: all                                     */
  uint16_t uuid16;         /* SERVICES, CHRCS: only this UUID (0: any)      */
  uint32_t uuid128_off;    /* ... or this one (0: none)                     */
  int32_t  result;
} __PACKED__ sc_bt_gatt_find_t;

VY_ASSERT_STRUCT_SIZE_LTE(sc_bt_gatt_find_t, 60);

/* BT.gatt_read: a value, long ones too. DONE: len. */
typedef struct{
  int32_t  handle;
  uint16_t attr;
  uint16_t _pad;
  int32_t  result;
} __PACKED__ sc_bt_gatt_read_t;

VY_ASSERT_STRUCT_SIZE_LTE(sc_bt_gatt_read_t, 60);

/* BT.gatt_write: a value; with cmd 1 without a response: no DONE, VY_BTA_E_AGAIN when there is no room. */
typedef struct{
  int32_t  handle;
  uint16_t attr;
  uint16_t len;
  uint32_t data_off;
  uint8_t  cmd;
  uint8_t  _pad[3];
  int32_t  result;
} __PACKED__ sc_bt_gatt_write_t;

VY_ASSERT_STRUCT_SIZE_LTE(sc_bt_gatt_write_t, 60);

/* BT.gatt_sub: a characteristic's notifications (bits 1), indications (2) or neither (0). cccd: its configuration
 * descriptor (UUID 0x2902, from GATT_FIND DESCS). */
typedef struct{
  int32_t  handle;
  uint16_t value;          /* the value's handle */
  uint16_t cccd;
  uint8_t  bits;
  uint8_t  _pad[3];
  int32_t  result;
} __PACKED__ sc_bt_gatt_sub_t;

VY_ASSERT_STRUCT_SIZE_LTE(sc_bt_gatt_sub_t, 60);

/* BT.gatt_get: bytes of the last op's answer: a value, or vy_bta_found_t after a FIND. */
typedef struct{
  int32_t  handle;
  uint32_t buf_off;
  uint16_t offset;         /* in the answer */
  uint16_t cap;
  uint16_t len;            /* reply: copied */
  uint16_t _pad;
  int32_t  result;
} __PACKED__ sc_bt_gatt_get_t;

VY_ASSERT_STRUCT_SIZE_LTE(sc_bt_gatt_get_t, 60);

/* --- SERVER: an LE device of the app's own ----------------------------------- */

/* The app's table: a SERVICE entry, then its characteristics, then the next service. The system adds what GATT wants
 * around them (declarations, a subscription descriptor where a value notifies) and answers reads from the value it
 * keeps; a write a client makes changes that value and waits as a record (RECV: attr = the entry). An entry's number
 * is its place in the table. */
enum { VY_BTA_SRV_SERVICE = 1, VY_BTA_SRV_VALUE = 2 };
#define VY_BTA_SRVF_ENCRYPT  0x01u   /* read, write and subscribe on an encrypted (paired) link only */
typedef struct{
  uint8_t  kind;           /* VY_BTA_SRV_*                                          */
  uint8_t  props;          /* VALUE: VY_BTA_P_*                                     */
  uint8_t  flags;          /* VALUE: VY_BTA_SRVF_*                                  */
  uint8_t  _pad;
  uint16_t uuid16;         /* 0: uuid128_off                                        */
  uint16_t max_len;        /* VALUE: the longest it gets                            */
  uint32_t uuid128_off;    /* 16 bytes, least significant first                     */
  uint32_t init_off;       /* VALUE: what it holds at first (0: nothing)            */
  uint16_t init_len;
  uint16_t _pad2;
} __PACKED__ vy_bta_srv_t;

VY_ASSERT_STRUCT_SIZE(vy_bta_srv_t, 20);

/* BT.srv_open: one app at a time. The system's own services (0x1800, 0x1801, 0x180A, 0x180F, 0x1812) are refused.
 * Bluetooth going off ends a server: its handle answers VY_BTA_E_STATE from then on; CLOSE it, and open a new one after
 * the STATE event that says on (VY_BTA_E_OFF before). A client writes at most 250 octets at once. */
typedef struct{
  uint32_t table_off;      /* vy_bta_srv_t[n], read during the call */
  uint8_t  n;
  uint8_t  _pad[3];
  int32_t  result;         /* the handle (> 0); VY_BTA_E_NOROOM: too many entries or bytes */
} __PACKED__ sc_bt_srv_open_t;

VY_ASSERT_STRUCT_SIZE_LTE(sc_bt_srv_open_t, 60);

/* BT.srv_adv: seen by scans, while the app is in front. ad: AD structures without Flags, at most 28 bytes; sr: the
 * scan response, at most 31; with name 1 the system puts the device's name into the scan response instead. */
typedef struct{
  int32_t  handle;
  uint8_t  on;
  uint8_t  connectable;
  uint8_t  name;
  uint8_t  ad_len;
  uint32_t ad_off;
  uint32_t sr_off;
  uint8_t  sr_len;
  uint8_t  _pad;
  uint16_t interval_ms;    /* 100..10000 (0: 100) */
  int32_t  result;
} __PACKED__ sc_bt_srv_adv_t;

VY_ASSERT_STRUCT_SIZE_LTE(sc_bt_srv_adv_t, 60);

/* BT.srv_set: an entry's value; tell 1: every client that subscribed gets it (VY_BTA_E_AGAIN: one had no room, the
 * value is set all the same, READY follows). */
typedef struct{
  int32_t  handle;
  uint8_t  entry;
  uint8_t  tell;
  uint16_t len;
  uint32_t data_off;
  int32_t  result;
} __PACKED__ sc_bt_srv_set_t;

VY_ASSERT_STRUCT_SIZE_LTE(sc_bt_srv_set_t, 60);

/* --- SERIAL: bytes both ways --------------------------------------------------- */

/* BT.ser_open: to a saved device (or one of a PICK), or listening for one that connects. One app listens at a time
 * (VY_BTA_E_BUSY), one device has it at a time, and new connections are taken only while the app is in front; a link
 * that is up lives on behind. Listening ends with Bluetooth off as every link does (VY_BTA_E_OFF while it is): the
 * handle answers VY_BTA_E_STATE from then on; CLOSE it, and open a new one after the STATE event that says on. */
typedef struct{
  vy_bta_peer_t peer;      /* listen 0: whom to connect to */
  uint8_t  listen;
  uint8_t  _pad[3];
  char     name[16];       /* listen 1: what the other side sees the service called ("": the app's) */
  int32_t  result;         /* the handle (> 0) */
} __PACKED__ sc_bt_ser_open_t;

VY_ASSERT_STRUCT_SIZE_LTE(sc_bt_ser_open_t, 60);

/* BT.ser_send: as many bytes as there is room for (fewer than len: READY follows). */
typedef struct{
  int32_t  handle;
  uint32_t data_off;
  uint16_t len;
  uint16_t _pad;
  int32_t  result;         /* bytes taken, or VY_BTA_E_* */
} __PACKED__ sc_bt_ser_send_t;

VY_ASSERT_STRUCT_SIZE_LTE(sc_bt_ser_send_t, 60);

/* --- Events ---------------------------------------------------------------------- */

typedef struct{
  uint8_t  state;          /* VY_BTA_ST_* */
  uint8_t  asked;          /* 1: this answers the app's ENABLE */
  uint8_t  _pad[2];
  int32_t  result;         /* asked: VY_BTA_OK, VY_BTA_E_DENIED */
} __PACKED__ ev_bt_state_t;

typedef struct{
  uint8_t  list;           /* VY_BTA_LIST_* */
  uint8_t  count;
  uint8_t  scanning;       /* FOUND: the scan still runs */
  uint8_t  _pad;
} __PACKED__ ev_bt_list_t;

typedef struct{
  vy_bta_peer_t peer;
  int32_t  result;         /* VY_BTA_OK, VY_BTA_E_DENIED: the user closed the list */
} __PACKED__ ev_bt_picked_t;

enum { VY_BTA_LINK_DOWN = 0, VY_BTA_LINK_CONNECTING = 1, VY_BTA_LINK_UP = 2 };
typedef struct{
  int32_t  handle;
  vy_bta_peer_t peer;
  uint8_t  state;          /* VY_BTA_LINK_* */
  uint8_t  classic;        /* 1: over BR/EDR */
  uint16_t value_max;      /* UP: the longest value one notification or write without a response carries; UP comes
                            * again when it grows (agreed on a moment after the link came up) */
  uint16_t why;            /* DOWN: the HCI reason, or a VY_BTA_WHY_* */
  uint16_t _pad;
} __PACKED__ ev_bt_link_t;
#define VY_BTA_WHY_TIMEOUT  0x100u   /* nobody answered            */
#define VY_BTA_WHY_PAIRING  0x101u   /* the pairing did not work   */
#define VY_BTA_WHY_SERVICE  0x102u   /* it does not offer this     */
#define VY_BTA_WHY_LOCAL    0x103u   /* the app or the user ended it */
#define VY_BTA_WHY_OVERRUN  0x104u   /* SERIAL: it sent more than was read, and would not wait */

typedef struct{
  int32_t  handle;
  uint16_t op;             /* VY_SC_BT_GATT_*                                        */
  uint8_t  more;           /* FIND: there is more behind these                       */
  uint8_t  att;            /* the ATT error the device answered (0: none)            */
  uint16_t len;            /* READ: the value's length                               */
  uint16_t count;          /* FIND: how many                                         */
  int32_t  result;         /* VY_BTA_OK, VY_BTA_E_FAIL, VY_BTA_E_STATE: the link went */
} __PACKED__ ev_bt_done_t;

typedef struct{
  int32_t  handle;
} __PACKED__ ev_bt_handle_t;

typedef struct{
  int32_t  handle;
  uint8_t  leds;           /* bits: Num Lock, Caps Lock, Scroll Lock, Compose, Kana */
  uint8_t  _pad[3];
} __PACKED__ ev_bt_leds_t;

typedef struct{
  int32_t  handle;
  vy_bta_peer_t peer;
  uint8_t  entry;
  uint8_t  bits;           /* 1 notifications, 2 indications, 0 neither */
  uint8_t  _pad[2];
} __PACKED__ ev_bt_sub_t;

VY_ASSERT_STRUCT_SIZE_LTE(ev_bt_link_t, 60);
VY_ASSERT_STRUCT_SIZE_LTE(ev_bt_done_t, 60);

#endif /* OS_SYSCALL_BT_H */
