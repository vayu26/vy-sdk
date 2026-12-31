"""Handing an app in to the store.

  vy publish [DIRECTORY] [--to REPOSITORY]     builds and checks it, and makes a request of it: a branch of the apps' repository with
                                               the app, its text and its pictures (store/ in the app's directory), sent as a pull
                                               request with `gh`. --to a directory: a clone of it; the branch stays there
  vy request [--main BRANCH] [COMMIT]          in a clone of the apps' repository: what the store will say to a request

What stands in store/, and the rules: docs/publish.md. The store looks at a request as files only: nothing in it is run."""
from __future__ import annotations

import json
import os
import re
import shutil
import subprocess
import sys
import tempfile

from . import listing as L
from .project import Project, ProjectError, build, size
from .wasm import about
import vy_sign as S

REPO = "vayu26/vy-apps"                        # the apps' repository on GitHub
TERMS = "https://github.com/%s/blob/main/TERMS.md"
FILES_MAX, BYTES_MAX = 12, 4 << 20


class Refused(RuntimeError):
    pass


class Git:
    """a repository, read by its objects: nothing of it is checked out"""

    def __init__(self, at: str):
        self.at = at
        self.env = dict(os.environ, GIT_TERMINAL_PROMPT="0", GIT_OPTIONAL_LOCKS="0", LC_ALL="C")
        for k in ("GIT_DIR", "GIT_WORK_TREE", "GIT_INDEX_FILE"):
            self.env.pop(k, None)

    def __call__(self, *a, data: bytes = None, ok: tuple = (0,), env: dict = None) -> bytes:
        r = subprocess.run(["git", "-C", self.at, "-c", "core.hooksPath=/dev/null", "-c", "core.quotePath=false"] + list(a), input=data,
                           capture_output=True, env=dict(self.env, **(env or {})), timeout=600)
        if r.returncode not in ok:
            raise Refused("git %s: %s" % (a[0], r.stderr.decode("utf-8", "replace").strip()[:400]))
        return r.stdout

    def line(self, *a, **k) -> str:
        return self(*a, **k).decode("utf-8", "replace").strip()

    def tree(self, commit: str, path: str) -> list:
        """[(mode, sort, size, object, path)] of what is there"""
        out = []
        for row in self("ls-tree", "-r", "-l", "-z", "--full-tree", commit, "--", path).split(b"\0"):
            if row:
                head, p = row.split(b"\t", 1)
                mode, sort, obj, n = head.split()
                out.append((mode.decode(), sort.decode(), int(n) if n != b"-" else 0, obj.decode(), p.decode("utf-8", "replace")))
        return out


def request(git: Git, main: str, commit: str):
    """(package, {file: bytes}) of what a commit asks for beside `main`; Refused: it is none"""
    try:
        base = git.line("merge-base", main, commit)
    except Refused:
        raise Refused("it was not made from the apps' repository")
    paths = [p.decode("utf-8", "replace") for p in git("diff-tree", "-r", "-z", "--no-renames", "--name-only", base, commit).split(b"\0") if p]
    if not paths:
        raise Refused("nothing in it")
    tops = sorted({"/".join(p.split("/")[:2]) for p in paths})
    if len(tops) > 1 or not re.fullmatch(r"apps/[^/]+", tops[0]) or any(p.count("/") != 2 for p in paths):
        raise Refused("it changes more than one app's own files (apps/<package>/..): %s" % ", ".join(paths[:6]))
    package, files, whole = tops[0][5:], {}, 0
    rows = git.tree(commit, tops[0] + "/")
    if not rows:
        raise Refused("it takes %s out: the store's owner does that when asked" % package)
    if len(rows) > FILES_MAX:
        raise Refused("%d files, at most %d" % (len(rows), FILES_MAX))
    for mode, sort, n, obj, p in rows:
        if sort != "blob" or mode not in ("100644", "100755"):
            raise Refused("%s: not a plain file" % p)
        whole += n
        if whole > BYTES_MAX:
            raise Refused("more than %s in all" % size(BYTES_MAX))
        files[p[len(tops[0]) + 1:]] = git("cat-file", "blob", obj)
    return package, files


def listed(git: Git, commit: str) -> dict:
    """{package: Listed} of the apps that stand in a commit"""
    out = {}
    for mode, sort, n, obj, p in git.tree(commit, "apps/"):
        if sort == "blob" and p.count("/") == 2 and p.endswith("/app.wasm") and n <= L.WASM_MAX:
            b = git("cat-file", "blob", obj)
            a, s = about(b), S.find(b)
            if a and s:
                out[p.split("/")[1]] = L.Listed(p.split("/")[1], a.name, s[0], s[1].hex(), a.app_version, a.caps, a.type)
    return out


def say_verdict(x: L.Listing, v: L.Verdict, say=print):
    a = x.app
    if a:
        say("%s %s (%s) by %s, %s" % (a.name, a.version_text, x.package, x.author or "?", size(len(x.files["app.wasm"]))))
    for w in v.wrong:
        say("  not taken: %s" % w)
    for w in v.ask:
        say("  the store's owner looks at it: %s" % w)
    if not v.wrong and not v.ask:
        say("  it can go in as it is")


def main_of(git: Git, want: str) -> str:
    for r in ([want] if want else ["origin/main", "origin/master", "main", "master"]):
        if git.line("rev-parse", "--verify", "--quiet", r + "^{commit}", ok=(0, 1)):
            return r
    raise Refused("no branch %s here" % (want or "main"))


def check_request(a: list, say=print) -> int:
    main, what = "", []
    while a:
        x = a.pop(0)
        if x == "--main" and a:
            main = a.pop(0)
        elif x.startswith("-"):
            raise ProjectError("usage: vy request [--main BRANCH] [COMMIT]")
        else:
            what.append(x)
    git = Git(".")
    main = main_of(git, main)
    package, files = request(git, main, what[0] if what else "HEAD")
    x, have = L.Listing(package, files), listed(git, main)
    v = L.judge(x, have.get(package), have.values())
    say_verdict(x, v, say)
    return 1 if v.wrong else 0


# ── the author's: a request made ──
ABOUT = '{\n  "summary": "",\n  "category": "other",\n  "contact": ""\n}\n'


def gather(p: Project, wasm: str) -> dict:
    d = os.path.join(p.dir, "store")
    if not os.path.isdir(d):
        os.makedirs(d)
        with open(os.path.join(d, "about.json"), "w", encoding="utf-8") as f:
            f.write(ABOUT)
        with open(os.path.join(d, "description.txt"), "w", encoding="utf-8") as f:
            f.write("")
        raise ProjectError("store/ is new: say what your app is in store/about.json and store/description.txt, put up to five pictures beside "
                           "them (1.png ..), and ask again (docs/publish.md)")
    files = {}
    for f in sorted(os.listdir(d)):
        if not f.startswith("."):
            with open(os.path.join(d, f), "rb") as h:
                files[f] = h.read(L.PICTURE_MAX * 4)
    with open(wasm, "rb") as f:
        files["app.wasm"] = f.read()
    return files


def branch(git: Git, main: str, package: str, files: dict, who: str, text: str, name: str, mail: str = "") -> str:
    """a commit on `main` with the app's files as they are now, on a branch of its own; nothing that is checked out is touched"""
    base = git.line("rev-parse", main + "^{commit}")
    with tempfile.TemporaryDirectory() as t:
        ix = {"GIT_INDEX_FILE": os.path.join(t, "index")}
        git("read-tree", base, env=ix)
        rows = ["0 %s\t%s\n" % ("0" * 40, r[4]) for r in git.tree(base, "apps/%s/" % package)]
        for f, b in files.items():
            rows.append("100644 %s\tapps/%s/%s\n" % (git.line("hash-object", "-w", "--stdin", "--no-filters", data=b), package, f))
        git("update-index", "--index-info", data="".join(rows).encode(), env=ix)
        tree = git.line("write-tree", env=ix)
    if tree == git.line("rev-parse", base + "^{tree}"):
        raise Refused("the store has it as it is")
    author = {"GIT_AUTHOR_NAME": who, "GIT_AUTHOR_EMAIL": mail, "GIT_COMMITTER_NAME": who, "GIT_COMMITTER_EMAIL": mail}
    commit = git.line("commit-tree", tree, "-p", base, data=text.encode(), env=author)
    git("update-ref", "refs/heads/" + name, commit)
    return commit


def publish(a: list, say=print) -> int:
    to, where = "", []
    while a:
        x = a.pop(0)
        if x == "--to" and a:
            to = a.pop(0)
        elif x.startswith("-"):
            raise ProjectError("usage: vy publish [DIRECTORY] [--to REPOSITORY]")
        else:
            where.append(x)
    if len(where) > 1:
        raise ProjectError("usage: vy publish [DIRECTORY] [--to REPOSITORY]")
    p = Project(where[0] if where else ".")
    files = gather(p, build(p.dir, say))
    x = L.Listing(p.package, files)
    v = L.judge(x, None, [])                   # (what can be said of it by itself)
    if v.wrong:
        say_verdict(x, L.Verdict(v.wrong, []), say)
        return 1
    local = os.path.isdir(to)
    if not local:
        if not shutil.which("gh"):
            raise ProjectError("`gh`, GitHub's own command, is missing: https://cli.github.com (or --to a clone of the repository)")
        repo = to or REPO
        d = os.path.join(os.path.expanduser(os.environ.get("XDG_CACHE_HOME") or "~/.cache"), "vy", "apps")
        if not os.path.isdir(d):
            os.makedirs(os.path.dirname(d), exist_ok=True)
            run(["gh", "repo", "fork", repo, "--clone=false"])
            run(["gh", "repo", "clone", repo, d, "--", "--filter=blob:none", "--no-checkout"])
        run(["git", "-C", d, "fetch", "--quiet", "origin"])
        to = d
    git = Git(to)
    main = main_of(git, "")
    have = listed(git, main)
    v = L.judge(x, have.get(x.package), have.values())
    say_verdict(x, v, say)
    if v.wrong:
        return 1
    name = "publish/%s-%s" % (x.package, x.app.version_text)
    title = "%s %s" % (x.app.name, x.app.version_text)
    login = "" if local else run(["gh", "api", "user", "--jq", ".login"]).strip()
    # (the commit is public: the name their apps have, and GitHub's address for them that says nothing)
    branch(git, main, x.package, files, x.author, title + "\n", name, login and login + "@users.noreply.github.com")
    if local:
        say("  the request is the branch %s of %s" % (name, to))
        return 0
    terms = TERMS % repo
    say("  it is public from now on, and goes in under the store's terms: %s" % terms)
    run(["git", "-C", to, "push", "--quiet", "--force", "https://github.com/%s/%s.git" % (login, repo.split("/")[-1]), "refs/heads/%s" % name])
    say(run(["gh", "pr", "create", "--repo", repo, "--head", "%s:%s" % (login, name), "--title", title, "--body",
             "%s\n\nHanded in with `vy publish`, under the [terms for authors](%s)." % (x.new or x.summary, terms)]).strip())
    return 0


def run(cmd: list) -> str:
    r = subprocess.run(cmd, stdout=subprocess.PIPE, text=True)
    if r.returncode:
        raise ProjectError("%s: it did not go through" % " ".join(cmd[:3]))
    return r.stdout


def main(cmd: str, a: list) -> int:
    from . import toolchain
    try:
        return publish(a) if cmd == "publish" else check_request(a)
    except (ProjectError, Refused, toolchain.NoToolchain, OSError, json.JSONDecodeError) as e:
        sys.stderr.write("vy: %s\n" % e)
        return 1


COMMANDS = ("publish", "request")
