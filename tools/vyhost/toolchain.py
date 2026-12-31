"""The compiler apps are built with: one release of wasi-sdk, the same for everybody, so that a source gives the same .wasm
everywhere. `vy setup` fetches it once and checks it against the sum written here."""
from __future__ import annotations

import hashlib
import os
import platform
import shutil
import sys
import tarfile
import tempfile
import urllib.request

VERSION = "27.0"
URL = "https://github.com/WebAssembly/wasi-sdk/releases/download/wasi-sdk-27/%s.tar.gz"
SUMS = {
    "wasi-sdk-27.0-arm64-linux": "4cf4c553c4640e63e780442146f87d83fdff5737f988c06a6e3b2f0228e37665",
    "wasi-sdk-27.0-arm64-macos": "055c3dc2766772c38e71a05d353e35c322c7b2c6458a36a26a836f9808a550f8",
    "wasi-sdk-27.0-arm64-windows": "2eed3c05909e090b4bc04ed6bd3ff476d4a383d1d79c844dff1b047db5974ff2",
    "wasi-sdk-27.0-x86_64-linux": "b7d4d944c88503e4f21d84af07ac293e3440b1b6210bfd7fe78e0afd92c23bc2",
    "wasi-sdk-27.0-x86_64-macos": "163dfd47f989b1a682744c1ae1f0e09a83ff5c4bbac9dcd8546909ab54cda5a1",
    "wasi-sdk-27.0-x86_64-windows": "4a576c13125c91996d8cc3b70b7ea0612c2044598d2795c9be100d15f874adf6",
}
EXE = ".exe" if os.name == "nt" else ""


class NoToolchain(RuntimeError):
    pass


def home() -> str:
    return os.environ.get("VY_HOME") or os.path.join(os.path.expanduser("~"), ".vy")


def release() -> str:
    """the name of this computer's"""
    m = {"arm64": "arm64", "aarch64": "arm64", "x86_64": "x86_64", "amd64": "x86_64"}.get(platform.machine().lower())
    o = {"darwin": "macos", "linux": "linux", "win32": "windows"}.get(sys.platform)
    n = "wasi-sdk-%s-%s-%s" % (VERSION, m, o)
    if n not in SUMS:
        raise NoToolchain("no compiler for this computer (%s, %s): set WASI_SDK_PATH to a wasi-sdk %s of your own" % (sys.platform, platform.machine(), VERSION))
    return n


def here() -> str:
    return os.path.join(home(), "toolchain", "wasi-sdk-" + VERSION)


def find() -> str:
    """where it is; NoToolchain says what to do"""
    for name in ("WASI_SDK_PATH", "VY_WASI_SDK_DIR"):
        p = os.environ.get(name)
        if p:
            if os.path.exists(os.path.join(p, "bin", "clang" + EXE)):
                return p
            raise NoToolchain("%s=%s: no compiler there" % (name, p))
    p = here()
    if os.path.exists(os.path.join(p, "bin", "clang" + EXE)):
        return p
    raise NoToolchain("the compiler is not here yet: `vy setup` fetches it (about 120 MB, once)")


def unpack(archive: str, name: str, to: str):
    """the archive's one directory as `to`, whole or not at all"""
    with open(archive, "rb") as f:
        h = hashlib.sha256()
        for part in iter(lambda: f.read(1 << 20), b""):
            h.update(part)
    if h.hexdigest() != SUMS[name]:
        raise NoToolchain("what came is not the release: SHA-256 %s, not %s" % (h.hexdigest(), SUMS[name]))
    os.makedirs(os.path.dirname(to), exist_ok=True)
    d = tempfile.mkdtemp(prefix=".unpack.", dir=os.path.dirname(to))
    try:
        with tarfile.open(archive) as t:
            if hasattr(tarfile, "data_filter"):
                t.extractall(d, filter="data")
            else:
                t.extractall(d)
        os.replace(os.path.join(d, name), to)
    finally:
        shutil.rmtree(d, ignore_errors=True)


def setup(say, progress=None) -> str:
    try:
        return find()
    except NoToolchain:
        if os.environ.get("WASI_SDK_PATH") or os.environ.get("VY_WASI_SDK_DIR"):
            raise
    name, to = release(), here()
    say("fetching %s" % (URL % name))
    os.makedirs(home(), exist_ok=True)
    fd, tmp = tempfile.mkstemp(prefix=".fetch.", dir=home())
    try:
        q = urllib.request.Request(URL % name, headers={"User-Agent": "vy-sdk"})
        with os.fdopen(fd, "wb") as f, urllib.request.urlopen(q, timeout=60) as r:
            whole, n = int(r.headers.get("Content-Length") or 0), 0
            for part in iter(lambda: r.read(1 << 18), b""):
                f.write(part)
                n += len(part)
                if progress:
                    progress(n, whole)
        say("checking and unpacking")
        unpack(tmp, name, to)
    finally:
        if os.path.exists(tmp):
            os.unlink(tmp)
    return to
