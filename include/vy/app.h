/* vy/app.h -- what every app is made with: its two entries, the calls of the system, its events (docs/guide.md).
 *
 *   void guest_entry(void)     once, when the app starts
 *   void event_handler(void)   each time something happened: the frame's turn, a touch, a timer, an answer
 *
 * In one file of the app only (it holds the buffer the system and the app talk through). */
#ifndef VY_APP_H
#define VY_APP_H
#include "sys/syscall/os_syscall.h"
#include "guests/include/vy_guest.h"
#endif
