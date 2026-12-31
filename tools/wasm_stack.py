#!/usr/bin/env python3
"""How much stack an app can need, and the .wasm made to say so.

Usage: wasm_stack.py <app.wasm>...          what each needs, and what it is given

A device cuts an app's stack to what its functions need: every function's frame, once (compute_lean_mem_layout in
vm/wasm/vy_wasm_lean_loader.c, _scan_mem_info in tools/wasm_transpiler.py). That is enough for functions that never
call themselves. One that does -- a parser, a walk through a tree -- has its frame on the stack once per turn, and
would run down into the app's own data. How deep it can get is known: a device stops an app at DEPTH calls within
each other. So the most an app can need is the dearest chain of DEPTH direct calls, and where that is more than every
frame once, declare() writes it into the module: as its initial __stack_pointer, which is where `-Wl,-z,stack-size=N`
puts it too. A device gives an app the stack it asks for when that is any other than the linker's default (RESERVE).

Calls through pointers are not followed (any function of the same type could be meant). An app that recurses through
one asks for its stack itself: "stack" in vy.json. One that runs out all the same is stopped for it ("stack overflow").

Used by tools/wasm_strip_unused.py (every app this tree builds), tools/vyhost/project.py (`vy build`) and
tools/wasm_transpiler.py. No other module of ours is needed here: it is part of the SDK.
"""

import sys

DEPTH = 64                                     # VY_WASM_LEAN_MAX_CALL_DEPTH, VY_WASM_MAX_CALL_DEPTH
RESERVE = 65536                                # wasm-ld's default, VY_WASM_LEAN_LINKER_STACK_RESERVE
PAGE = 65536


def _u(d, p):
    r = s = 0
    while True:
        b = d[p]
        p += 1
        r |= (b & 127) << s
        s += 7
        if b < 128:
            return r, p


def _s(d, p):
    r = s = 0
    while True:
        b = d[p]
        p += 1
        r |= (b & 127) << s
        s += 7
        if b < 128:
            return (r - (1 << s) if b & 64 else r), p


def _enc_u(v):
    out = bytearray()
    while True:
        b = v & 127
        v >>= 7
        out.append(b | (128 if v else 0))
        if not v:
            return bytes(out)


def _enc_s(v):
    out = bytearray()
    while True:
        b = v & 127
        v >>= 7
        if (v == 0 and not b & 64) or (v == -1 and b & 64):
            out.append(b)
            return bytes(out)
        out.append(b | 128)


def body_scan(d, p, end, sp):
    """a function's instructions, d[p:end]: (its frame's bytes, {the functions it calls by name}). `sp`: which global
    the stack pointer is. The frame is what the compiler takes off it at the start:
    global.get sp; i32.const n; i32.sub (or -n; i32.add); local.tee or local.set."""
    frame, calls, sub = 0, set(), 0            # sub: how far into that pattern
    n = 0
    while p < end:
        op = d[p]
        p += 1
        if op == 0x23:
            g, p = _u(d, p)
            sub = 1 if g == sp else 0
            continue
        if op == 0x41:
            v, p = _s(d, p)
            sub, n = (2, v) if sub == 1 else (0, 0)
            continue
        if sub == 2 and op in (0x6A, 0x6B):
            n = n if op == 0x6B else -n
            sub = 3 if n > 0 else 0
            continue
        if op in (0x21, 0x22):
            _, p = _u(d, p)
            if sub == 3:
                frame = max(frame, n)
            sub = 0
            continue
        sub = 0
        if op == 0x10:
            f, p = _u(d, p)
            calls.add(f)
        elif op == 0x11:
            _, p = _u(d, p)
            _, p = _u(d, p)
        elif op in (0x02, 0x03, 0x04, 0x42):
            _, p = _s(d, p)
        elif op in (0x0C, 0x0D, 0x20, 0x24, 0x25, 0x26, 0xD2):
            _, p = _u(d, p)
        elif op == 0x0E:
            k, p = _u(d, p)
            for _ in range(k + 1):
                _, p = _u(d, p)
        elif op == 0x1C:
            k, p = _u(d, p)
            p += k
        elif op == 0x43:
            p += 4
        elif op == 0x44:
            p += 8
        elif 0x28 <= op <= 0x3E:
            _, p = _u(d, p)
            _, p = _u(d, p)
        elif op in (0x3F, 0x40, 0xD0):
            p += 1
        elif op == 0xFC:
            k, p = _u(d, p)
            for _ in range({8: 2, 9: 1, 10: 2, 11: 1, 12: 2, 13: 1, 14: 2, 15: 1, 16: 1, 17: 1}.get(k, 0)):
                _, p = _u(d, p)
    return frame, calls


def deepest(frames, calls, depth=DEPTH):
    """the most stack a chain of `depth` calls within each other can hold: frames[i], and calls[i], whom i calls"""
    best = list(frames)
    for _ in range(depth - 1):
        new = [f + max((best[g] for g in c), default=0) for f, c in zip(frames, calls)]
        if new == best:
            break
        best = new
    return max(best, default=0)


class Layout:
    """what of a module matters here"""

    def __init__(self, d):
        self.d, self.sections = d, []          # (id, where it starts, its payload, its end)
        p = 8
        while p < len(d):
            at, sid = p, d[p]
            n, q = _u(d, p + 1)
            self.sections.append((sid, at, q, q + n))
            p = q + n
        self.funcs_in = self.globals_in = 0    # imported ones, which come first
        self.globals, self.memory = [], None   # (index, mutable i32, its value, where the value is written, and ends)
        self.data_end = None
        self.frames, self.calls = [], []
        self._imports()
        self._globals()
        self._exports()
        cand = [g for g in self.globals if g[1] and g[2] is not None and g[2] > 0]
        self.sp = max(cand, key=lambda g: g[2]) if cand else None          # (as the loader finds it)
        if self.sp:
            self._code()

    def _sec(self, sid):
        for s in self.sections:
            if s[0] == sid:
                return s
        return None

    def _imports(self):
        s, d = self._sec(2), self.d
        if not s:
            return
        n, p = _u(d, s[2])
        for _ in range(n):
            for _ in range(2):
                k, p = _u(d, p)
                p += k
            kind = d[p]
            p += 1
            if kind == 0:
                self.funcs_in += 1
                _, p = _u(d, p)
            elif kind == 1:
                p += 1
                p = self._limits(p)[1]
            elif kind == 2:
                self.memory = (s, p)
                p = self._limits(p)[1]
            else:
                self.globals_in += 1
                p += 2
        if self.memory is None:
            self._own_memory()

    def _own_memory(self):
        s = self._sec(5)
        if s and self.d[s[2]] == 1:
            self.memory = (s, s[2] + 1)

    def _limits(self, p):
        flags = self.d[p]
        lo, p = _u(self.d, p + 1)
        if flags & 1:
            _, p = _u(self.d, p)
        return lo, p

    def _globals(self):
        s, d = self._sec(6), self.d
        if not s:
            return
        n, p = _u(d, s[2])
        for i in range(n):
            i32, mut = d[p] == 0x7F, d[p + 1] == 1
            p += 2
            at = v = to = None
            if d[p] == 0x41:
                at = p + 1
                v, to = _s(d, at)
                p = to
            else:                              # another constant expression, one instruction long
                op = d[p]
                p += 1
                if op in (0x42, 0x23, 0xD2):
                    _, p = _s(d, p)
                elif op == 0xD0:
                    p += 1
                else:
                    p += {0x43: 4, 0x44: 8}.get(op, 0)
            if d[p] != 0x0B:
                return                         # not a plain one: none of ours
            p += 1
            self.globals.append((self.globals_in + i, i32 and mut, v, at, to))

    def _exports(self):
        s, d = self._sec(7), self.d
        if not s:
            return
        n, p = _u(d, s[2])
        for _ in range(n):
            k, p = _u(d, p)
            name = bytes(d[p:p + k])
            p += k
            kind = d[p]
            x, p = _u(d, p + 1)
            if kind == 3 and name == b"__data_end":
                self.data_end = next((g[2] for g in self.globals if g[0] == x), None)

    def _code(self):
        s, d = self._sec(10), self.d
        if not s:
            return
        n, p = _u(d, s[2])
        for _ in range(n):
            size, p = _u(d, p)
            end = p + size
            k, p = _u(d, p)
            for _ in range(k):
                _, p = _u(d, p)
                p += 1
            frame, calls = body_scan(d, p, end, self.sp[0])
            self.frames.append(frame)
            self.calls.append([f - self.funcs_in for f in calls if f >= self.funcs_in])
            p = end

    @property
    def once(self):
        return sum(self.frames)

    @property
    def deepest(self):
        return deepest(self.frames, self.calls)

    @property
    def floor(self):
        """where the stack may reach down to; None: it does not say, or its stack does not lie over its data"""
        if not self.data_end or not self.sp:
            return None
        lo = self.data_end + 15 & ~15
        return lo if self.sp[2] > lo else None

    @property
    def declared(self):
        """the stack it asks for, 0: none in particular"""
        lo = self.floor
        return 0 if lo is None or self.sp[2] - lo == RESERVE else self.sp[2] - lo


def declare(d: bytes) -> bytes:
    """the module, asking for the stack it can need where a device would give it less; else as it is"""
    m = Layout(d)
    if m.floor is None or m.declared:
        return d
    need = m.deepest + 15 & ~15
    if need <= m.once:
        return d
    if need == RESERVE:
        need += 16                             # (the default asks for nothing)
    top = m.floor + need
    edits = [(m._sec(6), m.sp[3], m.sp[4], _enc_s(top))]
    if m.memory:                               # its memory at the start: as much as that takes
        lo, _ = m._limits(m.memory[1])
        pages = max(lo, -(-top // PAGE))
        if pages != lo:
            edits.append((m.memory[0], m.memory[1] + 1, _u(d, m.memory[1] + 1)[1], _enc_u(pages)))
    out, at = bytearray(), 0
    for (sid, start, payload, end), a, b, new in sorted(edits, key=lambda e: e[1]):
        body = d[payload:a] + new + d[b:end]
        out += d[at:start] + bytes([sid]) + _enc_u(len(body)) + body
        at = end
    return bytes(out + d[at:])


if __name__ == "__main__":
    if len(sys.argv) < 2:
        sys.exit(__doc__.split("\n\n")[1])
    for path in sys.argv[1:]:
        with open(path, "rb") as f:
            m = Layout(f.read())
        print("%s: every frame once %d, the deepest %d calls %d, %s" % (
            path, m.once, DEPTH, m.deepest, "asks for %d" % m.declared if m.declared else "asks for none"))
