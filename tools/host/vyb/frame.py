"""vy_boot2 frame codec.

frame = A5 5A | ver u8 | cmd u8 | seq u16 | len u16 | crc16(hdr[0:8]) u16 | payload | crc32(payload) u32
All integers little-endian.  crc16 = CCITT-FALSE, crc32 = IEEE (zlib.crc32).
"""
from __future__ import annotations

import struct
import zlib

from . import proto_gen as P

HDR = struct.Struct("<BBBBHHH")


def crc16(data: bytes, crc: int = 0xFFFF) -> int:
    for b in data:
        crc ^= b << 8
        for _ in range(8):
            crc = ((crc << 1) ^ 0x1021) & 0xFFFF if crc & 0x8000 else (crc << 1) & 0xFFFF
    return crc


def build(cmd: int, seq: int, payload: bytes = b"") -> bytes:
    h = struct.pack("<BBBBHH", P.VYB_PROTO_SOF0, P.VYB_PROTO_SOF1, P.VYB_PROTO_VERSION, cmd,
                    seq & 0xFFFF, len(payload))
    h += struct.pack("<H", crc16(h))
    return h + payload + struct.pack("<I", zlib.crc32(payload) & 0xFFFFFFFF)


class Parser:
    """Feed raw bytes; get back frames and the non-frame bytes (console text) in order."""

    def __init__(self, max_payload: int = 65536):
        self.buf = bytearray()
        self.max_payload = max_payload
        self.bad_frames = 0

    def feed(self, data: bytes):
        """returns a list of ('frame', cmd, seq, payload) and ('text', bytes) items"""
        self.buf += data
        out = []
        text = bytearray()
        b = self.buf
        i = 0
        n = len(b)
        while i < n:
            j = b.find(b"\xa5\x5a", i)
            if j < 0:
                # keep a trailing A5 (could be the first SOF byte)
                end = n - 1 if b[n - 1] == 0xA5 else n
                text += b[i:end]
                i = end
                break
            text += b[i:j]
            if n - j < HDR.size:
                i = j
                break
            sof0, sof1, ver, cmd, seq, ln, hc = HDR.unpack_from(b, j)
            if crc16(bytes(b[j:j + 8])) != hc or ver != P.VYB_PROTO_VERSION or ln > self.max_payload:
                text += b[j:j + 1]
                i = j + 1
                continue
            total = HDR.size + ln + 4
            if n - j < total:
                i = j
                break
            payload = bytes(b[j + HDR.size:j + HDR.size + ln])
            crc = struct.unpack_from("<I", b, j + HDR.size + ln)[0]
            if crc != zlib.crc32(payload) & 0xFFFFFFFF:
                self.bad_frames += 1
                out_frame = ("badframe", cmd, seq, payload)
                if text:
                    out.append(("text", bytes(text)))
                    text = bytearray()
                out.append(out_frame)
                i = j + total
                continue
            if text:
                out.append(("text", bytes(text)))
                text = bytearray()
            out.append(("frame", cmd, seq, payload))
            i = j + total
        if text:
            out.append(("text", bytes(text)))
        del self.buf[:i]
        return out
