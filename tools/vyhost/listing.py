"""An app as it is handed in to the store, and how it is judged. The author's tool (`vy publish`), the repository's own check
and the store's job all ask this one file, so none of them says yes where another says no.

A directory of the apps' repository, apps/<package>/:

  app.wasm          the app, built and signed by its author
  about.json        "summary" (one line), "category", "contact"; also "website", "source", "licence", if there are any
  description.txt   what it is, in plain text
  new.txt           what is new in this version (not needed for the first)
  1.png .. 5.png    pictures of it (or .jpg); without any the store takes its own

Nothing in it is ever run, but app.wasm in its sandbox."""
from __future__ import annotations

import json
import re
import struct
import unicodedata

import vy_sign as S
from .wasm import Module, about
from .appfile import CAPS, TYPES, WORDS
from .project import PACKAGE, PACKAGE_MAX, RESERVED, rules

CATEGORIES = ("other", "games", "tools", "music", "reading", "health", "travel", "home", "learning", "art", "social", "developer")
WASM_MAX, SUMMARY_MAX, LINE_MAX, TEXT_MAX, NEW_MAX = 1 << 20, 80, 120, 4000, 1000        # bytes
PICTURES, PICTURE_MAX, SIDE_MIN, SIDE_MAX = 5, 300 << 10, 64, 1024
PICTURE = re.compile(r"([1-5])\.(png|jpg)")
SYSTEM_NAMES = {"settings", "store", "gba", "genesis", "sign in", "keyboard", "vayuos", "vayu os", "system", "updates"}
EYE = {"keyboard": "a keyboard sees everything that is typed", "service": "it runs without being seen"}


class Listed:
    """what is known of an app the store has: whose it is and what it may do"""

    def __init__(self, package: str, name: str, author: str, key: str, version: int, caps: int, type: int):
        self.package, self.name, self.author, self.key, self.version, self.caps, self.type = package, name, author, key, version, caps, type


# ── what is written in it ──
def text(b: bytes, most: int, what: str, wrong: list, lines: bool = False) -> str:
    """plain text a person reads: whole, of a length, and with nothing in it that shows as something else than it is"""
    try:
        s = b.decode("utf-8")
    except UnicodeDecodeError:
        wrong.append("%s: not UTF-8 text" % what)
        return ""
    s = unicodedata.normalize("NFC", s.replace("\r\n", "\n")).strip()
    odd = [c for c in s if unicodedata.category(c) in ("Cc", "Cf", "Co", "Cs", "Cn", "Zl", "Zp") and not (lines and c == "\n")]
    if odd:
        wrong.append("%s: a character that does not print (U+%04X)" % (what, ord(odd[0])))
    if len(s.encode("utf-8")) > most:
        wrong.append("%s: %d bytes, at most %d" % (what, len(s.encode("utf-8")), most))
    return s


def link(v: str) -> bool:
    return bool(re.fullmatch(r"https?://[A-Za-z0-9.-]+(:\d{1,5})?(/[!-~]*)?", v))


def picture(b: bytes):
    """(width, height) of a PNG or a JPEG a device can show, or why not"""
    if b[:8] == b"\x89PNG\r\n\x1a\n":
        if len(b) < 33 or b[12:16] != b"IHDR":
            return "not a whole PNG"
        w, h = struct.unpack(">II", b[16:24])
    elif b[:3] == b"\xff\xd8\xff":
        at, w = 2, 0
        while at + 9 <= len(b) and b[at] == 0xFF:
            m, n = b[at + 1], struct.unpack(">H", b[at + 2:at + 4])[0]
            if m in (0xC0, 0xC1):
                h, w = struct.unpack(">HH", b[at + 5:at + 9])
                break
            if m == 0xC2 or 0xC3 <= m <= 0xCF and m not in (0xC4, 0xC8, 0xCC):
                return "a progressive JPEG: devices show only the baseline kind"
            if m == 0xDA or n < 2:
                break
            at += 2 + n
        if not w:
            return "not a whole JPEG"
    else:
        return "neither PNG nor JPEG"
    return (w, h) if SIDE_MIN <= w <= SIDE_MAX and SIDE_MIN <= h <= SIDE_MAX else "%d x %d: a side is %d to %d" % (w, h, SIDE_MIN, SIDE_MAX)


class Listing:
    """The files of one app, looked at by themselves: `wrong` says what is not as it has to be."""

    def __init__(self, package: str, files: dict):
        self.package, self.files, self.wrong = package, files, []
        self.summary = self.website = self.contact = self.licence = self.source = self.description = self.new = ""
        self.category, self.app, self.module, self.key, self.author, self.pictures = "other", None, None, "", "", []
        w = self.wrong
        if not PACKAGE.fullmatch(package) or len(package) > PACKAGE_MAX:
            w.append("%r is no package: com.example.app" % package)
        for f in sorted(files):
            if f not in ("app.wasm", "about.json", "description.txt", "new.txt") and not PICTURE.fullmatch(f):
                w.append("%s: not one of the files an app has here" % f)
        self._app()
        self._about()
        if "description.txt" not in files:
            w.append("description.txt: missing")
        else:
            self.description = text(files["description.txt"], TEXT_MAX, "description.txt", w, True)
            if not self.description:
                w.append("description.txt: nothing in it")
        self.new = text(files.get("new.txt", b""), NEW_MAX, "new.txt", w, True)
        seen = set()
        for f in sorted(x for x in files if PICTURE.fullmatch(x)):
            n = f[0]
            if n in seen:
                w.append("%s: there is a picture %s already" % (f, n))
            seen.add(n)
            size = picture(files[f])
            if len(files[f]) > PICTURE_MAX:
                w.append("%s: %d KB, at most %d" % (f, len(files[f]) >> 10, PICTURE_MAX >> 10))
            elif isinstance(size, str):
                w.append("%s: %s" % (f, size))
            else:
                self.pictures.append((files[f],) + size)

    def _app(self):
        b, w = self.files.get("app.wasm"), self.wrong
        if b is None:
            w.append("app.wasm: missing")
            return
        if len(b) > WASM_MAX:
            w.append("app.wasm: %d KB, at most %d" % (len(b) >> 10, WASM_MAX >> 10))
            return
        m = self.module = Module(b)
        a = about(b)
        w += ["app.wasm: " + x for x in m.trouble + m.lacks + rules(a, m)[0]]
        if a:
            self.app = a
            text(a.name.encode(), 31, "app.wasm: its name", w)
            if a.package != self.package:
                w.append("app.wasm says it is %s, and stands as %s" % (a.package or "?", self.package))
        s = S.find(b)
        if not s:
            w.append("app.wasm: not signed (`vy setup --publisher \"Your name\"` makes your key)")
        elif not S.holds(b):
            w.append("app.wasm: its signature does not hold: it was changed after it was signed")
        else:
            self.author, self.key = s[0], s[1].hex()
            if not text(s[0].encode(), S.NAME_MAX, "its author's name", w):
                w.append("app.wasm: signed by nobody's name")

    def _about(self):
        w = self.wrong
        try:
            j = json.loads(self.files["about.json"].decode("utf-8"))
        except KeyError:
            w.append("about.json: missing")
            return
        except (ValueError, RecursionError):
            w.append("about.json: not JSON")
            return
        if not isinstance(j, dict) or any(not isinstance(v, str) for v in j.values()):
            w.append('about.json: { "summary": "..", "category": "..", "contact": ".." }')
            return
        odd = sorted(set(j) - {"summary", "category", "website", "contact", "licence", "source"})
        if odd:
            w.append("about.json: no such setting: %s" % ", ".join(odd)[:100])
        self.summary = text(j.get("summary", "").encode("utf-8", "replace"), SUMMARY_MAX, "summary", w)
        if not self.summary:
            w.append("about.json: summary: one line on what it is")
        self.category = j.get("category", "")
        if self.category not in CATEGORIES:
            w.append("about.json: category: one of %s" % ", ".join(CATEGORIES))
            self.category = "other"
        for k in ("contact", "licence"):
            setattr(self, k, text(j.get(k, "").encode("utf-8", "replace"), LINE_MAX, k, w))
        if not self.contact:
            w.append("about.json: contact: how to reach you (everybody can read it)")
        for k in ("website", "source"):
            v = j.get(k, "")
            if v and (not link(v) or len(v) > LINE_MAX):
                w.append("about.json: %s: an address, https://.., at most %d characters" % (k, LINE_MAX))
            else:
                setattr(self, k, v)

    def listed(self) -> Listed:
        a = self.app
        return Listed(self.package, a.name, self.author, self.key, a.app_version, a.caps, a.type)


# ── names that look like another's ──
_LIKE = str.maketrans({"0": "o", "1": "l", "i": "l", "5": "s", "2": "z", "8": "b", "|": "l"})


def bones(s: str) -> str:
    """a name as the eye takes it"""
    s = "".join(c for c in unicodedata.normalize("NFKD", s).casefold() if c.isalnum())
    return s.translate(_LIKE).replace("rn", "m").replace("vv", "w")


def near(a: str, b: str) -> bool:
    a, b = bones(a), bones(b)
    if not a or not b or a == b:
        return a == b
    if min(len(a), len(b)) < 5 or abs(len(a) - len(b)) > 1:
        return False
    if len(a) == len(b):
        d = [i for i in range(len(a)) if a[i] != b[i]]
        return len(d) == 1 or len(d) == 2 and d[1] == d[0] + 1 and a[d[0]] == b[d[1]] and a[d[1]] == b[d[0]]
    a, b = sorted((a, b), key=len)
    return any(b[:i] + b[i + 1:] == a for i in range(len(b)))


# ── the verdict ──
class Verdict:
    """wrong: it cannot go in. ask: it can, when the store's owner has looked at it: each a reason. Neither: it goes in."""

    def __init__(self, wrong: list, ask: list):
        self.wrong, self.ask = wrong, ask

    @property
    def word(self) -> str:
        return "refused" if self.wrong else "ask" if self.ask else "pass"


def asks(caps: int) -> list:
    return ["%s (%s)" % (n, WORDS[n]) for n, bit in CAPS.items() if caps & bit]


def judge(x: Listing, before: Listed | None, others, own=()) -> Verdict:
    """`before`: this package as the store has it (None: it does not); `others`: every other app the store has; `own`: the keys of the
    system's makers, whose apps may have the system's names and packages, and need nobody's look"""
    wrong, ask = list(x.wrong), []
    ours = x.key in own
    if x.package.startswith(RESERVED) and not ours:
        wrong.append("%s: names beginning with %s are the system's own" % (x.package, RESERVED))
    if wrong or not x.app:
        return Verdict(wrong or ["no app"], ask)
    n = x.listed()
    if n.name.casefold() in SYSTEM_NAMES and not ours:
        wrong.append("the name %s is the system's" % n.name)
    if before is None:
        ask.append("it is new: it asks for %s" % (", ".join(asks(n.caps)) or "nothing"))
    else:
        if n.key != before.key:
            wrong.append("%s belongs to another author: it is not signed with the key it was first published with" % n.package)
        if n.version <= before.version:
            wrong.append("its version is not above the one that is published")
        more = asks(n.caps & ~before.caps)
        if more:
            ask.append("it asks for more than before: %s" % ", ".join(more))
        if n.name != before.name:
            ask.append("it has another name than before: %s, now %s" % (before.name, n.name))
        if n.type != before.type:
            ask.append("it is another kind of app than before: %s, now %s" % (TYPES[before.type], TYPES[n.type]))
        if n.author != before.author:
            ask.append("its author goes by another name than before: %s, now %s" % (before.author, n.author))
    fresh = before is None or n.name != before.name
    if TYPES[n.type] in EYE and (before is None or n.type != before.type):
        ask.append("it is a %s: %s" % (TYPES[n.type], EYE[TYPES[n.type]]))
    if fresh and not n.name.isascii():
        ask.append("its name has letters that can look like others: %s" % " ".join("U+%04X" % ord(c) for c in n.name if ord(c) > 126))
    for o in others:
        if o.package == n.package:
            continue
        if o.name.casefold() == n.name.casefold():
            wrong.append("there is an app called %s already (%s)" % (o.name, o.package))
        elif fresh and near(o.name, n.name):
            ask.append("its name is close to %s (%s)" % (o.name, o.package))
        if o.key != n.key and near(o.author, n.author) and (before is None or n.author != before.author):
            ask.append("its author's name is that of %s's author, and the key is another" % o.package)
        if before is None and o.key != n.key and o.package.split(".")[:2] == n.package.split(".")[:2] and n.package.split(".")[1] != "example":
            ask.append("its package begins like %s, by another author" % o.package)
    return Verdict(wrong, [] if ours else sorted(set(ask), key=ask.index))
