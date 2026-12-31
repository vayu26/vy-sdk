"""What an app says about itself: the manifest in a .wasm (vm/common/vy_app_manifest.h) or in a blob's header (vy_blob.h)."""
from __future__ import annotations

import os
import struct
import sys

sys.path.insert(0, os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
try:
    import blob_extract as X  # noqa: E402  (a native blob's layout: not part of the SDK)
except ImportError:
    X = None
import vy_sign as S  # noqa: E402  (its signature)
from .wasm import about  # noqa: E402

TYPES = ("app", "keyboard", "service", "command")
CAPS_EXPLICIT = 0x01
# sys/syscall/os_syscall.h, named as `perm` does (sys/app/vy_app_policy.c vy_app_cap_at); what every app has is not here
CAPS = {"net": 0x4, "audio": 0x800, "fs": 0x8, "sensors": 0x20, "location": 0x40, "power": 0x1000, "mic": 0x2000,
        "alarm": 0x4000, "fs_read": 0x8000, "fs_card": 0x10000, "bt": 0x20000, "dev": 0x80, "admin": 0x100}
WORDS = {"net": "the network", "audio": "the speaker", "fs": "storage of its own", "sensors": "the sensors",
         "location": "where the device is", "power": "the battery, and keeping the display on", "mic": "the microphone",
         "alarm": "alarms", "fs_read": "the files on the memory card",
         "fs_card": "to change and delete files on the memory card", "bt": "Bluetooth", "dev": "the device itself",
         "admin": "the system's settings"}


class AppFile:
    def __init__(self, path: str, data: bytes = None):
        if data is None:
            with open(path, "rb") as f:
                data = f.read()
        self.bytes = data
        self.path, b = path, self.bytes
        self.kind, self.name, self.package, caps, flags = "app", "", "", 0, 0
        if b[:4] == b"\0asm":
            a = about(b)
            if a:
                flags, caps, self.name, self.package = a.flags, a.caps, a.name, a.package
                self.kind = TYPES[a.type] if a.type < len(TYPES) else "app"
        elif b[:4] == b"VBB0" and X is None:
            self.name = self.package = ""                              # (native: only the board can say what it is)
            flags, caps = 0, 0
        elif X and len(b) >= X.HDR_SIZE and struct.unpack_from("<I", b)[0] == X.VY_BLOB_MAGIC:
            h = struct.unpack_from(X.HDR_FMT, b)
            caps, strtab, size = h[3], h[15], h[16]
            kind, flags, _, name, package = h[-7:-2]
            text = b[strtab:strtab + size]
            self.name, self.package = self._text(text[name:] if name else b""), self._text(text[package:] if package else b"")
            self.kind = TYPES[kind] if kind < len(TYPES) else "app"
        else:
            raise ValueError("%s: neither a .wasm nor a VayuOS blob" % path)
        self.native = b[:4] == b"VBB0"
        self.builder = S.builder(b)                                  # (its name, its key), where a store built it
        self.signed = S.find(b)                                      # None: not signed; False: badly; (publisher, key ..)
        self.asks = [n for n, bit in CAPS.items() if caps & bit] if flags & CAPS_EXPLICIT else None   # None: it does not say

    @classmethod
    def of(cls, data: bytes, name: str):
        """bytes that are no file here"""
        return cls(name + ".app", data)

    @staticmethod
    def _text(b: bytes) -> str:
        return b.split(b"\0", 1)[0].decode("utf8", "replace").strip()

    def command(self) -> str:
        """a name to load it under: its file's"""
        base = os.path.basename(self.path).rsplit(".", 1)[0]
        return "".join(ch if ch.isalnum() or ch in "-_" else "-" for ch in base)[:20] or "app"
