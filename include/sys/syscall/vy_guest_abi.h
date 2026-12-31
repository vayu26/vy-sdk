#pragma once
#ifndef VY_GUEST_ABI_H
#define VY_GUEST_ABI_H

/*
 * vy_guest_abi.h — guest↔kernel protocol constants
 *
 * Zero dependencies beyond <stdint.h>. Include from:
 *   - Kernel code that needs to know the buffer offset or size
 *   - Guest SDK (guests/include/vy_guest.h) which adds the buffer
 *     declaration and accessor on top of these constants
 *
 * The kernel-side struct definitions (os_syscall_t and per-op layouts) live
 * in sys/syscall/os_syscall.h and are NOT visible to guests.
 */

#include <stdint.h>

/* Offset of the syscall buffer from the start of guest linear memory.
 * Enforced at link time: --global-base=0 for WASM guests places the data
 * segment (and therefore __vy_syscall_buf) at offset 0. The host uses this
 * as a compile-time constant: inst->mem + VY_SYSCALL_BUF_OFF. */
#define VY_SYSCALL_BUF_OFF  0u

/* Wire size of the syscall buffer. Must match sizeof(os_syscall_t). */
#define VY_SYSCALL_BUF_SIZE 64u

#endif /* VY_GUEST_ABI_H */
