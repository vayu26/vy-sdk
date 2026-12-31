/* vy_guest_sensor.h -- the device's sensors from an app (the SNS syscalls, os_syscall.h), and tilt as a stick.
 *
 *   #define VY_APP_CAPS (VY_CAP_BASELINE | VY_CAP_SENSORS)   // before vy_guest.h: ask for the permission
 *   ...
 *   vy_sensor_enable(VY_SNS_ACCEL, 60);                       // once; 0 hz turns it off
 *   vy_sns_sample_t s;
 *   if (vy_sensor_read(VY_SNS_ACCEL, &s) == VY_SNS_OK) ...    // each frame: s.v[] in mg, s.seq new or not
 *
 * Units and axes (VY_SNS_TYPE_LIST): ACCEL mg, GYRO milli-degrees a second, MAG nT, TEMP milli-degrees C, HUMIDITY thousandths of a percent,
 * PRESSURE milli-pascals, GAS ohms, LIGHT milli-lux, PROXIMITY the chip's counts (more = nearer), in
 * the frame of the picture the app draws -- X right, Y up, Z out of the glass; flat, face up, ACCEL reads
 * z = +1000. Results: VY_SNS_OK; VY_SNS_E_NODEV (no such sensor: the app should work without it), _PERM (the
 * user declined Sensors), _PAUSED (the app is not in front), _WARMING (starting; try next frame), _STALE (the
 * last good values; the sensor stopped answering), _OFF (read before enable).
 *
 * Tilt: vy_tilt_t turns the accelerometer into a stick -- the device's attitude when the game started (or when
 * vy_tilt_neutral is called) is the centre, tilting the right edge down pushes right, the top edge down
 * (away from you) pushes up. x, y in -127..127 with y down, as vy_guest_controls.h's stick. Integers only.
 */
#ifndef VY_GUEST_SENSOR_H
#define VY_GUEST_SENSOR_H

#include "guests/include/vy_guest.h"
#include "guests/include/vy_guest_gui.h"   /* vy_gui_atan2_d10 */
#include "sys/syscall/os_syscall.h"

static inline os_syscall_t* vy_sensor__sc(uint16_t op) {
  os_syscall_t* sc = (os_syscall_t*)vy_syscall_buf();
  __builtin_memset(sc, 0, sizeof *sc);
  sc->hdr.group_id = VY_SYSCALL_GROUP_SNS;
  sc->hdr.oper_id = op;
  return sc;
}

/* The index-th sensor (0, 1, ...) into *out; VY_SNS_OK, or VY_SNS_E_NODEV past the last. No permission needed. */
static inline int32_t vy_sensor_info(uint8_t index, sc_sns_info_t* out) {
  os_syscall_t* sc = vy_sensor__sc(VY_SC_SNS_INFO);
  sc_sns_info_t* r = (sc_sns_info_t*)sc->arg_buff;
  r->index = index;
  r->result = VY_SNS_E_NODEV;
  vy_syscall();
  if (out) __builtin_memcpy(out, r, sizeof *out);
  return r->result;
}

/* Does the device have a sensor of this type? */
static inline int vy_sensor_has(uint8_t type) {
  sc_sns_info_t in;
  for (uint8_t i = 0; i < 16 && vy_sensor_info(i, &in) == VY_SNS_OK; i++) if (in.type == type) return 1;
  return 0;
}

/* A type on at hz (0 = off): the rate it will run at (> 0), 0 for off, or a VY_SNS_E_* (< 0). */
static inline int32_t vy_sensor_enable(uint8_t type, uint16_t hz) {
  os_syscall_t* sc = vy_sensor__sc(VY_SC_SNS_ENABLE);
  sc_sns_enable_t* r = (sc_sns_enable_t*)sc->arg_buff;
  r->type = type;
  r->hz = hz;
  r->result = VY_SNS_E_NODEV;
  vy_syscall();
  return r->result < 0 ? r->result : (int32_t)r->actual_hz;
}

/* The latest sample of a type into *out; returns its status (VY_SNS_OK or a VY_SNS_E_*). */
static inline int32_t vy_sensor_read(uint8_t type, vy_sns_sample_t* out) {
  os_syscall_t* sc = vy_sensor__sc(VY_SC_SNS_READ);
  sc_sns_read_t* r = (sc_sns_read_t*)sc->arg_buff;
  r->s.type = type;
  r->s.status = VY_SNS_E_NODEV;
  vy_syscall();
  if (out) __builtin_memcpy(out, &r->s, sizeof *out);
  return r->s.status;
}

/* ── each chip's own sensors (a system with VY_SNS_PER_CHIP; any other answers VY_SNS_E_NODEV to all three) ────── */
/* vy_sensor_enable and vy_sensor_read reach the first chip of a type. These reach the index-th sensor of
 * vy_sensor_info's list -- one chip's one type: the second thermometer of a board with three. The index is a
 * sensor's for as long as the system runs. A request made this way is apart from the same type's made by type. */
/* The index-th sensor on at hz (0 = off): the rate it will run at (> 0), 0 for off, or a VY_SNS_E_* (< 0). */
static inline int32_t vy_sensor_enable_at(uint8_t index, uint16_t hz) {
  os_syscall_t* sc = vy_sensor__sc(VY_SC_SNS_ENABLE_AT);
  sc_sns_enable_at_t* r = (sc_sns_enable_at_t*)sc->arg_buff;
  r->index = index;
  r->hz = hz;
  r->result = VY_SNS_E_NODEV;
  vy_syscall();
  return r->result < 0 ? r->result : (int32_t)r->actual_hz;
}
/* Its latest sample into *out; returns its status (VY_SNS_OK or a VY_SNS_E_*). */
static inline int32_t vy_sensor_read_at(uint8_t index, vy_sns_sample_t* out) {
  os_syscall_t* sc = vy_sensor__sc(VY_SC_SNS_READ_AT);
  sc_sns_read_at_t* r = (sc_sns_read_at_t*)sc->arg_buff;
  r->index = index;
  r->s.status = VY_SNS_E_NODEV;
  vy_syscall();
  if (out) __builtin_memcpy(out, &r->s, sizeof *out);
  return r->s.status;
}
/* The chip the index-th sensor is one of -- its whole name, its bus and address, what it measures, how it is doing
 * -- into *out; VY_SNS_OK, or VY_SNS_E_NODEV (past the last sensor, or a system without the call). No permission
 * needed. */
static inline int32_t vy_sensor_chip(uint8_t index, sc_sns_chip_t* out) {
  os_syscall_t* sc = vy_sensor__sc(VY_SC_SNS_CHIP);
  sc_sns_chip_t* r = (sc_sns_chip_t*)sc->arg_buff;
  r->index = index;
  r->result = VY_SNS_E_NODEV;
  vy_syscall();
  if (out) __builtin_memcpy(out, r, sizeof *out);
  return r->result;
}

/* ── tilt as a stick ────────────────────────────────────────────────────── */

typedef struct {
  int32_t g[3];          /* gravity, smoothed (mg, the picture's axes)                 */
  int32_t n_roll, n_pitch;   /* the centre's attitude (tenths of a degree)             */
  int32_t roll_d10, pitch_d10;   /* the attitude now, from the centre (tenths)          */
  int16_t full_d10;      /* tilt for a full push (default 250: 25 degrees)             */
  int16_t dead_d10;      /* tilt that does nothing (default 30: 3 degrees)             */
  uint8_t have;          /* a sample has been seen                                     */
  uint8_t centre;        /* the next sample becomes the centre                         */
  int8_t  x, y;          /* the stick: -127..127, x right, y down                      */
} vy_tilt_t;

/* full_d10 / dead_d10: 0 for the defaults. The first sample is the centre. */
static inline void vy_tilt_init(vy_tilt_t* t, int16_t full_d10, int16_t dead_d10) {
  __builtin_memset(t, 0, sizeof *t);
  t->full_d10 = full_d10 > 0 ? full_d10 : 250;
  t->dead_d10 = dead_d10 >= 0 && dead_d10 < t->full_d10 ? (dead_d10 ? dead_d10 : 30) : 30;
  t->centre = 1;
}

/* The attitude at the next sample becomes the centre (a game's start, its return to the front). */
static inline void vy_tilt_neutral(vy_tilt_t* t) { t->centre = 1; }

static inline int8_t vy_tilt__axis(int32_t a, int32_t dead, int32_t full) {
  const int32_t m = a < 0 ? -a : a;
  if (m <= dead) return 0;
  int32_t v = (m - dead) * 127 / (full - dead);
  if (v > 127) v = 127;
  return (int8_t)(a < 0 ? -v : v);
}

/* Feed one ACCEL sample (a new one or not: an unchanged seq does nothing). 1 = the stick is live. */
static inline int vy_tilt_update(vy_tilt_t* t, const vy_sns_sample_t* s) {
  if (!s || s->type != VY_SNS_ACCEL || (s->status != VY_SNS_OK && s->status != VY_SNS_E_STALE)) {
    t->x = t->y = 0;
    return 0;
  }
  if (!t->have) { for (int k = 0; k < 3; k++) t->g[k] = s->v[k]; t->have = 1; }
  else for (int k = 0; k < 3; k++) t->g[k] += (s->v[k] - t->g[k]) / 4;   /* a little smoothing: hand shake */
  /* roll: the right edge down is positive; pitch: the top edge down (away) is positive */
  const int32_t roll = vy_gui_atan2_d10(-t->g[0], t->g[2] > 0 ? t->g[2] : 1);
  const int32_t pitch = vy_gui_atan2_d10(-t->g[1], t->g[2] > 0 ? t->g[2] : 1);
  if (t->centre) { t->n_roll = roll; t->n_pitch = pitch; t->centre = 0; }
  t->roll_d10 = roll - t->n_roll;
  t->pitch_d10 = pitch - t->n_pitch;
  t->x = vy_tilt__axis(t->roll_d10, t->dead_d10, t->full_d10);
  t->y = (int8_t)-vy_tilt__axis(t->pitch_d10, t->dead_d10, t->full_d10);   /* top edge down: up = -y */
  return 1;
}

#endif /* VY_GUEST_SENSOR_H */
