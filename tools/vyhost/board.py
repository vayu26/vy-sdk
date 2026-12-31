"""A board as the commands use it: its broker found or started, a line of its shell run with bytes in and out, its files,
an app read for what it asks for. Everything is done by the shell's own commands (kernel/docs/vy_text_shell.md): what
crosses the wire is a command, its input and its output, byte for byte."""
from __future__ import annotations

import hashlib
import json
import os
import re
import select
import shlex
import socket
import subprocess
import sys
import threading
import time

from vyb import proto_gen as P
from vyb.channels import Channels
from vyb.client import VybError

from . import broker
from .ports import BoardError, Port, remember


class SockTransport:
    """a broker's client: what Channels asks of a port"""

    def __init__(self, s: socket.socket):
        self.s, self.up = s, True

    def read(self, timeout: float = 0.05) -> bytes:
        try:
            if not select.select([self.s], [], [], timeout)[0]:
                return b""
            b = self.s.recv(262144)
        except OSError:
            b = b""
        self.up = bool(b)
        return b

    def write(self, data: bytes) -> None:
        try:
            self.s.sendall(data)
        except OSError:
            self.up = False

    def alive(self) -> bool:
        return self.up

    def close(self) -> None:
        self.s.close()


def _hello(s: socket.socket, wait: float):
    """the broker's first line; None: it was on its way out"""
    s.settimeout(wait)
    b = b""
    try:
        while not b.endswith(b"\n"):
            c = s.recv(1)
            if not c:
                return None
            b += c
    except OSError:
        return None
    s.settimeout(None)
    return json.loads(b)


def dial(port: Port, baud: int = 0, start: bool = True) -> SockTransport:
    path, _, log = broker.files(port.id)
    end, spawned = time.time() + 12, None
    while True:
        s = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
        try:
            s.connect(path)
            r = _hello(s, 12)
        except OSError:
            r = None
        if r and r.get("ok"):
            return SockTransport(s)
        s.close()
        if r:
            raise BoardError("%s: %s" % (port.name or port.id, r.get("error", "?")))
        if not start:
            raise BoardError("nobody has %s open" % (port.name or port.id))
        if time.time() > end:
            raise BoardError("%s: its broker does not start (%s)" % (port.name or port.id, log))
        if spawned is None or spawned.poll() is not None:
            env = dict(os.environ)
            if port.serial and port.id == port.serial:
                env["VYB_PORT_SERIAL"] = port.serial       # (this one, whatever name its port gets)
            else:
                env.pop("VYB_PORT_SERIAL", None)
            with open(log, "a") as f:
                spawned = subprocess.Popen([sys.executable, os.path.realpath(sys.argv[0]), "--broker", port.id, port.path, str(baud or port.baud or 115200)],
                                           stdin=subprocess.DEVNULL, stdout=f, stderr=f, start_new_session=True, env=env, cwd="/")
        time.sleep(0.02)


class Failed(Exception):
    """a command of the board's that did not end well: what it said"""

    def __init__(self, status: int, said: str):
        super().__init__(said or "status %d" % status)
        self.status = status


def quote(s: str) -> str:
    return shlex.quote(s)


class Board:
    def __init__(self, port: Port, baud: int = 0):
        self.port = port
        self.t = dial(port, baud)
        self.said = ""                         # the broker's last word
        self.c = Channels(self.t, on_log=self._log)
        self.c.open(5.0, log=False)
        self.on_log = lambda b: None
        self.ident = 0
        self.fresh = False                     # a batch session is open and its input has not ended

    def close(self):
        self.c.close()
        self.t.close()

    def _log(self, b: bytes):
        i = b.find(broker.SAYS)
        if i >= 0:
            self.said = b[i + len(broker.SAYS):].split(b"\n")[0].decode("utf8", "replace")
        self.on_log(b)

    # ── a line of its shell ──
    def exec(self, line: str, out=None, stdin=None, limit: float = 0) -> int:
        """its exit status; 254: it ended well, but part of its output was lost on the wire. out: its output, as it comes.
        stdin: bytes, or a file: its input, whole, and then its end; None: no input"""
        c, ch = self.c, P.VYB_CHID_CONSOLE
        out = out or (lambda b: None)
        try:
            if self.fresh and ch not in c.ended:
                c.on_data[ch] = out
            else:
                self._session(out)
            self.ident = self.ident % 0xFFFF + 1
            key = (ch, self.ident)
            c.gaps = 0
            c.execute(ch, self.ident, line)
            self.fresh = stdin is None
            fd = stdin if stdin is not None and not isinstance(stdin, (bytes, bytearray)) else None
            todo, more = bytes(stdin) if isinstance(stdin, (bytes, bytearray)) else b"", stdin is not None
            end = time.time() + limit if limit else 0
            while key not in c.exits:
                c.pump(0 if todo or (more and fd and self._ready(fd)) else 0.01 if more else 0.05)
                c.alive()
                if key in c.exits:
                    break
                if more and fd and len(todo) < broker.QUEUE and self._ready(fd):
                    b = os.read(fd.fileno(), broker.QUEUE)
                    todo += b
                    if not b:
                        fd = None
                if todo:
                    n = len(todo)
                    todo = c.type(ch, todo, c.max_data)
                    if len(todo) == n:
                        c.pump(0.005)          # (no room: the command reads as fast as it can)
                if more and not todo and not fd:
                    more = False
                    c.signal(ch, P.VYB_CHP_SIG_EOF)
                if end and time.time() > end:
                    end = time.time() + 2
                    limit, was = 0, limit
                    if not was:
                        break
                    c.signal(ch, P.VYB_CHP_SIG_QUIT)
            st = c.exits.pop(key, 124) & 0xFF
            return st or (254 if c.gaps else 0)
        except KeyboardInterrupt:
            self.fresh = False
            c.signal(ch, P.VYB_CHP_SIG_INT)
            raise
        except VybError as e:
            raise BoardError(self.said or str(e))

    @staticmethod
    def _ready(f) -> bool:
        return bool(select.select([f], [], [], 0)[0])

    def _session(self, out):
        end = time.time() + 5
        while True:
            try:
                self.c.session(P.VYB_CHID_CONSOLE, out, True)
                self.fresh = True
                return
            except VybError as e:
                if e.status == P.VYB_ST_TIMEOUT:
                    raise BoardError("%s does not answer: it starts, or no image runs on it" % (self.port.name or self.port.id))
                if e.status != P.VYB_ST_BUSY:
                    raise
                if time.time() > end:
                    raise BoardError("%d sessions are open on the board already" % self.c.sessions)
            time.sleep(0.05)

    def ask(self, line: str, stdin=None, ok=(0,)) -> str:
        """what it prints; raises Failed"""
        got = bytearray()
        st = self.exec(line, got.extend, stdin)
        text = got.decode("utf8", "replace")
        if st == 254:
            raise Failed(st, "part of the answer was lost on the wire")
        if st not in ok:
            raise Failed(st, text.strip())
        return text

    # ── its files ──
    def kind(self, path: str) -> str:
        """d, f, or nothing"""
        return self.ask("if [ -d %s ]; then echo d; elif [ -e %s ]; then echo f; fi" % (quote(path), quote(path))).strip()

    def names(self, path: str) -> list:
        """what a directory has: rows as ls_row makes them"""
        out = []
        for ln in self.ask("ls -l -a %s" % quote(path)).splitlines():
            row = ls_row(ln)
            if row:
                out.append(row)
        return out

    def put(self, f, path: str, on=None) -> int:
        """a file of this computer (open, binary) to the card, read back there; its bytes"""
        h, n = hashlib.sha256(), 0
        r, w = os.pipe()

        def feed():
            nonlocal n
            try:
                while True:
                    b = f.read(65536)
                    if not b:
                        break
                    h.update(b)
                    n += len(b)
                    while b:
                        b = b[os.write(w, b):]
                    if on:
                        on(n)
            except OSError:
                pass
            finally:
                os.close(w)
        th = threading.Thread(target=feed, daemon=True)
        th.start()
        with os.fdopen(r, "rb", buffering=0) as rf:
            self.ask("cat > %s" % quote(path), stdin=rf)
        th.join()
        if self.sum(path) != h.hexdigest():
            raise Failed(1, "%s: what is on the card is not what was sent" % path)
        return n

    def sum(self, path: str) -> str:
        for again in (True, True, False):              # (its answer may be what a bad line loses)
            try:
                return self.ask("sha256sum %s" % quote(path)).split(" ")[0]
            except Failed as e:
                if e.status != 254 or not again:
                    raise

    def get(self, path: str, f, on=None) -> int:
        """a file of the card into f (open, binary); what a bad line loses of it is fetched again, with all of it"""
        for again in (True, True, False):
            h, n, last = hashlib.sha256(), 0, b""
            f.seek(0)
            f.truncate()

            def out(b: bytes):
                nonlocal n, last
                f.write(b)
                h.update(b)
                n, last = n + len(b), b
                if on:
                    on(n)
            st = self.exec("cat %s" % quote(path), out)
            if st and st != 254:
                raise Failed(st, last.decode("utf8", "replace").strip().split("\n")[-1])
            if not st and self.sum(path) == h.hexdigest():
                return n
        raise Failed(1, "%s: what came is not what is on the card" % path)


ROW = re.compile(r"\s*(-|\d+)  (.{16})  (.+)$")


def ls_row(ln: str):
    """a line of `ls -l`: (name, is a directory, size, when)"""
    m = ROW.match(ln)
    if not m:
        return None
    size, when, name = m.groups()
    return (name[:-1], True, 0, when.strip()) if size == "-" else (name, False, int(size), when.strip())
