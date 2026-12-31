"""LVGL, for the apps made with it: an app brings LVGL along, the system has none. It is not in the SDK but LVGL's own release, fetched
from where it is made the first time an app needs it, changed by our patch (lvgl/vayuos.patch, five files: a way of drawing in which the
system draws), built, and kept (~/.vy/lvgl). After that nothing is fetched.

VY_LVGL=DIRECTORY: a copy of LVGL of that release that is here already, instead of fetching one. It is only read."""
from __future__ import annotations

import hashlib
import os
import re
import shutil
import subprocess
import tempfile
from concurrent.futures import ThreadPoolExecutor

from . import toolchain

URL, VERSION = "https://github.com/lvgl/lvgl", "9.3.0"
COMMIT = "c033a98afddd65aaafeebea625382a94020fe4a7"              # v9.3.0
SOURCES = "9e5aa6440109a038752ef08ff5dd7c95db042ddcf55ffc4c4c56cb5ab022649d"     # what is in the files used, whoever brings them
TOP = ("lvgl.h", "lvgl_private.h", "lv_version.h", "LICENCE.txt")
# not for here: a drawing library in C++, bitmap fonts (the font is the system's), and what reads fonts of an app's own
WITHOUT = ("thorvg", "vg_lite_tvg")
NOT = (re.compile(r"/font/(lv_font_montserrat_.*|lv_font_dejavu_.*|lv_font_simsun_.*|lv_font_unscii_.*|lv_font_source_han_sans_.*|lv_binfont_loader|lv_font_fmt_txt)\.c$"),
       re.compile(r"/libs/tiny_ttf/lv_tiny_ttf\.c$"))
FLAGS = ["--target=wasm32-wasi", "-nostdlib", "-Os", "-fno-jump-tables", "-fdata-sections", "-fno-builtin-memset", "-fno-builtin-memcpy",
         "-fno-builtin-memmove", "-DLV_CONF_INCLUDE_SIMPLE=1", "-DLV_LVGL_H_INCLUDE_SIMPLE=1", "-DLV_KCONFIG_IGNORE=1", "-w"]


class NoLvgl(toolchain.NoToolchain):
    pass


def ours() -> str:
    """where our part of it is: the SDK's lvgl/, in the system's own tree sdk/lvgl/"""
    root = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
    for d in (os.path.join(root, "lvgl"), os.path.join(root, "sdk", "lvgl")):
        if os.path.exists(os.path.join(d, "vayuos.patch")):
            return d
    raise NoLvgl("this SDK is not whole: lvgl/vayuos.patch is missing")


def _read(*p) -> bytes:
    with open(os.path.join(*p), "rb") as f:
        return f.read()


def here() -> str:
    """where it is kept: another patch, setting or compiler, another place"""
    h = hashlib.sha256(repr((COMMIT, SOURCES, FLAGS, [x.pattern for x in NOT], WITHOUT, toolchain.VERSION)).encode())
    for f in ("vayuos.patch", "lv_conf.h"):
        h.update(_read(ours(), f))
    return os.path.join(toolchain.home(), "lvgl", "%s-%s" % (VERSION, h.hexdigest()[:12]))


def _git(*a, cwd: str, what: str):
    env = dict(os.environ, LC_ALL="C", GIT_TERMINAL_PROMPT="0", GIT_CEILING_DIRECTORIES=os.path.dirname(os.path.abspath(cwd)))
    for k in ("GIT_DIR", "GIT_WORK_TREE", "GIT_INDEX_FILE"):
        env.pop(k, None)
    try:
        r = subprocess.run(["git", "-c", "core.autocrlf=false", "-c", "advice.detachedHead=false"] + list(a), cwd=cwd, env=env, capture_output=True, text=True)
    except FileNotFoundError:
        raise NoLvgl("LVGL is fetched with `git`, which is missing here")
    if r.returncode:
        raise NoLvgl("%s: %s" % (what, (r.stderr.strip().splitlines() or ["git ended with %d" % r.returncode])[-1]))
    return r.stdout.strip()


def used(tree: str) -> list:
    """the files of a copy of LVGL that are used, by path"""
    out = [f for f in TOP if os.path.isfile(os.path.join(tree, f))]
    for d, dirs, files in os.walk(os.path.join(tree, "src")):
        dirs[:] = sorted(x for x in dirs if x not in WITHOUT)
        out += [os.path.relpath(os.path.join(d, f), tree).replace(os.sep, "/") for f in files if f.endswith((".c", ".h"))]
    return sorted(out)


def sum_of(tree: str) -> str:
    h = hashlib.sha256()
    for f in used(tree):
        b = _read(tree, f)
        h.update(b"%s\0%d\0" % (f.encode(), len(b)) + b)
    return h.hexdigest()


def brought(work: str, say) -> str:
    """LVGL as it was released, in `work`"""
    own = os.environ.get("VY_LVGL")
    if own:
        if not os.path.isfile(os.path.join(own, "lvgl.h")):
            raise NoLvgl("VY_LVGL=%s: no LVGL there" % own)
        src = own
    else:
        say("fetching LVGL %s, once (%s)" % (VERSION, URL))
        src = os.path.join(work, "git")
        _git("clone", "--quiet", "--depth", "1", "--filter=blob:none", "--sparse", "--branch", "v" + VERSION, URL, src, cwd=work, what="LVGL cannot be fetched")
        _git("sparse-checkout", "set", "src", cwd=src, what="LVGL cannot be fetched")
        if _git("rev-parse", "HEAD", cwd=src, what="LVGL") != COMMIT:
            raise NoLvgl("what came is not LVGL %s as we know it" % VERSION)
    if sum_of(src) != SOURCES:
        raise NoLvgl("%s: not LVGL %s as it was released" % ("VY_LVGL=" + own if own else URL, VERSION))
    tree = os.path.join(work, "lvgl")
    for f in used(src):
        os.makedirs(os.path.dirname(os.path.join(tree, f)), exist_ok=True)
        shutil.copyfile(os.path.join(src, f), os.path.join(tree, f))
    return tree


def built(tree: str, work: str, sdk: str) -> str:
    """the library: its members by name and without times, so that the same input gives the same bytes"""
    src = [f for f in used(tree) if f.endswith(".c") and not any(x.search("/" + f) for x in NOT)]
    flags = FLAGS + ["--sysroot=" + os.path.join(sdk, "share", "wasi-sysroot"), "-I" + tree, "-ffile-prefix-map=%s=lvgl" % tree]
    objs = {f[4:-2].replace("/", "_") + ".o": f for f in src}         # (an archive has no directories)
    os.makedirs(os.path.join(work, "o"))

    def cc(o):
        return subprocess.run([os.path.join(sdk, "bin", "clang" + toolchain.EXE)] + flags + ["-c", os.path.join(tree, objs[o]), "-o", os.path.join(work, "o", o)], capture_output=True, text=True)
    with ThreadPoolExecutor(os.cpu_count() or 4) as p:
        for o, r in zip(objs, p.map(cc, objs)):
            if r.returncode:
                raise NoLvgl("LVGL does not build: %s\n%s" % (objs[o], r.stderr[-1500:]))
    with open(os.path.join(work, "o", "all"), "w") as f:            # (too many for a command line)
        f.write("\n".join(sorted(objs)))
    lib = os.path.join(work, "liblvgl.a")
    r = subprocess.run([os.path.join(sdk, "bin", "llvm-ar" + toolchain.EXE), "rcsD", lib, "@all"], cwd=os.path.join(work, "o"), capture_output=True, text=True)
    if r.returncode:
        raise NoLvgl("LVGL's library: %s" % r.stderr[-500:])
    return lib


def ready(sdk: str, say=lambda s: None) -> tuple:
    """(the library, where its headers are), made first where they are not"""
    to = here()
    lib, inc = os.path.join(to, "liblvgl.a"), os.path.join(to, "include")
    if os.path.exists(lib):
        return lib, inc
    base = os.path.dirname(to)
    os.makedirs(base, exist_ok=True)
    work = tempfile.mkdtemp(prefix=".new.", dir=base)
    try:
        tree = brought(work, say)
        shutil.copyfile(os.path.join(ours(), "lv_conf.h"), os.path.join(tree, "lv_conf.h"))
        _git("apply", "--whitespace=nowarn", os.path.join(ours(), "vayuos.patch"), cwd=tree, what="our patch does not go onto it")
        say("building LVGL, once")
        made = built(tree, work, sdk)
        new = os.path.join(work, "new")
        for f in used(tree) + ["lv_conf.h"]:
            if not f.endswith(".c"):
                os.makedirs(os.path.dirname(os.path.join(new, "include", f)), exist_ok=True)
                shutil.copyfile(os.path.join(tree, f), os.path.join(new, "include", f))
        os.replace(made, os.path.join(new, "liblvgl.a"))
        try:
            os.rename(new, to)                 # whole or not at all
        except OSError:
            if not os.path.exists(lib):        # (else another build was quicker: the same)
                raise
    finally:
        shutil.rmtree(work, ignore_errors=True)
    return lib, inc
