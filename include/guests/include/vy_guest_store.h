/* vy_guest_store.h — the app's own small key-value storage (VY_SC_BASIC_STORE_*).
 *
 *   int n = vy_store_get("subs", buf, sizeof buf);   // the value's length, or < 0
 *   vy_store_put("subs", buf, len);                   // 0 ok; len 0 deletes
 *
 * Kept by the shell under the app's identity (no app sees another's), on flash
 * where the device has it, else for the session. Keys: 1..15 printable ASCII
 * bytes, no spaces. A value: 1..2040 bytes. Each app may keep 16 keys and 8 KB,
 * and write about two values a second sustained (bursts of 32): batch what
 * changes often (a set of read marks) into one value written now and then.
 * Errors (os_syscall.h): VY_STORE_E_NONE (no such key), _PERM (the app did
 * not declare VY_CAP_FS, or the user said no), _INVAL, _FULL, _BUSY (later),
 * _NOSTORE (this host keeps none). The app declares VY_CAP_FS in VY_APP_CAPS.
 */
#ifndef VY_GUEST_STORE_H
#define VY_GUEST_STORE_H

#include "guests/include/vy_guest.h"
#include "sys/syscall/os_syscall.h"

static inline uint32_t vy_store__klen(const char* k) { uint32_t n = 0; while (k && k[n] && n <= VY_STORE_KEY_MAX) n++; return n; }

static inline int32_t vy_store__op(uint16_t op, const char* key, void* buf, uint32_t len) {
  os_syscall_t* sc = (os_syscall_t*)vy_syscall_buf();
  sc->hdr.group_id = VY_SYSCALL_GROUP_BASIC;
  sc->hdr.oper_id  = op;
  sc_store_t* r = (sc_store_t*)sc->arg_buff;
  r->key_off = (uint32_t)(uintptr_t)key;
  r->key_len = (uint8_t)vy_store__klen(key);
  r->buf_off = (uint32_t)(uintptr_t)buf;
  r->buf_len = len;
  r->_pad[0] = r->_pad[1] = r->_pad[2] = 0;
  r->result  = VY_STORE_E_NOSTORE;
  vy_syscall();
  return r->result;
}
/* The value's whole length (at most cap bytes copied), or VY_STORE_E_*. */
static inline int32_t vy_store_get(const char* key, void* buf, uint32_t cap) { return vy_store__op(VY_SC_BASIC_STORE_GET, key, buf, cap); }
/* 0, or VY_STORE_E_*. len 0 deletes the key. */
static inline int32_t vy_store_put(const char* key, const void* buf, uint32_t len) { return vy_store__op(VY_SC_BASIC_STORE_PUT, key, (void*)buf, len); }
static inline int32_t vy_store_del(const char* key) { return vy_store__op(VY_SC_BASIC_STORE_PUT, key, 0, 0); }

#endif /* VY_GUEST_STORE_H */
