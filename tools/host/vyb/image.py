"""VYOS image header: parse, pack (fill build/version/sha/flags), deflate, test images."""
from __future__ import annotations

import hashlib
import struct
import time
import zlib

from . import proto_gen as P

HDR = struct.Struct("<IIIIHBBIIIIII32s20s")
assert HDR.size == P.VYB_IMG_HDR_SIZE

CHIPS = {k[len("VYB_CHIP_"):].lower(): v for k, v in vars(P).items()
         if k.startswith("VYB_CHIP_") and isinstance(v, int)}
CHIP_NAMES = {v: k for k, v in CHIPS.items()}
CONFIRM = {"app": P.VYB_IMG_CONFIRM_APP, "host": P.VYB_IMG_CONFIRM_HOST, "jump": P.VYB_IMG_CONFIRM_JUMP}


def parse_header(b: bytes) -> dict:
    f = HDR.unpack_from(b, 0)
    keys = ("magic", "size", "dest_addr", "entry", "hdr_size", "hdr_ver", "chip_id", "flags", "status",
            "build_no", "version", "sec_ctr", "stored_size", "sha256")
    d = dict(zip(keys, f[:14]))
    st = d["status"]
    d["state"] = {
        "dirty": bool(st & P.VYB_STATUS_DIRTY),
        "latest": bool(st & P.VYB_STATUS_LATEST),
        "confirmed": not (st & P.VYB_STATUS_UNCONFIRMED),
        "valid": bool(st & P.VYB_STATUS_VALID),
        "tries": bin(st >> P.VYB_STATUS_TRIES_SHIFT).count("1"),
    }
    d["flash"] = bool(d["flags"] & P.VYB_IMG_F_FLASH)
    d["deflate"] = bool(d["flags"] & P.VYB_IMG_F_DEFLATE)
    d["wswap"] = bool(d["flags"] & P.VYB_IMG_F_WSWAP)
    return d


def word_reverse(b: bytes) -> bytes:
    """every 32-bit word byte-reversed (len a multiple of 4)"""
    return b"".join(b[i:i + 4][::-1] for i in range(0, len(b), 4))


def image_hash(img: bytes, size: int = None) -> bytes:
    size = len(img) if size is None else size
    h = bytearray(img[:P.VYB_IMG_HDR_SIZE])
    struct.pack_into("<I", h, P.VYB_IMG_OFF_STATUS, 0xFFFFFFFF)
    h[P.VYB_IMG_OFF_SHA256:P.VYB_IMG_OFF_SHA256 + 32] = bytes(32)
    m = hashlib.sha256(bytes(h))
    m.update(img[P.VYB_IMG_HDR_SIZE:size])
    return m.digest()


# ---- signing (Ed25519 over the header sha256; the block follows the stored bytes)
def load_sign_key(path: str):
    """a raw 32-byte Ed25519 seed (vyb keygen) or a PEM private key"""
    from cryptography.hazmat.primitives import serialization
    from cryptography.hazmat.primitives.asymmetric.ed25519 import Ed25519PrivateKey
    data = open(path, "rb").read()
    if len(data) == 32:
        return Ed25519PrivateKey.from_private_bytes(data)
    return serialization.load_pem_private_key(data, password=None)


def public_key_bytes(key) -> bytes:
    from cryptography.hazmat.primitives import serialization
    return key.public_key().public_bytes(serialization.Encoding.Raw, serialization.PublicFormat.Raw)


def key_id(pub: bytes) -> int:
    return int.from_bytes(hashlib.sha256(pub).digest()[:4], "little")


def sign_block(key, digest: bytes) -> bytes:
    return struct.pack("<II", P.VYB_SIG_MAGIC, key_id(public_key_bytes(key))) + key.sign(digest)


def pack(img: bytes, chip, kind: str = None, build_no: int = None, version: int = 0, sec_ctr: int = 0,
         tries: int = P.VYB_IMG_DEFAULT_TRIES, confirm: str = "app", deflate: bool = False, sign_key=None) -> bytes:
    """Fill the header of an image whose linker reserved a VYOS header at offset 0.
    The magic may also be the legacy 0xDEADBEEF when the rest of the header is reserved too (hdr_ver, hdr_size
    and the chip filled in, as vy_os links it): such a file still RAM-loads through the legacy stream, and pack
    turns it into a slot image.  Bytes after the header's size must be zero (a loader's tail padding) and are
    dropped.  kind: 'flash' or 'ram' (default: keep the image's flags).  sign_key: an Ed25519 private key
    (load_sign_key): the image gets IMG_F_SIGNED and the signature block after its stored bytes."""
    if len(img) < P.VYB_IMG_HDR_SIZE:
        raise ValueError("image shorter than a header")
    f = list(HDR.unpack_from(img, 0))
    magic, size, dest, entry, hdr_size, hdr_ver, chip_id, flags = f[:8]
    want_chip = CHIPS[chip] if isinstance(chip, str) else chip
    if magic == P.VYB_IMG_LEGACY_MAGIC and size:
        if hdr_ver != P.VYB_IMG_HDR_VER or not P.VYB_IMG_HDR_SIZE <= hdr_size <= 4096:
            raise ValueError("legacy image without a reserved VYOS header (hdr_ver %d, hdr_size %d); "
                             "legacy images cannot go into slots" % (hdr_ver, hdr_size))
        if chip_id != want_chip:
            raise ValueError("image is for chip %s, not %s" % (CHIP_NAMES.get(chip_id, chip_id),
                                                                CHIP_NAMES.get(want_chip, want_chip)))
    elif magic != P.VYB_IMG_MAGIC:
        raise ValueError("image has no VYOS header (magic 0x%08x); legacy images cannot go into slots" % magic)
    hdr_size = hdr_size or P.VYB_IMG_HDR_SIZE
    if size == 0:
        size = len(img)
    if size < len(img) and not any(img[size:]):
        img = img[:size]                                    # tail padding for a loader, not part of the image
    if size != len(img):
        raise ValueError("header size %d != file size %d" % (size, len(img)))
    chip_id = want_chip
    if flags & P.VYB_IMG_F_WSWAP:
        raise ValueError("image already stored word-reversed (IMG_F_WSWAP): pack the linker's output, not a packed image")
    if kind == "flash":
        flags = (flags & ~(P.VYB_IMG_F_RAM | P.VYB_IMG_F_DEFLATE)) | P.VYB_IMG_F_FLASH
        deflate = False
    elif kind == "ram":
        flags = (flags & ~P.VYB_IMG_F_FLASH) | P.VYB_IMG_F_RAM
    if not flags & (P.VYB_IMG_F_FLASH | P.VYB_IMG_F_RAM):
        raise ValueError("say --flash or --ram")
    flags &= ~(P.VYB_IMG_F_CONFIRM_MASK | P.VYB_IMG_F_DEFLATE | P.VYB_IMG_F_SIGNED)
    flags |= CONFIRM[confirm] << P.VYB_IMG_F_CONFIRM_SHIFT
    # the K210's XIP window hands every 32-bit fetch or load over byte-reversed: a flash image is stored that way
    # (include/vy_boot2/image.h F_WSWAP), its body padded to whole words
    wswap = chip_id == CHIPS["k210"] and bool(flags & P.VYB_IMG_F_FLASH)
    if wswap:
        flags |= P.VYB_IMG_F_WSWAP
        if (size - hdr_size) % 4:
            img += bytes(4 - (size - hdr_size) % 4)
            size = len(img)
    if deflate:
        flags |= P.VYB_IMG_F_DEFLATE
    if sign_key is not None:
        flags |= P.VYB_IMG_F_SIGNED                         # in the hashed header: it cannot be stripped
    status = P.VYB_STATUS_LOW_MASK | (((1 << tries) - 1) << P.VYB_STATUS_TRIES_SHIFT)
    if build_no is None:
        build_no = int(time.time())
    out = bytearray(img)
    HDR.pack_into(out, 0, P.VYB_IMG_MAGIC, size, dest, entry, hdr_size, P.VYB_IMG_HDR_VER, chip_id, flags,
                  status, build_no, version, sec_ctr, size, bytes(32), bytes(20))
    if wswap:
        out[hdr_size:] = word_reverse(bytes(out[hdr_size:]))
    body = None
    if deflate:
        c = zlib.compressobj(9, zlib.DEFLATED, -15)
        body = c.compress(bytes(out[hdr_size:])) + c.flush()
        struct.pack_into("<I", out, 40, hdr_size + len(body))   # stored_size is part of the hash
    digest = image_hash(bytes(out))
    out[P.VYB_IMG_OFF_SHA256:P.VYB_IMG_OFF_SHA256 + 32] = digest
    sig = sign_block(sign_key, digest) if sign_key is not None else b""
    if deflate:
        return bytes(out[:hdr_size]) + body + sig
    return bytes(out) + sig


def with_build_no(packed: bytes, build_no: int) -> bytes:
    """re-stamp build_no (and the hash) of a packed, uncompressed image"""
    h = parse_header(packed)
    if h["deflate"]:
        raise ValueError("re-stamp before compressing")
    if h["flags"] & P.VYB_IMG_F_SIGNED:
        raise ValueError("re-stamp before signing")
    out = bytearray(packed)
    struct.pack_into("<I", out, 28, build_no)
    out[P.VYB_IMG_OFF_SHA256:P.VYB_IMG_OFF_SHA256 + 32] = image_hash(bytes(out))
    return bytes(out)


def make_test_image(chip, kind: str, dest: int, size: int, entry_off: int = 0x100, seed: int = 1,
                    **kw) -> bytes:
    """synthetic image with a reserved VYOS header (for the simulator and device smoke tests)"""
    import random
    r = random.Random(seed)
    body = bytes(r.getrandbits(8) for _ in range(size - P.VYB_IMG_HDR_SIZE))
    hdr = HDR.pack(P.VYB_IMG_MAGIC, size, dest, dest + entry_off, P.VYB_IMG_HDR_SIZE, P.VYB_IMG_HDR_VER, 0, 0, 0,
                   0, 0, 0, 0, bytes(32), bytes(20))
    return pack(hdr + body, chip, kind, **kw)
