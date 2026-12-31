"""Byte transports: serial ports (pyserial), a spawned process (posix simulator) and a lossy wrapper."""
from __future__ import annotations

import contextlib
import errno
import os
import queue
import random
import subprocess
import sys
import threading
import time

# a full-speed USB bulk packet: the size a link that holds back a write's short last packet is padded in
USB_PACKET = 64
WRITE_TIMEOUT = 10.0          # how long a serial write may wait for the port to take it (pyserial write_timeout)


class WriteBlocked(Exception):
    """a write that waited all of its short timeout (Transport.short_writes): nothing reads the port -- a program on
    the chip holds its USB console, or boot2 has not started reading it yet"""


class Transport:
    def read(self, timeout: float = 0.05) -> bytes:
        raise NotImplementedError

    def write(self, data: bytes) -> None:
        raise NotImplementedError

    def write_last(self, data: bytes) -> None:
        """a write after which the host sends nothing for a while (REBOOT: what came next would fall into the next
        boot2's window)"""
        self.write(data)

    def close(self) -> None:
        pass

    def set_baud(self, baud: int) -> None:
        pass

    def reset(self, how: str) -> None:
        pass

    def alive(self) -> bool:
        return True

    def short_writes(self, seconds: float):
        """a context in which a write that the port does not take within `seconds` raises WriteBlocked (a SYNC
        loop keeps its deadline); a transport whose writes never wait needs nothing"""
        return contextlib.nullcontext()


class ProcTransport(Transport):
    """Run a command; its stdin/stdout are the serial line (the posix boot2 simulator)."""

    def __init__(self, argv, env=None, stderr=None, link1=False):
        """link1: also give the process a second serial line on a pair of pipes (the simulator's VYB_SIM_LINK1);
        self.link1 is its transport"""
        self.link1 = None
        self.baud_file = None      # the simulator's emulated UART reads the host's rate from this file
        fds = ()
        if link1:
            to_dev_r, to_dev_w = os.pipe()
            from_dev_r, from_dev_w = os.pipe()
            env = dict(env if env is not None else os.environ)
            env["VYB_SIM_LINK1"] = "%d,%d" % (to_dev_r, from_dev_w)
            fds = (to_dev_r, from_dev_w)
        self.p = subprocess.Popen(argv, stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=stderr,
                                  env=env, bufsize=0, pass_fds=fds)
        if link1:
            os.close(to_dev_r)
            os.close(from_dev_w)
            self.link1 = FdTransport(from_dev_r, to_dev_w, self.p)
        self.q: "queue.Queue[bytes]" = queue.Queue()
        self.eof = False
        self.t = threading.Thread(target=self._pump, daemon=True)
        self.t.start()

    def _pump(self):
        fd = self.p.stdout.fileno()
        while True:
            try:
                d = os.read(fd, 65536)
            except OSError:
                d = b""
            if not d:
                self.q.put(b"")
                return
            self.q.put(d)

    def read(self, timeout: float = 0.05) -> bytes:
        out = bytearray()
        if self.eof:
            time.sleep(timeout)        # the process is gone: never spin
            return b""
        try:
            d = self.q.get(timeout=timeout)
            if d == b"":
                self.eof = True
                return bytes(out)
            out += d
            while True:
                d = self.q.get_nowait()
                if d == b"":
                    self.eof = True
                    break
                out += d
        except queue.Empty:
            pass
        return bytes(out)

    def write(self, data: bytes) -> None:
        try:
            self.p.stdin.write(data)
            self.p.stdin.flush()
        except (BrokenPipeError, ValueError):
            pass

    def alive(self) -> bool:
        return self.p.poll() is None

    def set_baud(self, baud: int) -> None:
        if self.baud_file:
            with open(self.baud_file, "w") as f:
                f.write("%d" % baud)

    def wait(self, timeout=None) -> int:
        try:
            return self.p.wait(timeout=timeout)
        except subprocess.TimeoutExpired:
            return None

    def close(self) -> None:
        try:
            self.p.stdin.close()
        except Exception:
            pass
        if self.p.poll() is None:
            self.p.terminate()
            try:
                self.p.wait(timeout=2)
            except subprocess.TimeoutExpired:
                self.p.kill()
                self.p.wait()
        try:
            self.p.stdout.close()
        except Exception:
            pass


class FdTransport(Transport):
    """A serial line on a pair of pipe fds to a running process (the simulator's second link)."""

    def __init__(self, rfd, wfd, proc):
        self.rfd, self.wfd, self.p = rfd, wfd, proc
        self.q: "queue.Queue[bytes]" = queue.Queue()
        self.eof = False
        self.t = threading.Thread(target=self._pump, daemon=True)
        self.t.start()

    def _pump(self):
        while True:
            try:
                d = os.read(self.rfd, 65536)
            except OSError:
                d = b""
            if not d:
                self.q.put(b"")
                return
            self.q.put(d)

    def read(self, timeout: float = 0.05) -> bytes:
        out = bytearray()
        if self.eof:
            time.sleep(timeout)
            return b""
        try:
            d = self.q.get(timeout=timeout)
            while True:
                if d == b"":
                    self.eof = True
                    break
                out += d
                d = self.q.get_nowait()
        except queue.Empty:
            pass
        return bytes(out)

    def write(self, data: bytes) -> None:
        try:
            while data:
                data = data[os.write(self.wfd, data):]
        except OSError:
            pass

    def alive(self) -> bool:
        return self.p.poll() is None and not self.eof

    def close(self) -> None:
        for fd in (self.wfd,):
            try:
                os.close(fd)
            except OSError:
                pass
        self.wfd = -1


class LossyTransport(Transport):
    """Drops / corrupts bytes in both directions (seeded) to exercise the protocol's recovery."""

    def __init__(self, inner: Transport, drop: float = 0.0, corrupt: float = 0.0, seed: int = 1):
        self.inner = inner
        self.drop = drop
        self.corrupt = corrupt
        self.rng = random.Random(seed)

    def _mangle(self, data: bytes) -> bytes:
        if not self.drop and not self.corrupt:
            return data
        out = bytearray()
        for b in data:
            r = self.rng.random()
            if r < self.drop:
                continue
            if r < self.drop + self.corrupt:
                b ^= 1 << self.rng.randrange(8)
            out.append(b)
        return bytes(out)

    def read(self, timeout: float = 0.05) -> bytes:
        return self._mangle(self.inner.read(timeout))

    def write(self, data: bytes) -> None:
        self.inner.write(self._mangle(data))

    def short_writes(self, seconds: float):
        return self.inner.short_writes(seconds)

    def close(self) -> None:
        self.inner.close()

    def alive(self) -> bool:
        return self.inner.alive()


# USB CDC consoles of the chips' own USB stacks (RP2350 TinyUSB, BL618 CherryUSB, an ESP chip's USB OTG CDC-ACM: its
# ROM's download mode or vy_boot2's console "usb_otg") send nothing while DTR is low; the UART bridges and the ESP
# USB-Serial-JTAG (Espressif PID 0x1001) turn DTR into a boot strap, so there it must stay low
DTR_VIDS = (0x2E8A, 0x349B)

# the fastest rate a USB-UART bridge holds without losing bytes, by USB id: what a session raises boot2's UART to
# (boot2 itself starts at a rate every bridge manages).  The CH340 family shares one id; the C variant on the boards
# here drops bytes at 2 Mbaud.
BRIDGE_MAX_BAUD = {
    (0x1A86, 0x55D3): 3000000,     # CH343
    (0x1A86, 0x7523): 1500000,     # CH340C
    (0x1A86, 0x55D2): 2000000,     # CH342F
    (0x10C4, 0xEA60): 3000000,     # CP2102N
}
UNKNOWN_BRIDGE_BAUD = 921600       # one try on a bridge that is not in the table


def bridge_max_baud(port: str) -> int:
    """the rate to raise a session to on this port: the bridge's maximum, UNKNOWN_BRIDGE_BAUD for a serial port that
    is not in the table, 0 for a USB console that has no baud rate (or a port that is no serial device)"""
    vid, pid = usb_ids(port)
    if not vid:
        return 0
    if (vid, pid) in BRIDGE_MAX_BAUD:
        return BRIDGE_MAX_BAUD[(vid, pid)]
    if wants_dtr(port) or (vid == ESPRESSIF_VID and pid == ESP_USJ_PID):
        return 0
    return UNKNOWN_BRIDGE_BAUD
ESPRESSIF_VID, ESP_USJ_PID = 0x303A, 0x1001


def usb_ids(port: str):
    """(vid, pid) of the USB device behind `port`, or (0, 0)"""
    try:
        from serial.tools import list_ports
    except ImportError:
        return 0, 0
    base = os.path.basename(port).split(".", 1)[-1]
    for p in list_ports.comports():
        if os.path.basename(p.device).split(".", 1)[-1] == base:
            return p.vid or 0, p.pid or 0
    return 0, 0


def is_esp_otg(port: str) -> bool:
    """an ESP chip's own USB OTG CDC-ACM (the ROM's download mode, or vy_boot2 on a board whose console is usb_otg):
    Espressif's VID with the chip id as PID -- not the USB-Serial-JTAG (PID 0x1001)"""
    try:
        port = guard_port(port)
    except OSError:
        pass
    vid, pid = usb_ids(port)
    return vid == ESPRESSIF_VID and pid not in (0, ESP_USJ_PID)


def wants_dtr(port: str) -> bool:
    vid, pid = usb_ids(port)
    return vid in DTR_VIDS or (vid == ESPRESSIF_VID and pid not in (0, ESP_USJ_PID))


def own_usb_console(port: str) -> bool:
    """a USB console that is the chip itself: its own USB stack (RP2350, BL618, an ESP chip's OTG port -- the program
    on the chip builds the device and the next program replaces it) or the ESP USB-Serial-JTAG (hardware in the chip,
    reset with it).  Such a device can change or restart under a host that does not notice.  A USB-UART bridge is
    another chip: it never does, and resetting it could pulse the board's reset line."""
    vid, pid = usb_ids(port)
    return wants_dtr(port) or (vid == ESPRESSIF_VID and pid == ESP_USJ_PID)


def _usb_location(port: str):
    """(serial port info, pyserial location "bus-p.p") of `port`, or (None, None)"""
    from serial.tools import list_ports
    base = _port_name(port)
    for p in list_ports.comports():
        if _port_name(p.device) == base:
            return p, p.location
    return None, None


def usb_reenumerate(port: str) -> bool:
    """make the host enumerate the device behind `port` again (libusb's reset is a full re-enumeration on macOS,
    USBDeviceReEnumerate).  Two cases seen, both a device that stays listed and answers nothing: a program on the
    chip swapped its USB device and the host missed it (an RP2350 behind a hub that did not report the short
    disconnect), and an ESP32-S3's USB-Serial-JTAG after a chip reset in the middle of a large transfer (no bytes
    either way from then on, across further resets, until enumerated again).  Found by its place on the bus -- a
    stale device does not answer the requests that would read its serial number.  True when the reset was sent."""
    try:
        import usb.core
    except ImportError:
        return False
    info, loc = _usb_location(port)
    if not info or not loc or "-" not in loc:
        return False
    bus, path = loc.split("-", 1)
    want = (int(bus), tuple(int(x) for x in path.split(".") if x))
    for d in usb.core.find(find_all=True, idVendor=info.vid, idProduct=info.pid):
        if (d.bus, tuple(d.port_numbers or ())) != want:
            continue
        try:
            d.reset()
        except usb.core.USBError:
            pass                       # the device came back as another one: libusb reports it gone, as intended
        return True
    return False


def usb_device_at(port_location: str):
    """the serial port now at a bus location: (device path, product) or (None, None)"""
    from serial.tools import list_ports
    for p in list_ports.comports():
        if p.location == port_location:
            return p.device, p.product
    return None, None


class PortDenied(Exception):
    """a port VYB_PORT_DENY forbids: not an OSError, so no open loop retries it"""


def _port_name(path: str) -> str:
    return os.path.basename(path).split(".", 1)[-1]


def guard_port(port: str) -> str:
    """The device path to open for `port`, checked against USB serial numbers.  Boards whose default macOS names collide
    swap names across a re-enumeration (two ESP32-S3 USB-Serial-JTAG devices both want usbmodem1101: the first to
    enumerate gets it, the other a fallback), so a fixed path can reach the wrong board after any reset.
      VYB_PORT_SERIAL=<serial>   open only the device with this USB serial number, looked up at every open (the given
                                 path's cu. / tty. flavour is kept); absent -> OSError, so a waiting open keeps waiting
      VYB_PORT_DENY=<s1,s2,...>  never open a device with one of these serial numbers (PortDenied)
    Without either variable the path is used as given."""
    want = os.environ.get("VYB_PORT_SERIAL", "").strip()
    deny = [x.strip() for x in os.environ.get("VYB_PORT_DENY", "").split(",") if x.strip()]
    if (not want and not deny) or not port.startswith("/dev/"):
        return port
    from serial.tools import list_ports
    ports = list(list_ports.comports())
    if want:
        if want in deny:
            raise PortDenied("VYB_PORT_SERIAL %s is in VYB_PORT_DENY" % want)
        flavour = "cu." if "/cu." in port else "tty."
        for p in ports:
            if (p.serial_number or "") == want:
                path = "/dev/" + flavour + _port_name(p.device)
                if path != port:
                    sys.stderr.write("vyb: USB serial %s is %s now (asked for %s)\n" % (want, path, port))
                return path
        raise OSError(errno.ENOENT, "no port with USB serial %s (VYB_PORT_SERIAL)" % want)
    for p in ports:
        if _port_name(p.device) == _port_name(port) and (p.serial_number or "") in deny:
            raise PortDenied("%s is USB serial %s, which VYB_PORT_DENY forbids" % (port, p.serial_number))
    return port


def guard_check_open(path: str) -> None:
    """after an open: the path must still be the device the rules allow (the names can change between the lookup and
    the open); raises PortDenied otherwise"""
    want = os.environ.get("VYB_PORT_SERIAL", "").strip()
    if not want and not os.environ.get("VYB_PORT_DENY", "").strip():
        return
    try:
        again = guard_port(path)
    except OSError:
        raise PortDenied("%s: its USB serial changed during the open" % path)
    if again != path:
        raise PortDenied("%s: its USB serial changed during the open" % path)


class SerialTransport(Transport):
    def __init__(self, port: str, baud: int = 115200, reopen_timeout: float = 0.0, dtr: str = "auto"):
        import serial  # pyserial
        self.serial_mod = serial
        self.port = port
        self.baud = baud
        self.s = None
        self.keep_dtr = dtr == "on" or (dtr == "auto" and wants_dtr(port))
        # zero bytes after every write, for a bridge that holds the tail of a write until more data follows (the
        # BK7258 board's CH342F: a lone 14-byte frame never reached the chip, one with 8 bytes after it did), or a
        # link that holds back a write's short last USB packet (USB_PACKET or more: the ESP32-C5's USB-Serial-JTAG,
        # whose INFO went unanswered without, 64 zero bytes after it, 2026-11-23).  The loader skips them while it
        # hunts for the next frame's start (client.TAIL_PAD per chip).
        self.tail_pad = 0
        self._short = 0.0             # short_writes: the write timeout now, 0 = WRITE_TIMEOUT
        self._open(reopen_timeout)

    def _open(self, wait: float):
        t0 = time.time()
        deadline = t0 + wait
        while True:
            try:
                # macOS asserts DTR+RTS on open and pyserial then clears DTR before RTS: for a moment
                # RTS alone is asserted, which the ESP auto-reset circuit turns into an EN pulse.
                # Open with both asserted (no transition), then drop RTS first, DTR second.
                self.s = self.serial_mod.Serial(None, self.baud, timeout=0, write_timeout=self._short or WRITE_TIMEOUT)
                self.s.dtr = True
                self.s.rts = True
                self.s.port = guard_port(self.port)
                self.s.open()
                try:
                    guard_check_open(self.s.port)
                except PortDenied:
                    self.s.close()
                    raise
                self.s.rts = False
                self.s.dtr = self.keep_dtr
                return
            except (OSError, self.serial_mod.SerialException) as e:
                if e.errno == errno.EBUSY:             # vy_os's `vy` has it, for a moment after its last command (or, with a
                    deadline = max(deadline, t0 + 2.5)     # log being followed, until `vy release`)
                if time.time() >= deadline:
                    raise
                time.sleep(0.1)

    def read(self, timeout: float = 0.05) -> bytes:
        deadline = time.time() + timeout
        while True:
            try:
                n = self.s.in_waiting
                if n:
                    return self.s.read(n)
            except (OSError, self.serial_mod.SerialException):
                self._reopen()
                return b""
            if time.time() >= deadline:
                return b""
            time.sleep(0.001)

    def _reopen(self):
        try:
            self.s.close()
        except Exception:
            pass
        self._open(5.0)

    def write(self, data: bytes) -> None:
        if self.tail_pad:
            data = bytes(data) + bytes(self.tail_pad)
        self._write(data)

    def write_last(self, data: bytes) -> None:
        """a write after which nothing follows for a while (REBOOT).  On a link that holds back a write's short last
        USB packet (tail_pad of USB_PACKET or more) the zero bytes after the frame would themselves be held, and arrive
        later -- after a REBOOT in the next boot2's window, where any byte on a USB link stops the autoboot.  So the
        frame is padded to whole packets instead, nothing after it: on the ESP32-C5 a 14-byte INFO sent as one 64-byte
        packet was answered, and REBOOT sent that way left the new boot2 to autoboot its slot (2026-11-23).  A bridge's
        tail (tail_pad below USB_PACKET) is padded as every other write."""
        if self.tail_pad < USB_PACKET:
            self.write(data)
            return
        data = bytes(data)
        self._write(data + bytes(-len(data) % USB_PACKET))

    def _write(self, data: bytes) -> None:
        try:
            self.s.write(data)
        except self.serial_mod.SerialTimeoutException:
            if self._short:
                raise WriteBlocked("%s took nothing for %.2f s" % (self.port, self._short))
            self._reopen()
            self.s.write(data)
        except (OSError, self.serial_mod.SerialException):
            self._reopen()
            self.s.write(data)

    @contextlib.contextmanager
    def short_writes(self, seconds: float):
        """writes that give up after `seconds` and raise WriteBlocked, instead of waiting WRITE_TIMEOUT and reopening
        the port.  A chip's own USB console held by a program that reads nothing (vy_os on an ESP32-S3's
        USB-Serial-JTAG) takes a few SYNC frames, then none: each further write waited 10 s, so a 3 s SYNC took 10.7 s
        and, with the re-enumeration's second round, 22.3 s (2026-12-01)."""
        old = self._short
        self._short = seconds
        if self.s is not None:
            self.s.write_timeout = seconds
        try:
            yield
        finally:
            self._short = old
            if self.s is not None:
                self.s.write_timeout = old or WRITE_TIMEOUT

    def set_baud(self, baud: int) -> None:
        self.baud = baud
        self.s.baudrate = baud

    def reset(self, how: str) -> None:
        """rts: pulse EN through RTS (UART bridges); touch1200: CDC 1200-baud touch (port re-enumerates)"""
        if how == "rts":
            self.s.dtr = False
            self.s.rts = True
            time.sleep(0.12)
            self.s.rts = False
        elif how == "touch1200":
            self.s.baudrate = 1200
            time.sleep(0.05)
            try:
                self.s.close()
            except Exception:
                pass
            time.sleep(0.8)
            self._open(10.0)

    def close(self) -> None:
        try:
            self.s.close()
        except Exception:
            pass

    def reenumerate(self, timeout: float = 6.0) -> str:
        """a chip's own USB console that answers nothing: have the host enumerate the device again (usb_reenumerate)
        and reopen.  Returns "" when the port is back; otherwise what is at its place on the bus now ("<path>
        (<product>)", e.g. the program that replaced boot2's device), or "gone" -- the caller says so."""
        if not own_usb_console(self.port):
            return "not a chip's own USB console"
        if os.environ.get("VYB_NO_REENUM"):
            return "not wanted (VYB_NO_REENUM)"
        _, loc = _usb_location(self.port)
        self.close()
        if not usb_reenumerate(self.port):
            self._open(5.0)
            return "no USB reset possible"
        time.sleep(0.5)                                # the old node goes away within the reset call; let it settle
        try:
            self._open(timeout)
            return ""
        except (OSError, self.serial_mod.SerialException):
            path, product = usb_device_at(loc) if loc else (None, None)
            return "%s (%s)" % (path, product) if path else "gone"


class TtyTransport(Transport):
    """A terminal device that is no serial port, without modem lines or a rate (a pty: an image that runs on this
    computer)."""

    def __init__(self, path: str):
        import tty
        self.fd = os.open(path, os.O_RDWR | os.O_NOCTTY | os.O_NONBLOCK)
        tty.setraw(self.fd)
        self.gone = False
        self.came = b""

    def read(self, timeout: float = 0.05) -> bytes:
        import select
        if self.came:
            d, self.came = self.came, b""
            return d
        try:
            return os.read(self.fd, 65536) if select.select([self.fd], [], [], timeout)[0] else b""
        except BlockingIOError:
            return b""
        except OSError:
            self.gone = True
            return b""

    def write(self, data: bytes) -> None:
        """what comes meanwhile is taken in: the image may wait for that before it reads on"""
        import select
        while data:
            r, w, _ = select.select([self.fd], [self.fd], [])
            if r:
                d = os.read(self.fd, 65536)
                if not d:
                    raise OSError(errno.EIO, "the other end is gone")
                self.came += d
            if w:
                try:
                    data = data[os.write(self.fd, data):]
                except BlockingIOError:
                    pass

    def alive(self) -> bool:
        return not self.gone

    def close(self) -> None:
        if self.fd >= 0:
            os.close(self.fd)
        self.fd = -1


def open_transport(port: str, baud: int = 115200, dtr: str = "auto", wait: float = 0.0) -> Transport:
    """wait: keep trying that long while the port is absent (a USB device still enumerating)"""
    if port.startswith("exec:"):
        import shlex
        return ProcTransport(shlex.split(port[5:]))
    if port.startswith("tty:"):
        return TtyTransport(port[4:])
    return SerialTransport(port, baud, reopen_timeout=wait, dtr=dtr)
