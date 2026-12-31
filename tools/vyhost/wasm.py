"""What a VayuOS device takes: a .wasm read whole and checked against the loader's rules, and what it says about itself.

The rules are the device's (WebAssembly 1.0 with sign extension, saturating conversions and bulk memory; one import, the
system call; these limits), each function's operand stack proved as the device proves it, so that a file which passes here is
not refused there. tools/sdk_check_test.py holds the two against each other."""
from __future__ import annotations

import struct

PAGE = 65536
MODULE_MAX = 4 * 1024 * 1024
PAGES_MAX = 128
TYPES_MAX, FUNCS_MAX, TABLE_MAX, GLOBALS_MAX, LOCALS_MAX, PARAMS_MAX = 64, 2048, 256, 64, 512, 16
SYSCALL_BUF = 64                               # sys/syscall/os_syscall.h VY_SYSCALL_BUF_SIZE

MANIFEST = "<IHBBI32s48s8sI"                   # vm/common/vy_app_manifest.h vy_app_manifest_rec_t, version 3
MANIFEST_MAGIC = 0x4D415956
MANIFEST_MIN = 100                             # versions 1 and 2: up to the app's version

NUM = {0x7F: "i32", 0x7E: "i64", 0x7D: "f32", 0x7C: "f64"}
SECTIONS = ("custom", "type", "import", "function", "table", "memory", "global", "export", "start", "element", "code",
            "data", "data count")
ORDER = {1: 1, 2: 2, 3: 3, 4: 4, 5: 5, 6: 6, 7: 7, 8: 8, 9: 9, 12: 10, 10: 11, 11: 12}


class Bad(ValueError):
    """why a device would not take it"""


class Reader:
    def __init__(self, b: bytes, at: int = 0, end: int = -1):
        self.b, self.at, self.end = b, at, len(b) if end < 0 else end

    def u8(self) -> int:
        if self.at >= self.end:
            raise Bad("it ends in the middle of something")
        self.at += 1
        return self.b[self.at - 1]

    def raw(self, n: int) -> bytes:
        if n < 0 or self.at + n > self.end:
            raise Bad("it ends in the middle of something")
        self.at += n
        return self.b[self.at - n:self.at]

    def u32(self) -> int:
        v = s = 0
        for _ in range(5):
            c = self.u8()
            v |= (c & 0x7F) << s
            s += 7
            if not c & 0x80:
                if v >> 32:
                    raise Bad("a number is too big")
                return v
        raise Bad("a number is too long")

    def sint(self, bits: int) -> int:
        v = s = 0
        for _ in range((bits + 6) // 7):
            c = self.u8()
            v |= (c & 0x7F) << s
            s += 7
            if not c & 0x80:
                v = v - (1 << s) if c & 0x40 else v
                if not -(1 << bits - 1) <= v < 1 << bits - 1:
                    raise Bad("a number is too big")
                return v
        raise Bad("a number is too long")

    def name(self) -> str:
        return self.raw(self.u32()).decode("utf-8", "replace")

    def done(self, what: str):
        if self.at != self.end:
            raise Bad("bytes left over after the %s section" % what)


class Module:
    """A .wasm taken apart. `trouble`: what a device would refuse it for (all that was found); `notes`: worth knowing."""

    def __init__(self, b: bytes):
        self.bytes = b
        self.trouble, self.notes = [], []
        self.lacks = []                        # it would be loaded, but is no app
        self.types, self.funcs, self.globals, self.exports, self.segments, self.bodies = [], [], [], [], [], []
        self.imports = 0
        self.syscall = self.table = self.pages = self.pages_max = self.data_count = self.start = None
        self.elements, self.sections = [], {}
        try:
            self._read()
        except Bad as e:
            self.trouble.append(str(e))
        else:
            self._whole()

    # ── reading ──
    def _bad(self, s: str):
        self.trouble.append(s)

    def _read(self):
        b = self.bytes
        if len(b) < 8 or b[:4] != b"\0asm":
            raise Bad("not a .wasm file")
        if b[4:8] != b"\1\0\0\0":
            raise Bad("a WebAssembly version devices do not run")
        if len(b) > MODULE_MAX:
            raise Bad("%d bytes: a device takes at most %d" % (len(b), MODULE_MAX))
        r, last = Reader(b, 8), 0
        while r.at < r.end:
            sid = r.u8()
            size = r.u32()
            if r.at + size > r.end:
                raise Bad("a section runs past the end of the file")
            s = Reader(b, r.at, r.at + size)
            r.at += size
            if sid == 0:
                try:
                    n = s.name()
                except Bad:                    # (nobody's: a device passes over it)
                    continue
                self.sections[n] = self.sections.get(n, b"") + b[s.at:s.end]
                continue
            if sid not in ORDER:
                raise Bad("a section devices do not know (%d): a WebAssembly feature they do not run" % sid)
            if ORDER[sid] <= last:
                raise Bad("the %s section is there twice or out of place" % SECTIONS[sid])
            last = ORDER[sid]
            getattr(self, "_s%d" % sid)(s)
            if s.at != s.end:
                s.done(SECTIONS[sid])

    def _val(self, r) -> int:
        v = r.u8()
        if v not in NUM:
            raise Bad("a value type devices do not run (0x%02x)" % v)
        return v

    def _limits(self, r, what: str):
        flags = r.u8()
        if flags > 1:
            raise Bad("a %s of a kind devices do not run (shared or 64-bit)" % what)
        lo = r.u32()
        hi = r.u32() if flags else None
        if hi is not None and hi < lo:
            raise Bad("the %s's most is less than its least" % what)
        return lo, hi

    def _s1(self, r):
        n = r.u32()
        if n > TYPES_MAX:
            raise Bad("%d function types: a device takes %d" % (n, TYPES_MAX))
        for _ in range(n):
            if r.u8() != 0x60:
                raise Bad("a type that is not a function's")
            p = [self._val(r) for _ in range(self._few(r.u32(), PARAMS_MAX, "a function has %d parameters: a device takes %d"))]
            q = [self._val(r) for _ in range(self._few(r.u32(), 1, "a function gives %d results: a device takes %d"))]
            self.types.append((p, q))

    @staticmethod
    def _few(n: int, most: int, say: str) -> int:
        if n > most:
            raise Bad(say % (n, most))
        return n

    def _type(self, i: int):
        if i >= len(self.types):
            raise Bad("a function of no known type")
        return i

    def _s2(self, r):
        for _ in range(r.u32()):
            mod, field, kind = r.name(), r.name(), r.u8()
            if kind == 0:
                t = self._type(r.u32())
                if (mod, field) != ("vy", "syscall"):
                    self._bad("it calls %s.%s, which no device has%s" % (mod, field, self._hint(mod, field)))
                elif self.syscall is not None:
                    self._bad("it imports the system call twice")
                elif self.types[t] != ([], []):
                    self._bad("its system call takes or gives something: vy_guest.h declares it")
                else:
                    self.syscall = self.imports
                self.funcs.append(t)
                self.imports += 1
            elif kind == 2:
                if self.pages is not None:
                    raise Bad("a second memory")
                self.pages, self.pages_max = self._limits(r, "memory")
            elif kind in (1, 3):
                raise Bad("it imports the %s %s.%s, which no device has" % ("table" if kind == 1 else "global", mod, field))
            else:
                raise Bad("an import devices do not know")

    @staticmethod
    def _hint(mod: str, field: str) -> str:
        if mod == "env":
            return " (a function that is declared and nowhere defined: is its file in \"sources\"?)"
        if mod.startswith("wasi"):
            return " (the C library's files and streams are not there: see docs/reference.md for the system's own)"
        return ""

    def _s3(self, r):
        for _ in range(r.u32()):
            self.funcs.append(self._type(r.u32()))
        self._few(len(self.funcs), FUNCS_MAX, "%d functions: a device takes %d")

    def _s4(self, r):
        if self._few(r.u32(), 1, "%d tables: a device takes %d"):
            if r.u8() != 0x70:
                raise Bad("a table of something other than functions")
            lo, hi = self._limits(r, "table")
            self.table = lo
            self._few(max(lo, hi or 0), TABLE_MAX, "a table of %d functions called by pointer: a device takes %d")

    def _s5(self, r):
        if self._few(r.u32(), 1, "%d memories: a device takes %d"):
            if self.pages is not None:
                raise Bad("a second memory")
            self.pages, self.pages_max = self._limits(r, "memory")

    def _const(self, r, want: int) -> int:
        op = r.u8()
        kind = {0x41: 0x7F, 0x42: 0x7E, 0x43: 0x7D, 0x44: 0x7C}.get(op)
        if kind is None:
            if op != 0x23:
                raise Bad("a starting value that is not a constant")
            i = r.u32()                        # another global's, one from outside: there are none
            raise Bad("a starting value taken from global %d" % i)
        v = r.sint(32) if op == 0x41 else r.sint(64) if op == 0x42 else struct.unpack("<f", r.raw(4))[0] if op == 0x43 else struct.unpack("<d", r.raw(8))[0]
        if r.u8() != 0x0B:
            raise Bad("a starting value that is not one constant")
        if kind != want:
            raise Bad("a starting value of the wrong type")
        return v & 0xFFFFFFFF if op == 0x41 else v

    def _s6(self, r):
        for _ in range(self._few(r.u32(), GLOBALS_MAX, "%d globals: a device takes %d")):
            t, mut = self._val(r), r.u8()
            if mut > 1:
                raise Bad("a global that is neither fixed nor changeable")
            self.globals.append((t, mut, self._const(r, t)))

    def _s7(self, r):
        for _ in range(r.u32()):
            self.exports.append((r.name(), r.u8(), r.u32()))

    def _s8(self, r):
        self.start = r.u32()
        self._bad("it has a start function: `vy build` takes it out (tools: wasm_strip_unused.py)")

    def _s9(self, r):
        for _ in range(r.u32()):
            flags = r.u32()
            if flags & 5:
                raise Bad("a list of functions of a kind devices do not run")
            if flags & 2 and r.u32() != 0:
                raise Bad("a second table")
            if self.table is None:
                raise Bad("a list of functions and no table")
            at = self._const(r, 0x7F)
            if flags & 2 and r.u8() != 0:
                raise Bad("a list of something other than functions")
            fs = [r.u32() for _ in range(r.u32())]
            if any(f >= len(self.funcs) for f in fs):
                raise Bad("a list names a function that is not there")
            if at + len(fs) > self.table:
                raise Bad("a list of functions longer than its table")
            self.elements.append((at, fs))

    def _s10(self, r):
        n = r.u32()
        if n != len(self.funcs) - self.imports:
            raise Bad("%d functions declared, %d there" % (len(self.funcs) - self.imports, n))
        for i in range(n):
            size = r.u32()
            body = Reader(r.b, r.at, r.at + size)
            r.raw(size)
            own = list(self.types[self.funcs[self.imports + i]][0])
            for _ in range(body.u32()):
                more = body.u32()
                self._few(len(own) + more, LOCALS_MAX, "a function has %d values of its own: a device takes %d")
                own += [self._val(body)] * more
            self.bodies.append((body.at, body.end))
            self._code(body, i, own)

    def _s11(self, r):
        n = r.u32()
        if self.data_count is not None and n != self.data_count:
            raise Bad("%d pieces of data, %d announced" % (n, self.data_count))
        for _ in range(n):
            mode = r.u32()
            if mode > 2:
                raise Bad("a piece of data of a kind devices do not run")
            if mode == 2 and r.u32() != 0:
                raise Bad("data for a second memory")
            at = None if mode == 1 else self._const(r, 0x7F)
            if at is not None and self.pages is None:
                raise Bad("data and no memory")
            size = r.u32()
            self.segments.append((at, r.at, size))
            r.raw(size)

    def _s12(self, r):
        self.data_count = r.u32()

    # ── the code: which instructions, each whole, and what each takes from and leaves on the operand stack ──
    def _code(self, r, i: int, own: list):
        try:
            self._prove(r, own, self.types[self.funcs[self.imports + i]][1])
        except Bad as e:
            raise Bad("%s: %s" % (self._func(self.imports + i), e))
        if r.at != r.end:
            raise Bad("%s: more after its end" % self._func(self.imports + i))

    def _prove(self, r, own: list, gives: list):
        """the usual proof (WebAssembly 1.0, appendix): `st` the operand stack's types, None: any, after a jump. A block:
        [its opcode, what it leaves, the stack below it, whether the rest of it is never reached]"""
        st, blocks = [], [[0x02, gives, 0, False]]

        def pop(want=None):
            b = blocks[-1]
            if len(st) == b[2]:
                if b[3]:
                    return want
                raise Bad("it takes a value that is not there")
            have = st.pop()
            if want is not None and have is not None and have != want:
                raise Bad("it takes %s where %s is" % (NUM[want], NUM[have]))
            return have if want is None else want

        def left():
            b = blocks[-1]
            for t in reversed(b[1]):
                pop(t)
            if len(st) != b[2]:
                raise Bad("a block leaves more than it says")

        def label(n):
            if n >= len(blocks):
                raise Bad("a jump to nowhere")
            b = blocks[-1 - n]
            return [] if b[0] == 0x03 else b[1]    # (a loop's label is its start)

        def away():
            del st[blocks[-1][2]:]
            blocks[-1][3] = True

        while blocks:
            op = r.u8()
            sig = SIG.get(op)
            if sig:
                for t in sig[0]:
                    pop(t)
                st.append(sig[1])
            elif 0x20 <= op <= 0x22:
                n = r.u32()
                if n >= len(own):
                    raise Bad("a value of its own that is not there")
                if op == 0x20:
                    st.append(own[n])
                else:
                    pop(own[n])
                    if op == 0x22:
                        st.append(own[n])
            elif op in MEM:
                r.u32()
                r.u32()
                self._memory()
                t, store = MEM[op]
                if store:
                    pop(t)
                    pop(0x7F)
                else:
                    pop(0x7F)
                    st.append(t)
            elif op == 0x41:
                r.sint(32)
                st.append(0x7F)
            elif op == 0x42:
                r.sint(64)
                st.append(0x7E)
            elif op == 0x43:
                r.raw(4)
                st.append(0x7D)
            elif op == 0x44:
                r.raw(8)
                st.append(0x7C)
            elif op in (0x02, 0x03, 0x04):
                t = r.u8()
                if t != 0x40 and t not in NUM:
                    raise Bad("a block that takes or gives several values")
                if op == 0x04:
                    pop(0x7F)
                blocks.append([op, [] if t == 0x40 else [t], len(st), False])
            elif op == 0x05:
                b = blocks[-1]
                if b[0] != 0x04:
                    raise Bad("an else without its if")
                left()
                b[0], b[3] = 0x05, False
            elif op == 0x0B:
                b = blocks[-1]
                if b[0] == 0x04 and b[1]:
                    raise Bad("an if that gives a value, and no else")
                left()
                blocks.pop()
                st += b[1]
            elif op == 0x0C:
                for t in label(r.u32()):
                    pop(t)
                away()
            elif op == 0x0D:
                ts = label(r.u32())
                pop(0x7F)
                for t in ts:
                    pop(t)
                st += ts
            elif op == 0x0E:
                n = r.u32()
                pop(0x7F)
                ts = [label(r.u32()) for _ in range(n + 1)]
                if any(t != ts[0] for t in ts):
                    raise Bad("a jump table whose places take different values")
                for t in ts[0]:
                    pop(t)
                away()
            elif op == 0x0F:
                for t in gives:
                    pop(t)
                away()
            elif op in (0x10, 0x11):
                n = r.u32()
                if op == 0x10:
                    if n >= len(self.funcs):
                        raise Bad("a call of a function that is not there")
                    n = self.funcs[n]
                else:
                    self._type(n)
                    if r.u32() != 0 or self.table is None:
                        raise Bad("a call through a table that is not there")
                    pop(0x7F)
                for t in reversed(self.types[n][0]):
                    pop(t)
                st += self.types[n][1]
            elif op == 0x00:
                away()
            elif op == 0x01:
                pass
            elif op == 0x1A:
                pop()
            elif op == 0x1B:
                pop(0x7F)
                a = pop()
                b = pop()
                if a is not None and b is not None and a != b:
                    raise Bad("a choice between values of two types")
                st.append(b if a is None else a)
            elif op == 0x1C:
                if r.u32() != 1:
                    raise Bad("a choice between several values")
                t = self._val(r)
                pop(0x7F)
                pop(t)
                pop(t)
                st.append(t)
            elif op in (0x23, 0x24):
                g = r.u32()
                if g >= len(self.globals) or (op == 0x24 and not self.globals[g][1]):
                    raise Bad("a global that is not there, or is fixed")
                if op == 0x23:
                    st.append(self.globals[g][0])
                else:
                    pop(self.globals[g][0])
            elif op in (0x3F, 0x40):
                if r.u8():
                    raise Bad("a second memory")
                self._memory()
                if op == 0x40:
                    pop(0x7F)
                st.append(0x7F)
            elif op == 0xFC:
                self._fc(r, st, pop)
            else:
                raise Bad("an instruction devices do not run (0x%02x%s)" % (op, FEATURE.get(op, "")))

    def _memory(self):
        if self.pages is None:
            raise Bad("a load or a store and no memory")

    def _fc(self, r, st, pop):
        op = r.u32()
        if op <= 7:                                # a float to a whole number, the nearest it holds
            pop(0x7D if op & 2 == 0 else 0x7C)
            st.append(0x7F if op < 4 else 0x7E)
            return
        if op > 11:
            raise Bad("an instruction devices do not run (0xfc %d)" % op)
        if op in (8, 9) and (self.data_count is None or r.u32() >= self.data_count):
            raise Bad("a piece of data that is not there")
        for _ in range({8: 1, 9: 0, 10: 2, 11: 1}[op]):
            if r.u8():
                raise Bad("a second memory")
        if op != 9:
            self._memory()
            for _ in range(3):
                pop(0x7F)

    def _func(self, i: int) -> str:
        for name, kind, idx in self.exports:
            if kind == 0 and idx == i:
                return name
        return "function %d" % i

    # ── what only the whole shows ──
    def _whole(self):
        if self.funcs[self.imports:] and not self.bodies:
            self._bad("functions declared and no code")
        if self.pages is None:
            self.lacks.append("no memory")
        elif self.pages > PAGES_MAX:
            self._bad("%d KB of memory: a device gives an app at most %d" % (self.pages * 64, PAGES_MAX * 64))
        ends = self.memory
        for at, _, size in self.segments:
            if at is not None and at + size > min(ends, self.data_end + 15 & ~15):
                self.lacks.append("data beyond its memory")
                break
        for want in ("guest_entry", "event_handler"):
            i = next((x for n, k, x in self.exports if k == 0 and n == want), None)
            if i is None:
                self.lacks.append("no %s: every app has one (docs/guide.md)" % want)
            elif i >= len(self.funcs) or i < self.imports:
                self._bad("its %s is not a function of its own" % want)
            elif self.types[self.funcs[i]][0]:
                self._bad("its %s takes parameters: it is void %s(void)" % (want, want))
        for n, k, x in self.exports:
            if k == 0 and x >= len(self.funcs):
                self._bad("an export of a function that is not there")
            if k == 3 and n in ("vy_scbuf_off", "__data_end") and x >= len(self.globals):
                self._bad("its %s is not there" % n)
        if self.syscall is not None or self._global("vy_scbuf_off") is not None:
            at = self._global("vy_scbuf_off")
            off = self.u32_at(at) if at is not None else None
            if at is None:
                self._bad("no vy_scbuf_off: is vy_guest.h (or vk_app.h) included, in one file only?")
            elif off is None:
                self.lacks.append("its vy_scbuf_off is not in its data")
            elif off and (off & 3 or off + SYSCALL_BUF > max(ends, self.data_end)):
                self._bad("its system-call buffer is not in its memory")
            elif off + SYSCALL_BUF > (self.data_end + 15 & ~15) or any(at is not None and at < off + SYSCALL_BUF and off < at + size for at, _, size in self.segments):
                self.lacks.append("its system-call buffer lies over something else")    # (its memory is cut to what it uses)
        if self.pages and self.data_end > ends:
            self.lacks.append("its data ends beyond its memory")

    @property
    def memory(self) -> int:
        return (self.pages or 0) * PAGE

    @property
    def data_end(self) -> int:
        """how far its data goes: what a device gives it, and a stack of the depth its functions need"""
        return self._global("__data_end") or self.memory

    def _global(self, name: str):
        for n, k, x in self.exports:
            if k == 3 and n == name and x < len(self.globals):
                return self.globals[x][2]
        return None

    def u32_at(self, addr: int):
        """what its data puts there: of pieces over each other, the later one's"""
        v = [None] * 4
        for at, off, size in self.segments:
            if at is not None:
                for k in range(4):
                    if at <= addr + k < at + size:
                        v[k] = self.bytes[off + addr + k - at]
        return None if None in v else v[0] | v[1] << 8 | v[2] << 16 | v[3] << 24

    def about(self):
        return about(self.bytes)


def _signatures() -> dict:
    """an instruction of the plain kind: what it takes (the topmost first), what it gives"""
    i, l, f, d = 0x7F, 0x7E, 0x7D, 0x7C
    t = {0x45: ((i,), i), 0x50: ((l,), i)}
    for lo, hi, take, give in ((0x46, 0x4F, (i, i), i), (0x51, 0x5A, (l, l), i), (0x5B, 0x60, (f, f), i), (0x61, 0x66, (d, d), i),
                               (0x67, 0x69, (i,), i), (0x6A, 0x78, (i, i), i), (0x79, 0x7B, (l,), l), (0x7C, 0x8A, (l, l), l),
                               (0x8B, 0x91, (f,), f), (0x92, 0x98, (f, f), f), (0x99, 0x9F, (d,), d), (0xA0, 0xA6, (d, d), d),
                               (0xA7, 0xA7, (l,), i), (0xA8, 0xA9, (f,), i), (0xAA, 0xAB, (d,), i), (0xAC, 0xAD, (i,), l),
                               (0xAE, 0xAF, (f,), l), (0xB0, 0xB1, (d,), l), (0xB2, 0xB3, (i,), f), (0xB4, 0xB5, (l,), f),
                               (0xB6, 0xB6, (d,), f), (0xB7, 0xB8, (i,), d), (0xB9, 0xBA, (l,), d), (0xBB, 0xBB, (f,), d),
                               (0xBC, 0xBC, (f,), i), (0xBD, 0xBD, (d,), l), (0xBE, 0xBE, (i,), f), (0xBF, 0xBF, (l,), d),
                               (0xC0, 0xC1, (i,), i), (0xC2, 0xC4, (l,), l)):
        for op in range(lo, hi + 1):
            t[op] = (take, give)
    return t


SIG = _signatures()
# a load or a store: its type, a store?
MEM = {0x28 + n: ({"i": 0x7F, "l": 0x7E, "f": 0x7D, "d": 0x7C}[t], n >= 14) for n, t in enumerate("ilfdiiiillllll" "ilfd" "iilll")}
FEATURE = {0xFD: ": SIMD", 0xFE: ": threads", 0xD0: ": references", 0xD2: ": references", 0x06: ": exceptions",
           0x07: ": exceptions", 0x08: ": exceptions", 0x12: ": tail calls", 0x13: ": tail calls"}


class About:
    """the manifest: what the app says of itself"""

    def __init__(self, rec):
        self.version, self.type, self.flags, self.caps = rec[1:5]
        self.name = rec[5].split(b"\0", 1)[0].decode("utf-8", "replace")
        self.package = rec[6].split(b"\0", 1)[0].decode("utf-8", "replace")
        self.icon_cp, self.icon_fg, self.icon_bg, self.gui_abi, self.shapes, self.orient, self.api = struct.unpack("<HBBBBBB", rec[7])
        self.app_version = rec[8] if self.version >= 3 else 0

    @property
    def version_text(self) -> str:
        v = self.app_version
        return "%d.%d.%d" % (v >> 24, v >> 16 & 255, v & 65535) if v else ""


def about(b: bytes):
    """its manifest record, or None (a device looks for it in the whole file, the newest version first)"""
    for v in (3, 2, 1):
        at = b.find(struct.pack("<IH", MANIFEST_MAGIC, v))
        if at >= 0 and at + (struct.calcsize(MANIFEST) if v == 3 else MANIFEST_MIN) <= len(b):
            whole = b[at:at + struct.calcsize(MANIFEST)]
            return About(struct.unpack(MANIFEST, whole + b"\0" * (struct.calcsize(MANIFEST) - len(whole))))
    return None
