/* vy_guest_time.h -- the time for an app that shows it: the wall clock, the user's zone, 12 or 24 hours, and alarms
 * (BASIC.time_wall asked for more, and BASIC.alarm; sys/syscall/os_syscall.h).
 *
 *   vy_time_t t;
 *   vy_time_get(&t);                 // every system answers: t.utc_ms; t.known says whether the rest is told
 *   if (t.set) ... t.utc_ms + (int64_t)t.tz_min * 60000 is the local time ...   // else the clock is not set yet
 *   t.h24                            // the user reads 24 hours
 *   t.gen                            // moves when the clock is set or corrected: compare to notice a jump
 *
 *   #define VY_APP_CAPS (VY_CAP_BASELINE | VY_CAP_ALARM)        // before vy_guest.h
 *   if (t.alarms) vy_alarm_set(7, utc_ms, VY_ALARM_F_SHOW);     // 0, or VY_ALARM_E_*
 *   vy_alarm_cancel(7);  vy_alarm_clear();  vy_alarm_get(7, &utc_ms, &flags);
 *   ...in event_handler: ev_alarm_t ev; if (vy_alarm_event(sc, &ev)) -- alarm ev.id's time came (ev.flags has
 *        VY_ALARM_F_LATE when it comes more than a minute after it: the system was off, or the app could not be
 *        shown). The alarm is gone; one that repeats is set again.
 *
 * Alarms are kept by the system through the app being closed and through a restart; with VY_ALARM_F_SHOW the
 * display is woken and the app opened and put in front first. The alarm calls exist only where vy_time_get says
 * t.alarms: on a system without them the call is unknown and stops the app, so they answer VY_ALARM_E_NOSYS here
 * without making it until a vy_time_get has said yes. */
#ifndef VY_GUEST_TIME_H
#define VY_GUEST_TIME_H

#include "guests/include/vy_guest.h"
#include "sys/syscall/os_syscall.h"

typedef struct {
  uint64_t utc_ms;     /* the wall clock (UTC ms since 1970) when `set`; else what the platform counts */
  int32_t  tz_min;     /* local time = UTC + tz_min minutes                                           */
  uint32_t gen;        /* moves when the clock is set or corrected                                    */
  uint8_t  known;      /* the system told the rest (else: tz 0, 24 hours, and `set` is a guess: 1)    */
  uint8_t  set;        /* the wall clock is set                                                       */
  uint8_t  h24;        /* 24 hours (else 12, am / pm)                                                 */
  uint8_t  alarms;     /* the alarm calls are there                                                   */
} vy_time_t;

static uint8_t __vy_time_alarms;

static inline void vy_time_get(vy_time_t* t) {
  os_syscall_t* sc = (os_syscall_t*)vy_syscall_buf();
  __builtin_memset(sc, 0, sizeof *sc);
  sc->hdr.group_id = VY_SYSCALL_GROUP_BASIC;
  sc->hdr.oper_id  = VY_SC_BASIC_TIME_WALL;
  sc_time_ext_t* x = (sc_time_ext_t*)sc->arg_buff;
  x->ext = VY_TIME_EXT_ASK;
  vy_syscall();
  t->utc_ms = x->time_ms;
  t->known = x->ext == VY_TIME_EXT_OK;
  t->tz_min = t->known ? x->tz_min : 0;
  t->gen = t->known ? x->gen : 0;
  t->set = t->known ? (uint8_t)((x->flags & VY_TIME_F_SET) != 0) : 1;
  t->h24 = t->known ? (uint8_t)((x->flags & VY_TIME_F_24H) != 0) : 1;
  t->alarms = t->known ? (uint8_t)((x->feat & VY_TIME_FEAT_ALARM) != 0) : 0;
  __vy_time_alarms = t->alarms;
}

static inline int32_t vy_alarm__op(uint8_t op, uint16_t id, uint64_t at_ms, uint8_t flags, uint64_t* out_at, uint8_t* out_flags) {
  if (!__vy_time_alarms) return VY_ALARM_E_NOSYS;
  os_syscall_t* sc = (os_syscall_t*)vy_syscall_buf();
  __builtin_memset(sc, 0, sizeof *sc);
  sc->hdr.group_id = VY_SYSCALL_GROUP_BASIC;
  sc->hdr.oper_id  = VY_SC_BASIC_ALARM;
  sc_alarm_t* r = (sc_alarm_t*)sc->arg_buff;
  r->op = op; r->flags = flags; r->id = id; r->at_ms = at_ms;
  r->result = VY_ALARM_E_NOSYS;
  vy_syscall();
  if (out_at) *out_at = r->at_ms;
  if (out_flags) *out_flags = r->flags;
  return r->result;
}
/* Alarm `id` at `at_ms` (UTC), replacing the one of the same id. flags: 0 or VY_ALARM_F_SHOW. */
static inline int32_t vy_alarm_set(uint16_t id, uint64_t at_ms, uint8_t flags) { return vy_alarm__op(VY_ALARM_SET, id, at_ms, flags, 0, 0); }
static inline int32_t vy_alarm_cancel(uint16_t id) { return vy_alarm__op(VY_ALARM_CANCEL, id, 0, 0, 0, 0); }
/* Every alarm of the app; how many there were. */
static inline int32_t vy_alarm_clear(void) { return vy_alarm__op(VY_ALARM_CLEAR, 0, 0, 0, 0, 0); }
static inline int32_t vy_alarm_get(uint16_t id, uint64_t* at_ms, uint8_t* flags) { return vy_alarm__op(VY_ALARM_GET, id, 0, 0, at_ms, flags); }

/* In event_handler: is the event in the syscall buffer an alarm's? Copies it out (read it before any call). */
static inline int vy_alarm_event(const os_syscall_t* sc, ev_alarm_t* out) {
  if (sc->hdr.group_id != VY_SYSCALL_GROUP_BASIC || sc->hdr.oper_id != VY_EV_BASIC_ALARM) return 0;
  if (out) __builtin_memcpy(out, sc->arg_buff, sizeof *out);
  return 1;
}

#endif /* VY_GUEST_TIME_H */
