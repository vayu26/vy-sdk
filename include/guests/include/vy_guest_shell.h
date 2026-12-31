/* vy_guest_shell.h -- an app without a screen, run as a command of the text shell (the SHELL syscalls,
 * sys/syscall/os_syscall_shell.h): `hello world`, `sort < names.txt`, `snake`.
 *
 *   #include "guests/include/vy_guest_shell.h"
 *   int vy_main(int argc, char** argv) {
 *     sh_printf("hello %s\n", argc > 1 ? argv[1] : "world");
 *     return 0;                                  // over, with this status (0: it did what was asked)
 *   }
 *
 * This is the app's first include; it brings vy_guest.h. Before it, where wanted: VY_APP_NAME, and VY_APP_CAPS for what
 * it needs beyond log, timers, time and random numbers (VY_CAP_HEADLESS | VY_CAP_NET; never VY_CAP_GUI).
 *
 * Nothing waits, as nothing does in an app: there is no reading a line or sleeping. vy_main starts things and returns
 * SH_RUNS; the app goes on in its handlers and ends with sh_exit(status). A handler is a function named before the
 * include, all of them void:
 *
 *   #define SH_ON_LINE  on_line      on_line(char* line)   the input, line by line, without the line's end (one longer
 *                                                          than SH_LINE_MAX comes in pieces); NULL: that was the end
 *   #define SH_ON_KEY   on_key       on_key(int key)       the input key by key (after sh_screen(1), or it comes at
 *                                                          Enter): a character, or SH_KEY_*
 *   #define SH_ON_INPUT on_input     on_input(void)        bytes wait: sh_read them until it says 0 or VY_SH_E_END
 *   #define SH_ON_ROOM  on_room      on_room(void)         the output takes more, after sh_room() was 0
 *   #define SH_ON_AGAIN on_again     on_again(void)        asked for with sh_again(): a long computation in pieces
 *   #define SH_ON_TIMER on_timer     on_timer(uint32_t h)  a timer of sh_timer()
 *   #define SH_ON_INT   on_int       on_int(void)          Ctrl-C; without it Ctrl-C ends the app
 *   #define SH_ON_SIZE  on_size      on_size(void)         the terminal's size changed: draw again (sh_info)
 *   #define SH_ON_EVENT on_event     on_event(os_syscall_t* sc)   any other: the network's, files', sound's
 *
 * One of LINE, KEY, INPUT. With LINE and KEY the input stops by itself while the output takes no more, so a filter
 * needs no thought: `cat big.log | myfilter | tail` holds a few KB at a time, whoever is slow.
 *
 * Printing: sh_printf (no floating point; SH_PRINT_MAX bytes a call), sh_puts, sh_write; sh_eprintf for errors, which
 * reach the terminal also where the output goes into a file. An app that prints more than some 8 KB in one go looks at
 * sh_room() and goes on in ON_ROOM: what the output does not take is lost (sh_write says how much it took).
 *
 * One event has a budget (some milliseconds of computing): what takes longer is cut into pieces with sh_again().
 *
 * An app with a screen that wants its arguments only (`open maps 48.2 16.4`): #define SH_CALLS_ONLY 1, then sh_args(). */
#ifndef VY_GUEST_SHELL_H
#define VY_GUEST_SHELL_H

#include "sys/syscall/os_syscall.h"
#ifndef SH_CALLS_ONLY
#define SH_CALLS_ONLY 0
#endif
#if !SH_CALLS_ONLY
#ifndef VY_APP_TYPE
#define VY_APP_TYPE VY_APP_TYPE_HEADLESS
#endif
#ifndef VY_APP_CAPS
#define VY_APP_CAPS VY_CAP_HEADLESS
#endif
#endif
#include "guests/include/vy_guest.h"
#include <stdarg.h>

#ifndef SH_ARGS_BYTES
#define SH_ARGS_BYTES 512         /* room for the arguments' text */
#endif
#ifndef SH_ARGS_COUNT
#define SH_ARGS_COUNT 32
#endif
#ifndef SH_PRINT_MAX
#define SH_PRINT_MAX 512
#endif

/* ── the calls ── */
static inline void* sh__call(uint16_t group, uint16_t op, const void* arg, uint32_t n) {   /* arg_buff, answered */
  os_syscall_t* sc = (os_syscall_t*)vy_syscall_buf();
  __builtin_memset(sc, 0, sizeof *sc);
  sc->hdr.group_id = (__typeof__(sc->hdr.group_id))group;
  sc->hdr.oper_id = (__typeof__(sc->hdr.oper_id))op;
  if (n) __builtin_memcpy(sc->arg_buff, arg, n);
  vy_syscall();
  return sc->arg_buff;
}
#define SH__SYS(op, T, ...) ((T*)sh__call(VY_SYSCALL_GROUP_SHELL, op, &(T){ __VA_ARGS__ }, sizeof(T)))
#define SH__PTR(p) ((uint32_t)(uintptr_t)(p))
static inline uint32_t sh__len(const char* s) { uint32_t n = 0; while (s[n]) n++; return n; }

static uint32_t sh__room = 1;
static inline sc_sh_info_t sh_info(void) { return *SH__SYS(VY_SC_SH_INFO, sc_sh_info_t, 0); }
/* What the output takes gladly now, as the last write said; 0: ON_ROOM comes. */
static inline uint32_t sh_room(void) { return sh__room; }
static inline int32_t sh__write(uint32_t stream, const void* p, uint32_t n) {
  const sc_sh_write_t* r = SH__SYS(VY_SC_SH_WRITE, sc_sh_write_t, .buf_off = SH__PTR(p), .len = n, .stream = stream);
  if (stream == VY_SH_OUT) sh__room = r->result < 0 ? 1 : r->room;
  return r->result;
}
static inline int32_t sh_write(const void* p, uint32_t n) { return sh__write(VY_SH_OUT, p, n); }   /* the bytes it took */
static inline int32_t sh_puts(const char* s) { return sh_write(s, sh__len(s)); }                   /* (no line end of its own) */
static inline int32_t sh_eputs(const char* s) { return sh__write(VY_SH_ERR, s, sh__len(s)); }
static inline int32_t sh_read(void* p, uint32_t n) { return SH__SYS(VY_SC_SH_READ, sc_sh_read_t, .buf_off = SH__PTR(p), .buf_len = n)->result; }
static inline int32_t sh_mode(uint32_t mode) { return SH__SYS(VY_SC_SH_MODE, sc_sh_mode_t, .mode = mode)->result; }
static inline void sh_again(void) { (void)SH__SYS(VY_SC_SH_AGAIN, sc_sh_again_t, 0); }
static inline void sh_exit(int status) { (void)SH__SYS(VY_SC_SH_EXIT, sc_sh_exit_t, .status = status); }
/* The shell's directory; one of its variables. The bytes there are, the NUL counted, or VY_SH_E_* (E_NONE: not set). */
static inline int32_t sh_cwd(char* buf, uint32_t n) { return SH__SYS(VY_SC_SH_GET, sc_sh_get_t, .what = VY_SH_GET_CWD, .buf_off = SH__PTR(buf), .buf_len = n)->result; }
static inline int32_t sh_var(const char* name, char* buf, uint32_t n) {
  uint32_t k = 0;
  for (; name[k] && k + 1 < n; k++) buf[k] = name[k];
  if (name[k]) return VY_SH_E_ARG;
  buf[k] = 0;
  return SH__SYS(VY_SC_SH_GET, sc_sh_get_t, .what = VY_SH_GET_VAR, .buf_off = SH__PTR(buf), .buf_len = n)->result;
}

/* The arguments: how many, *argv them (argv[0] the app's name as it was called). They stay until the next sh_args(). */
static char  sh__args[SH_ARGS_BYTES];
static char* sh__argv[SH_ARGS_COUNT + 1];
static inline int sh_args(char*** argv) {
  const int32_t n = SH__SYS(VY_SC_SH_GET, sc_sh_get_t, .what = VY_SH_GET_ARGS, .buf_off = SH__PTR(sh__args), .buf_len = sizeof sh__args)->result;
  int c = 0;
  for (int32_t i = 0; i < n && i < (int32_t)sizeof sh__args && c < SH_ARGS_COUNT; ) {
    sh__argv[c++] = &sh__args[i];
    while (i < (int32_t)sizeof sh__args - 1 && sh__args[i]) i++;
    i++;
  }
  sh__argv[c] = 0;
  if (argv) *argv = sh__argv;
  return n > (int32_t)sizeof sh__args ? -1 : c;                /* -1: more than there is room for */
}

/* Formatted by the system (as printf, no floating point). */
static char sh__text[SH_PRINT_MAX];
static inline int sh_vformat(char* buf, uint32_t cap, const char* fmt, va_list ap) {   /* the length it needs, as vsnprintf */
  const sc_basic_format_t q = { .buf_off = SH__PTR(buf), .count = cap, .fmt_off = SH__PTR(fmt), .va_off = SH__PTR(ap) };
  return ((sc_basic_format_t*)sh__call(VY_SYSCALL_GROUP_BASIC, VY_SC_BASIC_FORMAT, &q, sizeof q))->result;
}
__attribute__((format(printf, 3, 4))) static inline int sh_format(char* buf, uint32_t cap, const char* fmt, ...) {
  va_list ap;
  va_start(ap, fmt);
  const int n = sh_vformat(buf, cap, fmt, ap);
  va_end(ap);
  return n;
}
static inline int32_t sh__vprint(uint32_t stream, const char* fmt, va_list ap) {
  int n = sh_vformat(sh__text, sizeof sh__text, fmt, ap);
  if (n >= (int)sizeof sh__text) n = (int)sizeof sh__text - 1;
  return n > 0 ? sh__write(stream, sh__text, (uint32_t)n) : n;
}
__attribute__((format(printf, 1, 2))) static inline int32_t sh_printf(const char* fmt, ...) {
  va_list ap;
  va_start(ap, fmt);
  const int32_t n = sh__vprint(VY_SH_OUT, fmt, ap);
  va_end(ap);
  return n;
}
__attribute__((format(printf, 1, 2))) static inline int32_t sh_eprintf(const char* fmt, ...) {
  va_list ap;
  va_start(ap, fmt);
  const int32_t n = sh__vprint(VY_SH_ERR, fmt, ap);
  va_end(ap);
  return n;
}

/* A timer: ON_TIMER with its handle every `ms`, or once. 0: none to be had. */
static inline uint32_t sh_timer(uint32_t ms, int repeat) {
  const sc_timer_sub_t q = { .period_ms = ms, .flags = repeat ? VY_SUB_FLAG_REPEAT : 0 };
  const int32_t h = ((sc_timer_sub_t*)sh__call(VY_SYSCALL_GROUP_BASIC, VY_SC_BASIC_TIMER_SUB, &q, sizeof q))->sub_handle;
  return h > 0 ? (uint32_t)h : 0;
}
static inline void sh_timer_stop(uint32_t h) {
  const sc_unsubscribe_t q = { .sub_handle = (int32_t)h };
  (void)sh__call(VY_SYSCALL_GROUP_BASIC, VY_SC_BASIC_UNSUBSCRIBE, &q, sizeof q);
}

/* ── a screen of its own ──
 * sh_screen(1): the terminal to itself -- keys as they come, another screen than the shell's, the cursor hidden. It is
 * given back by sh_screen(0), and at the app's end whatever became of it. */
static uint32_t sh__mode;
static inline void sh_screen(int on) {
  if (on) { (void)sh_mode(sh__mode |= VY_SH_MODE_RAW); sh_puts("\x1b[?1049h\x1b[?25l\x1b[2J"); }
  else { sh_puts("\x1b[?25h\x1b[?1049l"); (void)sh_mode(sh__mode &= ~VY_SH_MODE_RAW); }
}
static inline void sh_at(int row, int col) { sh_printf("\x1b[%d;%dH", row, col); }      /* 1, 1: the top left */
static inline void sh_color(int c) { sh_printf(c < 0 ? "\x1b[0m" : "\x1b[%dm", c); }     /* 30..37, 90..97; 40..: behind; -1: as it was */
static inline void sh_clear(void) { sh_puts("\x1b[2J\x1b[H"); }

#if !SH_CALLS_ONLY

#define SH_RUNS (-1)              /* vy_main: not over yet */
int vy_main(int argc, char** argv);

enum { SH_KEY_ENTER = 13, SH_KEY_TAB = 9, SH_KEY_ESC = 27, SH_KEY_BACKSPACE = 127,
       SH_KEY_UP = 0x110000, SH_KEY_DOWN, SH_KEY_RIGHT, SH_KEY_LEFT, SH_KEY_HOME, SH_KEY_END, SH_KEY_PGUP, SH_KEY_PGDN, SH_KEY_DEL };

#ifdef SH_ON_LINE
static void SH_ON_LINE(char* line);
#endif
#ifdef SH_ON_KEY
static void SH_ON_KEY(int key);
#endif
#ifdef SH_ON_INPUT
static void SH_ON_INPUT(void);
#endif
#ifdef SH_ON_ROOM
static void SH_ON_ROOM(void);
#endif
#ifdef SH_ON_AGAIN
static void SH_ON_AGAIN(void);
#endif
#ifdef SH_ON_TIMER
static void SH_ON_TIMER(uint32_t h);
#endif
#ifdef SH_ON_INT
static void SH_ON_INT(void);
#endif
#ifdef SH_ON_SIZE
static void SH_ON_SIZE(void);
#endif
#ifdef SH_ON_EVENT
static void SH_ON_EVENT(os_syscall_t* sc);
#endif

#if defined(SH_ON_LINE) || defined(SH_ON_KEY)
#ifndef SH_LINE_MAX
#define SH_LINE_MAX 256
#endif
static char     sh__in[512];
static uint32_t sh__in_at, sh__in_n;
static uint8_t  sh__in_end;       /* 1: the end is there, 2: and was told */
#ifdef SH_ON_LINE
static char     sh__line[SH_LINE_MAX];
static uint32_t sh__line_n;
static inline void sh__line_out(void) { sh__line[sh__line_n] = 0; sh__line_n = 0; SH_ON_LINE(sh__line); }
static inline void sh__byte(char b) {
  static char last;
  if (b == '\n') { if (sh__line_n && last == '\r') sh__line_n--; sh__line_out(); }
  else { if (sh__line_n + 1 >= SH_LINE_MAX) sh__line_out(); sh__line[sh__line_n++] = b; }
  last = b;
}
static inline void sh__over(void) { if (sh__line_n) sh__line_out(); SH_ON_LINE(0); }
#else
static uint8_t  sh__esc;          /* 1: ESC, 2: ESC [, 3: ESC O */
static uint32_t sh__num, sh__cp;
static uint8_t  sh__more;         /* bytes of a UTF-8 character still to come */
static inline void sh__byte(char ch) {
  const uint8_t b = (uint8_t)ch;
  if (sh__esc == 1 && (b == '[' || b == 'O')) { sh__esc = b == '[' ? 2 : 3; sh__num = 0; return; }
  if (sh__esc == 1) { sh__esc = 0; SH_ON_KEY(SH_KEY_ESC); }
  if (sh__esc) {
    if (b >= '0' && b <= '9') { sh__num = sh__num * 10 + (b - '0'); return; }
    if (b == ';') return;
    sh__esc = 0;
    if (b >= 'A' && b <= 'D') SH_ON_KEY(SH_KEY_UP + (b - 'A'));
    else if (b == 'H' || (b == '~' && (sh__num == 1 || sh__num == 7))) SH_ON_KEY(SH_KEY_HOME);
    else if (b == 'F' || (b == '~' && (sh__num == 4 || sh__num == 8))) SH_ON_KEY(SH_KEY_END);
    else if (b == '~' && sh__num == 3) SH_ON_KEY(SH_KEY_DEL);
    else if (b == '~' && sh__num == 5) SH_ON_KEY(SH_KEY_PGUP);
    else if (b == '~' && sh__num == 6) SH_ON_KEY(SH_KEY_PGDN);
    return;
  }
  if (sh__more && (b & 0xC0) == 0x80) {
    sh__cp = sh__cp << 6 | (b & 0x3F);
    if (!--sh__more) SH_ON_KEY((int)sh__cp);
    return;
  }
  sh__more = 0;
  if (b == 27) sh__esc = 1;
  else if (b == '\n' || b == '\r') SH_ON_KEY(SH_KEY_ENTER);
  else if (b == 8) SH_ON_KEY(SH_KEY_BACKSPACE);
  else if (b < 0x80) SH_ON_KEY(b);
  else if (b >= 0xF0) { sh__cp = b & 0x07; sh__more = 3; }
  else if (b >= 0xE0) { sh__cp = b & 0x0F; sh__more = 2; }
  else if (b >= 0xC0) { sh__cp = b & 0x1F; sh__more = 1; }
}
static inline void sh__over(void) { SH_ON_KEY(0); }            /* (the end: key 0) */
#endif
static void sh__pump(void) {      /* a piece of the input at an event: another event comes while more waits */
  for (int had = 0;; had = 1) {
    while (sh__in_at < sh__in_n) { if (!sh__room) return; sh__byte(sh__in[sh__in_at++]); }
#ifndef SH_ON_LINE
    if (sh__esc == 1) { sh__esc = 0; SH_ON_KEY(SH_KEY_ESC); }   /* (nothing after it: the key itself) */
#endif
    if (!sh__room || sh__in_end == 2) return;
    if (sh__in_end) { sh__in_end = 2; sh__over(); return; }
    if (had) return;
    const int32_t n = sh_read(sh__in, sizeof sh__in);
    sh__in_at = 0;
    sh__in_n = n > 0 ? (uint32_t)n : 0;
    if (n < 0) sh__in_end = 1;
  }
}
#endif

#ifdef SH_ON_LOAD                  /* on_load(void): inside the load, before there is anything to answer (rarely wanted) */
static void SH_ON_LOAD(void);
__attribute__((visibility("default"))) void guest_entry(void) { SH_ON_LOAD(); }
#else
__attribute__((visibility("default"))) void guest_entry(void) { }
#endif

__attribute__((visibility("default"))) void event_handler(void) {
  os_syscall_t* sc = (os_syscall_t*)vy_syscall_buf();
  const uint32_t group = sc->hdr.group_id, op = sc->hdr.oper_id;
  if (group == VY_SYSCALL_GROUP_SHELL) switch (op) {
    case VY_EV_SH_START: {
      char** argv;
      const int argc = sh_args(&argv);
      if (argc < 0) { sh_eputs("too much for its arguments\n"); sh_exit(126); return; }
#if defined(SH_ON_LINE) || defined(SH_ON_KEY) || defined(SH_ON_INPUT)
      sh__mode |= VY_SH_MODE_INPUT;
#endif
#ifdef SH_ON_INT
      sh__mode |= VY_SH_MODE_INT;
#endif
      const int st = vy_main(argc, argv);
      if (st != SH_RUNS) { sh_exit(st); return; }
      (void)sh_mode(sh__mode);    /* (what is typed is the app's only now: one that is over at once leaves it alone) */
      return;
    }
#if defined(SH_ON_LINE) || defined(SH_ON_KEY)
    case VY_EV_SH_INPUT: sh__pump(); return;
#elif defined(SH_ON_INPUT)
    case VY_EV_SH_INPUT: SH_ON_INPUT(); return;
#endif
    case VY_EV_SH_ROOM:
      sh__room = 1;
#ifdef SH_ON_ROOM
      SH_ON_ROOM();
#endif
#if defined(SH_ON_LINE) || defined(SH_ON_KEY)
      if (sh__room) sh__pump();
#endif
      return;
#ifdef SH_ON_AGAIN
    case VY_EV_SH_AGAIN: SH_ON_AGAIN(); return;
#endif
#ifdef SH_ON_INT
    case VY_EV_SH_INT: SH_ON_INT(); return;
#endif
#ifdef SH_ON_SIZE
    case VY_EV_SH_SIZE: SH_ON_SIZE(); return;
#endif
    default: return;
  }
#ifdef SH_ON_TIMER
  if (group == VY_SYSCALL_GROUP_BASIC && op == VY_EV_BASIC_TIMER_FIRED) { SH_ON_TIMER((uint32_t)((ev_timer_fired_t*)sc->arg_buff)->sub_handle); return; }
#endif
#ifdef SH_ON_EVENT
  SH_ON_EVENT(sc);
#endif
}

#endif /* !SH_CALLS_ONLY */
#endif /* VY_GUEST_SHELL_H */
