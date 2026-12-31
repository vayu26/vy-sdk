#!/usr/bin/env python3
"""Verify WASM function exports and extract guest ABI metadata.

Usage:
  wasm_check_exports.py [--offsets-header <file>] <file.wasm> <allowed_fn> ...

Exits non-zero if any function export (kind=0) is not in the allowlist, or
if any allowlist name is missing.

Global exports (kind=3) are handled separately.  In wasm-ld, exported C
global variables are represented as WASM globals whose init value is the
LINEAR MEMORY ADDRESS of the variable, not its value.  For vy_scbuf_off, the
check script:
  1. Finds the WASM global export "vy_scbuf_off" and reads its init value
     (= linear memory address where the variable lives, e.g. 1024).
  2. Looks up that address in the data section to read the stored uint32
     (= the value of vy_scbuf_off = &__vy_syscall_buf, e.g. 1040).
  3. Writes that value to --offsets-header as:
       #define VY_GUEST_SCBUF_OFF <N>u

Missing vy_scbuf_off is not an error — guests without vy_guest.h omit it.
"""

import sys
import os
import argparse
import struct


def _uleb128(data, pos):
    r, s = 0, 0
    while True:
        b = data[pos]; pos += 1
        r |= (b & 0x7F) << s; s += 7
        if not (b & 0x80):
            return r, pos


def _sleb128(data, pos):
    r, s = 0, 0
    while True:
        b = data[pos]; pos += 1
        r |= (b & 0x7F) << s; s += 7
        if not (b & 0x80):
            if s < 64 and (b & 0x40):
                r |= -(1 << s)
            return r, pos


def _skip_limits(data, pos):
    flags, pos = _uleb128(data, pos)
    _, pos = _uleb128(data, pos)      # min
    if flags & 1:
        _, pos = _uleb128(data, pos)  # max
    return pos


def _read_linear_u32(data_segs, addr):
    """Read a little-endian uint32 from virtual linear memory at addr."""
    for (seg_off, seg_bytes) in data_segs:
        if seg_off <= addr < seg_off + len(seg_bytes) - 3:
            rel = addr - seg_off
            return struct.unpack_from('<I', seg_bytes, rel)[0]
    return None


def parse_wasm(data):
    """Return (fn_exports, global_exports, data_segs) where:
      fn_exports     — list of exported function names (kind=0)
      global_exports — dict name -> int init_value for global exports (kind=3);
                       for C globals this is their linear memory address
      data_segs      — list of (offset, bytes) for active data segments
    """
    assert data[:4] == b'\x00asm', "Not a WASM binary"
    pos = 8

    n_import_globals = 0
    local_globals = []   # (value_type, mutability, init_value)
    fn_exports = []
    global_exports = {}
    data_segs = []

    while pos < len(data):
        sec_id = data[pos]
        sec_size, pos = _uleb128(data, pos + 1)
        sec_end = pos + sec_size

        if sec_id == 2:      # import section
            count, p = _uleb128(data, pos)
            for _ in range(count):
                mlen, p = _uleb128(data, p); p += mlen
                nlen, p = _uleb128(data, p); p += nlen
                kind = data[p]; p += 1
                if kind == 0:                        # func
                    _, p = _uleb128(data, p)
                elif kind == 1:                      # table
                    p += 1
                    p = _skip_limits(data, p)
                elif kind == 2:                      # memory
                    p = _skip_limits(data, p)
                elif kind == 3:                      # global
                    p += 2                           # value_type + mutability
                    n_import_globals += 1

        elif sec_id == 6:    # global section
            count, p = _uleb128(data, pos)
            for _ in range(count):
                vt  = data[p]; p += 1
                mut = data[p]; p += 1
                op  = data[p]; p += 1
                if op == 0x41:                       # i32.const
                    val, p = _sleb128(data, p)
                elif op == 0x42:                     # i64.const
                    val, p = _sleb128(data, p)
                elif op == 0x43:                     # f32.const
                    val = 0; p += 4
                elif op == 0x44:                     # f64.const
                    val = 0; p += 8
                else:
                    val = 0
                    while data[p] != 0x0B:
                        p += 1
                p += 1                               # end (0x0B)
                local_globals.append((vt, mut, val))

        elif sec_id == 7:    # export section
            count, p = _uleb128(data, pos)
            for _ in range(count):
                nlen, p = _uleb128(data, p)
                name = data[p:p + nlen].decode('utf-8'); p += nlen
                kind = data[p]; p += 1
                idx,  p = _uleb128(data, p)
                if kind == 0:
                    fn_exports.append(name)
                elif kind == 3:
                    local_idx = idx - n_import_globals
                    if 0 <= local_idx < len(local_globals):
                        global_exports[name] = local_globals[local_idx][2]
                    else:
                        global_exports[name] = None

        elif sec_id == 11:   # data section
            count, p = _uleb128(data, pos)
            for _ in range(count):
                flags, p = _uleb128(data, p)
                if flags == 0:                       # active, memory 0 implicit
                    op = data[p]; p += 1
                    if op == 0x41:                   # i32.const
                        seg_off, p = _sleb128(data, p)
                    else:
                        seg_off = 0
                        while data[p] != 0x0B:
                            p += 1
                    p += 1                           # end
                    dlen, p = _uleb128(data, p)
                    data_segs.append((seg_off, data[p:p + dlen]))
                    p += dlen
                elif flags == 2:                     # active, explicit memory idx
                    _, p = _uleb128(data, p)         # memory index
                    op = data[p]; p += 1
                    if op == 0x41:
                        seg_off, p = _sleb128(data, p)
                    else:
                        seg_off = 0
                        while data[p] != 0x0B:
                            p += 1
                    p += 1
                    dlen, p = _uleb128(data, p)
                    data_segs.append((seg_off, data[p:p + dlen]))
                    p += dlen
                else:                                # passive (flags=1) — skip
                    dlen, p = _uleb128(data, p)
                    p += dlen

        pos = sec_end

    return fn_exports, global_exports, data_segs


if __name__ == '__main__':
    ap = argparse.ArgumentParser(
        description='Verify WASM function exports and write guest ABI offsets header.')
    ap.add_argument('wasm_file')
    ap.add_argument('allowed', nargs='+', metavar='export',
                    help='Allowed function export names (exact set)')
    ap.add_argument('--offsets-header', metavar='FILE', default=None,
                    help='Write VY_GUEST_SCBUF_OFF define to this file')
    ap.add_argument('--ok-file', metavar='FILE', default=None,
                    help='exports-ok marker file (created once, content-stable)')
    args = ap.parse_args()

    data = open(args.wasm_file, 'rb').read()
    fn_exports, global_exports, data_segs = parse_wasm(data)

    allowlist  = set(args.allowed)
    export_set = set(fn_exports)
    extra   = export_set - allowlist
    missing = allowlist - export_set
    ok = True
    if extra:
        print(f'ERROR: {args.wasm_file} unexpected fn exports: {sorted(extra)}',
              file=sys.stderr)
        ok = False
    if missing:
        print(f'ERROR: {args.wasm_file} missing required exports: {sorted(missing)}',
              file=sys.stderr)
        ok = False
    if not ok:
        sys.exit(1)

    # Resolve vy_scbuf_off: WASM global init = linear memory address of the
    # C variable; dereference through data section to get the stored value
    # (= &__vy_syscall_buf = actual syscall buffer offset).
    scbuf_off = None
    raw_addr = global_exports.get('vy_scbuf_off')
    if raw_addr is not None:
        scbuf_off = _read_linear_u32(data_segs, raw_addr)

    print(f'OK: {args.wasm_file} fn={sorted(fn_exports)}'
          + (f' scbuf_off={scbuf_off}' if scbuf_off is not None else ''),
          file=sys.stderr)

    if args.ok_file:
        # Content-stable marker: create once, never rewrite — the cmake-side
        # `cmake -E touch` this replaces bumped the SHARED marker on every
        # per-dir refire, ping-ponging other RUN_TARGETs' w2c2 chains.
        if not os.path.exists(args.ok_file):
            tmp = f"{args.ok_file}.tmp.{os.getpid()}"
            with open(tmp, 'w') as f:
                f.write('ok\n')
            os.replace(tmp, args.ok_file)

    if args.offsets_header:
        body = '/* Auto-generated by wasm_check_exports.py — do not edit. */\n'
        body += '#pragma once\n'
        if scbuf_off is not None:
            body += f'#define VY_GUEST_SCBUF_OFF {scbuf_off}u\n'
        else:
            body += '/* vy_scbuf_off not exported by this guest */\n'
        # Content-stable: keep mtime when unchanged (fresh build dirs
        # re-fire DEPFILE custom commands; see wasm_transpiler.py note).
        try:
            if open(args.offsets_header).read() == body:
                # mtime forwarding: touched .wasm propagates to consumers
                if os.stat(args.wasm_file).st_mtime > os.stat(args.offsets_header).st_mtime:
                    os.utime(args.offsets_header, None)
                body = None
        except OSError:
            pass
        if body is not None:
            # Atomic publish: concurrent rule firings (the same custom
            # command can fire from two make fragments) must never
            # interleave writes — a torn header (two SCBUF_OFF defines)
            # silently breaks every bytes-interp executor.
            tmp = f"{args.offsets_header}.tmp.{os.getpid()}"
            with open(tmp, 'w') as f:
                f.write(body)
            os.replace(tmp, args.offsets_header)
