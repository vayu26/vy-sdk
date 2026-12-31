"""The app store, from this computer: what it has, and an app of it for a board that has no network.

  vy store list
  vy store search WORDS
  vy store show APP
  vy store install [-g] APP ..        (cmds.py: a board has to be there)

The store's files are looked at as a device does (storefile.py): the list has to be signed by the store, and no older than one that was
here; every other file is known by its hash. The board checks what is installed once more, by itself.

VY_STORE_URL, VY_STORE_KEYS (public keys, 128 hex digits each, a comma between them): another store than the SDK's own; empty: none."""
from __future__ import annotations

import json
import os
import re
import ssl
import sys
import textwrap
import time
import urllib.error
import urllib.request

from . import storefile as F
from .appfile import CAPS, WORDS
from .listing import CATEGORIES

with open(os.path.join(os.path.dirname(os.path.abspath(__file__)), "store.txt"), encoding="ascii") as _f:
    URL, *KEYS = [x.strip() for x in _f if x.strip() and x[0] != "#"]         # the store, and its public keys
# a chip as `sysinfo` calls it: which of the store's builds it runs
CHIPS = (("esp32-s31", "riscv32"), ("esp32-s3", "xtensa32"), ("esp32-p4", "riscv32"), ("esp32-c5", "riscv32sf"), ("bl618", "riscv32"), ("bl616", "riscv32"),
         ("rp2350", "arm32"), ("bk7258", "arm32"), ("rtl8735", "arm32"), ("k210", "riscv64"), ("arm64", "arm64"))


class NoStore(RuntimeError):
    pass


def kind_of(chip: str) -> str:
    """"" : not known here: the .wasm"""
    c = re.sub(r"[^a-z0-9]", "", chip.lower())
    for name, kind in CHIPS:
        if re.sub(r"[^a-z0-9]", "", name) in c:
            return kind
    return ""


def version(v: int) -> str:
    return "%d.%d.%d" % (v >> 24, v >> 16 & 255, v & 65535) if v else "-"


def _seen() -> str:
    return os.path.join(os.path.expanduser(os.environ.get("XDG_CONFIG_HOME") or "~/.config"), "vy", "store_seen.json")


class Market:
    def __init__(self):
        self.url = os.environ.get("VY_STORE_URL", URL).rstrip("/")           # (named and empty: none)
        self.keys = [k for k in os.environ.get("VY_STORE_KEYS", ",".join(KEYS)).split(",") if k]
        if not self.url or not self.keys:
            raise NoStore("this SDK knows of no store yet (VY_STORE_URL and VY_STORE_KEYS name one)")
        self.apps = self._list()

    def get(self, path: str, most: int) -> bytes:
        plain = ssl.create_default_context()
        for last in (False, True):
            try:
                with urllib.request.urlopen(urllib.request.Request(self.url + "/" + path, headers={"User-Agent": "vy"}), timeout=30,
                                            context=plain if self.url.startswith("https") else None) as r:
                    b = r.read(most + 1)
                break
            except urllib.error.HTTPError as e:
                raise NoStore("%s: %s" % (path[:20], e))
            except (OSError, ValueError) as e:
                if last or not self.url.startswith("https"):
                    raise NoStore("the store does not answer: %s" % e)
                plain = ssl._create_unverified_context()      # (a python without certificates: what comes is checked by its signature anyway)
        if len(b) > most:
            raise NoStore("%s: longer than it may be" % path[:20])
        return b

    def file(self, h: bytes, size: int) -> bytes:
        b = self.get("file/" + h.hex(), size)
        if len(b) != size or F.sha(b) != h:
            raise NoStore("a file of the store is not what its name says")
        return b

    def _list(self) -> list:
        try:
            x = F.read_list(self.get("list", 64 << 10))
        except F.NotAList as e:
            raise NoStore("the store's list: %s" % e)
        if x["key"] not in [k.lower() for k in self.keys]:
            raise NoStore("the list is not signed by the store")
        try:
            with open(_seen()) as f:
                seen = json.load(f)
        except (OSError, ValueError):
            seen = {}
        if x["number"] < seen.get(self.url, 0):
            raise NoStore("the list is older than the one that was here")
        if x["number"] > seen.get(self.url, 0):
            seen[self.url] = x["number"]
            os.makedirs(os.path.dirname(_seen()), mode=0o700, exist_ok=True)
            with open(_seen() + ".new", "w") as f:
                json.dump(seen, f)
            os.replace(_seen() + ".new", _seen())
        self.name = x["name"]
        out = []
        for size, h in x["pages"]:
            try:
                out += F.read_page(self.file(h, size))
            except F.NotAList as e:
                raise NoStore("the store's list: %s" % e)
        return out

    def find(self, name: str) -> dict:
        word = lambda s: re.sub(r"[^a-z0-9_.+]+", "-", s.lower()).strip("-")
        for a in self.apps:
            if name in (a["package"], a["name"]) or word(name) == word(a["name"]):
                if a["flags"] & F.WITHDRAWN:
                    raise NoStore("%s was withdrawn from the store" % a["name"])
                return a
        raise NoStore("%s: the store has no such app" % name)

    def about(self, a: dict) -> dict:
        return F.read_detail(self.file(a["detail"], a["detail_size"]))

    def build(self, a: dict, kind: str):
        """(the app's bytes for this kind of chip, what they are); no native build of it: the .wasm"""
        rows = self.about(a)["builds"]
        best = [r for r in rows if kind and F.KINDS[r[0]] == kind] if kind in F.KINDS else []
        best = best or [r for r in rows if F.KINDS[r[0]] == "wasm"]
        if not best:
            raise NoStore("%s: there is no build of it for this board" % a["name"])
        r = max(best, key=lambda r: r[1])
        return self.file(r[5], r[3]), "native (%s)" % kind if r[0] else ".wasm"


def main(a: list) -> int:
    try:
        m = Market()
        if a[0] == "show":
            if len(a) != 2:
                raise NoStore("usage: vy store show APP")
            x = m.find(a[1])
            d = m.about(x)
            print("%s %s by %s\n%s\n" % (x["name"], version(x["version"]), x["author"], x["summary"]))
            for k in ("description", "new"):
                if d.get(k):
                    print(("New in this version:\n" if k == "new" else "") + "\n".join(textwrap.fill(p, 100) for p in d[k].split("\n")) + "\n")
            print("package      %s\npublished    %s, %s" % (x["package"], time.strftime("%Y-%m-%d", time.gmtime(x["published"])), CATEGORIES[x["category"]] if x["category"] < len(CATEGORIES) else "other"))
            print("asks for     %s" % (", ".join(WORDS[n] for n, bit in CAPS.items() if x["caps"] & bit) or "nothing"))
            print("builds       %s" % ", ".join("%s %d KB" % (F.KINDS[b[0]], (b[3] + 1023) >> 10) for b in x["builds"] if b[0] < len(F.KINDS)))
            for k in ("website", "contact", "licence", "source"):
                if d.get(k):
                    print("%-12s %s" % (k, d[k]))
            return 0
        words = [w.lower() for w in a[1:]]
        if a[0] == "search" and not words:
            raise NoStore("usage: vy store search WORDS")
        for x in m.apps:
            if not x["flags"] & F.WITHDRAWN and all(w in (x["name"] + " " + x["summary"] + " " + x["author"] + " " + x["package"]).lower() for w in words):
                print("%-24s %-9s %-20s %s" % (x["name"], version(x["version"]), x["author"], x["summary"]))
        return 0
    except NoStore as e:
        sys.stderr.write("vy: %s\n" % e)
        return 1
