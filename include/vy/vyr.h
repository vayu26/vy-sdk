/* vy/vyr.h -- the vyr toolkit by itself: a tree of nodes the system lays out and draws (docs/vyr.md). It is compiled into the
 * file that includes this: one file of the app only. */
#ifndef VY_VYR_H
#define VY_VYR_H
#include <stddef.h>
#include <stdint.h>
#include "vy/app.h"
#include "guests/include/libc_freestanding.h"
#include "kernel/peri/vy_input.h"          /* VY_KEY_* */
void _putchar(char c) { (void)c; }
#include "deps/printf/printf.c"            /* snprintf */
#define VYR_FREESTANDING 1
#define VYR_NO_STDIO     1
#define VYR_BUILD_ONLY   1                 /* the app builds the tree and routes the touch; the system does the rest */
#include "kernel/gui/retained/vyr_node.c"
#include "kernel/gui/retained/vyr_dirty.c"
#include "kernel/gui/retained/vyr_region.c"
#include "kernel/gui/retained/vyr_input.c"
#include "kernel/gui/retained/vyr_layout.c"
#include "kernel/gui/retained/vyr_widgets.h"

/* The tree's context to the system: call it once in guest_entry, when the first tree is built. */
static inline void vyr_app_register(vyr_ctx_t* c) {
  os_syscall_t* const sc = (os_syscall_t*)vy_syscall_buf();
  sc->hdr.group_id = VY_SYSCALL_GROUP_GUI;
  sc->hdr.oper_id = VY_SC_GUI_REGISTER_CTX;
  sc_gui_register_ctx_t* const q = (sc_gui_register_ctx_t*)sc->arg_buff;
  q->ctx_off = (uint32_t)(uintptr_t)c; q->guest_kind = VY_GUI_GUEST_VYR; q->req_flags = 0; q->result = 0;
  vy_syscall();
}
#endif
