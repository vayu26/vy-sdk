/* vy_guest_loc.h -- where the device is (os_syscall.h's LOC group): the system's latest fix, for an app with
 * VY_CAP_LOCATION (the user is asked).
 *
 *   #define VY_APP_CAPS (VY_CAP_BASELINE | VY_CAP_LOCATION)   // before vy_guest.h
 *   sc_loc_t l;
 *   if (vy_loc_get(&l) == VY_LOC_OK) ... l.lat_e7, l.lon_e7 (degrees x 10^7), within l.acc_m metres, l.age_ms old
 *
 * VY_LOC_E_NONE: no fix yet (ask again later: the network may not be up); VY_LOC_E_PERM: declined;
 * VY_LOC_E_NOSYS: a system without the service. The call is cheap: nothing leaves the device for it. */
#ifndef VY_GUEST_LOC_H
#define VY_GUEST_LOC_H

#include "guests/include/vy_guest.h"
#include "sys/syscall/os_syscall.h"

static inline int32_t vy_loc_get(sc_loc_t* out) {
  os_syscall_t* sc = (os_syscall_t*)vy_syscall_buf();
  __builtin_memset(sc, 0, sizeof *sc);
  sc->hdr.group_id = VY_SYSCALL_GROUP_LOC;
  sc->hdr.oper_id = VY_SC_LOC_GET;
  sc_loc_t* r = (sc_loc_t*)sc->arg_buff;
  r->result = VY_LOC_E_NOSYS;
  vy_syscall();
  if (out) __builtin_memcpy(out, r, sizeof *out);
  return r->result;
}

#endif
