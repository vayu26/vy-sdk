/* vy_guest_sysinfo.h -- what the system says of itself, for an app that shows it (VY_SC_BASIC_SYS_LINE, os_syscall.h):
 * the lines of Settings > About, one at a time.
 *
 *   char line[64];
 *   if (vy_sys_line(VY_SYS_SEC_DEVICE, 0, line, sizeof line) > 0) ...   // "Waveshare ESP32-S3-Touch-LCD-3.5"
 *
 * VY_SYS_SEC_DEVICE: 0 the board, 1 the chip, 2 its memory. VY_SYS_SEC_SYSTEM: 0 the build. VY_SYS_SEC_NET (the app
 * declares VY_CAP_NET): 0 the link ("Connected to <name>", "Wi-Fi is off", "No Wi-Fi on this device"), 1 its
 * strength. The answer is the line's length -- 0: this device does not know it --, or VY_SYS_E_ARG past a section's
 * last line, VY_SYS_E_PERM, VY_SYS_E_NOSYS (a system without the call: show nothing). */
#ifndef VY_GUEST_SYSINFO_H
#define VY_GUEST_SYSINFO_H

#include "guests/include/vy_guest.h"
#include "sys/syscall/os_syscall.h"

static inline int32_t vy_sys_line(uint8_t section, uint8_t index, char* out, uint16_t cap) {
  if (!out || !cap) return VY_SYS_E_ARG;
  out[0] = 0;
  os_syscall_t* sc = (os_syscall_t*)vy_syscall_buf();
  __builtin_memset(sc, 0, sizeof *sc);
  sc->hdr.group_id = VY_SYSCALL_GROUP_BASIC;
  sc->hdr.oper_id = VY_SC_BASIC_SYS_LINE;
  sc_sys_line_t* r = (sc_sys_line_t*)sc->arg_buff;
  r->section = section; r->index = index; r->buf_len = cap; r->buf_off = (uint32_t)(uintptr_t)out;
  r->result = VY_SYS_E_NOSYS;
  vy_syscall();
  return r->result;
}

#endif /* VY_GUEST_SYSINFO_H */
