"""vy_boot2 protocol client."""
from __future__ import annotations

import contextlib
import hashlib
import re
import struct
import time
import zlib

from . import frame
from . import status
from . import proto_gen as P
from .transport import Transport, WriteBlocked


class VybError(Exception):
    def __init__(self, msg, status=None, busy=None):
        super().__init__(msg)
        self.status = status
        self.busy = busy          # VYB_ST_BUSY: {"kind", "link", "idle_ms"} of the link that owns the session


def busy_info(data: bytes) -> dict:
    """the payload of a VYB_ST_BUSY reply: which link owns the session and how long it has been silent"""
    if len(data) < 6:
        return {"kind": None, "link": None, "idle_ms": 0}
    kind, link, idle = struct.unpack_from("<BBI", data)
    return {"kind": kind, "link": link, "idle_ms": idle}


def busy_error(what: str, data: bytes) -> "VybError":
    b = busy_info(data)
    name = P.VYB_CON_NAMES.get(b["kind"], str(b["kind"])).lower()
    return VybError("%s: another link (%s) owns the session, silent for %.1f s -- LINK_CLAIM takes it over" % (
        what, name, b["idle_ms"] / 1000.0), P.VYB_ST_BUSY, busy=b)


def st_name(st: int) -> str:
    return P.VYB_ST_NAMES.get(st, "status %d" % st)


# boards whose boot stage before boot2 takes bytes already waiting for its own downloader: the host stays quiet until
# boot2's banner (bk7258: the vendor bootloader drops into its UART downloader; boot2 prints this before its window)
QUIET_UNTIL = {"bk7258": rb"vy_os bk7258 boot2|BK7258-BOOT2"}
# the longest a SYNC write may wait for the port to take it (transport.short_writes): a chip's own USB console held by
# a program that reads nothing blocked each write for the serial write timeout (10 s), past any SYNC deadline
SYNC_WRITE_S = 0.1
# boards whose link holds the last bytes of a write until more follow: zero bytes after every write (transport.tail_pad;
# the loader skips them between frames).  bk7258: the board's USB-UART bridge.  esp32c5: the chip's own USB-Serial-JTAG
# holds back a write's short last USB packet (since 2026-11-22, on every port it was on, the ROM's loader as well; cause
# unknown): without the pad a lone request is never answered -- SYNC only gets through because it is sent again and
# again -- and with 64 zero bytes every one is (INFO 0 of 5 / 5 of 5, a RAM load "XFER_BEGIN: no reply" / done,
# 2026-11-23).  REBOOT goes as whole packets there (transport.write_last).
TAIL_PAD = {"bk7258": 16, "esp32c5": 64}


class Device:
    def __init__(self, t: Transport, on_text=None, on_log=None, on_progress=None, max_payload=65536):
        self.t = t
        self.parser = frame.Parser(max_payload + 16)
        self.seq = 1
        self.on_text = on_text
        self.on_log = on_log
        # what boot2 reports while it works on its own (erase, program, verify, hash after a slot transfer):
        # with VYB_STATUS=1 and no callback of the caller's, a bar per phase
        self.on_progress = on_progress if on_progress or not status.enabled else status.phases("boot2")
        self.events = []          # pending (cmd, seq, payload) device events
        self.replies = {}         # (cmd, seq) -> payload
        self.text = bytearray()   # all console text seen
        self.max_payload = 4096
        self.window = 16384
        self.stats = {"rewinds": 0, "polls": 0, "bad": 0, "resent": 0}   # resent: XFER_END / RUN sent again
        self._reenumerated = False     # sync: the host made to enumerate the device again (once per Device)

    # ------------------------------------------------------------------ plumbing
    def _pump(self, timeout: float) -> bool:
        data = self.t.read(timeout)
        if not data:
            return False
        for item in self.parser.feed(data):
            if item[0] == "text":
                self.text += item[1]
                if self.on_text:
                    self.on_text(item[1])
            elif item[0] == "badframe":
                self.stats["bad"] += 1
            else:
                _, cmd, seq, payload = item
                if cmd & P.VYB_PROTO_RESP_BIT:
                    self.replies[(cmd & 0x7F, seq)] = payload
                elif cmd == P.VYB_EVT_LOG:
                    s = payload.decode(errors="replace")
                    self.text += payload
                    if self.on_log:
                        self.on_log(s)
                elif cmd == P.VYB_EVT_PROGRESS:
                    if self.on_progress and len(payload) >= 9:
                        ph, done, total = struct.unpack_from("<BII", payload)
                        self.on_progress(ph, done, total)
                    self.events.append((cmd, seq, payload))
                else:
                    self.events.append((cmd, seq, payload))
        return True

    def send(self, cmd: int, payload: bytes = b"", last: bool = False) -> int:
        """last: nothing follows for a while (transport.write_last)"""
        seq = self.seq
        self.seq = (self.seq + 1) & 0xFFFF or 1
        (self.t.write_last if last else self.t.write)(frame.build(cmd, seq, payload))
        return seq

    def request(self, cmd: int, payload: bytes = b"", timeout: float = 1.0, retries: int = 3,
                check: bool = True, last: bool = False):
        """send a command, wait for its reply; returns (status, data).  timeout is the longest
        silence allowed: any device event (PROGRESS during long flash work) restarts it."""
        for attempt in range(retries + 1):
            seq = self.send(cmd, payload, last)
            deadline = time.time() + timeout
            while time.time() < deadline:
                nev = len(self.events)
                if not self._pump(0.02) and not self.t.alive():
                    raise VybError("device went away", P.VYB_ST_TIMEOUT)
                if (cmd, seq) in self.replies:
                    r = self.replies.pop((cmd, seq))
                    st, data = (r[0], r[1:]) if r else (P.VYB_ST_BAD_ARG, b"")
                    if check and st == P.VYB_ST_BUSY:
                        raise busy_error(P.VYB_CMD_NAMES.get(cmd, cmd), data)
                    if check and st != P.VYB_ST_OK:
                        raise VybError("%s: %s" % (P.VYB_CMD_NAMES.get(cmd, cmd), st_name(st)), st)
                    return st, data
                if len(self.events) != nev:
                    deadline = time.time() + timeout
                    self.events = [e for e in self.events if e[0] != P.VYB_EVT_PROGRESS]
        raise VybError("%s: no reply" % P.VYB_CMD_NAMES.get(cmd, cmd), P.VYB_ST_TIMEOUT)

    # ------------------------------------------------------------------ session
    def sync(self, timeout: float = 5.0, interval: float = 0.03, quiet_until: bytes = None,
             reenumerate: bool = True) -> dict:
        """_sync, with a live status line (status.py; only when the command line turned it on)"""
        if not status.enabled:
            return self._sync(timeout, interval, quiet_until, reenumerate)
        baud = getattr(self.t, "baud", None)
        w = status.Wait("SYNC to boot2" + (" @ %d" % baud if baud else ""))
        self._wait = w
        try:
            r = self._sync(timeout, interval, quiet_until, reenumerate)
        except VybError as e:
            w.done("busy: another link has the session") if e.status == P.VYB_ST_BUSY else w.fail(str(e).split(" (")[0])
            raise
        finally:
            self._wait = None
        w.done("protocol %d, reason %d" % (r["proto"], r["reason"]))
        return r

    def _tick(self, extra: str = None):
        w = getattr(self, "_wait", None)
        if w:
            w.tick(extra)

    def _sync(self, timeout: float = 5.0, interval: float = 0.03, quiet_until: bytes = None,
              reenumerate: bool = True) -> dict:
        """spam SYNC until the device answers (breaks into the loader during the autoboot window).
        quiet_until: a regex the console must print first, nothing sent before -- for boards whose earlier boot stage
        takes waiting bytes for its own downloader (BK7258: the vendor bootloader; QUIET_UNTIL).
        reenumerate: with no answer, have the host enumerate a chip's own USB device again once and try once more (a
        device the host lost touch with); False for a probe whose caller resets the chip next anyway (vy_os
        tools/vyb_run.py: is boot2 already in its loader?).
        A write the port does not take within SYNC_WRITE_S is dropped and the loop goes on: no write waits past the
        deadline (a program holding the chip's USB console takes nothing; boot2 just reset may not read yet)."""
        deadline = time.time() + timeout
        if quiet_until is not None:          # at most 60 % of the time: a banner printed before we listened is
            start = len(self.text)           # missed, and a loader that already runs answers SYNC anyway
            rx = re.compile(quiet_until)
            quiet_end = time.time() + timeout * 0.6
            while time.time() < quiet_end and not rx.search(bytes(self.text[start:])):
                self._tick("quiet until boot2's banner")
                self._pump(0.01)
        mine = set()
        short = getattr(self.t, "short_writes", None)       # a transport without it: writes that never wait
        with short(SYNC_WRITE_S) if short else contextlib.nullcontext():
            while time.time() < deadline:
                try:
                    mine.add(self.send(P.VYB_CMD_SYNC, struct.pack("<I", P.VYB_PROTO_SYNC_MAGIC)))
                    self._tick("%d sent" % len(mine) if len(mine) % 10 == 1 else None)   # a changed text redraws now
                except WriteBlocked:
                    self._tick("the port takes nothing")
                end = time.time() + interval
                while time.time() < end:
                    self._pump(0.01)
                    for (c, s) in list(self.replies):
                        if c == P.VYB_CMD_SYNC:
                            r = self.replies.pop((c, s))
                            if s not in mine:
                                # the answer to a SYNC of an earlier call, still on its way when that call ended: a
                                # "busy" from before a LINK_CLAIM read after it would deny the session just taken
                                # (ESP32-P4, a claim on its USB link while UART0 owned the session, 2026-11-22)
                                continue
                            if r and r[0] == P.VYB_ST_BUSY:        # boot2 is there, but another link has the session
                                raise busy_error("SYNC", r[1:])
                            ver, maxp, chip, reason, xact = struct.unpack_from("<HHBBB", r, 1)
                            self.max_payload = maxp
                            # drain stragglers (answers to earlier SYNCs)
                            t_end = time.time() + 0.05
                            while time.time() < t_end:
                                self._pump(0.01)
                            self.replies = {k: v for k, v in self.replies.items() if k[0] != P.VYB_CMD_SYNC}
                            return {"proto": ver, "max_payload": maxp, "chip": chip, "reason": reason}
        # A USB console that is the chip itself and answers nothing may be a device the host has lost touch with: a
        # program on the chip replaced it unseen (an RP2350 left showing boot2's port while vy_os ran), or the chip was
        # reset in the middle of a transfer (an ESP32-S3's USB-Serial-JTAG: no bytes either way afterwards).  Once:
        # have the host enumerate it again.
        again = getattr(self.t, "reenumerate", None) if reenumerate else None
        if again and not self._reenumerated:
            self._reenumerated = True
            self._tick("no answer: the host enumerates the USB device again")
            now = again()
            if now == "":
                return self._sync(timeout, interval, quiet_until, reenumerate)
            if not now.startswith(("not ", "no USB")):
                raise VybError("no answer to SYNC; enumerated again, the USB device there is now %s" % now,
                               P.VYB_ST_TIMEOUT)
        raise VybError("no answer to SYNC (is boot2 in its loader?)", P.VYB_ST_TIMEOUT)

    def claim(self, force: bool = False) -> int:
        """take the session over from the link that owns it: allowed once that link was silent for boot2's takeover
        time, or at once with force (its transfer is abandoned).  Returns the kind (VYB_CON_*) of the previous
        owner; raises VybError (VYB_ST_BUSY, .busy) when the owner is still active."""
        _, d = self.request(P.VYB_CMD_LINK_CLAIM, bytes([1 if force else 0]), retries=0)
        return d[0] if d else 0

    def info(self) -> dict:
        _, d = self.request(P.VYB_CMD_INFO)
        out = {}
        i = 0
        while i + 2 <= len(d):
            tag, n = d[i], d[i + 1]
            v = d[i + 2:i + 2 + n]
            i += 2 + n
            name = P.VYB_INFO_NAMES.get(tag, "tag%d" % tag)[2:].lower()
            if tag in (P.VYB_INFO_T_BOARD, P.VYB_INFO_T_BUILD):
                out[name] = v.decode(errors="replace")
            elif n == 4:
                out[name] = struct.unpack("<I", v)[0]
            elif n == 8:
                out[name] = struct.unpack("<II", v)
            else:
                out[name] = v
        if "max_payload" in out:
            self.max_payload = out["max_payload"]
        if "window" in out:
            self.window = out["window"]
        return out

    # ------------------------------------------------------------------ transfers
    def xfer(self, target: int, data: bytes, addr: int = 0, slot: int = 0, flags: int = 0,
             out_size: int = 0, unlock: bool = False, end_timeout: float = 15.0, progress=None):
        size = len(data)
        payload = struct.pack("<BBBBIII", target, flags, slot, 0, addr, size, out_size)
        if unlock:
            payload += struct.pack("<I", P.VYB_PROTO_UNLOCK_KEY)
        _, r = self.request(P.VYB_CMD_XFER_BEGIN, payload, timeout=2.0)
        window, maxp = struct.unpack_from("<II", r)
        max_chunk = min(maxp, self.max_payload) - 4
        chunk = max_chunk
        clean = 0                 # frames acked since the last rewind (grows the chunk back)
        sent = acked = 0
        last_rewind = (-1, 0.0)
        last_progress = time.time()
        idle_since = time.time()
        while acked < size:
            while sent < size and sent - acked < window:
                n = min(chunk, size - sent)
                self.t.write(frame.build(P.VYB_CMD_DATA, self.seq, struct.pack("<I", sent) + data[sent:sent + n]))
                self.seq = (self.seq + 1) & 0xFFFF or 1
                sent += n
            got = self._pump(0.02)
            if not got and not self.t.alive():
                raise VybError("device went away", P.VYB_ST_TIMEOUT)
            moved = False
            for ev in [e for e in self.events if e[0] == P.VYB_EVT_ACK]:
                self.events.remove(ev)
                nxt, win, fl = struct.unpack_from("<IIB", ev[2])
                if nxt > acked:
                    clean += (nxt - acked) // max(chunk, 1)
                    acked = nxt
                    moved = True
                    if clean >= 16 and chunk < max_chunk:
                        chunk = min(max_chunk, chunk * 2)
                        clean = 0
                if fl & P.VYB_ACK_NAK and nxt < sent:
                    now = time.time()
                    if last_rewind[0] != nxt or now - last_rewind[1] > 0.1:
                        if last_rewind[0] == nxt or clean < 2:
                            chunk = max(256, chunk // 2)   # frames keep breaking: make them smaller
                        clean = 0
                        sent = nxt
                        last_rewind = (nxt, now)
                        self.stats["rewinds"] += 1
            self.events = [e for e in self.events if e[0] != P.VYB_EVT_PROGRESS]
            if moved or got:
                idle_since = time.time()
            if moved and progress and time.time() - last_progress > 0.2:
                progress(acked, size)
                last_progress = time.time()
            if time.time() - idle_since > 0.3:
                # no ACK for a while: ask where the device is and resume from there
                self.stats["polls"] += 1
                _, r = self.request(P.VYB_CMD_XFER_POLL, timeout=0.5, retries=6)
                nxt, active = struct.unpack_from("<II", r)
                if not active:
                    raise VybError("transfer aborted by the device", P.VYB_ST_BAD_STATE)
                acked = max(acked, nxt) if nxt <= size else acked
                sent = nxt
                chunk = max(256, chunk // 2)
                clean = 0
                idle_since = time.time()
        if progress:
            progress(size, size)
        st, out_len = self._xfer_end(self._digest(data), size, end_timeout)
        if st != P.VYB_ST_OK:
            raise VybError("transfer: %s" % st_name(st), st)
        return out_len

    def _digest(self, data: bytes) -> bytes:
        return hashlib.sha256(data).digest()

    def _poll_state(self, tries: int = 3, timeout: float = 0.3):
        """XFER_POLL: the reply's data (core/cmds.c; VYB_POLL_*), or None when nothing answers"""
        for _ in range(tries):
            try:
                st, r = self.request(P.VYB_CMD_XFER_POLL, timeout=timeout, retries=0, check=False)
            except VybError:
                if not self.t.alive():
                    return None
                continue
            if st == P.VYB_ST_OK and len(r) >= P.VYB_POLL_LEN_OLD:
                return r
        return None

    def _xfer_end(self, digest: bytes, size: int, end_timeout: float):
        """XFER_END -> (status, out_len).  The device does its work on it once and answers once, so the host does not
        simply repeat it: after a second of silence it asks where the device stands (XFER_POLL, then at doubling
        intervals -- a device busy with the END answers nothing meanwhile).  A transfer that still waits never got
        the END, which is sent again; one that ended says how in the POLL reply (end_seen), so a lost reply costs
        nothing.  An older boot2 has no end_seen: a transfer that still waits is safe to end again, one that is gone
        cannot be asked."""
        END, POLL = P.VYB_CMD_XFER_END, P.VYB_CMD_XFER_POLL
        seq = self.send(END, digest)
        sends = 1
        quiet = time.time()                       # the device's last sign of life
        gap = 1.0
        ask_at = quiet + gap
        pseq, pdead = None, 0.0
        try:
            while True:
                nev = len(self.events)
                if not self._pump(0.02) and not self.t.alive():
                    raise VybError("device went away", P.VYB_ST_TIMEOUT)
                now = time.time()
                if (END, seq) in self.replies:
                    r = self.replies.pop((END, seq))
                    if not r:
                        return P.VYB_ST_BAD_ARG, 0
                    return r[0], (struct.unpack_from("<I", r, 5)[0] if len(r) >= 9 else 0)
                if pseq is not None and (POLL, pseq) in self.replies:
                    r = self.replies.pop((POLL, pseq))
                    pseq = None
                    d = r[1:] if r and r[0] == P.VYB_ST_OK else b""
                    if len(d) >= P.VYB_POLL_LEN_OLD:
                        quiet = now
                        nxt, active = struct.unpack_from("<II", d)
                        if len(d) >= P.VYB_POLL_LEN and d[P.VYB_POLL_OFF_END_SEEN]:
                            return d[P.VYB_POLL_OFF_END_STATUS], struct.unpack_from("<I", d, P.VYB_POLL_OFF_END_LEN)[0]
                        if active and nxt == size:
                            if sends >= 4:
                                raise VybError("XFER_END: no reply", P.VYB_ST_TIMEOUT)
                            seq = self.send(END, digest)             # it never arrived
                            sends += 1
                            self.stats["resent"] += 1
                            gap = 1.0
                        elif not active and len(d) < P.VYB_POLL_LEN:
                            raise VybError("XFER_END: its reply was lost and this boot2 cannot repeat it",
                                           P.VYB_ST_TIMEOUT)
                        else:
                            raise VybError("transfer aborted by the device", P.VYB_ST_BAD_STATE)
                        ask_at = now + gap
                if len(self.events) != nev:                          # PROGRESS: the device is working on the END
                    quiet = now
                    gap = 1.0
                    ask_at = now + gap
                    self.events = [e for e in self.events if e[0] != P.VYB_EVT_PROGRESS]
                if now - quiet > end_timeout:
                    raise VybError("XFER_END: no reply", P.VYB_ST_TIMEOUT)
                if pseq is not None and now > pdead:
                    pseq = None                                      # that POLL, or its reply, was lost
                if pseq is None and now >= ask_at:
                    pseq = self.send(POLL)
                    pdead = now + 0.5
                    gap = min(gap * 2.0, 8.0)
                    ask_at = now + gap
        finally:
            self.replies = {k: v for k, v in self.replies.items() if k[0] not in (END, POLL)}

    def load_ram(self, image: bytes, addr: int = None, deflate: bool = False, progress=None) -> int:
        if addr is None:
            addr = struct.unpack_from("<I", image, 8)[0]
        if deflate:
            c = zlib.compressobj(9, zlib.DEFLATED, -15)
            z = c.compress(image) + c.flush()
            return self.xfer(P.VYB_XFER_RAM, z, addr=addr, flags=P.VYB_XFER_F_DEFLATE, out_size=len(image),
                             progress=progress)
        return self.xfer(P.VYB_XFER_RAM, image, addr=addr, progress=progress)

    def run(self, addr: int = 0) -> None:
        """RUN.  boot2 answers and jumps, so neither the frame nor the reply is repeated by itself.  When no reply
        comes the host asks (XFER_POLL): nothing answers -> the image is running, the reply was lost; boot2 answers
        and its count of accepted RUNs has not moved -> the frame never arrived, sent again; the count moved -> it
        ran and the image has come back already (never run twice).  An older boot2 has no count: when it still
        answers after a silent RUN, that stays an error."""
        before = self._poll_state()
        c0 = before[P.VYB_POLL_OFF_RUN_COUNT] if before is not None and len(before) >= P.VYB_POLL_LEN else None
        for _ in range(3):
            try:
                self.request(P.VYB_CMD_RUN, struct.pack("<I", addr), timeout=2.0, retries=0)
                return
            except VybError as e:
                if e.status != P.VYB_ST_TIMEOUT or not self.t.alive():
                    raise
            after = self._poll_state()
            if after is None:
                return                                    # nothing answers: the image runs
            if c0 is None or len(after) < P.VYB_POLL_LEN:
                raise VybError("RUN: no reply, and this boot2 cannot say whether it ran", P.VYB_ST_TIMEOUT)
            if after[P.VYB_POLL_OFF_RUN_COUNT] != c0:
                return                                    # it ran; the image returned
            self.stats["resent"] += 1                     # the frame never arrived
        raise VybError("RUN: no reply", P.VYB_ST_TIMEOUT)

    def flash_write(self, off: int, data: bytes, erase: bool = True, unlock: bool = False, progress=None):
        return self.xfer(P.VYB_XFER_FLASH, data, addr=off, flags=P.VYB_XFER_F_ERASE if erase else 0,
                         unlock=unlock, progress=progress)

    def ota_write(self, image: bytes, slot: int = P.VYB_XFER_SLOT_AUTO, force: bool = False, progress=None):
        """write an image into a slot.  boot2 refuses to write over the slot that starts now while the other one could
        not take over; a board with one slot has no other one, so its write says force"""
        if not force and self.slot_status()["nslot"] == 1:
            force = True
        i = self.info()
        if len(image) > i["staging"][1]:
            return self._ota_write_pieces(image, slot, force, i, progress)
        return self.xfer(P.VYB_XFER_SLOT, image, slot=slot, flags=P.VYB_XFER_F_FORCE if force else 0,
                         progress=progress)

    def _ota_write_pieces(self, image: bytes, slot: int, force: bool, info: dict, progress=None):
        """an image larger than boot2's staging RAM (the BL618: 2 MB of its 4 MB PSRAM; a slot there holds 3.9 MB),
        written as a range of flash, a piece at a time, in the order boot2's own commit has: the old header goes first,
        then the bytes, then the new header, marked dirty, and dirty is cleared only when the hash of what is in flash is
        right.  Cut short anywhere, no header stands over bytes that are not its image's.  Any boot2 takes it."""
        from .image import image_hash, parse_header
        HDR, sec = P.VYB_IMG_HDR_SIZE, info["sector"]

        def refuse(why, st):
            raise VybError("an image over boot2's staging area (%d of %d bytes): %s" % (
                len(image), info["staging"][1], why), st)

        h = parse_header(image)
        whole = h["stored_size"] + (P.VYB_SIG_SIZE if h["flags"] & P.VYB_IMG_F_SIGNED else 0)
        if h["magic"] != P.VYB_IMG_MAGIC or h["chip_id"] != info["chip"] or whole != len(image):
            refuse("not a slot image for this chip", P.VYB_ST_BAD_IMAGE)
        if h["deflate"] or not h["flash"]:
            refuse("only a flash image goes in by pieces", P.VYB_ST_NO_SPACE)
        if image_hash(image, h["size"]) != h["sha256"]:
            refuse("its hash is wrong", P.VYB_ST_HASH_MISMATCH)
        st = self.slot_status()
        sel, slots = st["selected"], st["slots"]
        if slot == P.VYB_XFER_SLOT_AUTO:                    # the slot that would not start now, as boot2 has it
            slot = 0 if sel is None else 1 - sel
            if not slots[slot]["size"]:
                slot = 1 - slot
        if slot > 1 or not slots[slot]["size"]:
            refuse("no such slot", P.VYB_ST_BAD_ARG)
        s, o = slots[slot], slots[1 - slot]
        off, (xip, xip_len) = s["offset"], info["xip"]
        if len(image) > s["size"]:
            refuse("the slot holds %d" % s["size"], P.VYB_ST_NO_SPACE)
        if h["dest_addr"] not in (xip, xip + off) or h["dest_addr"] + h["size"] > xip + xip_len:
            refuse("linked for 0x%08x, which is not where this slot runs" % h["dest_addr"], P.VYB_ST_BAD_RANGE)
        if slot == sel and not o["candidate"] and not force:
            refuse("this slot starts now and no other one could take over", P.VYB_ST_BAD_STATE)

        word = (h["status"] & P.VYB_STATUS_TRIES_MASK) | P.VYB_STATUS_LOW_MASK
        if not h["state"]["tries"]:
            word |= ((1 << P.VYB_IMG_DEFAULT_TRIES) - 1) << P.VYB_STATUS_TRIES_SHIFT
        at = P.VYB_IMG_OFF_STATUS
        head = image[:at] + struct.pack("<I", word) + image[at + 4:HDR]
        step = info["staging"][1] // 0x10000 * 0x10000 or info["staging"][1] // sec * sec
        body = b"\xff" * HDR + image[HDR:]                   # the header's place stays blank until the end
        self.flash_write(off, body[:sec])
        for p in range(sec, len(body), step):
            self.flash_write(off + p, body[p:p + step],
                             progress=progress and (lambda n, _, p=p: progress(p + n, len(body))))
        if self.flash_hash(off + HDR, len(image) - HDR) != hashlib.sha256(image[HDR:]).digest():
            refuse("what is in flash is not what was sent", P.VYB_ST_HASH_MISMATCH)
        self.flash_write(off, head, erase=False)
        if self.flash_read(off, HDR) != head:
            refuse("its header did not go in", P.VYB_ST_FLASH_ERR)
        self.flash_write(off + at, struct.pack("<I", word & ~P.VYB_STATUS_DIRTY), erase=False)
        if o["present"] and o["header"]["state"]["latest"]:
            self.flash_write(o["offset"] + at, struct.pack("<I", o["header"]["status"] & ~P.VYB_STATUS_LATEST),
                             erase=False)
        return len(image)

    def flash_read(self, off: int, length: int, progress=None) -> bytes:
        buf = bytearray(length)
        have = []          # covered [start, end) ranges relative to off
        todo = [(off, length)]
        stalls = 0         # rounds in a row that added nothing: a lossy link (CH340 at 1.5 Mbaud) costs a round per
        while todo:        # dropped frame, so only rounds without progress count against the read
            covered = sum(e - s for s, e in _merge(have))
            if stalls > 20:
                raise VybError("flash read: too many retries")
            o, n = todo.pop(0)
            seq = self.send(P.VYB_CMD_FLASH_READ, struct.pack("<II", o, n))
            deadline = time.time() + 5.0
            got_reply = False
            while time.time() < deadline:
                self._pump(0.02)
                for ev in [e for e in self.events if e[0] == P.VYB_EVT_RDATA]:
                    self.events.remove(ev)
                    ro = struct.unpack_from("<I", ev[2])[0]
                    d = ev[2][4:]
                    if off <= ro and ro + len(d) <= off + length:
                        buf[ro - off:ro - off + len(d)] = d
                        have.append((ro - off, ro - off + len(d)))
                        deadline = time.time() + 5.0
                        if progress:
                            progress(sum(e - s for s, e in _merge(have)), length)
                if (P.VYB_CMD_FLASH_READ, seq) in self.replies:
                    r = self.replies.pop((P.VYB_CMD_FLASH_READ, seq))
                    if r[0] != P.VYB_ST_OK:
                        raise VybError("flash read: %s" % st_name(r[0]), r[0])
                    got_reply = True
                    break
            # whatever is still missing in [o, o+n) goes back on the list
            stalls = stalls + 1 if sum(e - s for s, e in _merge(have)) == covered else 0
            missing = _gaps(_merge(have), o - off, o - off + n)
            if not got_reply and not missing:
                continue
            for s, e in missing:
                todo.append((off + s, e - s))
        return bytes(buf)

    def flash_erase(self, off: int, length: int, unlock: bool = False):
        p = struct.pack("<II", off, length) + (struct.pack("<I", P.VYB_PROTO_UNLOCK_KEY) if unlock else b"")
        self.request(P.VYB_CMD_FLASH_ERASE, p, timeout=15.0, retries=0)

    def flash_hash(self, off: int, length: int) -> bytes:
        _, d = self.request(P.VYB_CMD_FLASH_HASH, struct.pack("<II", off, length), timeout=15.0, retries=1)
        return d[:32]

    def part_get(self):
        _, d = self.request(P.VYB_CMD_PART_GET)
        return struct.unpack_from("<I", d)[0], d[4:]

    def part_set(self, table: bytes):
        self.request(P.VYB_CMD_PART_SET, struct.pack("<I", P.VYB_PROTO_UNLOCK_KEY) + table, timeout=10.0, retries=0)

    def binfo_get(self):
        """(state VYB_BINFO_ST_*, the active board info block: b"" unless it is valid)"""
        _, d = self.request(P.VYB_CMD_BINFO_GET)
        return d[0], bytes(d[1:])

    def slot_status(self) -> dict:
        from .image import parse_header
        _, d = self.request(P.VYB_CMD_SLOT_STATUS, timeout=5.0)
        nslot, sel, rule = d[0], d[1], d[2]
        slots = []
        pos = 4
        for i in range(2):
            off, size, present, cand = struct.unpack_from("<IIBB", d, pos)
            pos += 12
            hdr = d[pos:pos + P.VYB_IMG_HDR_SIZE]
            pos += P.VYB_IMG_HDR_SIZE
            slots.append({"offset": off, "size": size, "present": bool(present), "candidate": bool(cand),
                          "header": parse_header(hdr) if present else None})
        return {"nslot": nslot, "selected": None if sel == 0xFF else sel, "rule": rule, "slots": slots}

    def slot_op(self, slot: int, op: int):
        self.request(P.VYB_CMD_SLOT_OP, bytes([slot, op]), timeout=15.0, retries=0)

    def reboot(self, mode: int = P.VYB_REBOOT_NORMAL, slot: int = 0):
        # last: nothing of the frame may arrive after the reset -- on a USB link any byte in the new boot2's window
        # stops its autoboot
        self.request(P.VYB_CMD_REBOOT, bytes([mode, slot]), timeout=1.0, retries=1, last=True)

    def set_baud(self, baud: int):
        self.request(P.VYB_CMD_SET_BAUD, struct.pack("<I", baud), timeout=1.0, retries=0)
        time.sleep(0.02)
        self.t.set_baud(baud)
        self.request(P.VYB_CMD_SYNC, struct.pack("<I", P.VYB_PROTO_SYNC_MAGIC), timeout=0.3, retries=3)
        self.baud = baud

    def sync_any(self, rates, timeout: float = 5.0, **kw) -> int:
        """find boot2 at one of these rates (tried in order, the time shared between them); returns the rate.
        boot2's UART starts at the rate in its board info block, else 115200, so a host that does not know the
        board tries the bridge's maximum and 115200."""
        rates = [r for i, r in enumerate(rates) if r and r not in rates[:i]]
        per = max(0.5, timeout / max(1, len(rates)))
        last = None
        for r in rates:
            self.t.set_baud(r)
            try:
                self.sync(timeout=per, **kw)
                self.baud = r
                return r
            except VybError as e:
                if e.status == P.VYB_ST_BUSY:
                    self.baud = r                           # boot2 answered: the rate is right
                    raise
                last = e
        raise last or VybError("no answer to SYNC", P.VYB_ST_TIMEOUT)

    def raise_baud(self, target: int) -> bool:
        """raise the link to `target` for this session; on failure stay at the old rate (boot2 goes back to it by
        itself 500 ms after a switch nobody followed).  False: the link stayed where it was."""
        old = getattr(self, "baud", None)
        if not target or target == old:
            return True
        try:
            self.set_baud(target)
            return True
        except VybError:
            if old:
                self.t.set_baud(old)
            time.sleep(0.6)
            self.sync(timeout=3.0)
            return False

    def mem_read(self, addr: int, n: int) -> bytes:
        _, d = self.request(P.VYB_CMD_MEM_READ, struct.pack("<II", addr, n))
        return d


def _merge(r):
    out = []
    for s, e in sorted(r):
        if out and s <= out[-1][1]:
            out[-1] = (out[-1][0], max(out[-1][1], e))
        else:
            out.append((s, e))
    return out


def _gaps(merged, lo, hi):
    gaps = []
    cur = lo
    for s, e in merged:
        if e <= cur:
            continue
        if s > cur:
            gaps.append((cur, min(s, hi)))
        cur = max(cur, e)
        if cur >= hi:
            break
    if cur < hi:
        gaps.append((cur, hi))
    return [g for g in gaps if g[1] > g[0]]
