/* vy_guest_power.h -- the battery's state and wake locks from an app (the PWR syscalls, os_syscall.h).
 *
 *   #define VY_APP_CAPS (VY_CAP_BASELINE | VY_CAP_POWER)   // before vy_guest.h: ask for the permission
 *   ...
 *   sc_pwr_info_t b;
 *   if (vy_power_info(&b) == VY_PWR_OK && (b.flags & VY_PWR_INFO_F_BATTERY)) ... b.pct, b.mv, b.charge ...
 *   vy_power_wakelock(VY_PWR_LOCK_SCREEN, 1);              // a video, a map: the screen stays on while in front
 *   vy_power_wakelock(VY_PWR_LOCK_SCREEN, 0);              // given back (also when the app closes)
 *
 * Results: VY_PWR_OK; VY_PWR_E_PERM (the user declined Power: work without it), VY_PWR_E_NODEV (a system without
 * the power service), VY_PWR_E_ARG (a bad lock kind). Without a battery INFO answers OK with VY_PWR_INFO_F_BATTERY
 * clear. A SCREEN lock counts only while the app is in front, and not at all while the battery is critical
 * (VY_PWR_INFO_F_CRITICAL). A SYSTEM lock is for background work: it holds off light sleep while the display is
 * off, in front or behind, and not while the battery is critical; it never keeps the display on, and an app needs
 * none to play audio or to run a transfer (the system holds its own lock for those). Apps get no power actions.
 * A CALL lock (VY_PWR_LOCK_CALL; also needs VY_CAP_MIC) is for a call ringing or under way: the app runs behind as in
 * front, its microphone keeps capturing behind and with the display asleep, the system stays awake enough for the
 * call, and taking it wakes the display and brings the app to the front. Take it when a call starts or rings, give
 * it back when the call ends; a system without it answers VY_PWR_E_ARG (keep the screen on with SCREEN instead). */
#ifndef VY_GUEST_POWER_H
#define VY_GUEST_POWER_H

#include "guests/include/vy_guest.h"
#include "sys/syscall/os_syscall.h"

static inline os_syscall_t* vy_power__sc(uint16_t op) {
  os_syscall_t* sc = (os_syscall_t*)vy_syscall_buf();
  __builtin_memset(sc, 0, sizeof *sc);
  sc->hdr.group_id = VY_SYSCALL_GROUP_PWR;
  sc->hdr.oper_id = op;
  return sc;
}

/* The battery's state into *out; VY_PWR_OK or a VY_PWR_E_* (out's fields "not known" then). */
static inline int32_t vy_power_info(sc_pwr_info_t* out) {
  os_syscall_t* sc = vy_power__sc(VY_SC_PWR_INFO);
  vy_syscall();
  const sc_pwr_info_t* r = (const sc_pwr_info_t*)sc->arg_buff;
  if (out) __builtin_memcpy(out, r, sizeof *out);
  return r->result;
}

/* Take (on 1) or give back (on 0) a lock of a kind (VY_PWR_LOCK_SCREEN / _SYSTEM); VY_PWR_OK or a VY_PWR_E_*.
 * *held (may be NULL): the app's locks after the call, a bit (1 << kind) each. */
static inline int32_t vy_power_wakelock(uint8_t kind, int on, uint8_t* held) {
  os_syscall_t* sc = vy_power__sc(VY_SC_PWR_WAKELOCK);
  sc_pwr_wakelock_t* r = (sc_pwr_wakelock_t*)sc->arg_buff;
  r->kind = kind;
  r->on = on ? 1u : 0u;
  vy_syscall();
  if (held) *held = r->held;
  return r->result;
}

#endif
