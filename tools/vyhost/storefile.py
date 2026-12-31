"""The app store's files, as devices read them. (On a device: sys/shop/vy_shop_form.h.) Little-endian; every text UTF-8.

  list              the one file that changes: signed, and numbered. It names the pages.
  file/<sha256>     everything else, by what is in it: the pages, each app's own page, its builds, its pictures. Never changed, so a
                    device that has the list can fetch the rest from anywhere and know it by its name.

THE LIST
     0   4  "VYSL"
     4   2  1: this form
     6   2  where the pages stand (64)
     8   4  its number: each issue has a higher one
    12   4  when it was made, in seconds since 1970
    16   4  how many pages
    20   4  how many apps
    24   4  how long it is good for, in seconds
    28   4  the pages' bytes in all
    32  32  the store's name, NUL-padded
    64  36  a page: its size (4), its SHA-256 (32). As many as there are; then
         4  "VYSS"
         4  the bytes before this block
        64  the store's public key
        64  its signature, over SHA-256("VayuOS storelist", the file up to here)

A PAGE  is records, one after the other, by the apps' names. A record:
     0   2  its length
     2   2  where its builds stand (80)
     4   1  1: withdrawn
     5   1  category (vyhost/listing.py CATEGORIES)
     6   1  what kind of app (vy_app_type_t)
     7   1  how many builds
     8   1  the API level it needs
     9   1  the layout of vyr it was built with, 0: it does not use vyr
    10   1  the screens it is made for (VY_APP_SHAPE_*), 0: any
    11   1  orientation
    12   2  its icon's sign, then 1 and 1: its colours
    16   4  version
    20   4  permissions (VY_CAP_*)
    24   4  when this version was published
    28   4  the memory it needs, in bytes
    32  12  the author's key: the first 12 bytes of its SHA-256
    44   4  the size of its own page
    48  32  its SHA-256
    80   8  a build: kind (1), form (1), 0 (2), size (4). As many as there are; then four texts, each a length (1) and its bytes:
            package, name, author, summary

AN APP'S OWN PAGE   "VYSD", 1 (2), 0 (2), then parts: what (1), 0 (1), length (2), bytes. A device skips what it does not know."""
import hashlib
import os
import struct
import sys

sys.path.insert(0, os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
import vy_sign as S  # noqa: E402

LIST, FORM, PREFIX = b"VYSL", 1, b"VayuOS storelist"
HEAD = struct.Struct("<4sHHIIIIII32s")
SIGNED = 136
REC = struct.Struct("<HHBBBBBBBBHBBIIII12sI32s")
BUILD = struct.Struct("<BBHI")
PAGE_MAX, PAGES_MAX, RECORD_MAX, DETAIL_MAX = 8192, 512, 640, 16384
WITHDRAWN = 1
KINDS = ("wasm", "riscv32", "riscv32sf", "xtensa32", "arm32", "riscv64", "arm64")        # a build's number: never another's
DETAIL = b"VYSD"
TEXTS = {"description": 1, "new": 2, "website": 3, "contact": 4, "licence": 5, "source": 6, "withdrawn": 7}
D_BUILD, D_PICTURE = 16, 17
DBUILD = struct.Struct("<BBHII32s")            # kind, form, 0, size, CRC-32, SHA-256
DPICTURE = struct.Struct("<HHI32s")            # width, height, size, SHA-256
GOOD_FOR = 30 * 86400


def sha(b: bytes) -> bytes:
    return hashlib.sha256(b).digest()


def _short(s: str, most: int) -> bytes:
    b = s.encode("utf-8")
    if len(b) > most:
        raise ValueError("%r: %d bytes, at most %d" % (s, len(b), most))
    return bytes([len(b)]) + b


def record(a: dict) -> bytes:
    """a: package name author summary category type api vyr shapes orient icon (sign, fg, bg) version caps published mem key withdrawn
    detail (bytes) builds [(kind, form, size)]"""
    text = _short(a["package"], 47) + _short(a["name"], 31) + _short(a["author"], 32) + _short(a["summary"], 80)
    builds = b"".join(BUILD.pack(KINDS.index(k), form, 0, size) for k, form, size in a["builds"])
    n = REC.size + len(builds) + len(text)
    b = REC.pack(n, REC.size, WITHDRAWN if a.get("withdrawn") else 0, a["category"], a["type"], len(a["builds"]), a["api"], a["vyr"], a["shapes"],
                 a["orient"], a["icon"][0], a["icon"][1], a["icon"][2], a["version"], a["caps"], a["published"], a["mem"],
                 sha(bytes.fromhex(a["key"]))[:12], len(a["detail"]), sha(a["detail"])) + builds + text
    if len(b) > RECORD_MAX:
        raise ValueError("%s: its record is %d bytes" % (a["package"], len(b)))
    return b


def detail(texts: dict, builds: list, pictures: list) -> bytes:
    """builds [(kind, form, size, crc, sha)], pictures [(width, height, size, sha)]"""
    b = DETAIL + struct.pack("<HH", 1, 0)
    for k, d in [(D_BUILD, DBUILD.pack(KINDS.index(x[0]), x[1], 0, *x[2:])) for x in builds] + [(D_PICTURE, DPICTURE.pack(*x)) for x in pictures] + \
                [(TEXTS[k], v.encode("utf-8")) for k, v in texts.items() if v]:
        b += struct.pack("<BBH", k, 0, len(d)) + d
    if len(b) > DETAIL_MAX:
        raise ValueError("an app's page of %d bytes" % len(b))
    return b


def pages(records: list) -> list:
    out = [b""]
    for r in records:
        if len(out[-1]) + len(r) > PAGE_MAX:
            out.append(b"")
        out[-1] += r
    out = [p for p in out if p]
    if len(out) > PAGES_MAX:
        raise ValueError("%d pages, at most %d" % (len(out), PAGES_MAX))
    return out


def the_list(name: str, number: int, made: int, paged: list, apps: int, key, good_for: int = GOOD_FOR) -> bytes:
    b = HEAD.pack(LIST, FORM, HEAD.size, number, made, len(paged), apps, good_for, sum(map(len, paged)), name.encode("utf-8")[:32])
    b += b"".join(struct.pack("<I", len(p)) + sha(p) for p in paged)
    b += b"VYSS" + struct.pack("<I", len(b)) + key[2]
    return b + S.ecdsa_sign(key[1], sha(PREFIX + b))


# ── reading it again: a computer's side (vy store), and the tests ──
class NotAList(ValueError):
    pass


def read_list(b: bytes) -> dict:
    if len(b) < HEAD.size + SIGNED or b[:4] != LIST:
        raise NotAList("not a store's list")
    _, form, at, number, made, n, apps, good, size, name = HEAD.unpack_from(b)
    end = len(b) - SIGNED
    if form != FORM or at != HEAD.size or n > PAGES_MAX or end != at + 36 * n or b[end:end + 8] != b"VYSS" + struct.pack("<I", end):
        raise NotAList("a list of a form this does not know")
    pub, sig = b[end + 8:end + 72], b[end + 72:]
    if not S.ecdsa_verify(pub, sha(PREFIX + b[:-64]), sig):
        raise NotAList("its signature does not hold")
    return {"number": number, "made": made, "apps": apps, "good_for": good, "size": size, "name": name.split(b"\0")[0].decode("utf-8", "replace"),
            "key": pub.hex(), "pages": [(struct.unpack_from("<I", b, at + 36 * i)[0], b[at + 36 * i + 4:at + 36 * i + 36]) for i in range(n)]}


def read_page(b: bytes) -> list:
    out, at = [], 0
    while at < len(b):
        if at + REC.size > len(b):
            raise NotAList("half a record")
        r = REC.unpack_from(b, at)
        n, fix = r[0], r[1]
        if n > RECORD_MAX or at + n > len(b) or fix < REC.size or fix + r[5] * BUILD.size + 4 > n:
            raise NotAList("a record that is not whole")
        a = dict(zip(("flags", "category", "type", "n", "api", "vyr", "shapes", "orient", "icon", "fg", "bg", "version", "caps", "published", "mem", "author_id",
                      "detail_size", "detail"), r[2:]))
        a["builds"] = [BUILD.unpack_from(b, at + fix + i * BUILD.size) for i in range(r[5])]
        p = at + fix + r[5] * BUILD.size
        for k in ("package", "name", "author", "summary"):
            if p >= at + n or p + 1 + b[p] > at + n:
                raise NotAList("a record that is not whole")
            a[k] = b[p + 1:p + 1 + b[p]].decode("utf-8", "replace")
            p += 1 + b[p]
        out.append(a)
        at += n
    return out


def read_detail(b: bytes) -> dict:
    if b[:6] != DETAIL + b"\1\0":
        raise NotAList("not an app's page")
    d, at, back = {"builds": [], "pictures": []}, 8, {v: k for k, v in TEXTS.items()}
    while at + 4 <= len(b):
        k, _, n = struct.unpack_from("<BBH", b, at)
        v = b[at + 4:at + 4 + n]
        at += 4 + n
        if len(v) != n:
            raise NotAList("an app's page that is not whole")
        if k == D_BUILD and n == DBUILD.size:
            d["builds"].append(DBUILD.unpack(v))
        elif k == D_PICTURE and n == DPICTURE.size:
            d["pictures"].append(DPICTURE.unpack(v))
        elif k in back:
            d[back[k]] = v.decode("utf-8", "replace")
    return d
