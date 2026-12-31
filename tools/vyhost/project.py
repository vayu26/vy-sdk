"""An app's project: vy.json, and what is made of it.

  vy setup [--publisher NAME]         the compiler, once; a key to sign your apps with (--publisher: the name people see)
  vy new DIRECTORY [--ui KIND] [--package ID] [--name NAME]
                                      a new app. KIND: kit (the default: the widget kit), vyr, lvgl, draw, none
  vy build [DIRECTORY]                its .wasm, checked and signed: build/<directory>.wasm
  vy check [FILE.wasm | DIRECTORY]    would a device take it? What it is, what it asks for, what it needs

docs/project.md has every setting of vy.json."""
from __future__ import annotations

import contextlib
import io
import json
import os
import re
import subprocess
import sys

from . import lvgl, toolchain
from .wasm import Module, about

TOOLS = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
if TOOLS not in sys.path:
    sys.path.insert(0, TOOLS)
import vy_sign as S  # noqa: E402
import wasm_stack  # noqa: E402
import wasm_strip_unused as W  # noqa: E402

UI = ("kit", "vyr", "lvgl", "draw", "none")
with open(os.path.join(os.path.dirname(os.path.abspath(__file__)), "icons.txt"), encoding="ascii") as _f:
    ICONS = {int(x[0], 16) for x in (y.split("#")[0].split() for y in _f) if x}      # the signs in the devices' font
TYPES = {"app": "GUI", "keyboard": "IME", "service": "SERVICE", "command": "HEADLESS"}
PERMISSIONS = {"net": "NET", "audio": "AUDIO", "fs": "FS", "sensors": "SENSORS", "location": "LOCATION", "power": "POWER",
               "mic": "MIC", "alarm": "ALARM", "fs_read": "FS_READ", "fs_card": "FS_CARD", "bt": "BT"}
COLORS = ("red", "orange", "amber", "green", "teal", "cyan", "blue", "indigo", "purple", "pink", "brown", "grey", "slate",
          "black", "white")
SHAPES = {"rect": "RECT", "rounded": "ROUNDED", "round": "ROUND"}
OPTIONS = {"no_background": "NO_BACKGROUND", "fullscreen": "FULLSCREEN"}
NAME_MAX, PACKAGE_MAX = 31, 47
PACKAGE = re.compile(r"[a-z][a-z0-9_]*(\.[a-z][a-z0-9_]*){2,}")
RESERVED = "com.vy."                           # the system's own apps
KEYS = {"name", "package", "version", "ui", "type", "permissions", "icon", "sources", "include", "defines", "cflags", "assets",
        "api", "options", "orientation", "shapes", "stack", "units"}


class ProjectError(RuntimeError):
    pass


def root() -> str:
    """the SDK (or the system's own tree, which has the same files in the same places)"""
    return os.path.dirname(TOOLS)


def headers() -> str:
    p = os.path.join(root(), "include")
    return p if os.path.isdir(p) else root()


def _text(v, what: str, most: int) -> str:
    if not isinstance(v, str) or not v.strip():
        raise ProjectError("%s: a text is missing" % what)
    if len(v.encode("utf-8")) > most:
        raise ProjectError("%s: %d bytes, at most %d" % (what, len(v.encode("utf-8")), most))
    if any(ord(c) < 32 for c in v):
        raise ProjectError("%s: a character that does not print" % what)
    return v


def _of(v, known, what: str) -> str:
    if v not in known:
        raise ProjectError("%s: %r is none of: %s" % (what, v, ", ".join(known)))
    return v


def _list(v, what: str) -> list:
    if not isinstance(v, list) or any(not isinstance(x, str) or not x for x in v):
        raise ProjectError('%s: a list of texts, [".."]' % what)
    return v


def version(v: str) -> tuple:
    m = re.fullmatch(r"(\d{1,3})\.(\d{1,3})\.(\d{1,5})", v if isinstance(v, str) else "")
    n = tuple(int(x) for x in m.groups()) if m else ()
    if not m or n[0] > 255 or n[1] > 255 or n[2] > 65535 or not any(n):
        raise ProjectError('version: "1.0.0", each update a higher one (up to 255.255.65535)')
    return n


class Project:
    def __init__(self, where: str = "."):
        self.dir = os.path.abspath(where)
        path = os.path.join(self.dir, "vy.json")
        if not os.path.exists(path):
            raise ProjectError("%s: no vy.json: not an app's directory (`vy new` makes one)" % where)
        try:
            with open(path, encoding="utf-8") as f:
                j = json.load(f)
        except ValueError as e:
            raise ProjectError("vy.json: %s" % e)
        if not isinstance(j, dict):
            raise ProjectError('vy.json: { "name": .. }')
        odd = sorted(set(j) - KEYS)
        if odd:
            raise ProjectError("vy.json: no such setting: %s (docs/project.md)" % ", ".join(odd))
        self.id = re.sub(r"[^A-Za-z0-9_-]", "_", os.path.basename(self.dir)) or "app"
        self.name = _text(j.get("name"), "name", NAME_MAX)
        self.package = _text(j.get("package"), "package", PACKAGE_MAX)
        if not PACKAGE.fullmatch(self.package):
            raise ProjectError('package: "com.example.app": small letters, digits and _, three parts or more')
        self.version = version(j.get("version"))
        self.ui = _of(j.get("ui", "kit"), UI, "ui")
        self.type = _of(j.get("type", "app"), TYPES, "type")
        if self.ui == "none" and self.type in ("app", "keyboard"):
            raise ProjectError('ui "none" is for a "service" or a "command": an app has something to show')
        self.permissions = [_of(p, PERMISSIONS, "permissions") for p in _list(j.get("permissions", []), "permissions")]
        self.sources = [self._file(s, "sources") for s in _list(j.get("sources", ["main.c"]), "sources")]
        self.include = [self._path(s, "include") for s in _list(j.get("include", []), "include")]
        self.assets = [self._file(s, "assets") for s in _list(j.get("assets", []), "assets")]
        self.cflags = _list(j.get("cflags", []), "cflags")
        d = j.get("defines", {})
        if not isinstance(d, dict) or any(not re.fullmatch(r"[A-Za-z_]\w*", k) or not isinstance(v, (str, int)) for k, v in d.items()):
            raise ProjectError('defines: { "NAME": 1, "OTHER": "text" }')
        self.defines = d
        self.api = j.get("api", 1)
        if not isinstance(self.api, int) or not 1 <= self.api <= 255:
            raise ProjectError("api: the API level it needs, 1 or more")
        self.stack = j.get("stack", 0)
        if not isinstance(self.stack, int) or (self.stack and not 4096 <= self.stack <= 1 << 20):
            raise ProjectError("stack: bytes, 4096 to 1048576")
        self.units = _of(j.get("units", "dp"), ("dp", "px"), "units")
        self.options = [_of(o, OPTIONS, "options") for o in _list(j.get("options", []), "options")]
        self.orientation = _of(j.get("orientation", "any"), ("any", "portrait", "landscape"), "orientation")
        self.shapes = [_of(s, SHAPES, "shapes") for s in _list(j.get("shapes", []), "shapes")]
        i = j.get("icon", {})
        if not isinstance(i, dict) or set(i) - {"symbol", "color", "background"}:
            raise ProjectError('icon: { "symbol": "F015", "color": "white", "background": "blue" }')
        try:
            self.icon = int(i.get("symbol", "0"), 16)
        except (TypeError, ValueError):
            raise ProjectError('icon: symbol: the code of a FontAwesome sign, "F015"')
        if not 0 <= self.icon <= 0xFFFF:
            raise ProjectError("icon: symbol: up to FFFF")
        self.icon_fg = _of(i["color"], COLORS, "icon: color") if "color" in i else "default"
        self.icon_bg = _of(i["background"], COLORS, "icon: background") if "background" in i else "default"

    def _path(self, p: str, what: str) -> str:
        q = os.path.normpath(os.path.join(self.dir, p))
        if not os.path.exists(q):
            raise ProjectError("%s: %s: no such file" % (what, p))
        return q

    def _file(self, p: str, what: str) -> str:
        q = self._path(p, what)
        if not os.path.isfile(q):
            raise ProjectError("%s: %s: not a file" % (what, p))
        return q

    # ── what the compiler is told ──
    def config(self) -> str:
        """vy.json as what vy_guest.h asks for"""
        c = lambda s: '"%s"' % s.replace("\\", "\\\\").replace('"', '\\"')
        base = "VY_CAP_HEADLESS" if self.type in ("service", "command") else "VY_CAP_BASELINE"
        rows = [("VY_APP_NAME", c(self.name)), ("VY_APP_PACKAGE", c(self.package)),
                ("VY_APP_VERSION", "VY_APP_VER(%d, %d, %d)" % self.version),
                ("VY_APP_TYPE", "VY_APP_TYPE_" + TYPES[self.type]),
                ("VY_APP_CAPS", "(%s)" % " | ".join([base] + ["VY_CAP_" + PERMISSIONS[p] for p in self.permissions])),
                ("VY_APP_API_MIN", str(self.api)),
                ("VY_APP_ICON_CP", "0x%04X" % self.icon),
                ("VY_APP_ICON_FG", "VY_APP_COLOR_" + self.icon_fg.upper()), ("VY_APP_ICON_BG", "VY_APP_COLOR_" + self.icon_bg.upper()),
                ("VY_APP_ORIENT", "VY_APP_ORIENT_" + self.orientation.upper())]
        if self.shapes:
            rows.append(("VY_APP_SHAPES", "(%s)" % " | ".join("VY_APP_SHAPE_" + SHAPES[s] for s in self.shapes)))
        if self.options:
            rows.append(("VY_APP_OPTIONS", "(%s)" % " | ".join("VY_APP_MF_" + OPTIONS[o] for o in self.options)))
        if self.units == "dp" and self.ui in ("lvgl", "draw"):
            rows.append(("VY_APP_GUI_DP", "1"))     # (the kit's and vyr's always do)
        rows += [(k, c(v) if isinstance(v, str) else str(v)) for k, v in self.defines.items()]
        return "/* made by `vy build` from vy.json */\n#include \"sys/syscall/os_syscall.h\"\n" + "".join("#define %s %s\n" % r for r in rows)

    def command(self, sdk: str, out: str, config: str, say=lambda s: None) -> list:
        inc = headers()
        library, theirs = lvgl.ready(sdk, say) if self.ui == "lvgl" else ("", "")
        a = [os.path.join(sdk, "bin", "clang" + toolchain.EXE)]
        if self.ui == "lvgl":
            a += ["--target=wasm32-wasi", "--sysroot=" + os.path.join(sdk, "share", "wasi-sysroot"), "-fdata-sections",
                  "-Wl,--no-merge-data-segments", "-DLV_CONF_INCLUDE_SIMPLE=1", "-DLV_LVGL_H_INCLUDE_SIMPLE=1", "-DLV_KCONFIG_IGNORE=1",
                  "-Wno-unknown-warning-option"]
        else:
            a += ["--target=wasm32", "-mbulk-memory"]
        a += ["-nostdlib", "-Os", "-fno-jump-tables", "-ffile-prefix-map=%s=." % self.dir, "-ffile-prefix-map=%s=vy" % root()]
        a += ["-fno-builtin-" + f for f in ("memset", "memcpy", "memmove", "bzero", "calloc", "free")]
        a += ["-Wl,--no-entry", "-Wl,--import-memory", "-Wl,--global-base=8", "-Wl,--fatal-warnings",
              "-Wl,--export=guest_entry", "-Wl,--export=event_handler",
              "-Wl,--export-if-defined=vy_scbuf_off", "-Wl,--export-if-defined=__data_end"]
        if self.stack:
            a += ["-Wl,-z,stack-size=%d" % self.stack]
        a += ["-include", config, "-I" + self.dir] + ["-I" + p for p in self.include]
        if inc == root():
            a += ["-I" + os.path.join(inc, "sdk", "include")]
        a += ["-I" + inc, "-I" + os.path.join(inc, "kernel"), "-I" + os.path.join(inc, "guests", "kit")]
        if self.ui == "lvgl":
            a += ["-I" + theirs, "-I" + os.path.join(inc, "guests", "include")]
        a += self.cflags + self.sources
        if self.ui == "lvgl":
            a += [library]
        return a + ["-o", out]


# ── the commands ──
def size(n: float) -> str:
    return "%d bytes" % n if n < 1024 else "%.1f KB" % (n / 1024) if n < 1024 * 1024 else "%.1f MB" % (n / 1048576)


def build(where: str = ".", say=print) -> str:
    """the app's .wasm, whole and new, or an error: never half of one"""
    p = Project(where)
    sdk = toolchain.find()
    d = os.path.join(p.dir, "build")
    os.makedirs(d, exist_ok=True)
    config, raw, out = os.path.join(d, "vy_app_config.h"), os.path.join(d, p.id + ".raw.wasm"), os.path.join(d, p.id + ".wasm")
    with open(config, "w", encoding="utf-8") as f:
        f.write(p.config())
    if os.path.exists(out):
        os.unlink(out)                         # (a failed build leaves none to mistake for it)
    r = subprocess.run(p.command(sdk, raw, config, say), cwd=p.dir)
    if r.returncode:
        raise ProjectError("not built")
    with open(raw, "rb") as f:
        with contextlib.redirect_stdout(io.StringIO()), contextlib.redirect_stderr(io.StringIO()):
            b = wasm_stack.declare(W.append_assets_section(W.strip_sections(f.read()), p.assets))
    os.unlink(raw)
    m, a = Module(b), about(b)
    wrong = m.trouble + m.lacks + rules(a, m)[0]
    if wrong:
        raise ProjectError("built, but a device would refuse it:\n  " + "\n  ".join(wrong))
    key = S.load_key()
    if key:
        b = S.sign_bytes(b, key)
    tmp = out + ".new"
    with open(tmp, "wb") as f:
        f.write(b)
    os.replace(tmp, out)
    if p.icon >= 0xE000 and p.icon not in ICONS:
        say("  note: devices have no sign %04X: they show the name's first letter (docs/icons.md: those there are)" % p.icon)
    say("%s %s: %s, %s of memory and its stack%s" % (p.name, a.version_text, size(len(b)), size(m.data_end), "" if key else "; not signed"))
    if not key:
        say('  `vy setup --publisher "Your name"` makes the key that signs it: a signed app can only be replaced by you')
    say("  %s" % os.path.relpath(out))
    return out


def rules(a, m: Module):
    """(what is wrong, what is worth knowing) in what an app says of itself"""
    bad, note = [], []
    if a is None:
        return ["it does not say what it is: is vy_guest.h (or vk_app.h) included?"], note
    if not a.name:
        bad.append("it has no name")
    if not PACKAGE.fullmatch(a.package):
        bad.append("its package %r is not of the form com.example.app" % a.package)
    elif a.package.startswith(RESERVED):
        note.append("its package %s is one of the system's: not to be published under it" % a.package)
    if not a.app_version:
        bad.append("it has no version")
    if not a.flags & 1:
        bad.append("it does not say which permissions it needs")
    if a.caps & 0x180:
        bad.append("it asks for what only the system's own parts may do")
    return bad, note


def check(what: str, say=print) -> int:
    if os.path.isdir(what):
        p = Project(what)
        path = os.path.join(p.dir, "build", p.id + ".wasm")
        if not os.path.exists(path):
            path = build(what, say)
    else:
        path = what
    with open(path, "rb") as f:
        b = f.read()
    m = Module(b)
    a = about(b)
    bad, note = rules(a, m)
    if a:
        say("%s %s (%s)" % (a.name or "?", a.version_text, a.package or "?"))
        from .appfile import CAPS, WORDS
        asks = [n for n, bit in CAPS.items() if a.caps & bit]
        say("  asks for      %s" % (", ".join("%s (%s)" % (n, WORDS[n]) for n in asks) or "nothing"))
        say("  needs         API level %d" % max(a.api, 1))
    say("  size          %s, %s of memory and its stack" % (size(len(b)), size(m.data_end)))
    s = S.find(b)
    if s is None:
        say("  signed        no")
    elif not s or not S.holds(b):
        bad.append("its signature does not hold: the file was changed after it was signed")
    else:
        say("  signed        by %s, %s" % (s[0] or "?", S.fingerprint(s[1])))
    for n in note + m.notes:
        say("  note          %s" % n)
    for n in m.trouble + m.lacks + bad:
        say("  a device refuses it: %s" % n)
    return 1 if m.trouble or m.lacks or bad else 0


def new(a: list, say=print) -> int:
    ui, package, name = "kit", "", ""
    where = []
    while a:
        x = a.pop(0)
        if x in ("--ui", "--package", "--name"):
            if not a:
                raise ProjectError("%s: what?" % x)
            v = a.pop(0)
            ui, package, name = (v if x == "--ui" else ui), (v if x == "--package" else package), (v if x == "--name" else name)
        elif x.startswith("-"):
            raise ProjectError("vy new: %s?" % x)
        else:
            where.append(x)
    if len(where) != 1:
        raise ProjectError("usage: vy new DIRECTORY [--ui %s] [--package com.example.app] [--name NAME]" % "|".join(UI))
    _of(ui, UI, "--ui")
    d = os.path.abspath(where[0])
    base = os.path.basename(d)
    if os.path.exists(d) and os.listdir(d):
        raise ProjectError("%s: is there already" % where[0])
    word = re.sub(r"[^a-z0-9_]", "", base.lower().replace("-", "_").replace(" ", "_")).lstrip("0123456789_") or "app"
    name = _text(name or re.sub(r"[-_]+", " ", base).strip().capitalize() or "App", "--name", NAME_MAX)
    package = package or "com.example." + word
    if not PACKAGE.fullmatch(package) or len(package) > PACKAGE_MAX:
        raise ProjectError("--package: com.example.app: small letters, digits and _, three parts or more, at most %d" % PACKAGE_MAX)
    src = os.path.join(root(), "sdk", "templates") if os.path.isdir(os.path.join(root(), "sdk", "templates")) else os.path.join(root(), "templates")
    t = os.path.join(src, ui)
    if not os.path.isdir(t):
        raise ProjectError("no template for %s here" % ui)
    j = lambda s: json.dumps(s, ensure_ascii=False)[1:-1]
    for at, dirs, files in os.walk(t):
        dirs.sort()
        to = os.path.normpath(os.path.join(d, os.path.relpath(at, t)))
        os.makedirs(to, exist_ok=True)
        for f in sorted(files):
            if f.startswith("."):
                continue
            with open(os.path.join(at, f), encoding="utf-8") as fh:
                s = fh.read()
            s = s.replace("@NAME@", j(name)).replace("@PACKAGE@", package)
            with open(os.path.join(to, "." + f[4:] if f.startswith("dot_") else f), "w", encoding="utf-8", newline="\n") as fh:
                fh.write(s)
    say("%s: %s (%s), %s" % (where[0], name, package, ui))
    say("  cd %s && vy build" % where[0])
    return 0


def setup(a: list, say=print) -> int:
    who = ""
    while a:
        x = a.pop(0)
        if x == "--publisher" and a:
            who = _text(a.pop(0), "--publisher", S.NAME_MAX)
        else:
            raise ProjectError('usage: vy setup [--publisher "Your name"]')
    tty = sys.stderr.isatty()

    def far(n, whole):
        if tty and whole:
            sys.stderr.write("\r\x1b[K  %d of %d MB" % (n >> 20, whole >> 20))
    p = toolchain.setup(say, far)
    if tty:
        sys.stderr.write("\r\x1b[K")
    say("the compiler: %s" % p)
    key = S.load_key()
    if who and not key:
        S.make_key(name=who)
        key = S.load_key()
        say("a key made: %s" % S.key_path())
        say("  Keep a copy of it somewhere safe. Whoever has it can publish as you; without it you cannot update your apps.")
    elif who and key[0] != who:
        say("a key is there already, of %s: %s (left as it is)" % (key[0], S.key_path()))
    if key:
        say("apps are signed by %s, %s" % (key[0], S.fingerprint(key[2])))
    else:
        say('no key yet: `vy setup --publisher "Your name"`')
    return 0


def main(cmd: str, a: list) -> int:
    try:
        if cmd == "setup":
            return setup(a)
        if cmd == "new":
            return new(a)
        if cmd == "build":
            if len(a) > 1 or any(x.startswith("-") for x in a):
                raise ProjectError("usage: vy build [DIRECTORY]")
            build(a[0] if a else ".")
            return 0
        if len(a) > 1:
            raise ProjectError("usage: vy check [FILE.wasm | DIRECTORY]")
        return check(a[0] if a else ".")
    except (ProjectError, toolchain.NoToolchain, OSError) as e:
        sys.stderr.write("vy: %s\n" % e)
        return 1


COMMANDS = ("setup", "new", "build", "check")
