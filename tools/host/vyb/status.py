"""What the host tool is doing right now, on stderr: a line per step with the time since the command started, and a
live line while it waits for something (a ROM's SYNC, boot2's SYNC, a port coming back) with a spinner, the seconds
waited and the attempt.  The live line redraws only on a
terminal; elsewhere (a log file) a wait prints its start and its outcome, one line each.

Off by default, for the command line and the library alike: VYB_STATUS=1 in the environment turns it on (vyb --status
too)."""
import os
import sys
import time

enabled = os.environ.get("VYB_STATUS") == "1"
_t0 = time.time()
_SPIN = "|/-\\"


def enable(on: bool = True):
    global enabled, _t0
    enabled, _t0 = on, time.time()


def _tty() -> bool:
    try:
        return sys.stderr.isatty()
    except (AttributeError, ValueError):
        return False


def _stamp() -> str:
    return "[%6.1fs]" % (time.time() - _t0)


def step(msg: str, n: int = 0, of: int = 0):
    """a step begins: '[  1.2s] (2/6) msg'"""
    if not enabled:
        return
    sys.stderr.write("%s %s%s\n" % (_stamp(), "(%d/%d) " % (n, of) if of else "", msg))
    sys.stderr.flush()


class Wait:
    """a wait with a live line: w = Wait("SYNC to boot2"); w.tick("attempt 3"); ...; w.done("answered") or
    w.fail("no answer").  Also a context manager: an exception out of the block ends the line as failed."""

    def __init__(self, msg: str):
        self.msg, self.t0, self.last, self.i, self.extra, self.open = msg, time.time(), 0.0, 0, "", enabled
        if self.open and not _tty():
            sys.stderr.write("%s %s ...\n" % (_stamp(), msg))
            sys.stderr.flush()
        self.tick()

    def tick(self, extra: str = None):
        changed = extra is not None and extra != self.extra
        if extra is not None:
            self.extra = extra
        if not self.open or not _tty():
            return
        now = time.time()
        if now - self.last < 0.1 and self.i and not changed:     # the spinner at most 10 times a second
            return
        self.last, self.i = now, self.i + 1
        sys.stderr.write("\r\x1b[K%s %s %s %4.1f s%s" % (_stamp(), self.msg, _SPIN[self.i % 4], now - self.t0,
                                                          "  " + self.extra if self.extra else ""))
        sys.stderr.flush()

    def _end(self, word: str, why: str):
        if not self.open:
            return
        self.open = False
        line = "%s %s: %s after %.1f s%s" % (_stamp(), self.msg, word, time.time() - self.t0,
                                               " (%s)" % why if why else "")
        sys.stderr.write(("\r\x1b[K" if _tty() else "") + line + "\n")
        sys.stderr.flush()

    def done(self, why: str = ""):
        self._end("ok", why)

    def fail(self, why: str = ""):
        self._end("failed", why)

    def __enter__(self):
        return self

    def __exit__(self, et, ev, tb):
        if et is None:
            self.done()
        else:
            self.fail(str(ev).split("\n")[0].split(" (")[0][:80] if ev else et.__name__)   # the error itself follows
        return False


def progress(label: str):
    """a transfer's bar: progress(label) -> cb(done, total).  Shown whenever it is asked for (the command line always
    asks, as it always did; another user of the library passes it when status is on).  A terminal: redrawn in place at most 10 times a
    second and at the end; a log: a line at each quarter, the last with the time it took."""
    t0, state = time.time(), {"last": 0.0, "q": -1, "ended": False}

    def cb(done: int, total: int):
        if state["ended"]:
            return                    # a transfer reports its end twice (the last ACK, then the transfer's end)
        now = time.time()
        pct = 100.0 * done / total if total else 100.0
        rate = done / max(now - t0, 1e-3) / 1024
        end = done >= total
        line = "%s %5.1f%% %8d/%d  %6.1f KiB/s" % (label, pct, done, total, rate)
        if _tty():
            if not end and now - state["last"] < 0.1:
                return
            state["last"], state["ended"] = now, end
            sys.stderr.write("\r\x1b[K" + line + ("  %.1f s\n" % (now - t0) if end else ""))
        else:
            q = 4 if end else int(pct // 25)
            if q == state["q"]:
                return
            state["q"], state["ended"] = q, end
            sys.stderr.write(line + ("  %.1f s" % (now - t0) if end else "") + "\n")
        sys.stderr.flush()
    return cb


def phases(who: str):
    """a device's progress events -> a bar per phase: cb(phase, done, total), phase a VYB_PHASE_* number.  A new phase
    (or the same one starting again) begins a new bar; a bar its phase left short of its total (a hash reported every
    64 KiB) is ended with what it reached."""
    from . import proto_gen as P
    cur = {"ph": None, "bar": None, "done": 0, "total": 0}

    def close():
        if cur["bar"] and cur["done"] < cur["total"]:
            sys.stderr.write("\n" if _tty() else "")
            sys.stderr.flush()
        cur["bar"] = None

    def cb(ph: int, done: int, total: int):
        if ph != cur["ph"] or done < cur["done"] or cur["bar"] is None:
            close()
            cur["ph"] = ph
            cur["bar"] = progress("%s %s" % (who, P.VYB_PHASE_NAMES.get(ph, "phase %d" % ph).lower()))
        cur["done"], cur["total"] = done, total
        cur["bar"](done, total)
        if total and done >= total:
            cur["bar"] = None
    return cb

