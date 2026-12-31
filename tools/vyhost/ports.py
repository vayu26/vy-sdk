"""The boards on this computer: found by what their USB ports say (none is opened for it), and what is remembered of them
(a name, the rate that worked) in ~/.config/vy/boards.json."""
from __future__ import annotations

import json
import os

# USB vendors: a chip's own console, or a serial bridge a board has
VENDORS = {0x303A: "Espressif", 0x2E8A: "Raspberry Pi", 0x349B: "Bouffalo Lab", 0x1A86: "WCH bridge", 0x10C4: "CP210x bridge",
           0x0403: "FTDI bridge", 0x067B: "PL2303 bridge"}
BRIDGES = (0x1A86, 0x10C4, 0x0403, 0x067B)
FILE = os.path.join(os.environ.get("XDG_CONFIG_HOME") or os.path.expanduser("~/.config"), "vy", "boards.json")


class BoardError(Exception):
    """no such board, or not one alone; or one that does not answer"""


def known() -> dict:
    try:
        with open(FILE) as f:
            d = json.load(f)
        return d if isinstance(d, dict) else {}
    except (OSError, ValueError):
        return {}


def remember(ident: str, **what):
    d = known()
    was = d.get(ident) or {}
    now = {k: v for k, v in {**was, **what}.items() if v}
    if now == was:
        return
    d[ident] = now
    if not now:
        del d[ident]
    os.makedirs(os.path.dirname(FILE), exist_ok=True)
    part = "%s.%d" % (FILE, os.getpid())
    with open(part, "w") as f:
        json.dump(d, f, indent=1, sort_keys=True)
        f.write("\n")
    os.replace(part, FILE)


class Port:
    """id: the USB serial number, or the port's name where there is none, or several ports have the same"""

    def __init__(self, path: str, ident: str, serial: str = "", vid: int = 0, pid: int = 0, product: str = ""):
        self.path, self.id, self.serial, self.vid, self.pid = path, ident, serial, vid, pid
        self.product = product
        about = known().get(ident) or {}
        self.name, self.baud, self.board = about.get("name", ""), about.get("baud", 0), about.get("board", "")

    @property
    def usb_console(self) -> bool:
        return self.vid not in BRIDGES and self.vid != 0

    def row(self) -> dict:
        return {"id": self.id, "port": self.path, "name": self.name, "board": self.board, "usb": self.product or VENDORS.get(self.vid, "")}


def ports() -> list:
    try:
        from serial.tools import list_ports
    except ImportError:
        raise BoardError("pyserial is not installed (pip3 install pyserial)")
    found = [p for p in list_ports.comports() if p.vid in VENDORS]
    serials = [p.serial_number or "" for p in found]
    out = []
    for p in sorted(found, key=lambda p: p.device):
        s = p.serial_number or ""
        out.append(Port(p.device, s if s and serials.count(s) == 1 else os.path.basename(p.device).split(".", 1)[-1], s,
                        p.vid, p.pid, p.product or ""))
    return out


def _bare(s: str) -> str:
    return s.replace(":", "").replace("-", "").lower()


def find(want: str) -> Port:
    """`want`: a name given to it, its id or the end of that, its port; empty: the only one there is"""
    if want.startswith(("tty:", "exec:")):
        return Port(want, want)
    here = ports()
    if not want:
        if len(here) == 1:
            return here[0]
        raise BoardError("no board on a USB port" if not here else
                         "%d boards: say which one with -s (vy devices), or in VY_BOARD" % len(here))
    for same in (lambda p: want in (p.name, p.id, p.path, os.path.basename(p.path)),
                 lambda p: len(_bare(want)) >= 3 and _bare(p.id).endswith(_bare(want)),
                 lambda p: len(want) >= 3 and want in p.path):
        hit = [p for p in here if same(p)]
        if len(hit) == 1:
            return hit[0]
        if hit:
            raise BoardError("%r fits %s" % (want, ", ".join(p.id for p in hit)))
    raise BoardError("no board %r (vy devices)" % want)
