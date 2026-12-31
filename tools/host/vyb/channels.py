"""The console of a running vy_os image in channels: its log and its text shell's sessions apart on one wire (the
commands at 0x70..0x79, spec/vyb_proto.json groups ch, chid, chp; the image's side is vy_os kernel/cli/vy_cli_chan.c).

Channels is the protocol: requests one at a time, repeated until they are answered; events handed on as they come.
interactive() is `vyb console --shell`: a terminal on a session, the log beside it (Screen: over the line being typed;
Pane: in rows of its own at the bottom). run() is `vyb console -c LINE`: a command, its output, its exit status."""
from __future__ import annotations

import collections
import os
import random
import re
import shutil
import signal
import struct
import sys
import time
import zlib

from . import frame
from . import proto_gen as P
from .client import VybError, st_name

DATA_MAX = 64            # typed bytes in one request: a session that does not read takes little ahead
STALL = 0.4              # how long the rest of a frame may take to come


class WireParser:
    """frame.Parser for a wire that may stop speaking frames at any moment (a crash report is plain text): a damaged
    frame's bytes, and one whose rest does not come, are looked at again as text."""

    def __init__(self):
        self.buf = bytearray()
        self.since = 0.0
        self.bad = 0

    def feed(self, data: bytes, now: float):
        out, text, b, i = [], bytearray(), self.buf, 0
        if data:
            b += data
            self.since = now
        stalled = not data and b and now - self.since > STALL
        n = len(b)

        def put_text():
            if text:
                out.append(("text", bytes(text)))
                text.clear()
        while i < n:
            j = b.find(b"\xa5", i)
            if j < 0:
                text += b[i:]
                i = n
                break
            text += b[i:j]
            i = j
            if n - j < 2:
                if stalled:
                    text += b[j:]
                    i = n
                break
            if b[j + 1] != 0x5A:
                text.append(0xA5)
                i = j + 1
                continue
            if n - j < frame.HDR.size:
                if stalled:
                    i = n
                break
            _, _, ver, cmd, seq, ln, hc = frame.HDR.unpack_from(b, j)
            if frame.crc16(bytes(b[j:j + 8])) != hc or ver != P.VYB_PROTO_VERSION or ln > 4096:
                self.bad += 1
                i = j + 2
                continue
            total = frame.HDR.size + ln + 4
            whole = n - j >= total
            if not whole and not stalled:
                break
            payload = bytes(b[j + frame.HDR.size:j + total - 4])
            if not whole or struct.unpack_from("<I", b, j + total - 4)[0] != zlib.crc32(payload) & 0xFFFFFFFF:
                self.bad += 1
                i = j + frame.HDR.size
                continue
            put_text()
            out.append(("frame", cmd, seq, payload))
            i = j + total
        put_text()
        del b[:i]
        return out


class Channels:
    def __init__(self, t, on_log=None, keepalive: float = 5.0):
        self.t = t
        self.parser = WireParser()
        self.on_log = on_log or (lambda b: None)      # the log's bytes, plain text between frames too
        self.on_text = None                           # those between frames apart: a crash report, the loader's words
        self.on_data = {}                             # channel -> bytes
        self.on_lost = lambda n: None                 # log lines the image dropped
        self.seq = random.randrange(1, 0xFFFF)
        self.keepalive = keepalive
        self.sent_at = 0.0
        self.replies = {}
        self.evt = None
        self.opening = None                           # OPEN's seq until its answer is here
        self.gaps = 0                                 # frames of the image lost on the wire
        self.exits = {}                               # (channel, id) -> status
        self.ended = set()                            # sessions that ended by themselves
        self.unacked = []
        self.sessions = 0
        self.max_data = 0

    # ── the wire ──
    def pump(self, timeout: float = 0.02) -> bool:
        data = self.t.read(timeout)
        for item in self.parser.feed(data, time.time()):
            if item[0] == "text":
                (self.on_text or self.on_log)(item[1])
                continue
            _, cmd, seq, p = item
            if cmd & P.VYB_PROTO_RESP_BIT:
                self.replies[(cmd & 0x7F, seq)] = p
                if seq == self.opening and cmd & 0x7F == P.VYB_CH_OPEN:   # what came before it was for a tool that is gone:
                    self.opening, self.evt, self.gaps, self.unacked = None, 0, 0, []   # not this one's to acknowledge
                    self.exits.clear()
                    self.ended.clear()
                continue
            if not P.VYB_CH_OPEN <= cmd <= P.VYB_CH_PING or not p:
                continue
            if self.evt is not None and seq != self.evt:
                self.gaps += (seq - self.evt) & 0xFFFF
            self.evt = (seq + 1) & 0xFFFF
            ch = p[0]
            if cmd == P.VYB_CH_DATA:
                if ch == P.VYB_CHID_LOG:
                    self.on_log(p[1:])
                elif ch in self.on_data:
                    self.on_data[ch](p[1:])
            elif cmd == P.VYB_CH_EXIT and len(p) >= 7:
                ident, st = struct.unpack_from("<Hi", p, 1)
                self.exits[(ch, ident)] = st
                self.unacked.append((ch, ident))
            elif cmd == P.VYB_CH_SESSION:
                self.ended.add(ch)
            elif cmd == P.VYB_CH_LOST and len(p) >= 5:
                self.on_lost(struct.unpack_from("<I", p, 1)[0])
        return bool(data)

    def _ask(self, cmd: int, payload: bytes, tries: int, timeout: float):
        self.seq = self.seq + 1 & 0xFFFF or 1
        b = frame.build(cmd, self.seq, payload)
        for _ in range(tries):
            self.t.write(b)
            self.sent_at = time.time()
            end = time.time() + timeout
            while time.time() < end:
                self.pump(0.005)
                r = self.replies.pop((cmd, self.seq), None)
                if r is not None:
                    self.replies.clear()
                    return (r[0], r[1:]) if r else (P.VYB_ST_BAD_ARG, b"")
                if not self.t.alive():
                    raise VybError("the port is gone")
        return None

    def ask(self, cmd: int, payload: bytes = b"", ok=(P.VYB_ST_OK,), tries: int = 12, timeout: float = 0.4):
        """a request, repeated until it is answered: (status, the rest of the answer)"""
        r = self._ask(cmd, payload, tries, timeout)
        if r is None:
            raise VybError("%s: no answer" % P.VYB_CH_NAMES.get(cmd, cmd), P.VYB_ST_TIMEOUT)
        if ok and r[0] not in ok:
            raise VybError("%s: %s" % (P.VYB_CH_NAMES.get(cmd, cmd), st_name(r[0])), r[0])
        return r

    def alive(self):
        """now and then: the image keeps the channels as long as it hears from the host; what ended acknowledged"""
        while self.unacked:
            ch, ident = self.unacked.pop()
            self.ask(P.VYB_CH_EXIT, struct.pack("<BH", ch, ident), ok=None)
        if time.time() - self.sent_at > self.keepalive / 4:
            self.ask(P.VYB_CH_PING)

    # ── the protocol ──
    def open(self, timeout: float = 5.0, log: bool = True, kept: bool = False, hush: bool = True):
        """hush: what is on the wire from before goes nowhere"""
        flags = (0 if log else P.VYB_CHP_F_NO_LOG) | (P.VYB_CHP_F_LOG_KEPT if kept else 0)
        end = time.time() + timeout
        on_log, r = self.on_log, None
        if hush:
            self.on_log = lambda b: None
        while r is None:
            self.opening = self.seq + 1 & 0xFFFF or 1
            r = self._ask(P.VYB_CH_OPEN, struct.pack("<BBH", P.VYB_CHP_VERSION, flags, int(self.keepalive * 1000)), 1, 0.4)
            if r is None and time.time() > end:
                self.on_log = on_log
                raise VybError("no answer: no vy_os image with a text shell on this port (its Developer page has the switch)",
                               P.VYB_ST_TIMEOUT)
        self.on_log = on_log
        if r[0] == P.VYB_ST_BAD_CMD:
            raise VybError("vy_boot2 answers on this port: no image is running", r[0])
        if r[0] != P.VYB_ST_OK or len(r[1]) < 4:
            raise VybError("OPEN: %s" % st_name(r[0]), r[0])
        _, self.sessions, self.max_data = struct.unpack_from("<BBH", r[1])
        return self

    def close(self):
        try:
            self._ask(P.VYB_CH_CLOSE, b"", 3, 0.3)
        except (OSError, VybError):
            pass

    def session(self, ch: int, on_data, batch: bool = False, cols: int = 0, rows: int = 0, run: bool = False):
        """batch: for execute(), its input and output bytes as they are; run: for execute() too, on a terminal"""
        self.on_data[ch] = on_data
        self.ended.discard(ch)
        op = P.VYB_CHP_SESSION_OPEN_BATCH if batch else P.VYB_CHP_SESSION_OPEN_RUN if run else P.VYB_CHP_SESSION_OPEN
        self.ask(P.VYB_CH_SESSION, struct.pack("<BBHH", ch, op, cols, rows))

    def type(self, ch: int, data: bytes, most: int = DATA_MAX) -> bytes:
        """typed bytes; what the session has no room for now comes back"""
        while data:
            st, _ = self.ask(P.VYB_CH_DATA, bytes([ch]) + data[:most], ok=(P.VYB_ST_OK, P.VYB_ST_BUSY, P.VYB_ST_BAD_STATE))
            if st != P.VYB_ST_OK:
                return data if st == P.VYB_ST_BUSY else b""
            data = data[most:]
        return data

    def signal(self, ch: int, sig: int):
        self.ask(P.VYB_CH_SIGNAL, bytes([ch, sig]), ok=None)

    def size(self, ch: int, cols: int, rows: int):
        self.ask(P.VYB_CH_SIZE, struct.pack("<BHH", ch, cols, rows), ok=None)

    def execute(self, ch: int, ident: int, line: str):
        self.exits.pop((ch, ident), None)
        end = time.time() + 5
        while True:
            st, _ = self.ask(P.VYB_CH_EXEC, struct.pack("<BH", ch, ident) + line.encode(), ok=None)
            if st != P.VYB_ST_BUSY or time.time() > end:
                break
            self.alive()
            self.pump(0.02)
        if st != P.VYB_ST_OK:
            raise VybError("%r: %s" % (line, "too long, or empty" if st == P.VYB_ST_BAD_ARG else st_name(st)), st)

    def reboot(self, mode: int, slot: int = 0):
        """the image restarts itself (its settings written out first)"""
        r = self._ask(P.VYB_CMD_REBOOT, bytes([mode, slot]), 4, 0.5)
        if r is None:
            raise VybError("REBOOT: no answer from a running image", P.VYB_ST_TIMEOUT)
        if r[0] != P.VYB_ST_OK:
            raise VybError("REBOOT: %s" % st_name(r[0]), r[0])


# ── the log, line by line ──
class LogLines:
    """whole lines out of the log's bytes, to a file (each with the time) and to a view"""

    def __init__(self, path=None, view=None):
        self.f = None if not path else sys.stderr if path == "-" else open(path, "a", buffering=1, errors="replace")
        self.stamp = bool(path) and path != "-"
        self.view = view
        self.part = b""

    def feed(self, data: bytes):
        self.part += data.replace(b"\0", b"")
        *lines, self.part = self.part.split(b"\n")
        for ln in lines:
            self.line(ln.rstrip(b"\r").decode("utf8", "replace"))

    def line(self, s: str):
        if self.f:
            t = time.time()
            self.f.write("%s.%03d %s\n" % (time.strftime("%H:%M:%S", time.localtime(t)), t * 1000 % 1000, s) if self.stamp else s + "\n")
        if self.view:
            self.view(s)

    def lost(self, n: int):
        self.line("[%d lines of the log lost]" % n)

    def end(self):
        if self.part:
            self.feed(b"\n")
        if self.f and self.f is not sys.stderr:
            self.f.close()


CLEAN = re.compile(r"\x1b\[[0-9;?]*[@-~]|[\x00-\x08\x0b-\x1f\x7f]")


class Screen:
    """the session on the terminal, the log's lines above the line being typed; while an app has the screen (the
    alternate one) they wait, and come after it"""

    def __init__(self, write, cols: int, rows: int):
        self.w, self.cols, self.rows = write, cols, rows
        self.row = b""                    # the session's row the cursor is on, as it was written
        self.alt = False
        self.held = collections.deque(maxlen=500)
        self.dropped = 0

    def session_size(self):
        return self.cols, self.rows

    def resize(self, cols: int, rows: int):
        self.cols, self.rows = cols, rows

    def data(self, b: bytes):
        self.w(b)
        tail = (self.row + b)[-4096:]
        for m in re.finditer(rb"\x1b\[\?(?:1049|1047|47)([hl])", tail[max(0, len(self.row) - 8):]):
            self.alt = m.group(1) == b"h"
        k = tail.rfind(b"\n")
        self.row = tail[k + 1:]
        k = self.row.rfind(b"\r", 0, max(0, len(self.row) - 1))
        if k > 0:
            self.row = self.row[k:]
        if not self.alt and self.held:
            held, self.held = list(self.held), collections.deque(maxlen=500)
            if self.dropped:
                held.insert(0, "[%d lines of the log before these]" % self.dropped)
                self.dropped = 0
            for s in held:
                self.log(s)

    def log(self, s: str):
        if self.alt:
            self.dropped += len(self.held) == self.held.maxlen
            self.held.append(s)
            return
        self.w(b"\r\x1b[K" + CLEAN.sub("", s).encode("utf8", "replace") + b"\r\n" + self.row)

    def end(self):
        pass


class Pane(Screen):
    """the session in the terminal's upper rows, the last lines of the log in the lower ones"""
    AGAIN = re.compile(rb"\x1b\[\?(?:1049|1047|47)[hl]|\x1b\[[0-3]?J|\x1bc|\x1b\[[0-9;]*r")

    def __init__(self, write, cols: int, rows: int, lines: int):
        super().__init__(write, cols, rows)
        self.want = lines
        self.last = collections.deque(maxlen=200)
        self.w(b"\r\n" * lines + b"\x1b[%dA" % lines)
        self.paint(True)

    def lines(self):
        return max(0, min(self.want, self.rows - 6))

    def session_size(self):
        n = self.lines()
        return self.cols, self.rows - n - 1 if n else self.rows

    def resize(self, cols: int, rows: int):
        super().resize(cols, rows)
        self.paint(True)

    def paint(self, region: bool):
        n = self.lines()
        if not n:
            return
        top = self.rows - n
        out = b"\x1b7"
        if region:
            out += b"\x1b[1;%dr" % (top - 1)
        out += b"\x1b[%d;1H\x1b[0;7m%s\x1b[0m" % (top, " log ".ljust(self.cols).encode())
        last = list(self.last)[-n:]
        for i in range(n):
            s = CLEAN.sub("", last[i]) if i < len(last) else ""
            out += b"\x1b[%d;1H%s\x1b[K" % (top + 1 + i, s[:self.cols].encode("utf8", "replace"))
        self.w(out + b"\x1b8")

    def data(self, b: bytes):
        self.w(b)
        if self.AGAIN.search(b):
            self.paint(True)

    def log(self, s: str):
        self.last.append(s)
        self.paint(False)

    def end(self):
        self.w(b"\x1b7\x1b[r\x1b8\x1b[0m")


# ── the commands ──
def interactive(t, log=None, pane: int = 0, kept: bool = False, fd_in: int = None, fd_out: int = None, timeout: float = 5.0,
                line: str = None, quiet: bool = False) -> int:
    """a session on this terminal until it ends or Ctrl-] is typed. line: that command only, without a prompt; its status.
    quiet: the log stays out of sight"""
    import select
    import termios
    fd_in = sys.stdin.fileno() if fd_in is None else fd_in
    fd_out = sys.stdout.fileno() if fd_out is None else fd_out

    def out(b: bytes):
        while b:
            b = b[os.write(fd_out, b):]

    def term():
        try:
            c, r = os.get_terminal_size(fd_out)
        except OSError:
            c, r = shutil.get_terminal_size()
        return c or 80, r or 24
    c = Channels(t)
    was = termios.tcgetattr(fd_in)
    raw = termios.tcgetattr(fd_in)
    raw[0] &= ~(termios.ICRNL | termios.IXON | termios.INLCR | termios.IGNCR)
    raw[1] &= ~termios.OPOST
    raw[3] &= ~(termios.ICANON | termios.ECHO | termios.ISIG | termios.IEXTEN)
    raw[6][termios.VMIN], raw[6][termios.VTIME] = 0, 0
    ch = P.VYB_CHID_CONSOLE
    lines = LogLines(log)
    c.on_log, c.on_lost = lines.feed, lines.lost
    c.open(timeout, log=not quiet or bool(log), kept=kept)
    if line is None:
        out(b"[Ctrl-] leaves]\r\n")
    size = term()
    scr = Pane(out, *size, pane) if pane else Screen(out, *size)
    if not quiet:
        lines.view = scr.log
    resized = [False]
    old = signal.signal(signal.SIGWINCH, lambda *_: resized.__setitem__(0, True)) if hasattr(signal, "SIGWINCH") else None
    typed, code = b"", 0
    try:
        termios.tcsetattr(fd_in, termios.TCSANOW, raw)
        c.session(ch, scr.data, False, *scr.session_size(), run=line is not None)
        if line is not None:
            c.execute(ch, 1, line)
        while ch not in c.ended:
            if (ch, 1) in c.exits:
                code = c.exits[(ch, 1)] & 0xFF
                c.alive()
                break
            if resized[0]:
                resized[0] = False
                scr.resize(*term())
                c.size(ch, *scr.session_size())
            c.pump(0.005)
            c.alive()
            if select.select([fd_in], [], [], 0)[0]:
                b = os.read(fd_in, 4096)
                if not b or b"\x1d" in b:
                    break
                for k in re.split(rb"([\x03\x1c])", b):
                    if k in (b"\x03", b"\x1c"):        # at once, past what waits to be read
                        typed = b""
                        c.signal(ch, P.VYB_CHP_SIG_INT if k == b"\x03" else P.VYB_CHP_SIG_QUIT)
                    else:
                        typed += k
            if typed:
                typed = c.type(ch, typed)
    except VybError as e:
        out(("\r\nvyb: %s\r\n" % e).encode())
        code = 2
    finally:
        if old is not None:
            signal.signal(signal.SIGWINCH, old)
        c.close()
        scr.end()
        lines.view = None
        lines.end()
        termios.tcsetattr(fd_in, termios.TCSANOW, was)
        if line is None or scr.row.strip(b"\r"):
            out(b"\r\n")
    if c.gaps:
        sys.stderr.write("vyb: %d frames were lost on the wire\n" % c.gaps)
    return code


def run(t, commands, log=None, stdin=None, stdout=None, limit: float = 0, timeout: float = 5.0) -> int:
    """commands one after the other in one session, up to the first that fails; its exit status. 124: the time was up;
    254: a command ended well but part of its output was lost on the wire. stdin: a binary file given to them. Its
    bytes and those of the output are as they are."""
    stdout = stdout or sys.stdout.buffer
    lines = LogLines(log)
    c = Channels(t, on_log=lines.feed if log else None)
    c.on_lost = lines.lost if log else c.on_lost
    ch, status = P.VYB_CHID_CONSOLE, 0

    def data(b: bytes):
        stdout.write(b)
        stdout.flush()
    c.open(timeout, log=bool(log))
    try:
        c.session(ch, data, True)
        typed, ended = b"", stdin is None
        end = time.time() + limit if limit else None
        for i, line in enumerate(commands):
            key = (ch, i + 1)
            c.execute(ch, i + 1, line)
            late = False
            while key not in c.exits:
                c.pump(0.005)
                c.alive()
                if not ended and len(typed) < 4096:
                    b = stdin.read(4096)
                    typed += b
                    if not b:
                        ended = True
                        if not typed:
                            c.signal(ch, P.VYB_CHP_SIG_EOF)
                if typed:
                    typed = c.type(ch, typed, c.max_data)
                    if not typed and ended:
                        c.signal(ch, P.VYB_CHP_SIG_EOF)
                if end and time.time() > end and not late:
                    late, end = True, time.time() + 2
                    c.signal(ch, P.VYB_CHP_SIG_QUIT)
                elif late and time.time() > end:
                    break
            if late:
                sys.stderr.write("vyb: %r: the time was up\n" % line)
                return 124
            status = c.exits[key] & 0xFF
            c.alive()
            if status:
                break
        if c.gaps and not status:
            sys.stderr.write("vyb: %d frames were lost on the wire: the output is not whole\n" % c.gaps)
            status = 254
        return status
    finally:
        c.close()
        lines.end()
