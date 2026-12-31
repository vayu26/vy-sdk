"""vy's commands"""
from __future__ import annotations

import hashlib
import json
import os
import re
import sys
import time

from vyb import proto_gen as P
from vyb.channels import CLEAN, Channels, interactive
from vyb.client import VybError

from . import __doc__ as USAGE, broker
from .appfile import WORDS, AppFile
from .market import NoStore  # noqa: E402
from .board import Board, Failed, dial, ls_row, quote
from vy_sign import fingerprint  # noqa: E402  (tools/, on the path since .appfile)
from .ports import BoardError, find, known, ports, remember


def out(b: bytes):
    sys.stdout.buffer.write(b)
    sys.stdout.buffer.flush()


def note(s: str):
    sys.stderr.write(s + "\n")
    sys.stderr.flush()


def size(n: float) -> str:
    for u in ("B", "KB", "MB"):
        if n < 1024 or u == "MB":
            return "%d %s" % (n, u) if u == "B" or n >= 10 else "%.1f %s" % (n, u)
        n /= 1024


class Meter:
    """how far a copy is, on a terminal"""

    def __init__(self, what: str, whole: int = 0):
        self.what, self.whole, self.t0, self.at = what, whole, time.time(), 0.0
        self.on = sys.stderr.isatty()

    def __call__(self, n: int):
        t = time.time()
        if self.on and t - self.at > 0.1:
            self.at = t
            sys.stderr.write("\r\x1b[K%s  %s%s" % (self.what, size(n), " of " + size(self.whole) if self.whole else ""))
            sys.stderr.flush()

    def end(self, n: int):
        t = max(time.time() - self.t0, 1e-3)
        note("%s%s: %s in %.1f s (%s/s)" % ("\r\x1b[K" if self.on else "", self.what, size(n), t, size(n / t)))


class Vy:
    def __init__(self, want: str, baud: int, as_json: bool):
        self.want, self.baud, self.json = want, baud, as_json
        self._board = None

    def port(self):
        return find(self.want)

    def board(self) -> Board:
        if not self._board:
            port = self.port()
            self._board = Board(port, self.baud)
            if not port.path.startswith(("tty:", "exec:")):
                if self.baud:
                    remember(port.id, baud=self.baud)
                if not port.board:                     # (for `vy devices`, which asks nobody)
                    m = re.search(r"board *: (.+)", self._board.ask("sysinfo"))
                    remember(port.id, board=m[1].strip() if m else "")
        return self._board

    def close(self):
        if self._board:
            self._board.close()

    def lines(self, line: str) -> list:
        return self.board().ask(line).splitlines()

    # ── which board ──
    def devices(self, a):
        rows = [dict(p.row(), held=self._held(p.id)) for p in ports()]
        if self.json:
            print(json.dumps(rows, indent=1))
            return 0
        for r in rows:
            print("%-22s %-28s %s" % (r["id"], r["port"], ", ".join(x for x in (r["name"], r["board"] or r["usb"], "in use by vy" if r["held"] else "") if x)))
        return 0 if rows else 1

    @staticmethod
    def _held(ident: str) -> bool:
        import socket
        s = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
        try:
            s.connect(broker.files(ident)[0])
            return True
        except OSError:
            return False
        finally:
            s.close()

    def name(self, a):
        p = self.port()
        want = a[0] if a else ""
        if any(v.get("name") == want and k != p.id for k, v in known().items() if want):
            raise BoardError("another board is called %s" % want)
        remember(p.id, name=want)
        return 0

    def release(self, a):
        port = self.port()
        try:
            t = dial(port, start=False)
        except BoardError:
            return 0
        from vyb import frame
        t.write(frame.build(broker.RELEASE, 1, b""))
        end = time.time() + 5
        while t.alive() and time.time() < end:
            t.read(0.1)
        return 0

    def wait(self, a):
        end = time.time() + (float(a[0]) if a else 60)
        while True:
            try:
                self.board()
                return 0
            except (BoardError, VybError) as e:
                if time.time() > end:
                    raise BoardError(str(e))
            time.sleep(broker.QUIET)                   # (a board that starts is left alone meanwhile)

    # ── its shell ──
    def shell(self, a):
        tty = quiet = nothing = False
        while a and a[0] in ("-t", "-n", "-q", "-tn", "--"):
            o = a.pop(0)
            if o == "--":
                break
            tty, nothing, quiet = tty or "t" in o, nothing or "n" in o, quiet or "q" in o
        if not a or tty:
            return interactive(self.on_wire(), quiet=quiet or bool(a), line=" ".join(a) or None)
        return self.line(" ".join(a), self._stdin(nothing))

    @staticmethod
    def _stdin(nothing: bool = False):
        """what a command reads: this one's input (a terminal's lines, up to Ctrl-D), or nothing, and its end"""
        return b"" if nothing or not sys.stdin else sys.stdin.buffer

    def on_wire(self):
        """a board's transport, for who has channels of their own on it"""
        return dial(self.port(), self.baud)

    def line(self, line: str, stdin=None) -> int:
        b = self.board()
        try:
            return b.exec(line, out, stdin)
        except KeyboardInterrupt:
            return 130

    def through(self, *words) -> int:
        return self.line(" ".join(quote(w) for w in words))

    def logcat(self, a):
        """[-d]: what there is, and no more. TAG[:LEVEL]: only those lines. -o: the board prints no others meanwhile"""
        once, board = "-d" in a, "-o" in a
        want = [w.split(":") for w in a if w not in ("-d", "-o")]
        if any(w.startswith("-") and w not in ("-d", "-o") for w in a) or (board and (once or not want)):
            raise SystemExit("usage: vy logcat [-d] [TAG[:LEVEL] ..] | -o TAG[:LEVEL] ..   (E W I D V; *:W: all tags)")
        levels = {"E": 0, "W": 1, "I": 2, "D": 3, "V": 4, "T": 4}
        shape = re.compile(r"\[\s*[\d.:]+\|([A-Z]+)\|([^\]]*)\]")
        part = b""

        def fits(s: str) -> bool:
            if not want:
                return True
            m = shape.match(s)
            if not m:
                return s.startswith("***") or "vy: " in s
            lv = levels.get(m.group(1)[0], 2)
            return any((w[0] in ("*", "") or w[0].lower() == m.group(2).strip().lower()) and
                       lv <= levels.get(w[1][:1].upper() if len(w) > 1 else "V", 4) for w in want)

        def show(b: bytes):
            nonlocal part
            part += b
            *done, part = part.split(b"\n")
            for ln in done:
                s = ln.rstrip(b"\r").decode("utf8", "replace")
                s = CLEAN.sub("", s) if not sys.stdout.isatty() else s.replace("\0", "")
                if fits(s):
                    sys.stdout.write(s + "\n")
            sys.stdout.flush()
        if once:
            return self.line("dmesg") if not want else self._filtered(fits)
        was = self._only(want) if board else None
        t = self.on_wire()
        c = Channels(t, on_log=show)
        c.on_lost = lambda n: note("[%d lines of the log lost]" % n)
        try:
            c.open(5.0, log=True, kept=True, hush=False)
            while t.alive():
                c.pump(0.25)
                c.alive()
            return 3                                   # (why was said in the log)
        except KeyboardInterrupt:
            return 130
        finally:
            t.close()
            if was:
                try:
                    self.lines("log state " + was)
                except (BoardError, Failed, VybError) as e:    # (it was let go, or restarts: that puts back what is saved)
                    note("the log's switches were not put back: %s" % e)

    def _only(self, want) -> str:
        """the board's log down to these tags; how it was, for `log state`"""
        was = "".join(self.lines("log state")).strip()
        if not re.fullmatch(r"4c[0-9a-f]{6,}", was):
            raise BoardError("this image's log has no switches (-o): %s" % was)
        try:
            for w in ["all off", "untagged off"] + ["%s %s" % ("all" if w[0] in ("*", "") else quote(w[0]), (w[1][:1] if len(w) > 1 else "") or "T") for w in want]:
                self.lines("log " + w)
        except BaseException:                          # (no such tag or level, Ctrl-C: as it was)
            self.lines("log state " + was)
            raise
        return was

    def _filtered(self, fits) -> int:
        for s in self.lines("dmesg"):
            if fits(s):
                print(s)
        return 0

    def reboot(self, a):
        how = {"": (P.VYB_REBOOT_NORMAL, 0), "loader": (P.VYB_REBOOT_LOADER, 0), "rom": (P.VYB_REBOOT_ROM, 0),
               "slot a": (P.VYB_REBOOT_BOOT_ONCE, 0), "slot b": (P.VYB_REBOOT_BOOT_ONCE, 1)}.get(" ".join(a))
        if not how:
            raise SystemExit("usage: vy reboot [loader | rom | slot a|b]")
        self.board().c.reboot(*how)
        return 0

    # ── apps ──
    def apps(self, a):
        rows = []
        for ln in self.lines("apps"):
            m = re.match(r"(\S+)\s+(app|keyboard|service|command|game|\S+)\s+(built in|store|card|dropped)\s+(\d+) KB(.*)$", ln)
            if m:
                rows.append({"name": m[1], "kind": m[2], "from": m[3], "kb": int(m[4]), "runs": "runs" in m[5], "damaged": "damaged" in m[5]})
            if not self.json:
                print(ln)
        if self.json:
            print(json.dumps(rows, indent=1))
        return 0

    def perm(self, a):
        return self.through("perm", *a)

    @staticmethod
    def _about(f: AppFile):
        note("%s%s, %s" % (f.name or f.command(), " (%s)" % f.package if f.package else "", size(len(f.bytes))))
        note("  %s" % ("not signed" if f.signed is None else "a signature that does not hold" if not f.signed else
                       "signed by %s, %s%s" % (f.signed[0] or "?", fingerprint(f.signed[1]), "; built by %s, %s" % (f.builder[0] or "?", fingerprint(f.builder[1])) if f.builder else "")))
        if f.asks is None:
            note("  does not say what it needs")
        for n in f.asks or ():
            note("  asks for %-9s %s" % (n, WORDS[n]))

    def _trust(self, f: AppFile):
        """a native app's publisher (a system without the command asks nobody)"""
        if f.native and f.signed and not f.builder:       # (a store's build: the firmware names its stores, nobody else can)
            self.board().exec("publishers allow %s %s" % (hashlib.sha256(f.signed[1]).hexdigest(), quote(f.signed[0] or "?")))

    def _allow(self, name: str):
        """everything it asks for"""
        for ln in self.lines("perm %s" % quote(name)):
            w = ln.split()
            if len(w) > 1 and w[1] != "on":
                self.board().ask("perm %s %s on" % (quote(name), w[0]))

    @staticmethod
    def _here() -> list:
        """the project of this directory, where there is one"""
        return ["."] if os.path.exists("vy.json") else []

    @staticmethod
    def _built(what: str) -> str:
        """a project's directory: its .wasm, built now"""
        if not os.path.isdir(what):
            return what
        from .project import ProjectError, build
        from .toolchain import NoToolchain
        try:
            return build(what, note)
        except (ProjectError, NoToolchain) as e:
            raise ValueError(str(e))

    def install(self, a):
        allow = "-g" in a
        files = [AppFile(self._built(x)) for x in [x for x in a if x != "-g"] or self._here()]
        if not files:
            raise SystemExit("usage: vy install [-g] FILE ..")
        self._put(files, allow)
        return 0

    def store(self, a):
        """install, from the store by way of this computer (its other words: market.py, without a board)"""
        from . import market
        if a[:1] != ["install"] or len(a) < 2:
            raise SystemExit("usage: vy store list | search WORDS | show APP | install [-g] APP ..")
        m = re.search(r"chip *: (.+)", self.board().ask("sysinfo"))
        shop = market.Market()
        for name in [x for x in a[1:] if x != "-g"]:
            app = shop.find(name)
            b, what = shop.build(app, market.kind_of(m[1].strip() if m else ""))
            note("%s %s by %s: %s" % (app["name"], market.version(app["version"]), app["author"], what))
            f = AppFile.of(b, app["name"])
            self._put([f], "-g" in a)
        return 0

    def _put(self, files: list, allow: bool):
        import zlib
        for f in files:
            self._about(f)
            if allow:
                self._trust(f)
            t0 = time.time()
            said = self.board().ask("install - %d %08x" % (len(f.bytes), zlib.crc32(f.bytes)), stdin=f.bytes).strip()
            note("%s (%.1f s)" % (said, time.time() - t0))
            if allow:
                self._allow("store:" + re.sub(r" (is )?(installed|updated).*$", "", said))

    def uninstall(self, a):
        if not a:
            raise SystemExit("usage: vy uninstall APP ..")
        return self.through("uninstall", *a) if len(a) == 1 else max(self.through("uninstall", x) for x in a)

    def run(self, a):
        allow = bool(a) and a[0] == "-g"
        a = a[1:] if allow else a
        if not a:
            raise SystemExit("usage: vy run [-g] FILE [ARGUMENT ..]")
        f, b = AppFile(self._built(a[0])), self.board()
        name = f.command()
        app = "ram:" + name
        b.exec("kill %s" % app)                        # (one of before)
        said = b.ask("load %s %d" % (quote(name), len(f.bytes)), stdin=f.bytes).strip()
        app = said.split("\n")[-1]
        if allow:
            self._trust(f)
            self._allow(app)
        line = " ".join([app] + [quote(x) for x in a[1:]])
        if f.kind != "command":
            return self.line(line)                     # (it opens on the board's screen, and stays)
        try:
            if sys.stdin.isatty() and sys.stdout.isatty():
                return interactive(self.on_wire(), quiet=True, line=line)
            return self.line(line, self._stdin())
        finally:
            b.exec("kill %s; unload %s" % (app, app))

    # ── the card's files ──
    def push(self, a):
        if len(a) < 2:
            raise SystemExit("usage: vy push FILE .. TO")
        *what, to = a
        b = self.board()
        into = b.kind(to) == "d"
        if not into and (len(what) > 1 or to.endswith("/")):
            raise BoardError("%s: no such directory on the card" % to)
        whole, t0 = 0, time.time()
        count = 0
        for w in what:
            name = os.path.basename(os.path.abspath(w))
            at = to.rstrip("/") + "/" + name if into else to
            if os.path.isdir(w):
                jobs = []
                for d, dirs, names in os.walk(w):
                    dirs.sort()
                    rel = os.path.relpath(d, w)
                    there = at if rel == "." else at + "/" + rel.replace(os.sep, "/")
                    b.ask("mkdir -p %s" % quote(there))
                    jobs += [(os.path.join(d, n), there + "/" + n) for n in sorted(names)]
            else:
                jobs = [(w, at)]
            for src, dst in jobs:
                m = Meter(dst, os.path.getsize(src))
                with open(src, "rb") as f:
                    n = b.put(f, dst, m)
                m.end(n)
                whole += n
                count += 1
        if count > 1:
            t = max(time.time() - t0, 1e-3)
            note("%d files, %s in %.1f s (%s/s)" % (count, size(whole), t, size(whole / t)))
        return 0

    def pull(self, a):
        if not a:
            raise SystemExit("usage: vy pull PATH .. [TO]")
        what, to = (a[:-1], a[-1]) if len(a) > 1 else (a, ".")
        b = self.board()
        into = os.path.isdir(to)
        if not into and len(what) > 1:
            raise BoardError("%s: no such directory" % to)
        for w in what:
            kind = b.kind(w)
            if not kind:
                raise BoardError("%s: no such file or directory on the card" % w)
            at = os.path.join(to, os.path.basename(w.rstrip("/")) or "card") if into else to
            self._pull(b, w.rstrip("/") or "/", at, kind)
        return 0

    def _pull(self, b, path: str, at: str, kind: str):
        if kind == "d":
            os.makedirs(at, exist_ok=True)
            for name, is_dir, _, _ in b.names(path):
                if name in (".", "..") or "/" in name:
                    continue
                self._pull(b, path.rstrip("/") + "/" + name, os.path.join(at, name), "d" if is_dir else "f")
            return
        part = "%s.%d.part" % (at, os.getpid())
        m = Meter(at)
        try:
            with open(part, "wb") as f:
                n = b.get(path, f, m)
            os.replace(part, at)
        finally:
            if os.path.exists(part):
                os.unlink(part)
        m.end(n)

    def ls(self, a):
        if not self.json:
            return self.through("ls", *a)
        rows = {}
        what = [x for x in a if not x.startswith("-")] or ["/"]
        for w in what:
            rows[w] = [dict(zip(("name", "dir", "size", "time"), r)) for r in map(ls_row, self.lines("ls -l -a %s" % quote(w))) if r]
        print(json.dumps(rows if len(what) > 1 else rows[what[0]], indent=1))
        return 0

    def df(self, a):
        if not self.json:
            return self.through("df", *a)
        head, row = [ln.split("  ") for ln in self.lines("df")[:2]]
        print(json.dumps(dict(zip([h.strip() for h in head if h.strip()], [r.strip() for r in row if r.strip()])), indent=1))
        return 0


THROUGH = ("rm", "mv", "cp", "mkdir", "rmdir", "stat", "cat")
OWN = ("store", "devices", "name", "release", "wait", "shell", "logcat", "reboot", "apps", "perm", "install", "uninstall", "run", "push", "pull", "ls", "df")


def reader_gone() -> bool:
    """Whoever read this program's output has ended (vy ls | head): the rest of it is for nobody. (Then the exit status is
    141, what a shell says of a program that a closed pipe ended.)"""
    try:
        sys.stdout.flush()
        return False
    except BrokenPipeError:
        os.dup2(os.open(os.devnull, os.O_WRONLY), sys.stdout.fileno())
        return True


def main(argv) -> int:
    rc = command(argv)
    return 141 if reader_gone() else rc


def command(argv) -> int:
    want, baud, as_json = os.environ.get("VY_BOARD", ""), 0, False
    a = list(argv)
    while a and a[0].startswith("-"):
        o = a.pop(0)
        if o == "-s" and a:
            want = a.pop(0)
        elif o == "-b" and a and a[0].isdigit():
            baud = int(a.pop(0))
        elif o == "--json":
            as_json = True
        elif o in ("-h", "--help"):
            sys.stdout.write(USAGE)
            return 0
        else:
            note("vy: %s? (vy --help)" % o)
            return 2
    if not a:
        sys.stdout.write(USAGE)
        return 2
    cmd = a.pop(0)
    if "--json" in a and cmd in ("devices", "apps", "ls", "df"):
        a.remove("--json")
        as_json = True
    if cmd not in OWN and cmd not in THROUGH:
        note("vy: no command %r (vy --help; a command of the board's shell: vy shell %s)" % (cmd, " ".join([cmd] + a)))
        return 2
    v = Vy(want, baud, as_json)
    try:
        return v.through(cmd, *a) if cmd in THROUGH else getattr(v, cmd)(a)
    except Failed as e:
        note("vy: %s" % e)
        return e.status or 1
    except (BoardError, VybError) as e:
        note("vy: %s" % e)
        return 3
    except (OSError, ValueError, NoStore) as e:
        if isinstance(e, BrokenPipeError) and reader_gone():
            return 141
        note("vy: %s" % e)
        return 1
    except KeyboardInterrupt:
        return 130
    finally:
        try:
            v.close()
        except (OSError, VybError):
            pass
