/* vy_guest_file.h -- an app's own files on the memory card (the FS syscalls, os_syscall.h): a directory the system
 * keeps for the app, which no other app's calls reach.
 *
 *   #define VY_APP_CAPS (VY_CAP_BASELINE | VY_CAP_FS)       // before vy_guest.h
 *   vy_file_open("b1661.txt", VY_FS_O_WRITE, 601234);        // begun: the outcome comes as an event
 *   ...in event_handler: ev_fs_t ev; if (vy_file_event(sc, &ev)) -- ev.op says which call, ev.result its outcome
 *        OPEN: ev.result is the handle (0 ..) or a VY_FS_E_*; reading: ev.size is the file's length
 *   vy_file_write(h, bytes, n);   -> event: ev.result = n      vy_file_read(h, off, buf, n);  -> event: bytes in buf
 *   vy_file_close(h);             -> event: VY_FS_OK: a file written is the card's from here
 *   vy_file_drop(h);              a file being written, not kept
 *   vy_file_remove("b1661.txt");  vy_file_list(1) / vy_file_list(0): a name and a size an event, result 0: no more
 *   vy_file_info();               -> event: ev.size KiB the app's files take, ev.count files, ev.aux KiB free on the card
 *
 * Every call answers at once: VY_FS_OK means begun, and exactly one VY_EV_FS_DONE follows; anything else is the
 * refusal and nothing follows. Contract:
 *  - one call at a time: while one is in flight on the card another answers VY_FS_E_BUSY -- wait for its event (a
 *    call that needs nothing of the card is over when it returns; its event comes all the same, in its turn);
 *  - names: up to 8 of a-z 0-9 _ - and an extension of up to 3 ("b1661.txt"); a name is open once at a time;
 *  - a file opened for writing is new: bytes are added at its end, and it replaces one of the same name only when
 *    it is closed. Until then nothing of it is on the card: if the app closes, traps or the power goes, it is as if
 *    it was never begun, and the file it would have replaced is still there. Say its length at the open if it is
 *    known: room for all of it is found then, in one piece if there is one;
 *  - a READ or WRITE carries at most vy_file_max() bytes (4096; 0 on a system without the service). A WRITE's bytes
 *    are copied before the call returns; a READ's buffer is filled before its event -- keep it until then;
 *  - VY_FS_E_NOSPC: the card is full or the app has what it may have -- what was written so far can still be closed
 *    (kept) or dropped. VY_FS_E_IO: the card failed or was taken out; a file being written is lost;
 *  - VY_FS_E_NODEV: no card; VY_FS_E_NOSYS: a system without the service (offer no "save");
 *    VY_FS_E_PERM: the user declined storage; VY_FS_E_BUSY also while something else has the card to itself (a game
 *    playing from it): try later.
 *
 * By path (where vy_file_feat() has VY_FS_FEAT_PATHS, after a vy_file_info()): long names, folders, and with
 * VY_CAP_FS_READ (the user is asked) the whole card:
 *   vy_file_stat(VY_FS_SCOPE_CARD, "/Music/01 Song.mp3")   -> event: ev.size bytes, ev.aux mtime, ev.count attr | flags << 8
 *   vy_file_readdir(VY_FS_SCOPE_CARD, "/Music", buf, sizeof buf, cursor)
 *        -> event: ev.result records in buf (walk them with vy_file_dirent_next), ev.aux the next cursor, ev.count 1 at the end
 *   vy_file_openp(VY_FS_SCOPE_CARD, "/Music/01 Song.mp3")  -> event: as vy_file_open's; then vy_file_read / vy_file_close
 *   vy_file_card()                                          -> event: ev.size MiB, ev.aux MiB free, ev.name the card's label */
#ifndef VY_GUEST_FILE_H
#define VY_GUEST_FILE_H

#include "guests/include/vy_guest.h"
#include "sys/syscall/os_syscall.h"

static uint32_t __vy_file_max, __vy_file_feat;

static inline os_syscall_t* vy_file__sc(uint16_t op) {
  os_syscall_t* sc = (os_syscall_t*)vy_syscall_buf();
  __builtin_memset(sc, 0, sizeof *sc);
  sc->hdr.group_id = VY_SYSCALL_GROUP_FS;
  sc->hdr.oper_id = op;
  return sc;
}
static inline uint32_t vy_file__len(const char* s) { uint32_t n = 0; while (s && s[n]) n++; return n; }

/* A file opened to read (VY_FS_O_READ), or begun (VY_FS_O_WRITE; size_hint: its length if known, else 0). */
static inline int32_t vy_file_open(const char* name, uint8_t flags, uint32_t size_hint) {
  os_syscall_t* sc = vy_file__sc(VY_SC_FS_OPEN);
  sc_fs_open_t* r = (sc_fs_open_t*)sc->arg_buff;
  r->name_off = (uint32_t)(uintptr_t)name;
  r->name_len = (uint16_t)vy_file__len(name);
  r->flags = flags;
  r->size_hint = size_hint;
  r->result = VY_FS_E_NOSYS;
  vy_syscall();
  return r->result;
}
static inline int32_t vy_file__rw(uint16_t op, int32_t handle, uint32_t off, const void* buf, uint32_t len) {
  os_syscall_t* sc = vy_file__sc(op);
  sc_fs_rw_t* r = (sc_fs_rw_t*)sc->arg_buff;
  r->handle = handle;
  r->off = off;
  r->buf_off = (uint32_t)(uintptr_t)buf;
  r->len = len;
  r->result = VY_FS_E_NOSYS;
  vy_syscall();
  return r->result;
}
/* len bytes from the file's byte `off` into buf (the event: how many, fewer at the file's end). */
static inline int32_t vy_file_read(int32_t handle, uint32_t off, void* buf, uint32_t len) { return vy_file__rw(VY_SC_FS_READ, handle, off, buf, len); }
/* len bytes added at the file's end. */
static inline int32_t vy_file_write(int32_t handle, const void* buf, uint32_t len) { return vy_file__rw(VY_SC_FS_WRITE, handle, 0, buf, len); }
static inline int32_t vy_file__close(int32_t handle, uint32_t flags) {
  os_syscall_t* sc = vy_file__sc(VY_SC_FS_CLOSE);
  sc_fs_close_t* r = (sc_fs_close_t*)sc->arg_buff;
  r->handle = handle;
  r->flags = flags;
  r->result = VY_FS_E_NOSYS;
  vy_syscall();
  return r->result;
}
/* Let go; a file being written is made the card's (the event says whether it was). */
static inline int32_t vy_file_close(int32_t handle) { return vy_file__close(handle, 0); }
/* A file being written, not kept. */
static inline int32_t vy_file_drop(int32_t handle) { return vy_file__close(handle, VY_FS_CLOSE_F_DROP); }
/* ── long writes ── (where vy_file_feat() & VY_FS_FEAT_SYNC: a system before them traps on these)
 * A file being written made the card's as far as it is, kept open for more: a recording survives a cut from here
 * (the event: VY_FS_OK). Its close later is a last sync. */
static inline int32_t vy_file_sync(int32_t handle) {
  os_syscall_t* sc = vy_file__sc(VY_SC_FS_SYNC);
  sc_fs_close_t* r = (sc_fs_close_t*)sc->arg_buff;
  r->handle = handle;
  r->flags = 0;
  r->result = VY_FS_E_NOSYS;
  vy_syscall();
  return r->result;
}
/* len bytes a file being written already has, changed from its byte `off` (a header filled in at the end; the event:
 * len). */
static inline int32_t vy_file_pwrite(int32_t handle, uint32_t off, const void* buf, uint32_t len) { return vy_file__rw(VY_SC_FS_PWRITE, handle, off, buf, len); }
static inline int32_t vy_file_remove(const char* name) {
  os_syscall_t* sc = vy_file__sc(VY_SC_FS_REMOVE);
  sc_fs_name_t* r = (sc_fs_name_t*)sc->arg_buff;
  r->name_off = (uint32_t)(uintptr_t)name;
  r->name_len = (uint16_t)vy_file__len(name);
  r->result = VY_FS_E_NOSYS;
  vy_syscall();
  return r->result;
}
/* The next file's name and size (first: from the first again). The event's result: 1 a file, 0 no more. */
static inline int32_t vy_file_list(int first) {
  os_syscall_t* sc = vy_file__sc(VY_SC_FS_LIST);
  sc_fs_list_t* r = (sc_fs_list_t*)sc->arg_buff;
  r->flags = first ? VY_FS_LIST_F_FIRST : 0u;
  r->result = VY_FS_E_NOSYS;
  vy_syscall();
  return r->result;
}
/* What the app's files take and the card's room (by event); also learns vy_file_max(). */
static inline int32_t vy_file_info(void) {
  os_syscall_t* sc = vy_file__sc(VY_SC_FS_INFO);
  sc_fs_info_t* r = (sc_fs_info_t*)sc->arg_buff;
  r->result = VY_FS_E_NOSYS;
  r->max = 0;
  r->feat = 0;   /* (a system that predates it leaves it as it is) */
  vy_syscall();
  __vy_file_max = r->max;
  __vy_file_feat = r->feat;
  return r->result;
}
/* The bytes a read or a write carries at most: known after a vy_file_info() (0: none made, or no service). */
static inline uint32_t vy_file_max(void) { return __vy_file_max; }
/* What the system's file service has: VY_FS_FEAT_*, known after a vy_file_info() or a vy_file_feat_query() (0 before). */
static inline uint32_t vy_file_feat(void) { return __vy_file_feat; }
/* What the service has, asked at once (VY_FS_FEAT_*; also learns vy_file_max()): nothing begun, nothing made on the
 * card. A system that predates the question begins an INFO -- its event comes, and makes the app's directory. */
static inline uint32_t vy_file_feat_query(void) {
  os_syscall_t* sc = vy_file__sc(VY_SC_FS_INFO);
  sc_fs_info_t* r = (sc_fs_info_t*)sc->arg_buff;
  r->result = VY_FS_E_NOSYS;
  r->max = 0;
  r->feat = 0;
  r->flags = VY_FS_INFO_F_FEAT;
  vy_syscall();
  __vy_file_max = r->max;
  __vy_file_feat = r->result == VY_FS_OK || r->result == VY_FS_E_PERM ? r->feat : 0u;
  return __vy_file_feat;
}

/* ── by path ── (call only where vy_file_feat() & VY_FS_FEAT_PATHS: a system before them traps on these) */
static inline int32_t vy_file__path(uint16_t op, uint8_t scope, const char* path, uint8_t flags, void* buf, uint32_t buf_len, uint32_t arg) {
  os_syscall_t* sc = vy_file__sc(op);
  sc_fs_path_t* r = (sc_fs_path_t*)sc->arg_buff;
  r->size = (uint16_t)sizeof *r;
  r->scope = scope;
  r->flags = flags;
  r->path_off = (uint32_t)(uintptr_t)path;
  r->path_len = (uint16_t)vy_file__len(path);
  r->buf_off = (uint32_t)(uintptr_t)buf;
  r->buf_len = buf_len;
  r->arg = arg;
  r->result = VY_FS_E_NOSYS;
  vy_syscall();
  return r->result;
}
/* What a path is (the event: size, mtime, attr | flags << 8). */
static inline int32_t vy_file_stat(uint8_t scope, const char* path) { return vy_file__path(VY_SC_FS_STAT, scope, path, 0, 0, 0, 0); }
/* A directory's entries from `cursor` (0: the first) into buf: records of vy_fs_dirent_t (the event: how many,
 * ev.aux the cursor to go on from, ev.count 1 when there are no more). */
static inline int32_t vy_file_readdir(uint8_t scope, const char* path, void* buf, uint32_t len, uint32_t cursor) { return vy_file__path(VY_SC_FS_READDIR, scope, path, 0, buf, len, cursor); }
/* A file opened to read by its path (the event: the handle, ev.size its length). */
static inline int32_t vy_file_openp(uint8_t scope, const char* path) { return vy_file__path(VY_SC_FS_OPENP, scope, path, VY_FS_O_READ, 0, 0, 0); }
/* The card: its size, its room, its label. */
static inline int32_t vy_file_card(void) { return vy_file__path(VY_SC_FS_CARD, VY_FS_SCOPE_CARD, 0, 0, 0, 0, 0); }
/* ── by path, changing the card ── (where vy_file_feat() & VY_FS_FEAT_WRITE; in the card's scope VY_CAP_FS_CARD) */
/* A directory made. */
static inline int32_t vy_file_mkdir(uint8_t scope, const char* path) { return vy_file__path(VY_SC_FS_MKDIR, scope, path, 0, 0, 0, 0); }
/* A file, or a directory with nothing in it, removed. */
static inline int32_t vy_file_unlink(uint8_t scope, const char* path) { return vy_file__path(VY_SC_FS_UNLINK, scope, path, 0, 0, 0, 0); }
/* Moved to `to` (the same directory: renamed). */
static inline int32_t vy_file_rename(uint8_t scope, const char* from, const char* to) {
  return vy_file__path(VY_SC_FS_RENAME, scope, from, 0, (void*)(uintptr_t)to, vy_file__len(to), 0);
}
/* A file begun by its path (size_hint: its length if known): the event's handle takes vy_file_write, then
 * vy_file_close makes it the card's (replacing one of its name). */
static inline int32_t vy_file_create(uint8_t scope, const char* path, uint32_t size_hint) { return vy_file__path(VY_SC_FS_OPENP, scope, path, VY_FS_O_WRITE, 0, 0, size_hint); }
/* The record at *off of a READDIR's `bytes` (the event's ev.size), *off moved to the next; 0 after the last. */
static inline const vy_fs_dirent_t* vy_file_dirent_next(const void* buf, uint32_t bytes, uint32_t* off) {
  if (*off + (uint32_t)sizeof(vy_fs_dirent_t) > bytes) return 0;
  const vy_fs_dirent_t* e = (const vy_fs_dirent_t*)(const void*)((const uint8_t*)buf + *off);
  if (e->rec_len < sizeof(vy_fs_dirent_t) || *off + e->rec_len > bytes) return 0;
  *off += e->rec_len;
  return e;
}

/* ── open with ── (where vy_file_feat() & VY_FS_FEAT_OPEN: a system before it traps on these)
 * The file at `path` (VY_FS_SCOPE_CARD, or the app's VY_FS_SCOPE_DOCS) handed to the app that opens its kind, which
 * the system launches or brings to the front (the event: VY_FS_OK; VY_FS_E_NOAPP: no app opens it). */
static inline int32_t vy_file_send(uint8_t scope, const char* path) { return vy_file__path(VY_SC_FS_SEND, scope, path, 0, 0, 0, 0); }
/* The file handed to this app, once (at its start, and when it comes to the front): its card path into buf (cap
 * bytes, NUL-terminated), *size its length. VY_FS_OK, or VY_FS_E_NOENT: none. At once, no event. Then
 * vy_file_openp(VY_FS_SCOPE_GRANT, "/") reads it (the path not looked at). */
static inline int32_t vy_file_arg(char* buf, uint32_t cap, uint32_t* size) {
  os_syscall_t* sc = vy_file__sc(VY_SC_FS_ARG);
  sc_fs_path_t* r = (sc_fs_path_t*)sc->arg_buff;
  r->size = (uint16_t)sizeof *r;
  r->scope = VY_FS_SCOPE_GRANT;
  r->buf_off = (uint32_t)(uintptr_t)buf;
  r->buf_len = cap;
  r->arg = 0;
  r->result = VY_FS_E_NOSYS;
  vy_syscall();
  if (size) *size = r->result == VY_FS_OK ? r->arg : 0u;
  return r->result;
}

/* In event_handler: is the event in the syscall buffer a file call's outcome? Copies it out (the buffer is the one
 * every syscall uses: read it before making one). */
static inline int vy_file_event(const os_syscall_t* sc, ev_fs_t* out) {
  if (sc->hdr.group_id != VY_SYSCALL_GROUP_FS || sc->hdr.oper_id != VY_EV_FS_DONE) return 0;
  if (out) __builtin_memcpy(out, sc->arg_buff, sizeof *out);
  return 1;
}

#endif
