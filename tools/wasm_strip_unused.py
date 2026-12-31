#!/usr/bin/env python3
"""Strip wasm-ld-emitted sections that aren't actually used by the guest.

Usage: wasm_strip_unused.py <input.wasm> <output.wasm> [--asset FILE]... [--keep-names]

Three transformations, all safe under our build conventions (--import-memory
host, no externally-visible indirect calls into the guest's table):

  0. Symbol tables (unless --keep-names).  The `name` custom section keeps
     only its data-segment-names subsection (id 9: the lean transpiler tells
     `.rodata` from `.data` by it); the function / local / module names go,
     as do the `producers` and `target_features` customs and any `.debug_*`.
     The transpiler needs the exports and the segment names, nothing else;
     an LVGL guest carried ~22 KB of function names into every image that
     embeds it (the browser catalog, the boards' INCBINs).

  1. Start section (id 8).  With --import-memory the host provides zeroed
     pages, so wasm-ld's __wasm_init_memory start function (a BSS zero-fill)
     is redundant.  Stripping it lets the lean interpreter load the module
     (it doesn't support start sections) and removes an unnecessary call
     from w2c2 Instantiate.

  2. Table section (id 4) when no Element section (id 9) is present.
     wasm-ld emits an empty indirect-function-table by default even for
     modules with zero `call_indirect` ops.  w2c2 transpiles a Table
     declaration into `wasmTable` slots managed via wasmTableAllocate /
     wasmTableFree, which call libc `calloc` / `free` — externs the XIP
     blob pipeline rejects.  An Element-less table has no contents that
     could be reached by `call_indirect`, so the table struct is pure
     overhead and dropping it makes the module XIP-safe without any
     observable behavior change.
"""

import sys
import os


def read_uleb128(data: bytes, pos: int):
    result, shift = 0, 0
    while True:
        b = data[pos]; pos += 1
        result |= (b & 0x7F) << shift; shift += 7
        if not (b & 0x80):
            break
    return result, pos


def encode_uleb128(value: int) -> bytes:
    if value == 0:
        return b'\x00'
    out = bytearray()
    while value:
        b = value & 0x7F
        value >>= 7
        if value:
            out.append(b | 0x80)
        else:
            out.append(b)
    return bytes(out)


def _custom_name(data: bytes, body_pos: int):
    """(name, offset just past the name) of a custom section's body."""
    name_len, np = read_uleb128(data, body_pos)
    return data[np:np + name_len].decode('latin-1', errors='replace'), np + name_len


def _trim_name_section(data: bytes, payload_pos: int, body_end: int):
    """The `name` custom section with only its data-segment-names subsection
    (id 9) kept, as a complete section (id + size + payload); b'' = nothing
    worth keeping (the section is dropped)."""
    kept = bytearray()
    pos = payload_pos
    while pos < body_end:
        sub_id = data[pos]
        sub_sz, sub_body = read_uleb128(data, pos + 1)
        sub_end = sub_body + sub_sz
        if sub_id == 9:
            kept.extend(data[pos:sub_end])
        pos = sub_end
    if not kept:
        return b''
    name = b'name'
    payload = bytearray(encode_uleb128(len(name)) + name) + kept
    return bytes([0]) + encode_uleb128(len(payload)) + bytes(payload)


def _custom_drops(name: str) -> bool:
    """Customs with nothing a consumer of ours reads."""
    return name in ('producers', 'target_features') or name.startswith('.debug_')


def strip_sections(data: bytes, keep_names: bool = False) -> bytes:
    assert data[:4] == b'\x00asm', "Not a WASM binary"

    # First pass: decide whether to drop the Table section.  Element
    # section presence (id 9) is the signal — a wasm module with any
    # `call_indirect` op needs an Element segment to populate the table
    # (wasm-ld always emits one when indirect calls exist).  If there are
    # no Elements, the Table is unreachable and dropping it is a no-op
    # for guest behavior.  Trying to detect call_indirect by byte-scanning
    # the Code section is unreliable: 0x11 is a common byte inside leb128
    # immediates and other opcodes' arguments, so the scan false-positives
    # on virtually every non-trivial guest.
    # Table stripping is DISABLED: the old "no Element section => table
    # unreachable" inference is unsound.  wasm-ld emits call_indirect
    # instructions in dead included-code paths WITHOUT an Element section
    # (nothing ever takes a table slot), and a module containing
    # call_indirect but no table is spec-invalid — the lean validator
    # correctly rejects it (caught live: vya_studio under both interps,
    # 'validation failed at op 0x11').  An empty table is a few bytes and
    # validates everywhere; a missing one is a landmine.  Start-section
    # stripping below is unaffected.
    drop_table = False

    # Second pass: identify ORDER positions (0-indexed across all sections,
    # including customs) of sections we'll strip.  reloc.* custom sections
    # encode their target as an ORDER index in the original binary; when we
    # remove an earlier section, every reference whose order > stripped
    # position must shift down by 1 to stay valid in the output.
    stripped_orders = []
    order_idx = 0
    pos = 8
    while pos < len(data):
        sec_id = data[pos]
        sec_size, body_pos = read_uleb128(data, pos + 1)
        body_end = body_pos + sec_size
        if sec_id == 8 or (sec_id == 4 and drop_table):
            stripped_orders.append(order_idx)
        elif sec_id == 0 and not keep_names:
            cname, payload_pos = _custom_name(data, body_pos)
            if _custom_drops(cname) or (cname == 'name' and not _trim_name_section(data, payload_pos, body_end)):
                stripped_orders.append(order_idx)
        pos = body_end
        order_idx += 1

    # Third pass: copy the binary, dropping start (always) and table
    # (when safe), and patching the section_index field inside reloc.*
    # custom sections to compensate for the order shift.  Without this
    # the post-strip reloc.CODE/.DATA point at the wrong section index
    # (e.g. Code shifts from order 6 to 5 when Table is removed, but the
    # reloc still says 6) and downstream consumers like the browser JS
    # patcher silently skip every entry whose target lookup misses.
    out = bytearray(data[:8])
    pos = 8
    stripped_start = 0
    stripped_table = 0
    patched_relocs = 0
    stripped_names = 0
    while pos < len(data):
        sec_id = data[pos]
        sec_size, body_pos = read_uleb128(data, pos + 1)
        body_end = body_pos + sec_size
        if sec_id == 8:                                # start
            stripped_start += 1
            pos = body_end
            continue
        if sec_id == 4 and drop_table:                  # table
            stripped_table += 1
            pos = body_end
            continue
        if sec_id == 0 and not keep_names:              # symbol tables: the segment names stay, the rest goes
            cname, payload_pos = _custom_name(data, body_pos)
            if _custom_drops(cname):
                stripped_names += body_end - pos
                pos = body_end
                continue
            if cname == 'name':
                trimmed = _trim_name_section(data, payload_pos, body_end)
                stripped_names += (body_end - pos) - len(trimmed)
                out.extend(trimmed)
                pos = body_end
                continue
        if sec_id == 0 and stripped_orders:             # custom — maybe reloc.*
            name_len, np = read_uleb128(data, body_pos)
            name = data[np:np + name_len].decode('latin-1', errors='replace')
            name_end = np + name_len
            if name.startswith('reloc.') and name_end < body_end:
                old_si, si_end = read_uleb128(data, name_end)
                decrement = sum(1 for s in stripped_orders if s < old_si)
                if decrement > 0:
                    new_si_leb = encode_uleb128(old_si - decrement)
                    new_payload = bytearray()
                    new_payload.extend(data[body_pos:name_end])  # name_len + name
                    new_payload.extend(new_si_leb)
                    new_payload.extend(data[si_end:body_end])
                    out.append(0)
                    out.extend(encode_uleb128(len(new_payload)))
                    out.extend(new_payload)
                    patched_relocs += 1
                    pos = body_end
                    continue
        out.extend(data[pos:body_end])
        pos = body_end

    msg = []
    if stripped_start: msg.append(f"start={stripped_start}")
    if stripped_table: msg.append(f"table={stripped_table}")
    if patched_relocs: msg.append(f"reloc_section_index={patched_relocs}")
    if stripped_names: msg.append(f"names={stripped_names}B")
    if msg:
        print(f"wasm_strip_unused: stripped {' '.join(msg)} "
              f"({len(data)} → {len(out)} bytes)", file=sys.stderr)
    return bytes(out)


def append_assets_section(out: bytes, asset_paths) -> bytes:
    """Append a `vy.assets` CUSTOM section carrying Design-A asset files —
    the wasm-artifact mirror of the blob's v7 asset directory, so interp
    executors resolve the SAME assets the AOT blob serves (tier parity for
    SAMPLE_PLAY etc.).  Custom sections are ignored by every validator and
    engine: the output stays a spec-valid .wasm.

    Payload layout (offsets are FILE-ABSOLUTE, mirroring the blob's
    artifact-relative blob_off semantics; the loader stamps
    asset_blob_base = wasm base):
        u32 magic 'VYAS'   u16 version=1   u16 reserved
        u32 count
        count x { u32 file_off; u32 size; u32 window_lo=0; u32 window_hi=0;
                  u32 name_off (file-absolute, NUL-terminated) }
        names...  then 16-aligned asset bytes (absolute file offsets, so
        16-aligned embedding => 16-aligned assets, matching the blob).

    The section-size LEB length feeds back into absolute offsets; resolved
    by fixpoint over the (1..5 byte) LEB width.
    """
    if not asset_paths:
        return out
    import struct as _st
    assets = []
    for ap in asset_paths:
        with open(ap, "rb") as f:
            assets.append((os.path.splitext(os.path.basename(ap))[0]
                           .encode("ascii"), f.read()))

    name = b"vy.assets"
    name_blob = encode_uleb128(len(name)) + name
    hdr_fixed = 4 + 2 + 2 + 4                 # magic, ver, resv, count
    dir_bytes = 20 * len(assets)
    names_blob = b"".join(n + b"\0" for n, _ in assets)

    sec_start = len(out)                      # section id byte goes here
    for leb_len in range(1, 6):
        # payload begins after: id(1) + size LEB(leb_len)
        payload_off = sec_start + 1 + leb_len
        names_off = payload_off + len(name_blob) + hdr_fixed + dir_bytes
        cursor = names_off + len(names_blob)
        entries = []
        n_cursor = names_off
        for n, b in assets:
            cursor = (cursor + 15) & ~15      # absolute 16-aligned bytes
            entries.append((cursor, len(b), n_cursor))
            n_cursor += len(n) + 1
            cursor += len(b)
        payload_size = (len(name_blob) + hdr_fixed + dir_bytes
                        + len(names_blob)
                        + (cursor - (names_off + len(names_blob))))
        if len(encode_uleb128(payload_size)) == leb_len:
            break
    else:
        sys.exit("vy.assets: section size LEB did not converge")

    payload = bytearray()
    payload += name_blob
    payload += _st.pack("<IHHI", 0x53415956, 1, 0, len(assets))  # 'VYAS'
    for (off, size, noff), (_, b) in zip(entries, assets):
        payload += _st.pack("<IIIII", off, size, 0, 0, noff)
    payload += names_blob
    # pad + bytes (pads bring each asset to its absolute 16-aligned slot)
    abs_pos = payload_off + len(payload)
    for (off, size, _), (_, b) in zip(entries, assets):
        payload += b"\0" * (off - abs_pos)
        payload += b
        abs_pos = off + size
    assert len(payload) == payload_size, (len(payload), payload_size)

    res = bytearray(out)
    res.append(0)                              # custom section id
    res += encode_uleb128(payload_size)
    res += payload
    print(f"wasm_strip_unused: appended vy.assets ({len(assets)} assets, "
          f"{sum(len(b) for _, b in assets)} bytes)", file=sys.stderr)
    return bytes(res)


if __name__ == "__main__":
    args = sys.argv[1:]
    asset_paths = []
    while "--asset" in args:
        i = args.index("--asset")
        asset_paths.append(args[i + 1])
        del args[i:i + 2]
    keep_names = "--keep-names" in args
    args = [a for a in args if a != "--keep-names"]
    if len(args) != 2:
        sys.exit(f"usage: {sys.argv[0]} <input.wasm> <output.wasm> "
                 f"[--asset FILE]... [--keep-names]")
    sys.argv = [sys.argv[0]] + args
    data = open(sys.argv[1], "rb").read()
    out  = strip_sections(data, keep_names)
    out  = append_assets_section(out, asset_paths)
    sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
    import vy_sign
    import wasm_stack
    out  = wasm_stack.declare(out)      # functions that call themselves: the stack they can need
    out  = vy_sign.build_sign(out)      # the last section: nothing goes after it
    # Content-stable + mtime forwarding: an unchanged .wasm keeps its bytes,
    # but if the INPUT is newer (someone touched the guest source upstream)
    # the output mtime advances so the touch propagates to consumers.
    # Stamp-driven refires (fresh dirs) have an old input -> fully silent.
    try:
        if open(sys.argv[2], "rb").read() == out:
            if os.stat(sys.argv[1]).st_mtime > os.stat(sys.argv[2]).st_mtime:
                os.utime(sys.argv[2], None)
            sys.exit(0)
    except OSError:
        pass
    _tmp = sys.argv[2] + ".tmp." + str(os.getpid())
    open(_tmp, "wb").write(out)
    os.replace(_tmp, sys.argv[2])   # atomic: no torn .wasm under duplicate firings
