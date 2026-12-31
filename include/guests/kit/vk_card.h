/* vk_card.h -- an app's memory-card calls taking turns (guests/include/vy_guest_file.h allows one call in flight):
 * a whole file read into a buffer or written from one, a folder made, a file removed or renamed, a path looked at, a
 * directory's records read -- and a turn for a caller's own calls (a player reading a track a piece at a time).
 * vk_app.h first; the app declares VY_CAP_FS (its own files), VY_CAP_FS_READ / VY_CAP_FS_CARD (the whole card).
 *
 *   static vk_cjob_t j;
 *   vk_card_read(&j, VY_FS_SCOPE_APP, "/wiki/a1b2c3d4.art", buf, sizeof buf, on_done, user);
 *   event_handler: if (vk_card_event()) return;   frames and timers: vk_card_tick();
 *   on_done(j, result, n): result VY_FS_OK (n bytes; VK_CARD_E_BIG: the file was longer than the buffer, its first
 *                          n bytes read) or a VY_FS_E_*
 *
 * In pieces (no buffer of the whole file in between -- a document saved from, and read back into, the arrays it is
 * kept in):
 *   static vk_cseg_t seg[3] = { { head, sizeof head }, { text, text_n }, { runs, runs_n } };
 *   vk_card_writev(&j, scope, path, seg, 3, on_done, user);          // the pieces one after another, as one file
 *   vk_card_readv(&j, scope, path, seg, 3, on_first, on_done, user); // the file into the pieces in turn; with
 *                         // on_first: only the first piece is read, then on_first(&j) -- it sets the other pieces'
 *                         // sizes from what the first says (1), or stops the job (0: on_done gets VK_CARD_E_HEAD)
 * The pieces (and the array) are the caller's until on_done or vk_card_cancel. A write's bytes are taken as each
 * call is made; a read's arrive with its event -- one may still land after the job was dropped, until
 * vk_card_dropped_out() is false.
 *
 * A job is the caller's (static) until its on_done; its path is copied. It may be dropped (vk_card_cancel) or
 * started again at any time: a call of its still out and a file it had open are the kit's to see off. Jobs go in priority order (0 first: a player
 * that must not starve), one call each per turn, round robin within a priority: a long write does not hold a
 * listing back for its whole length. A call the system refuses for being busy (another app has the card to itself)
 * is tried again on the next tick. Paths need VY_FS_FEAT_PATHS (asked once at the first job; without it an app-scope
 * job takes the name after the path's last '/', which must then be 8.3, and card-scope jobs fail VY_FS_E_NOSYS). */
#ifndef VK_CARD_H
#define VK_CARD_H

#include "guests/include/vy_guest_file.h"

#define VK_CARD_PATH 192
#define VK_CARD_E_BIG 1       /* (a result > 0: read whole up to the buffer, the file longer) */
#define VK_CARD_E_HEAD 2      /* (a result > 0: readv's on_first said no) */
typedef struct { uint8_t* p; uint32_t n; } vk_cseg_t;

enum { VK_CJ_READ = 1, VK_CJ_WRITE, VK_CJ_UNLINK, VK_CJ_MKDIR, VK_CJ_STAT, VK_CJ_READDIR, VK_CJ_RENAME, VK_CJ_TURN };

typedef struct vk_cjob_s vk_cjob_t;
typedef void (*vk_card_done_fn)(vk_cjob_t* j, int32_t result, uint32_t n);
struct vk_cjob_s {
  uint8_t   kind, scope, prio, step;
  uint8_t*  buf;              /* READ: into / WRITE: from / READDIR: the records into                       */
  uint32_t  cap;              /* READ: buf's size / WRITE: the bytes / READDIR: buf's size                  */
  uint32_t  cursor;           /* READDIR: where to go on (0: the start); after: ev.aux, the next cursor     */
  vk_card_done_fn done;
  void*     user;
  /* TURN: the caller's calls. turn(j) makes exactly one file call and returns its result (VY_FS_OK: begun --
   * its event goes to on_ev), or VK_CARD_IDLE when it has none to make now (vk_card_kick() when it has),
   * or VK_CARD_END when it is done for good. */
  int32_t (*turn)(vk_cjob_t* j);
  void    (*on_ev)(vk_cjob_t* j, const ev_fs_t* ev);
  /* where it is */
  vk_cseg_t* seg;            /* readv / writev: the pieces (NULL: buf, cap)                                 */
  uint8_t   nseg, headed;     /* ... how many; readv: on_first was asked                                     */
  int     (*on_first)(vk_cjob_t* j);
  int32_t   fh;
  uint32_t  at, size, asked;  /* (asked: the bytes the read in flight asked for)                             */
  ev_fs_t   ev;               /* the last event (STAT: size, aux mtime, count attr; READDIR: size bytes, aux cursor, count 1 at the end) */
  char      path[VK_CARD_PATH];
  char      path2[VK_CARD_PATH];   /* RENAME: to */
  vk_cjob_t* next;
  uint8_t   queued, idle;
};
#define VK_CARD_IDLE ((int32_t)0x7FFF0001)
#define VK_CARD_END  ((int32_t)0x7FFF0002)

static vk_cjob_t* vk__cq;          /* the jobs, in priority order */
static vk_cjob_t* vk__cfly;        /* the job whose call is in flight */
static vk_cjob_t* vk__clast;       /* the job that had the last turn (round robin) */
static uint8_t     vk__cfeat_asked, vk__crefused;
/* What a dropped job leaves: a call of its still out -- vk__cgone stands in for it until the event (the job itself
 * is the caller's again at once) -- and files left open, shut when the card is next free. */
static vk_cjob_t  vk__cgone;
static struct { int32_t fh; uint8_t write; } vk__corph[6];
static uint8_t     vk__corph_n;
static uint32_t    vk_card_calls;   /* calls made (a test reads it) */

static void vk__ccopy(char* d, const char* s) {
  uint32_t i = 0;
  if (s) for (; s[i] && i + 1 < VK_CARD_PATH; i++) d[i] = s[i];
  d[i] = 0;
}
static inline bool vk_card_paths(void) {
  if (!vk__cfeat_asked) { vk__cfeat_asked = 1; vy_file_feat_query(); }
  return (vy_file_feat() & VY_FS_FEAT_PATHS) != 0;
}
static inline uint32_t vk__cmax(void) { const uint32_t m = vy_file_max(); return m ? m : 4096u; }
static const char* vk__cbase(const char* p) { const char* b = p; for (; *p; p++) if (*p == '/') b = p + 1; return b; }

static void vk__cunlink(vk_cjob_t* j) {
  for (vk_cjob_t** pp = &vk__cq; *pp; pp = &(*pp)->next)
    if (*pp == j) { *pp = j->next; break; }
  j->next = 0; j->queued = 0;
  if (vk__clast == j) vk__clast = 0;
}
static void vk__cfinish(vk_cjob_t* j, int32_t result, uint32_t n) {
  vk__cunlink(j);
  if (j->done) j->done(j, result, n);
}
/* The job let go of where it is: a call of its out is the stand-in's from here, a file it has open is shut later. */
static void vk__cdrop(vk_cjob_t* j) {
  const int rw = j->kind == VK_CJ_READ || j->kind == VK_CJ_WRITE;
  if (j->queued) vk__cunlink(j);
  if (vk__cfly == j) {
    vk__cgone = *j; vk__cgone.step = 0xFF; vk__cgone.queued = 0; vk__cgone.next = 0;
    vk__cfly = &vk__cgone;
  } else if (rw && j->fh >= 0 && j->step != 0xFF) {
    if (vk__corph_n < sizeof vk__corph / sizeof vk__corph[0]) { vk__corph[vk__corph_n].fh = j->fh; vk__corph[vk__corph_n].write = j->kind == VK_CJ_WRITE; vk__corph_n++; }
  }
  j->fh = -1; j->step = 0;
}
static inline uint32_t vk__ctotal(const vk_cjob_t* j) { uint32_t n = 0; for (uint8_t i = 0; i < j->nseg; i++) n += j->seg[i].n; return n; }
/* Byte `at` of the job's data: where it is, and how many bytes lie there in one piece. */
static uint8_t* vk__cat(const vk_cjob_t* j, uint32_t at, uint32_t* room) {
  if (!j->seg) { *room = j->cap - at; return j->buf + at; }
  for (uint8_t i = 0; i < j->nseg; i++) {
    if (at < j->seg[i].n) { *room = j->seg[i].n - at; return j->seg[i].p + at; }
    at -= j->seg[i].n;
  }
  *room = 0;
  return 0;
}
static void vk_card_go(vk_cjob_t* j) {
  if (j->kind == VK_CJ_TURN) { if (j->queued) vk__cunlink(j); }   /* (a caller's own calls: one of them out is still its to hear of) */
  else if (j->queued || vk__cfly == j) vk__cdrop(j);
  j->step = 0; j->fh = -1; j->at = 0; j->size = 0; j->asked = 0; j->headed = 0; j->idle = 0; j->queued = 1; j->next = 0;
  vk_cjob_t** pp = &vk__cq;
  while (*pp && (*pp)->prio <= j->prio) pp = &(*pp)->next;
  j->next = *pp; *pp = j;
}
static void vk__cprep(vk_cjob_t* j, uint8_t kind, uint8_t scope, const char* path, vk_card_done_fn done, void* user) {
  j->kind = kind; j->scope = scope; j->done = done; j->user = user;
  if (!j->prio) j->prio = 2;   /* (file jobs after a priority-0 player, unless the caller chose) */
  j->seg = 0; j->nseg = 0; j->on_first = 0;
  vk__ccopy(j->path, path);
}

/* ── the jobs ── */
static void vk_card_read(vk_cjob_t* j, uint8_t scope, const char* path, void* buf, uint32_t cap, vk_card_done_fn done, void* user) {
  vk__cprep(j, VK_CJ_READ, scope, path, done, user); j->buf = (uint8_t*)buf; j->cap = cap; vk_card_go(j);
}
static void vk_card_write(vk_cjob_t* j, uint8_t scope, const char* path, const void* data, uint32_t n, vk_card_done_fn done, void* user) {
  vk__cprep(j, VK_CJ_WRITE, scope, path, done, user); j->buf = (uint8_t*)(uintptr_t)data; j->cap = n; vk_card_go(j);
}
/* The file read into the pieces in turn / written from them (see the top). */
static void vk_card_readv(vk_cjob_t* j, uint8_t scope, const char* path, vk_cseg_t* seg, uint8_t nseg, int (*on_first)(vk_cjob_t*), vk_card_done_fn done, void* user) {
  vk__cprep(j, VK_CJ_READ, scope, path, done, user);
  j->seg = seg; j->nseg = nseg; j->on_first = on_first; j->buf = 0;
  j->cap = on_first && nseg ? seg[0].n : vk__ctotal(j);
  vk_card_go(j);
}
static void vk_card_writev(vk_cjob_t* j, uint8_t scope, const char* path, vk_cseg_t* seg, uint8_t nseg, vk_card_done_fn done, void* user) {
  vk__cprep(j, VK_CJ_WRITE, scope, path, done, user);
  j->seg = seg; j->nseg = nseg; j->buf = 0; j->cap = vk__ctotal(j);
  vk_card_go(j);
}
static void vk_card_unlink(vk_cjob_t* j, uint8_t scope, const char* path, vk_card_done_fn done, void* user) {
  vk__cprep(j, VK_CJ_UNLINK, scope, path, done, user); vk_card_go(j);
}
static void vk_card_mkdir(vk_cjob_t* j, uint8_t scope, const char* path, vk_card_done_fn done, void* user) {
  vk__cprep(j, VK_CJ_MKDIR, scope, path, done, user); vk_card_go(j);
}
static void vk_card_stat(vk_cjob_t* j, uint8_t scope, const char* path, vk_card_done_fn done, void* user) {
  vk__cprep(j, VK_CJ_STAT, scope, path, done, user); vk_card_go(j);
}
/* One page of a directory's records into buf (walk them with vy_file_dirent_next over n bytes); j->ev.aux is the
 * cursor for the next page, j->ev.count 1 once there are no more. */
static void vk_card_readdir(vk_cjob_t* j, uint8_t scope, const char* path, void* buf, uint32_t cap, uint32_t cursor, vk_card_done_fn done, void* user) {
  vk__cprep(j, VK_CJ_READDIR, scope, path, done, user); j->buf = (uint8_t*)buf; j->cap = cap; j->cursor = cursor; vk_card_go(j);
}
static void vk_card_rename(vk_cjob_t* j, uint8_t scope, const char* from, const char* to, vk_card_done_fn done, void* user) {
  vk__cprep(j, VK_CJ_RENAME, scope, from, done, user); vk__ccopy(j->path2, to); vk_card_go(j);
}
/* A caller's own calls, a turn at a time (see turn / on_ev); done(j, VY_FS_OK, 0) when its turn says VK_CARD_END. */
static void vk_card_turns(vk_cjob_t* j, uint8_t prio, int32_t (*turn)(vk_cjob_t*), void (*on_ev)(vk_cjob_t*, const ev_fs_t*), vk_card_done_fn done, void* user) {
  j->kind = VK_CJ_TURN; j->prio = prio; j->turn = turn; j->on_ev = on_ev; j->done = done; j->user = user; j->path[0] = 0;
  vk_card_go(j);
}
/* A TURN job that said VK_CARD_IDLE has a call to make again. */
static inline void vk_card_kick(vk_cjob_t* j) { j->idle = 0; }
/* Drop a job: no on_done. A call of its out is seen off by the kit (its event swallowed, what it opened shut; a
 * file being written is not kept), a file it had open shut when the card is next free. The job is the caller's again
 * at once. */
static void vk_card_cancel(vk_cjob_t* j) {
  if (!j->queued && vk__cfly != j) return;
  vk__cdrop(j);
}
static inline bool vk_card_busy(void) { return vk__cq != 0 || vk__cfly != 0 || vk__corph_n != 0; }
/* A dropped job's call is still out: a read of its may yet land in the memory it was given. */
static inline bool vk_card_dropped_out(void) { return vk__cfly == &vk__cgone; }

/* One call for j: VY_FS_OK (begun), VK_CARD_IDLE, VK_CARD_END, or a refusal. */
static int32_t vk__cstep(vk_cjob_t* j) {
  const bool paths = vk_card_paths();
  if (!paths && j->kind != VK_CJ_TURN && (j->scope != VY_FS_SCOPE_APP ||
                                           (j->kind != VK_CJ_READ && j->kind != VK_CJ_WRITE && j->kind != VK_CJ_UNLINK)))
    return VY_FS_E_NOSYS;
  switch (j->kind) {
    case VK_CJ_READ:
      if (j->step == 0) return paths ? vy_file_openp(j->scope, j->path) : vy_file_open(vk__cbase(j->path), VY_FS_O_READ, 0);
      if (j->step == 1) {
        const uint32_t want = j->size < j->cap ? j->size : j->cap;
        if (j->at >= want) return vy_file_close(j->fh);
        uint32_t room = 0;
        uint8_t* to = vk__cat(j, j->at, &room);
        uint32_t n = want - j->at < vk__cmax() ? want - j->at : vk__cmax();
        if (n > room) n = room;               /* (a piece's end: the next call goes on in the next) */
        if (!to || !n) return VY_FS_E_IO;
        j->asked = n;
        return vy_file_read(j->fh, j->at, to, n);
      }
      return VY_FS_E_IO;
    case VK_CJ_WRITE:
      if (j->step == 0) return paths ? vy_file_create(j->scope, j->path, j->cap) : vy_file_open(vk__cbase(j->path), VY_FS_O_WRITE, j->cap);
      if (j->step == 1) {
        if (j->at >= j->cap) return vy_file_close(j->fh);
        uint32_t room = 0;
        uint8_t* from = vk__cat(j, j->at, &room);
        uint32_t n = j->cap - j->at < vk__cmax() ? j->cap - j->at : vk__cmax();
        if (n > room) n = room;
        if (!from || !n) return VY_FS_E_IO;
        return vy_file_write(j->fh, from, n);
      }
      return VY_FS_E_IO;
    case VK_CJ_UNLINK: return paths ? vy_file_unlink(j->scope, j->path) : vy_file_remove(vk__cbase(j->path));
    case VK_CJ_MKDIR:  return vy_file_mkdir(j->scope, j->path);
    case VK_CJ_STAT:   return vy_file_stat(j->scope, j->path);
    case VK_CJ_READDIR: return vy_file_readdir(j->scope, j->path, j->buf, j->cap, j->cursor);
    case VK_CJ_RENAME: return vy_file_rename(j->scope, j->path, j->path2);
    case VK_CJ_TURN:   return j->turn(j);
  }
  return VY_FS_E_IO;
}
/* The job over with its file still open: the file shut (a file being written not kept) by the stand-in or among the
 * files left open -- the job is the caller's again before its on_done. */
static void vk__cshut(vk_cjob_t* j) {
  const int32_t fh = j->fh;
  const int wr = j->kind == VK_CJ_WRITE;
  vk__cunlink(j);
  j->fh = -1; j->step = 0;
  if (fh < 0) return;
  if (!vk__cfly && (wr ? vy_file_drop(fh) : vy_file_close(fh)) == VY_FS_OK) {
    vk__cgone.kind = 0; vk__cgone.step = 0xFF; vk__cgone.fh = -1;   /* (that close's event: swallowed) */
    vk__cfly = &vk__cgone;
    return;
  }
  if (vk__corph_n < sizeof vk__corph / sizeof vk__corph[0]) { vk__corph[vk__corph_n].fh = fh; vk__corph[vk__corph_n].write = (uint8_t)wr; vk__corph_n++; }
}
/* Its call's event. */
static void vk__cevent(vk_cjob_t* j, const ev_fs_t* ev) {
  j->ev = *ev;
  if (j->step == 0xFF) {                           /* dropped (the stand-in): what this call opened shut, quietly */
    if ((j->kind == VK_CJ_READ || j->kind == VK_CJ_WRITE) && ev->op != VY_SC_FS_CLOSE) {
      const int opened = j->fh < 0;                /* (the call out was its open: the handle is the event's) */
      const int32_t fh = opened ? ev->result : j->fh;
      const int wr = j->kind == VK_CJ_WRITE;
      j->kind = 0; j->fh = -1;
      if (fh >= 0) {
        if ((wr ? vy_file_drop(fh) : vy_file_close(fh)) == VY_FS_OK) vk__cfly = j;   /* (its event: swallowed) */
        else if (vk__corph_n < sizeof vk__corph / sizeof vk__corph[0]) { vk__corph[vk__corph_n].fh = fh; vk__corph[vk__corph_n].write = (uint8_t)wr; vk__corph_n++; }
      }
    }
    return;
  }
  switch (j->kind) {
    case VK_CJ_READ:
    case VK_CJ_WRITE:
      if (j->step == 0) {
        if (ev->result < 0) { vk__cfinish(j, ev->result, 0); return; }
        j->fh = ev->result; j->size = j->kind == VK_CJ_READ ? ev->size : j->cap; j->step = 1; return;
      }
      if (ev->op == VY_SC_FS_CLOSE) {
        const uint32_t n = j->kind == VK_CJ_READ ? (j->size < j->cap ? j->size : j->cap) : j->cap;
        vk__cfinish(j, ev->result < 0 ? ev->result : (j->kind == VK_CJ_READ && j->size > j->cap ? VK_CARD_E_BIG : VY_FS_OK), n);
        return;
      }
      if (ev->result <= 0) {                       /* a failed read or write: the file let go, the job over */
        vk__cshut(j);
        if (j->done) j->done(j, ev->result < 0 ? ev->result : VY_FS_E_IO, j->at);
        return;
      }
      j->at += (uint32_t)ev->result;
      if (j->kind == VK_CJ_READ && (uint32_t)ev->result < j->asked && j->at < (j->size < j->cap ? j->size : j->cap)) j->size = j->at;   /* (shorter than said) */
      if (j->kind == VK_CJ_READ && j->on_first && !j->headed && j->nseg && j->at >= j->seg[0].n) {   /* the first piece is in */
        j->headed = 1;
        if (!j->on_first(j)) { const uint32_t n = j->at; vk__cshut(j); if (j->done) j->done(j, VK_CARD_E_HEAD, n); return; }
        j->cap = vk__ctotal(j);
      }
      return;
    case VK_CJ_TURN:
      if (j->on_ev) j->on_ev(j, ev);
      return;
    default:
      vk__cfinish(j, ev->result < 0 ? ev->result : VY_FS_OK, j->kind == VK_CJ_READDIR ? ev->size : 0);
      return;
  }
}
/* The next call, if the card is free: the first job (by priority, round robin within one) with a call to make. */
static void vk__crun(void) {
  while (!vk__cfly && vk__corph_n) {             /* files dropped jobs left open: shut first */
    const int32_t fh = vk__corph[vk__corph_n - 1].fh;
    const int32_t r = vk__corph[vk__corph_n - 1].write ? vy_file_drop(fh) : vy_file_close(fh);
    if (r == VY_FS_E_BUSY) { vk__crefused = 1; return; }
    vk__corph_n--;
    if (r == VY_FS_OK) { vk__cgone.kind = 0; vk__cgone.step = 0xFF; vk__cgone.fh = -1; vk__cfly = &vk__cgone; return; }
  }
  while (!vk__cfly && vk__cq) {
    vk_cjob_t* start = vk__clast && vk__clast->queued && vk__clast->next && vk__clast->next->prio == vk__clast->prio
                        ? vk__clast->next : vk__cq;
    vk_cjob_t* pick = 0;
    for (vk_cjob_t* j = vk__cq; j; j = j->next) {           /* the best priority with a call to make */
      if (j->kind == VK_CJ_TURN && j->idle) continue;
      pick = j; break;
    }
    if (!pick) return;
    if (start->prio == pick->prio && !(start->kind == VK_CJ_TURN && start->idle)) pick = start;   /* its turn within the priority */
    const int32_t r = vk__cstep(pick);
    if (r == VY_FS_OK) { vk__cfly = pick; vk__clast = pick; vk_card_calls++; return; }
    if (r == VK_CARD_IDLE) { pick->idle = 1; continue; }
    if (r == VK_CARD_END) { vk__cfinish(pick, VY_FS_OK, 0); continue; }
    if (r == VY_FS_E_BUSY) { vk__crefused = 1; return; }      /* the card is someone else's for now: the next tick */
    if (pick->fh >= 0 && (pick->kind == VK_CJ_READ || pick->kind == VK_CJ_WRITE)) {
      const uint32_t at = pick->at;
      vk__cshut(pick);
      if (pick->done) pick->done(pick, r, at);
      if (vk__cfly) return;
      continue;
    }
    vk__cfinish(pick, r, 0);
  }
}
/* From event_handler: true when the event was a card call's outcome (taken). */
static bool vk_card_event(void) {
  ev_fs_t ev;
  if (!vy_file_event((const os_syscall_t*)vy_syscall_buf(), &ev)) return false;
  vk_cjob_t* j = vk__cfly;
  vk__cfly = 0;
  if (j) vk__cevent(j, &ev);
  vk__crun();
  return true;
}
/* Frames and timers: a refused call tried again, jobs started. */
static void vk_card_tick(void) {
  vk__crefused = 0;
  vk__crun();
}

#endif /* VK_CARD_H */
