#!/usr/bin/env python3
"""vy_sign.py -- sign VayuOS apps (.wasm and .blob), and look at their signatures.

  vy_sign.py keygen [--name "Your Name"] [--key FILE]   make a signing key (never over one that is there)
  vy_sign.py sign   [--key FILE] APP...                 sign in place (an old signature is replaced)
  vy_sign.py strip  APP...                              take the signature off
  vy_sign.py show   APP...                              who signed it, and whether the signature holds
  vy_sign.py verify APP...                              the same, exit 1 unless every one is signed and holds
  vy_sign.py pub    [--key FILE]                        the public key (128 hex digits) and its fingerprint
  vy_sign.py inc    --out FILE [PUBKEY...]              the build's: the keys a firmware trusts, as C (a key is made
                                                        where there is none)
  vy_sign.py stores --out FILE [PUBKEY...]              the build's: the stores a firmware takes apps from, as C
  vy_sign.py built  --of APP.wasm [--key FILE] APP.blob a store's: native code made of an author's signed .wasm, signed by the
                                                        store and still the author's

The key: --key, else $VY_APP_KEY, else ~/.config/vy/app_signing.key. Keep a copy of it: a signed app can be updated
only by the key that signed it. The name in it is shown to whoever installs your apps.

The block (kernel/storage/vy_appsig.h has the same table) is the last 184 bytes of the file: a WebAssembly custom
section "vy.sig" with the algorithm, the app's length, the publisher's name, the public key, an ECDSA P-256 signature
over SHA-256(prefix || the file up to the signature), and a footer. The nonce is RFC 6979's: the same app and key always
give the same bytes. Nothing but Python's own library is needed.

The build signs what it makes by sign_bytes() here (tools/blob_extract.py, tools/wasm_strip_unused.py).
"""
import hashlib
import hmac
import json
import os
import secrets
import struct
import sys

LEN, TAIL, NAME_MAX = 184, 72, 32
AUTHOR = struct.pack("<4sHH", b"VYSA", 208, 1)      # an author's part, 208 bytes (kernel/storage/vy_appsig.h)
AUTHOR_LEN = 208
HEAD = bytes([0x00, 0xB5, 0x01, 0x06]) + b"vy.sig"
FOOT = struct.pack("<HH4s", LEN, 1, b"VYSG")
PREFIX = b"VayuOS app sig 1"

# ── P-256 ──────────────────────────────────────────────────────────────────
P = 0xFFFFFFFF00000001000000000000000000000000FFFFFFFFFFFFFFFFFFFFFFFF
N = 0xFFFFFFFF00000000FFFFFFFFFFFFFFFFBCE6FAADA7179E84F3B9CAC2FC632551
B = 0x5AC635D8AA3A93E7B3EBBD55769886BC651D06B0CC53B0F63BCE3C3E27D2604B
G = (0x6B17D1F2E12C4247F8BCE6E563A440F277037D812DEB33A0F4A13945D898C296,
     0x4FE342E2FE1A7F9B8EE7EB4A7C0F9E162BCE33576B315ECECBB6406837BF51F5)


def _dbl(p):
    x, y, z = p
    if not y or not z:
        return (0, 1, 0)
    d = z * z % P
    g = y * y % P
    b = x * g % P
    a = 3 * (x - d) * (x + d) % P
    x3 = (a * a - 8 * b) % P
    return (x3, (a * (4 * b - x3) - 8 * g * g) % P, ((y + z) * (y + z) - g - d) % P)


def _add(p, q):
    if not p[2]:
        return q
    if not q[2]:
        return p
    z1, z2 = p[2] * p[2] % P, q[2] * q[2] % P
    u1, u2 = p[0] * z2 % P, q[0] * z1 % P
    s1, s2 = p[1] * q[2] * z2 % P, q[1] * p[2] * z1 % P
    h, r = (u2 - u1) % P, (s2 - s1) % P
    if not h:
        return _dbl(p) if not r else (0, 1, 0)
    h2 = h * h % P
    h3, v = h * h2 % P, u1 * h2 % P
    x3 = (r * r - h3 - 2 * v) % P
    return (x3, (r * (v - x3) - s1 * h3) % P, h * p[2] * q[2] % P)


def _mul(k, pt):
    r, q = (0, 1, 0), (pt[0], pt[1], 1)
    while k:
        if k & 1:
            r = _add(r, q)
        q = _dbl(q)
        k >>= 1
    return r


def _affine(p):
    if not p[2]:
        return None
    i = pow(p[2], -1, P)
    return (p[0] * i * i % P, p[1] * i * i * i % P)


def public_of(d):
    x, y = _affine(_mul(d, G))
    return x.to_bytes(32, "big") + y.to_bytes(32, "big")


def _nonces(d, h):
    """RFC 6979, SHA-256: the candidates for k, in order."""
    x, z = d.to_bytes(32, "big"), (int.from_bytes(h, "big") % N).to_bytes(32, "big")
    k, v = b"\0" * 32, b"\1" * 32
    for t in (b"\0", b"\1"):
        k = hmac.new(k, v + t + x + z, hashlib.sha256).digest()
        v = hmac.new(k, v, hashlib.sha256).digest()
    while True:
        v = hmac.new(k, v, hashlib.sha256).digest()
        c = int.from_bytes(v, "big")
        if 0 < c < N:
            yield c
        k = hmac.new(k, v + b"\0", hashlib.sha256).digest()
        v = hmac.new(k, v, hashlib.sha256).digest()


def ecdsa_sign(d, h):
    z = int.from_bytes(h, "big")
    for k in _nonces(d, h):
        r = _affine(_mul(k, G))[0] % N
        s = pow(k, -1, N) * (z + r * d) % N
        if r and s:
            return r.to_bytes(32, "big") + s.to_bytes(32, "big")


def ecdsa_verify(pub, h, sig):
    x, y = int.from_bytes(pub[:32], "big"), int.from_bytes(pub[32:], "big")
    r, s = int.from_bytes(sig[:32], "big"), int.from_bytes(sig[32:], "big")
    if x >= P or y >= P or (y * y - (x * x * x - 3 * x + B)) % P or not 0 < r < N or not 0 < s < N:
        return False
    w = pow(s, -1, N)
    a = _affine(_add(_mul(int.from_bytes(h, "big") * w % N, G), _mul(r * w % N, (x, y))))
    return a is not None and a[0] % N == r


# ── the key file ───────────────────────────────────────────────────────────
def key_path(path=None):
    return path or os.environ.get("VY_APP_KEY") or os.path.expanduser("~/.config/vy/app_signing.key")


def load_key(path=None):
    """(name, d, pub), or None where there is no key."""
    p = key_path(path)
    try:
        with open(p) as f:
            j = json.load(f)
        d = int(j["private"], 16)
    except FileNotFoundError:
        return None
    except (ValueError, KeyError, TypeError) as e:
        sys.exit(f"vy_sign: {p} is not a signing key ({e})")
    if j.get("type") != "vy-app-key-1" or not 0 < d < N:
        sys.exit(f"vy_sign: {p} is not a signing key")
    return j.get("name", ""), d, bytes.fromhex(j["public"]) if "public" in j else public_of(d)


def make_key(path=None, name="VayuOS developer"):
    """Make a key where there is none; one that is there stays. Two at once: one of them wins, whole."""
    p = key_path(path)
    if os.path.exists(p):
        return False
    if not 0 < len(name.encode()) <= NAME_MAX or any(ord(c) < 32 for c in name):
        sys.exit(f"vy_sign: a name of 1..{NAME_MAX} bytes")
    d = secrets.randbelow(N - 1) + 1
    os.makedirs(os.path.dirname(os.path.abspath(p)), mode=0o700, exist_ok=True)
    tmp = f"{p}.tmp.{os.getpid()}"
    with os.fdopen(os.open(tmp, os.O_WRONLY | os.O_CREAT | os.O_EXCL, 0o600), "w") as f:
        json.dump({"type": "vy-app-key-1", "name": name, "public": public_of(d).hex(), "private": f"{d:064x}"}, f, indent=1)
        f.write("\n")
    try:
        os.link(tmp, p)
        return True
    except FileExistsError:
        return False
    finally:
        os.unlink(tmp)


def fingerprint(pub):
    h = hashlib.sha256(pub).hexdigest().upper()[:16]
    return "-".join(h[i:i + 4] for i in range(0, 16, 4))


# ── the block ──────────────────────────────────────────────────────────────
def is_app(b):
    return b[:4] in (b"\0asm", b"VBB0")


def find(b):
    """None: not signed. False: a block that is not well formed. Else (publisher, pub, sig, app length)."""
    if b[-4:] != FOOT[4:]:
        return None
    k = b[-LEN:]
    if len(b) <= LEN or k[:10] != HEAD or k[-8:] != FOOT or k[10:12] not in (b"\1\0", b"\1\1"):
        return False
    whole = LEN + (AUTHOR_LEN if k[11] else 0)
    if len(b) <= whole or struct.unpack("<I", k[12:16])[0] != len(b) - whole:
        return False
    if k[11]:                                    # built by somebody else: whose it is stands before the block
        a = b[-whole:-LEN]
        if b[:4] != b"VBB0" or a[:8] != AUTHOR or a[204:]!= b"\0\0\0\0":
            return False
        return _text(a[8:40]), a[40:104], a[136:200], len(b) - whole
    return _text(k[16:48]), k[48:112], k[112:176], len(b) - LEN


def _text(b):
    return b.split(b"\0", 1)[0].decode("utf-8", "replace")


def builder(b):
    """(its name, its key), where somebody else than the publisher made these bytes; else None"""
    k = b[-LEN:]
    return (_text(k[16:48]), k[48:112]) if find(b) and k[11] else None


def strip_bytes(b):
    f = find(b)
    return b[:f[3]] if f else b


def holds(b):
    f = find(b)
    if not f:
        return False
    k = b[-LEN:]
    if not ecdsa_verify(k[48:112], hashlib.sha256(PREFIX + b[:-TAIL]).digest(), k[112:176]):
        return False
    return not k[11] or ecdsa_verify(f[1], b[-LEN - AUTHOR_LEN:-LEN][104:136], f[2])


def sign_built(blob, wasm, key):
    """`blob`, made of the author's signed `wasm` by the holder of `key`: the app stays the author's"""
    f = find(wasm)
    if not f or wasm[:4] != b"\0asm" or not holds(wasm):
        raise ValueError("the .wasm has no author's signature that holds")
    blob = strip_bytes(blob)
    if blob[:4] != b"VBB0":
        raise ValueError("not a native app")
    name = wasm[-LEN:][16:48]
    part = AUTHOR + name + f[1] + hashlib.sha256(PREFIX + wasm[:-TAIL]).digest() + f[2] + struct.pack("<II", f[3], 0)
    b = blob + part + HEAD + b"\1\1" + struct.pack("<I", len(blob)) + key[0].encode()[:NAME_MAX].ljust(NAME_MAX, b"\0") + key[2]
    return b + ecdsa_sign(key[1], hashlib.sha256(PREFIX + b).digest()) + FOOT


def sign_bytes(b, key):
    name, d, pub = key
    b = strip_bytes(b)
    b = b + HEAD + b"\1\0" + struct.pack("<I", len(b)) + name.encode()[:NAME_MAX].ljust(NAME_MAX, b"\0") + pub
    return b + ecdsa_sign(d, hashlib.sha256(PREFIX + b).digest()) + FOOT


def build_sign(b):
    """The build's: signed with this machine's key; as it is where there is none (cmake/app_sign.cmake makes one)."""
    key = load_key()
    if key is None:
        if b[:4] == b"VBB0":                 # (a .wasm needs none)
            print(f"vy_sign: no key at {key_path()}: not signed", file=sys.stderr)
        return b
    return sign_bytes(b, key)


def write_inc(out, more, path=None):
    if make_key(path):
        print(f"made a key to sign apps with: {key_path(path)} -- keep a copy of it")
    key = load_key(path)
    keys = [(key[2], f"this build's: {fingerprint(key[2])}")]
    for h in more:
        try:
            pub = bytes.fromhex(h)
        except ValueError:
            pub = b""
        if len(pub) != 64:
            sys.exit(f"vy_sign: '{h}' is not a public key (128 hex digits: vy_sign.py pub)")
        if pub not in [k[0] for k in keys]:
            keys.append((pub, fingerprint(pub)))
    return _ids(out, keys, "inc: the SHA-256 of each public key this firmware trusts")


def write_stores(out, more):
    keys = []
    for h in more:
        pub = bytes.fromhex(h) if len(h) == 128 and all(c in "0123456789abcdefABCDEF" for c in h) else b""
        if len(pub) != 64:
            sys.exit(f"vy_sign: '{h}' is not a public key (128 hex digits: vy_sign.py pub)")
        keys.append((pub, "a store: " + fingerprint(pub)))
    return _ids(out, keys, "stores: the SHA-256 of the public key of each store this firmware takes apps from")


def _ids(out, keys, what):
    text = f"/* made by tools/vy_sign.py {what} */\n"
    for pub, what in keys:
        text += "{ " + ", ".join(f"0x{b:02x}" for b in hashlib.sha256(pub).digest()) + " },   /* " + what + " */\n"
    try:
        with open(out) as f:
            if f.read() == text:
                return 0
    except OSError:
        pass
    os.makedirs(os.path.dirname(os.path.abspath(out)), exist_ok=True)
    with open(out, "w") as f:
        f.write(text)
    return 0


# ── the command ────────────────────────────────────────────────────────────
def _write(path, b):
    tmp = f"{path}.tmp.{os.getpid()}"
    with open(tmp, "wb") as f:
        f.write(b)
    os.chmod(tmp, os.stat(path).st_mode & 0o777)
    os.replace(tmp, path)


def main(av):
    if not av or av[0] in ("-h", "--help"):
        print(__doc__)
        return 0 if av else 2
    cmd, args, opt = av[0], [], {"--key": None, "--name": None, "--out": None, "--of": None}
    it = iter(av[1:])
    for a in it:
        if a in opt:
            opt[a] = next(it, None)
            if opt[a] is None:
                sys.exit(f"vy_sign: {a} what?")
        elif a.startswith("--"):
            sys.exit(f"vy_sign: {a}?")
        else:
            args.append(a)
    if cmd == "keygen":
        if not make_key(opt["--key"], opt["--name"] or "VayuOS developer"):
            sys.exit(f"vy_sign: {key_path(opt['--key'])} is there already: it stays")
        print(f"{key_path(opt['--key'])}: made; keep a copy of it")
    if cmd in ("keygen", "pub"):
        key = load_key(opt["--key"])
        if key is None:
            sys.exit(f"vy_sign: no key at {key_path(opt['--key'])} (vy_sign.py keygen makes one)")
        print(f"{key[2].hex()}\n{fingerprint(key[2])}  {key[0]}")
        return 0
    if cmd == "inc" and opt["--out"]:
        return write_inc(opt["--out"], args, opt["--key"])
    if cmd == "stores" and opt["--out"]:
        return write_stores(opt["--out"], args)
    if cmd not in ("sign", "strip", "show", "verify", "built") or not args or (cmd == "built") != bool(opt["--of"]):
        print(__doc__, file=sys.stderr)
        return 2
    key = load_key(opt["--key"]) if cmd in ("sign", "built") else None
    if cmd in ("sign", "built") and key is None:
        sys.exit(f"vy_sign: no key at {key_path(opt['--key'])} (vy_sign.py keygen makes one)")
    bad = 0
    for path in args:
        with open(path, "rb") as f:
            b = f.read()
        if not is_app(b):
            print(f"{path}: not an app (.wasm or .blob)", file=sys.stderr)
            bad = 1
            continue
        if cmd == "sign":
            _write(path, sign_bytes(b, key))
        elif cmd == "built":
            try:
                with open(opt["--of"], "rb") as f:
                    _write(path, sign_built(b, f.read(), key))
            except ValueError as e:
                sys.exit(f"vy_sign: {path}: {e}")
        elif cmd == "strip":
            if find(b):
                _write(path, strip_bytes(b))
        else:
            f = find(b)
            ok = f and holds(b)
            print(f"{path}: " + ("not signed" if f is None else "a signature that does not hold" if not ok else
                                 f"signed by {f[0] or '?'}, {fingerprint(f[1])}" +
                                 (f"; built by {builder(b)[0] or '?'}, {fingerprint(builder(b)[1])}" if builder(b) else "")))
            bad |= cmd == "verify" and not ok
    return int(bad)


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
