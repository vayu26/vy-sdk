/* os_syscall_shell.h -- the SHELL group of the shared syscall ABI (included by os_syscall.h, never alone): an app and
 * the text shell that runs it, and the arguments any app is opened with.
 *
 * A headless app (VY_APP_TYPE_HEADLESS) is run as a command: `grep -i error`, `snake`. It has the command's three
 * streams, which are whatever the line says -- the terminal, the next command of a pipe, a file -- its arguments, and a
 * status it ends with. The log is not one of them (BASIC.log_write). Any other app has no streams (VY_SH_E_NOSHELL), but
 * may have been opened with arguments (`open maps 48.2 16.4`): INFO and GET answer it too.
 *
 * Nothing here waits, as nothing does: the app is entered with an event, does what there is to do, and returns.
 *   START  once, after guest_entry: the arguments are there, the streams are there.
 *   INPUT  bytes wait, or the end is there: READ until it answers 0 or VY_SH_E_END.
 *   ROOM   a WRITE before had answered `room` 0: the stream takes bytes again.
 *   AGAIN  asked for with AGAIN: a long computation in pieces, each within the fuel of one event.
 * It ends when it says so (EXIT), when it traps, or when somebody ends it (Ctrl-C, `kill`). An app that has nothing
 * under way and has not said EXIT is still running.
 *
 * No capability is needed: an app reads and writes only the streams somebody gave it. Offsets are guest memory, read or
 * written during the call and never kept. */
#ifndef OS_SYSCALL_SHELL_H
#define OS_SYSCALL_SHELL_H

/* --- Operations (SHELL group) --------------------------------------------- */
#define VY_SC_SH_INFO               0x0001u  /* sc_sh_info_t: what the streams are, how big the terminal is */
#define VY_SC_SH_GET                0x0002u  /* sc_sh_get_t: the arguments, the directory, a variable       */
#define VY_SC_SH_READ               0x0003u  /* sc_sh_read_t: what waits on the input                       */
#define VY_SC_SH_WRITE              0x0004u  /* sc_sh_write_t: to the output, or the errors                 */
#define VY_SC_SH_MODE               0x0005u  /* sc_sh_mode_t: the terminal to itself, Ctrl-C to itself      */
#define VY_SC_SH_AGAIN              0x0006u  /* sc_sh_again_t: an AGAIN event on the next turn of the loop  */
#define VY_SC_SH_EXIT               0x0007u  /* sc_sh_exit_t: the app is over; does not return              */

/* Events (kernel -> guest event_handler). */
#define VY_EV_SH_START              0x1001u  /* no payload */
#define VY_EV_SH_ARGS               0x1002u  /* a running app was opened again, with other arguments: GET them */
#define VY_EV_SH_INT                0x1003u  /* Ctrl-C, when MODE asked for it (else it ends the app; Ctrl-\ always does) */
#define VY_EV_SH_SIZE               0x1004u  /* the terminal has another size, or the app is in front again: draw (INFO says how big) */
#define VY_EV_SH_INPUT              0x1005u
#define VY_EV_SH_ROOM               0x1006u
#define VY_EV_SH_AGAIN              0x1007u

enum {
  VY_SH_OK        =  0,
  VY_SH_E_ARG     = -1,   /* no such op, stream or name; a buffer outside the app */
  VY_SH_E_NOSHELL = -2,   /* no shell runs this app: it has no streams */
  VY_SH_E_END     = -3,   /* READ: nothing more will come */
  VY_SH_E_NOSYS   = -4,   /* a system without the text shell */
  VY_SH_E_NONE    = -5,   /* GET: not set */
};

#define VY_SH_F_SHELL       0x01u   /* a shell runs it: it has streams */
#define VY_SH_F_IN_TTY      0x02u   /* its input is typed */
#define VY_SH_F_OUT_TTY     0x04u   /* its output goes to a terminal: colours, a screen of its own make sense */
#define VY_SH_F_ERR_TTY     0x08u
#define VY_SH_F_FRONT       0x10u   /* it has the terminal: what is typed is for it, its screen is seen (not in the background) */

/* SHELL.info: no input; all of it is the reply. */
typedef struct{
  int32_t  result;
  uint32_t flags;        /* VY_SH_F_* */
  uint16_t cols, rows;   /* the terminal's; 80 x 24 when it has not said */
  uint16_t argc;         /* arguments, the first the app's name as it was called; 0: opened without any */
  uint16_t pid;          /* what `ps` shows, 0: none */
  uint32_t args_len;     /* bytes GET of VY_SH_GET_ARGS brings */
} __PACKED__ sc_sh_info_t;

VY_ASSERT_STRUCT_SIZE_LTE(sc_sh_info_t, 60);

/* SHELL.get: text into buf, what does not fit cut off. result: the bytes there are, the NULs counted (more than buf_len:
 * it was cut), or VY_SH_E_*. */
#define VY_SH_GET_ARGS  0u   /* every argument, each with its NUL, one after the other */
#define VY_SH_GET_CWD   1u   /* the shell's directory on the memory card ("/": the card's top) */
#define VY_SH_GET_VAR   2u   /* a variable of the shell's: its name is in buf (NUL-terminated), the value replaces it */
typedef struct{
  uint32_t what;
  uint32_t buf_off;
  uint32_t buf_len;
  int32_t  result;
} __PACKED__ sc_sh_get_t;

VY_ASSERT_STRUCT_SIZE_LTE(sc_sh_get_t, 60);

/* SHELL.read: up to buf_len bytes. result: how many; 0: none now, INPUT comes when there are; VY_SH_E_END. Typed input
 * comes line by line, echoed and corrected by the terminal, unless MODE says VY_SH_MODE_RAW: then key by key. An app
 * that never reads leaves its input alone; the first READ (or MODE_INPUT) is what turns it towards the app. */
typedef struct{
  uint32_t buf_off;
  uint32_t buf_len;
  int32_t  result;
} __PACKED__ sc_sh_read_t;

VY_ASSERT_STRUCT_SIZE_LTE(sc_sh_read_t, 60);

/* SHELL.write: result: the bytes taken, or VY_SH_E_*. room: what the stream takes gladly now. An app that prints a few
 * lines need not look at either: a good deal more than `room` is taken (VY_SH_WRITE_AHEAD beyond it, then no more until
 * there is room). One with much to print writes no more than `room` and, at 0, returns and goes on at ROOM. */
#define VY_SH_OUT  1u
#define VY_SH_ERR  2u
#define VY_SH_WRITE_AHEAD 8192u
typedef struct{
  uint32_t buf_off;
  uint32_t len;
  uint32_t stream;       /* VY_SH_OUT / VY_SH_ERR */
  int32_t  result;
  uint32_t room;
} __PACKED__ sc_sh_write_t;

VY_ASSERT_STRUCT_SIZE_LTE(sc_sh_write_t, 60);

/* SHELL.mode: all of it at once, 0 to begin with. */
#define VY_SH_MODE_INPUT  0x01u   /* it reads: what is typed is for it (as its first READ says) */
#define VY_SH_MODE_RAW    0x02u   /* the terminal to itself: keys as they come, nothing echoed; the screen is put right at the end */
#define VY_SH_MODE_INT    0x04u   /* Ctrl-C is an event (VY_EV_SH_INT) and does not end it; with RAW, Ctrl-Z a key like any (else: to the background) */
typedef struct{
  uint32_t mode;
  int32_t  result;
} __PACKED__ sc_sh_mode_t;

VY_ASSERT_STRUCT_SIZE_LTE(sc_sh_mode_t, 60);

typedef struct{
  int32_t  result;
} __PACKED__ sc_sh_again_t;

VY_ASSERT_STRUCT_SIZE_LTE(sc_sh_again_t, 60);

/* SHELL.exit: 0 = it did what was asked (`$?`, 0..255). Returns only to an app no shell runs (VY_SH_E_NOSHELL). */
typedef struct{
  int32_t  status;
  int32_t  result;
} __PACKED__ sc_sh_exit_t;

VY_ASSERT_STRUCT_SIZE_LTE(sc_sh_exit_t, 60);

#endif /* OS_SYSCALL_SHELL_H */
