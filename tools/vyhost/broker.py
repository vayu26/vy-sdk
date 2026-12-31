"""One process per board that has its port, for as long as somebody uses the board: `vy logcat` in one window and `vy
install` in another are two clients of it. Started by the first, gone LINGER seconds after the last; the console is plain
text again then, and the port free for `vyb` (`vy release` does it at once).

A client is on a Unix socket. It is told in one line of JSON how it went ({"ok": true} or {"error": ..}),
and from then on hears what an image says on its console (vy_boot2 spec, groups ch, chid, chp): Channels of vy_boot2's
host package work on it as on a cable. A line of text that begins with SAYS is this process's own: why it ends.
Here a client's sessions get their real channels, and:
  - DATA for a session is taken up to QUEUE bytes ahead, in frames of up to CHUNK, and goes on in the image's size;
  - the log is asked for once, with what the image has kept, and copied to each who wants it;
  - text between the frames (a crash report, boot2's words, an image that starts) goes to those too."""
from __future__ import annotations

import collections
import fcntl
import json
import os
import re
import select
import socket
import struct
import sys
import tempfile
import termios
import time

from vyb import frame
from vyb import proto_gen as P
from vyb.channels import Channels, WireParser
from vyb.client import VybError
from vyb.transport import PortDenied, open_transport, usb_ids

from . import ports

PAD = 16                 # zero bytes after every write to a USB-UART bridge: the T5's keeps the last ones until more follow (vyb's
                         # TAIL_PAD). The image skips them
LINGER = 1.0             # seconds without a client
QUEUE = 65536            # input taken ahead for a session
CHUNK = 2048             # the most in one DATA from a client
LOG_KEEP = 1 << 20       # of the log, for one who comes later
STUCK = 64 << 20         # a client that takes nothing: dropped with that much waiting for it
SAYS = b"\0vy: "
QUIET = 3.0              # an image that went away: nothing is written that long after the last sign of its port (a byte in
                         # boot2's window keeps it from starting the image)
RELEASE = 0x7F           # a client's word to the broker itself: let go of the port (no command of the protocol)
STARTS = re.compile(rb"ESP-ROM:|\brst:0x|(?m:^)(?:boot2|vyb): ")   # a chip that was reset: its ROM, boot2
RUNS = re.compile(rb"(?m)^\[\d+\|[A-Z]{3}\|")   # a line of a running image's log


def place() -> str:
    d = os.path.join(tempfile.gettempdir(), "vy-%d" % os.getuid())
    os.makedirs(d, mode=0o700, exist_ok=True)
    st = os.stat(d)
    if st.st_uid != os.getuid() or st.st_mode & 0o077:
        raise VybError("%s is not this user's alone" % d)
    return d


def files(ident: str):
    base = os.path.join(place(), re.sub(r"[^A-Za-z0-9]", "_", ident)[-60:])
    return base + ".sock", base + ".lock", base + ".log"


class Client:
    def __init__(self, s: socket.socket):
        self.s = s
        self.parser = WireParser()
        self.out = bytearray()
        self.evt = 0
        self.last = None             # (cmd, seq, its answer)
        self.real = {}               # its channel -> the image's
        self.log = None              # how far it has the log (a count of bytes); None: it does not want it
        self.asks = None             # it asked for the log: with what is kept of it, or without
        self.gone = False

    def put(self, b: bytes):
        self.out += b
        self.flush()

    def flush(self):
        while self.out and not self.gone:
            try:
                n = self.s.send(self.out[:262144])
            except BlockingIOError:
                break
            except OSError:
                self.gone = True
                break
            del self.out[:n]
        if len(self.out) > STUCK:
            self.gone = True

    def bye(self, why: str):
        self.put(SAYS + why.encode() + b"\n")
        self.gone = True

    def event(self, cmd: int, payload: bytes):
        self.put(frame.build(cmd, self.evt, payload))
        self.evt = self.evt + 1 & 0xFFFF

    def answer(self, cmd: int, seq: int, payload: bytes):
        b = frame.build(cmd | P.VYB_PROTO_RESP_BIT, seq, payload)
        self.last = (cmd, seq, b)
        self.put(b)


class Session:
    def __init__(self, owner: Client, ch: int):
        self.owner, self.ch = owner, ch    # ch: the owner's number for it
        self.todo = collections.deque()    # bytes, or a signal: in this order
        self.bytes = 0


class Broker:
    def __init__(self, ident: str, port: str, baud: int, linger: float):
        self.ident, self.port, self.baud, self.linger = ident, port, baud, linger
        self.clients = []
        self.sessions = {}                 # the image's channel -> Session
        self.t = self.c = None
        self.log = bytearray()             # what came of it, from the count log_at on
        self.log_at = 0
        self.log_new = 0                   # from this count on it was printed after it was asked for
        self.log_on = False
        self.rebooted, self.plain, self.loader = False, b"", False
        self.lost = 0.0                    # when the image went away; 0: it is there
        self.quit = False
        self.mine = None                   # the port's fd that is held for this process alone

    # ── the image ──
    def start(self):
        t = open_transport(self.port, self.baud, wait=2.0)
        if usb_ids(self.port)[0] in ports.BRIDGES:
            t.tail_pad = PAD
        try:
            self.t, self.c = t, Channels(t, on_log=self.on_text)
            self.c.on_lost, self.c.on_text = self.on_lines_lost, self.on_plain
            self.c.open(3.0, log=False)
        except BaseException:
            t.close()
            raise

    def on_plain(self, b: bytes):
        """text between the frames: a crash report; or the board restarted without a word to this process"""
        self.on_text(b)
        self.plain = (self.plain + b)[-400:]
        if not self.lost and STARTS.search(self.plain):
            self.rebooted = True

    def on_text(self, b: bytes):
        if not self.log_on and not self.lost:
            return                                       # (nobody wants it)
        self.log += b
        if len(self.log) > 2 * LOG_KEEP:
            self.log_at += len(self.log) - LOG_KEEP
            del self.log[:-LOG_KEEP]
        for k in self.clients:
            self.log_to(k)

    def log_to(self, k: Client):
        if k.log is None:
            return
        end = self.log_at + len(self.log)
        for at in range(max(k.log, self.log_at), end, CHUNK):
            i = at - self.log_at
            k.event(P.VYB_CH_DATA, bytes([P.VYB_CHID_LOG]) + self.log[i:i + CHUNK])
        k.log = max(k.log, end)

    def on_lines_lost(self, n: int):
        for k in self.clients:
            if k.log is not None:
                k.event(P.VYB_CH_LOST, struct.pack("<BI", P.VYB_CHID_LOG, n))

    def log_want(self, want: bool):
        """asked for as long as somebody wants it: from the first line that is kept"""
        if want == self.log_on or self.lost:
            return
        self.log_on = want
        if want:
            self.log_new = self.log_at + len(self.log)
        op = P.VYB_CHP_SESSION_OPEN if want else P.VYB_CHP_SESSION_CLOSE
        r = self.c.ask(P.VYB_CH_SESSION, struct.pack("<BBHH", P.VYB_CHID_LOG, op, 0, 0))
        if want:
            self.log_new += struct.unpack_from("<I", r[1])[0]
        else:
            self.log_at += len(self.log)
            self.log.clear()

    def log_start(self, k: Client, kept: bool):
        self.log_want(True)
        k.log = self.log_at if kept else max(self.log_new, self.log_at + len(self.log))
        self.log_to(k)

    def gone(self, why: str):
        """the image does not answer: its sessions are over; those who only read the log stay and hear what follows"""
        for k in self.clients:
            if k.log is None or k.real:
                k.bye(why)
        self.sessions.clear()
        self.lost, self.loader, self.plain = time.time(), False, b""
        self.log_on = False
        self.on_text(b"\n" + SAYS + why.encode() + b"\n")
        print("%s: %s" % (self.ident, why), flush=True)

    def again(self):
        """an image that went away, once nothing says that its board is still starting"""
        if time.time() - self.lost < QUIET and not RUNS.search(self.plain):   # (a line of the new image)
            return
        try:
            self.c.open(0.5, log=False, hush=False)
        except VybError as e:
            self.lost = time.time()
            if e.status == P.VYB_ST_BAD_CMD and not self.loader:
                self.loader = True
                self.on_text(SAYS + b"the board is in its loader, no image runs\n")
            return
        self.on_text(SAYS + b"the board is back\n")
        self.lost = 0.0
        self.log_want(any(k.log is not None for k in self.clients))
        for k in self.clients:                         # (its log from the start: all of it is new)
            self.log_to(k)

    # ── a client ──
    def close(self, k: Client):
        for ch in [r for r, s in self.sessions.items() if s.owner is k]:
            self.close_session(ch)
        self.clients.remove(k)
        k.s.close()
        self.log_want(any(x.log is not None for x in self.clients))

    def close_session(self, real: int):
        s = self.sessions.pop(real)
        s.owner.real.pop(s.ch, None)
        self.c.on_data.pop(real, None)
        if not self.lost:
            self.c.ask(P.VYB_CH_SESSION, struct.pack("<BBHH", real, P.VYB_CHP_SESSION_CLOSE, 0, 0), ok=None)

    def request(self, k: Client, cmd: int, seq: int, p: bytes):
        if k.last and k.last[:2] == (cmd, seq):
            k.put(k.last[2])
            return
        k.answer(cmd, seq, self.serve(k, cmd, p))

    def serve(self, k: Client, cmd: int, p: bytes) -> bytes:
        ok, bad = bytes([P.VYB_ST_OK]), bytes([P.VYB_ST_BAD_ARG])
        c = self.c
        if cmd == P.VYB_CMD_REBOOT:
            if self.lost:
                return bytes([P.VYB_ST_TIMEOUT])
            r = c._ask(cmd, p, 4, 0.5)
            if r and r[0] == P.VYB_ST_OK:
                self.rebooted = True
            return bytes([r[0]]) + r[1] if r else bytes([P.VYB_ST_TIMEOUT])
        if cmd == P.VYB_CH_OPEN:
            if len(p) < 4 or p[0] != P.VYB_CHP_VERSION:
                return bytes([P.VYB_ST_UNSUPPORTED])
            for real in list(k.real.values()):
                self.close_session(real)
            k.evt = 0
            if not p[1] & P.VYB_CHP_F_NO_LOG and k.log is None:
                k.asks = bool(p[1] & P.VYB_CHP_F_LOG_KEPT)
            return ok + struct.pack("<BBH", P.VYB_CHP_VERSION, c.sessions, CHUNK)
        if cmd == P.VYB_CH_PING:
            return ok + bytes([sum(1 << ch for ch in k.real)])
        if cmd == P.VYB_CH_CLOSE:
            for real in list(k.real.values()):
                self.close_session(real)
            return ok
        if not p:
            return bad
        ch, real = p[0], k.real.get(p[0])
        if cmd == P.VYB_CH_SESSION:
            if len(p) < 6:
                return bad
            if self.lost:
                return bytes([P.VYB_ST_TIMEOUT])
            if real is not None:
                self.close_session(real)
            if p[1] == P.VYB_CHP_SESSION_CLOSE:
                return ok if real is not None else bytes([P.VYB_ST_BAD_STATE])
            free = [n for n in range(P.VYB_CHID_CONSOLE, P.VYB_CHID_CONSOLE + c.sessions) if n not in self.sessions]
            if not free:
                return bytes([P.VYB_ST_BUSY])
            real = free[0]
            r = c.ask(cmd, bytes([real]) + p[1:], ok=None)
            if r[0] == P.VYB_ST_OK:
                k.real[ch] = real
                self.sessions[real] = Session(k, ch)
                c.ended.discard(real)
                for key in [x for x in c.exits if x[0] == real]:
                    del c.exits[key]
                c.on_data[real] = lambda b: k.event(P.VYB_CH_DATA, bytes([ch]) + b)
            return bytes([r[0]]) + r[1]
        if real is None:
            return bytes([P.VYB_ST_BAD_STATE])
        s = self.sessions[real]
        if cmd == P.VYB_CH_EXIT:
            return ok                                  # (the image's was acknowledged here)
        if cmd == P.VYB_CH_DATA:
            if s.bytes + len(p) - 1 > QUEUE:
                return bytes([P.VYB_ST_BUSY])
            if len(p) > 1:
                s.todo.append(p[1:])
                s.bytes += len(p) - 1
            return ok
        if cmd == P.VYB_CH_SIGNAL and len(p) >= 2:
            if p[1] == P.VYB_CHP_SIG_EOF and s.todo:   # after what is on its way
                s.todo.append(p[1])
                return ok
            if p[1] in (P.VYB_CHP_SIG_INT, P.VYB_CHP_SIG_QUIT):
                s.todo.clear()
                s.bytes = 0
        r = c.ask(cmd, bytes([real]) + p[1:], ok=None)
        return bytes([r[0]]) + r[1]

    def forward(self, real: int, s: Session) -> bool:
        """a piece of what a session was sent; False: there is no room for it now"""
        x = s.todo[0]
        if isinstance(x, int):
            self.c.signal(real, x)
            s.todo.popleft()
            return True
        n = self.c.max_data
        st, _ = self.c.ask(P.VYB_CH_DATA, bytes([real]) + x[:n], ok=None)
        if st == P.VYB_ST_BUSY:
            return False
        s.todo.popleft()
        s.bytes -= min(n, len(x))
        if st != P.VYB_ST_OK:                          # (the session is over)
            s.todo.clear()
            s.bytes = 0
        elif len(x) > n:
            s.todo.appendleft(x[n:])
        return True

    def ended(self):
        c = self.c
        if c.gaps:                                     # frames lost on the wire: in each one's own count too
            c.gaps = 0
            for k in self.clients:
                k.evt = k.evt + 1 & 0xFFFF
        for (real, ident), st in list(c.exits.items()):
            del c.exits[(real, ident)]
            s = self.sessions.get(real)
            if s:
                s.owner.event(P.VYB_CH_EXIT, struct.pack("<BHi", s.ch, ident, st))
        for real in list(c.ended):
            c.ended.discard(real)
            s = self.sessions.pop(real, None)
            if s:
                s.owner.real.pop(s.ch, None)
                c.on_data.pop(real, None)
                s.owner.event(P.VYB_CH_SESSION, struct.pack("<BBHH", s.ch, P.VYB_CHP_SESSION_CLOSE, 0, 0))

    # ── the loop ──
    def port_fd(self):
        t = self.t
        try:
            return t.s.fileno() if hasattr(t, "s") else getattr(t, "fd", None)
        except Exception:
            return None

    def turn(self, ls: socket.socket, wait: float):
        fd = self.port_fd()
        if fd != self.mine and hasattr(self.t, "s"):   # nobody else may open it: what comes would go to either
            self.mine = fd
            try:
                fcntl.ioctl(fd, termios.TIOCEXCL)
            except (OSError, TypeError, ValueError):
                pass
        rd = [ls] + [k.s for k in self.clients] + ([fd] if fd is not None and fd >= 0 else [])
        wr = [k.s for k in self.clients if k.out]
        r, _, _ = select.select(rd, wr, [], wait if fd is not None else min(wait, 0.005))
        self.c.pump(0)
        self.ended()
        if ls in r:
            s, _ = ls.accept()
            s.setblocking(False)
            k = Client(s)
            self.clients.append(k)
            k.put(json.dumps({"ok": True}).encode() + b"\n")
        for k in [k for k in self.clients if not k.gone]:
            k.flush()
            if k.s in r:
                self.hear(k)
        for k in [k for k in self.clients if k.gone]:
            self.close(k)

    def hear(self, k: Client):
        try:
            b = k.s.recv(65536)
        except BlockingIOError:
            return
        except OSError:
            b = b""
        for item in k.parser.feed(b, time.time()) if b else ():
            if item[0] == "frame" and item[1] == RELEASE:
                self.quit = True
            elif item[0] == "frame":
                self.request(k, item[1], item[2], item[3])
        if k.asks is not None:
            kept, k.asks = k.asks, None
            self.log_start(k, kept)
        if not b:
            k.gone = True

    def run(self, ls: socket.socket):
        alone = time.time()
        while not self.quit:
            try:
                went = [self.forward(real, s) for real, s in list(self.sessions.items()) if s.todo]
                self.turn(ls, 0.0 if any(went) else 0.003 if went else 0.25)
                if self.lost:
                    self.again()
                else:
                    self.c.alive()
                if self.rebooted:
                    self.rebooted = False
                    raise VybError("the board restarts")
            except PortDenied:
                raise
            except (VybError, OSError) as e:           # (the port's own errors are OSErrors)
                if self.lost:
                    self.lost = time.time()
                    time.sleep(0.1)
                else:
                    self.gone(str(e))
            if self.clients:
                alone = time.time()
            elif self.lost or time.time() - alone > self.linger:
                break
        for k in self.clients:
            k.bye("the port was let go")
        if not self.lost:
            self.c.close()
        self.t.close()


def main(ident: str, port: str, baud: int) -> int:
    sock, lock, _ = files(ident)
    lf = open(lock, "w")
    end = time.time() + 5
    while True:                                        # (one before that is on its way out)
        try:
            fcntl.flock(lf, fcntl.LOCK_EX | fcntl.LOCK_NB)
            break
        except OSError:
            if time.time() > end:
                return 0
            time.sleep(0.02)
    try:
        os.unlink(sock)
    except FileNotFoundError:
        pass
    b = Broker(ident, port, baud, float(os.environ.get("VY_LINGER") or LINGER))
    ls = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
    err = ""
    try:
        b.start()
    except (VybError, OSError, PortDenied) as e:
        err = str(e)
    ls.bind(sock)
    ls.listen(16)
    try:
        if err:                                        # to those who wait for it, and no more
            print("%s: %s" % (ident, err), flush=True)
            ls.settimeout(1.0)
            try:
                while True:
                    s, _ = ls.accept()
                    s.sendall(json.dumps({"error": err}).encode() + b"\n")
                    s.close()
                    ls.settimeout(0.1)
            except OSError:
                pass
            return 1
        b.run(ls)
        return 0
    finally:
        try:
            os.unlink(sock)
        except FileNotFoundError:
            pass
        ls.close()
