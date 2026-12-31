#ifndef VY_GUEST_LOG_H
#define VY_GUEST_LOG_H
/* vy_guest_log.h — printf-style console logging for guests, via the
 * VY_SC_BASIC_LOG_WRITE syscall. Opt-in so shipping guests pay nothing:
 *
 *   #define VY_GUEST_LOG 1            // BEFORE this include (0/absent = off)
 *   #include "guests/include/vy_guest_log.h"
 *   ...
 *   VY_LOG("spawned car lane=%d v*100=%d", lane, (int)(v * 100));
 *
 * Notes:
 *  - include AFTER vy_guest.h + os_syscall.h (uses vy_syscall_buf/vy_syscall).
 *  - vendors deps/printf (float-free printf) into the single guest TU; adds
 *    a few KB of code — that's why it's compile-time gated.
 *  - vy_log() CLOBBERS the shared 32-byte syscall buffer: snapshot the tick
 *    before logging mid-frame (see the draw-IR submission-boundary notes).
 *  - the format buffer is static (the host reads it from guest memory by
 *    offset after the syscall returns — a stack buffer would be stale).
 */

#if defined(VY_GUEST_LOG) && VY_GUEST_LOG

#include <stdarg.h>
void _putchar(char c) { (void)c; }            /* deps/printf char sink (unused) */
#include "deps/printf/printf.c"

static void vy_log(const char* fmt, ...) {
  static char vy_log_buf[128];
  va_list ap;
  va_start(ap, fmt);
  int n = vsnprintf(vy_log_buf, sizeof vy_log_buf, fmt, ap);
  va_end(ap);
  if (n <= 0) return;
  if ((size_t)n >= sizeof vy_log_buf) n = (int)sizeof vy_log_buf - 1;
  os_syscall_t* sc = (os_syscall_t*)vy_syscall_buf();
  sc->hdr.group_id = VY_SYSCALL_GROUP_BASIC;
  sc->hdr.oper_id  = VY_SC_BASIC_LOG_WRITE;
  sc_log_write_t* req = (sc_log_write_t*)sc->arg_buff;
  req->buf_off = (uint32_t)(uintptr_t)vy_log_buf;
  req->len     = (uint32_t)n;
  req->result  = 0;
  vy_syscall();
}
#define VY_LOG(fmt, ...) vy_log("[%s] " fmt, __FUNCTION__, ##__VA_ARGS__)

#else  /* logging disabled — zero footprint */

#define vy_log(...) ((void)0)
#define VY_LOG(...) ((void)0)

#endif
#endif /* VY_GUEST_LOG_H */
