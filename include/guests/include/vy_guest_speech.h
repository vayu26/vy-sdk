/* vy_guest_speech.h -- text read aloud by the system's voice, from an app (the SPEECH syscalls, os_syscall.h). The
 * host has the engine and the voice: the app hands text over and reads a mailbox.
 *
 *   #define VY_APP_CAPS (VY_CAP_BASELINE | VY_CAP_AUDIO)   // before vy_guest.h
 *   if (vy_speech_open(256) == VY_SPEECH_OK) ...            // 256: the voice's own pace
 *   uint32_t taken;
 *   vy_speech_say(text, len, 1, 0, &taken);                 // a chunk, named 1; taken < len: hand the rest over next
 *   ...in event_handler: if (vy_speech_event(sc, &ev) && (ev.why & VY_SPEECH_WHY_ROOM)) -- hand the next chunk over
 *   ...any time: vy_speech_cur_id(), vy_speech_cur_off(), vy_speech_cur_len(): the sentence being said
 *   vy_speech_pause(); vy_speech_resume(0); vy_speech_stop(); vy_speech_set_speed(384); vy_speech_close();
 *
 * Results: VY_SPEECH_OK; VY_SPEECH_E_NOSYS (a system without the voice: offer no "listen"); VY_SPEECH_E_PERM (the user
 * declined sound); VY_SPEECH_E_BUSY (another app is having something read, and this one is not in front);
 * VY_SPEECH_E_FULL (a chunk is being said and one waits: wait for ROOM); VY_SPEECH_E_STATE (not open, or the voice
 * was taken: VY_SPEECH_ST_LOST -- open again); VY_SPEECH_E_ARG; VY_SPEECH_E_NOMEM. Contract:
 *  - text is UTF-8, English; a chunk is at most vy_speech_text_max() bytes (2047). The host copies it before the
 *    call returns and says it a sentence at a time; cut chunks where sentences end (a paragraph each is natural). A
 *    longer text is cut by the host after its last whole sentence: `taken` says where;
 *  - two chunks at most are held: the one being said and one waiting, which begins with no gap. Hand the next over
 *    on VY_SPEECH_WHY_ROOM -- from the event, not from a frame tick: events come behind other apps and with the
 *    display asleep, frame ticks do not;
 *  - an id names a chunk (not 0): vy_speech_cur_id() is the one being said, vy_speech_done_id() the last one said
 *    to its end; vy_speech_cur_off() / _len() are the sentence's bytes within the chunk -- for a highlight;
 *  - the shell's own read aloud comes first: VY_SPEECH_ST_HELD meanwhile, then the sentence begins again
 *    (vy_speech_restarts() steps);
 *  - the mailbox must be static (it is, here): the host writes it between the app's turns; never memory.grow. */
#ifndef VY_GUEST_SPEECH_H
#define VY_GUEST_SPEECH_H

#include "guests/include/vy_guest.h"
#include "sys/syscall/os_syscall.h"

static vy_speech_shm_t __vy_sp_shm;
static uint32_t        __vy_sp_text_max;
static uint32_t        __vy_sp_caps;

static inline os_syscall_t* vy_speech__sc(uint16_t op) {
  os_syscall_t* sc = (os_syscall_t*)vy_syscall_buf();
  __builtin_memset(sc, 0, sizeof *sc);
  sc->hdr.group_id = VY_SYSCALL_GROUP_SPEECH;
  sc->hdr.oper_id = op;
  return sc;
}

/* Take the voice at a pace (256 the voice's own, VY_SPEECH_SPEED_MIN .. _MAX; 0: its own). VY_SPEECH_OK or a
 * VY_SPEECH_E_*. Opened again by the holder: from nothing. */
static inline int32_t vy_speech_open(uint16_t speed_q8) {
  os_syscall_t* sc = vy_speech__sc(VY_SC_SPEECH_OPEN);
  sc_speech_open_t* r = (sc_speech_open_t*)sc->arg_buff;
  r->shm_off = (uint32_t)(uintptr_t)&__vy_sp_shm;
  r->speed_q8 = speed_q8;
  r->result = VY_SPEECH_E_NOSYS;
  vy_syscall();
  __vy_sp_text_max = r->result == VY_SPEECH_OK ? r->text_max : 0u;
  __vy_sp_caps = r->result == VY_SPEECH_OK ? r->caps : 0u;
  return r->result;
}

/* Hand a chunk over: len bytes of text, named id (not 0); flags: VY_SPEECH_SAY_F_FLUSH in place of everything handed
 * over before. *taken (may be NULL): the bytes the host took. VY_SPEECH_OK or a VY_SPEECH_E_*. */
static inline int32_t vy_speech_say(const char* text, uint32_t len, uint32_t id, uint8_t flags, uint32_t* taken) {
  os_syscall_t* sc = vy_speech__sc(VY_SC_SPEECH_SAY);
  sc_speech_say_t* r = (sc_speech_say_t*)sc->arg_buff;
  r->text_off = (uint32_t)(uintptr_t)text;
  r->text_len = len;
  r->id = id;
  r->flags = flags;
  r->result = VY_SPEECH_E_NOSYS;
  vy_syscall();
  if (taken) *taken = r->result == VY_SPEECH_OK ? r->taken : 0u;
  return r->result;
}

static inline int32_t vy_speech__ctrl(uint8_t op, uint8_t flags, uint16_t speed_q8) {
  os_syscall_t* sc = vy_speech__sc(VY_SC_SPEECH_CTRL);
  sc_speech_ctrl_t* r = (sc_speech_ctrl_t*)sc->arg_buff;
  r->op = op;
  r->flags = flags;
  r->speed_q8 = speed_q8;
  r->result = VY_SPEECH_E_NOSYS;
  vy_syscall();
  return r->result;
}
/* Nothing more is said (what is queued, ~40 ms, plays out). */
static inline int32_t vy_speech_pause(void) { return vy_speech__ctrl(VY_SPEECH_CTRL_PAUSE, 0, 0); }
/* On from where it stopped; from_sentence_start: the sentence again. */
static inline int32_t vy_speech_resume(int from_sentence_start) {
  return vy_speech__ctrl(VY_SPEECH_CTRL_RESUME, from_sentence_start ? VY_SPEECH_CTRL_F_RESTART : 0, 0);
}
/* Everything handed over is dropped; quiet at once. */
static inline int32_t vy_speech_stop(void) { return vy_speech__ctrl(VY_SPEECH_CTRL_STOP, 0, 0); }
/* The pace, from the next sentence. */
static inline int32_t vy_speech_set_speed(uint16_t speed_q8) { return vy_speech__ctrl(VY_SPEECH_CTRL_SPEED, 0, speed_q8); }

/* Give the voice back (also when the app closes). */
static inline int32_t vy_speech_close(void) {
  os_syscall_t* sc = vy_speech__sc(VY_SC_SPEECH_CLOSE);
  sc_speech_close_t* r = (sc_speech_close_t*)sc->arg_buff;
  r->result = VY_SPEECH_E_NOSYS;
  vy_syscall();
  return r->result;
}

/* In event_handler: is the event in the syscall buffer the voice's? Copies it out (the buffer is the one every
 * syscall uses: read it before making one). */
static inline int vy_speech_event(const os_syscall_t* sc, ev_speech_t* out) {
  if (sc->hdr.group_id != VY_SYSCALL_GROUP_SPEECH || sc->hdr.oper_id != VY_EV_SPEECH_UPDATE) return 0;
  if (out) __builtin_memcpy(out, sc->arg_buff, sizeof *out);
  return 1;
}

static inline uint32_t vy_speech_text_max(void) { return __vy_sp_text_max; }                             /* a chunk's bytes at most; 0 not open */
static inline int      vy_speech_trained(void)  { return (__vy_sp_caps & VY_SPEECH_CAP_TRAINED) != 0; }  /* the trained voice speaks */
static inline uint32_t vy_speech_state(void)    { return __vy_sp_shm.state; }     /* VY_SPEECH_ST_*, 0 not open     */
static inline uint32_t vy_speech_seq(void)      { return __vy_sp_shm.seq; }       /* steps at every change           */
static inline uint32_t vy_speech_cur_id(void)   { return __vy_sp_shm.cur_id; }    /* the chunk being said            */
static inline uint32_t vy_speech_cur_off(void)  { return __vy_sp_shm.cur_off; }   /* the sentence: bytes in the chunk */
static inline uint32_t vy_speech_cur_len(void)  { return __vy_sp_shm.cur_len; }
static inline uint32_t vy_speech_cur_ms(void)   { return __vy_sp_shm.cur_ms; }    /* ms of the sentence rendered     */
static inline uint32_t vy_speech_done_id(void)  { return __vy_sp_shm.done_id; }   /* the last chunk said to its end  */
static inline uint32_t vy_speech_queued(void)   { return __vy_sp_shm.queued; }    /* chunks the host holds: 0..2     */
static inline uint32_t vy_speech_restarts(void) { return __vy_sp_shm.restarts; }  /* sentences begun again           */
static inline int32_t  vy_speech_error(void)    { return __vy_sp_shm.error; }     /* why speech stopped, VY_SPEECH_OK */

#endif
