#!/usr/bin/env python3
"""A program published as Experimental, from the author's archive to the
users of every client, on this host: throwaway keys, a bare repository for
the branch `channel`, a local web server for the channels and the archives.

    tests/test_channel_levels.py --engine-source ENGINE [--keep]

ENGINE has build/apkg and build/test_pm_view built. The released clients are
built from this repository's tags: apkg 1.0 (v1.0.0-r4) whole, and of arospkg
0.8.8, which only runs on AROS, the planner that decides an installation. The
first publication is made by the tools the catalogue is pinned to today, so
what follows starts from a channel as it is now.

The story: a channel with one stable program; OWB comes as Experimental; one
user asks for it and gets the next Experimental one; a stable OWB appears
beside it, then a newer stable one, to which that user moves and with which
they stay; the Experimental ones that follow are for those who ask. Other
users never ask, one of them comes from apkg 1.0 in the middle, and one stays
on 1.0. Nothing here signs with a real key or publishes anything.
"""
import argparse
import base64
import contextlib
import functools
import hashlib
import http.server
import io
import json
import os
import shutil
import subprocess
import sys
import tarfile
import tempfile
import threading
import zipfile
from pathlib import Path

HERE = Path(__file__).resolve().parents[1]
TARGET = "x86_64-aros-v1-native"
BASE = "https://example.invalid/"
PINNED = "82e9ed584423e442528f05b928d0f5faeecb1c1a"     # arospkg-index publish.yml, 2026-12-20
fails = []


def check(cond, what, detail=""):
    print(("ok   " if cond else "FAIL ") + what, flush=True)
    if not cond:
        fails.append(what)
        if detail:
            print("     " + detail.strip().replace("\n", "\n     "))


def run(*cmd, ok=True, env=None):
    r = subprocess.run([str(c) for c in cmd], capture_output=True, text=True, env=env, timeout=300)
    if ok and r.returncode:
        raise SystemExit(f"FAILED ({r.returncode}): {' '.join(map(str, cmd))}\n{r.stdout}{r.stderr}")
    return r


def source(ref, into):
    """This repository at a tag or commit, in a drawer of its own."""
    data = subprocess.run(["git", "archive", ref], cwd=HERE, capture_output=True, check=True).stdout
    into.mkdir(parents=True)
    with tarfile.open(fileobj=io.BytesIO(data)) as t:
        t.extractall(into, filter="tar")
    return into


@contextlib.contextmanager
def serve(directory):
    class Quiet(http.server.SimpleHTTPRequestHandler):
        def log_message(self, *args):
            pass
    server = http.server.ThreadingHTTPServer(("127.0.0.1", 0), functools.partial(Quiet, directory=str(directory)))
    threading.Thread(target=server.serve_forever, kwargs={"poll_interval": 0.02}, daemon=True).start()
    try:
        yield f"http://127.0.0.1:{server.server_port}"
    finally:
        server.shutdown()
        server.server_close()


class Catalogue:
    """The author's side and the publication."""
    def __init__(self, work, engine, base):
        self.work, self.engine, self.base = work, engine, base
        self.index, self.uploads, self.site = work / "index", work / "www/uploads", work / "www/packages"
        self.remote, self.day = work / "remote.git", 10
        (self.index / "manifests").mkdir(parents=True)
        run("git", "init", "-q", "--bare", self.remote)
        keys = work / "keys"
        run("bash", HERE / "tools/make-channel-keys.sh", engine, keys)
        self.ids = json.loads((keys / "identities.json").read_text())
        blob = io.BytesIO()
        with tarfile.open(fileobj=blob, mode="w:gz") as t:
            for n in ("apps.key", "system.key", "channel.key", "identities.json"):
                t.add(keys / n, arcname=n)
        self.env = {**os.environ, "APKG_PACKAGES_KEYS": base64.b64encode(blob.getvalue()).decode()}
        self.env.pop("GITHUB_STEP_SUMMARY", None)

    def release(self, pid, version, revision=1, maturity=None):
        """The author: upload a ZIP, describe it, submit it."""
        d = pid.capitalize()
        name = f"{pid}-{version}-r{revision}{'-' + maturity if maturity else ''}.zip"
        elf = bytearray(64)
        elf[:6], elf[18:20] = b"\x7fELF\x02\x01", (62).to_bytes(2, "little")
        self.uploads.mkdir(parents=True, exist_ok=True)
        with zipfile.ZipFile(self.uploads / name, "w") as z:
            z.writestr(f"{d}/{d}", bytes(elf) + b"\0" * 64)
            z.writestr(f"{d}/ReadMe", f"{version}\n")
            z.writestr(f"{d}.info", b"\xe3\x10" + b"\0" * 76)
        text = "".join(f"{k} = {json.dumps(v)}\n" for k, v in {
            "id": pid, "version": version, "revision": revision, **({"maturity": maturity} if maturity else {}),
            "summary": f"Test {pid}", "kind": "app", "arch": "x86_64", "abi": "v1", "subdir": d,
            "icon": f"{d}.info", "depends": [], "depends_checked": True}.items())
        manifest = self.work / f"{pid}.toml"
        manifest.write_text(text)
        return run(sys.executable, HERE / "tools/apkg-pack", "submit", BASE + name, "--manifest", manifest,
                   "--index", self.index, "--use-local-copy", self.uploads / name, ok=False)

    def publish(self, tools=HERE, engine=None):
        """The workflow after a merge: check and catalogue, then the channels."""
        r = run(sys.executable, tools / "tools/ci_check_index.py", self.index, "--out-dir", self.index,
                "--review-dir", self.index / "review", "--use-local-copies", self.uploads, ok=False)
        check(r.returncode == 0, "the catalogue passes its check", r.stdout + r.stderr)
        self.day += 1
        c = run(sys.executable, tools / "tools/publish_channel.py", self.index, "--remote", self.remote,
                "--repo", "test/test", "--engine-source", engine or self.engine, "--cache", self.work / "cache",
                "--published-on", f"2026-12-{self.day}", "--use-local-copies", self.uploads, ok=False,
                env=self.env)
        check(c.returncode == 0, "the channels are published", c.stdout + c.stderr)
        # The branch as the web server has it. The authors' address is not
        # signed (the SHA-256 beside it decides), so it can lead here.
        shutil.rmtree(self.site, ignore_errors=True)
        run("git", "clone", "-q", "--branch", "channel", self.remote, self.site)
        for f in self.site.glob("*/upstream/*/upstream.json"):
            f.write_text(f.read_text().replace(BASE, f"{self.base}/uploads/"))
        return r.stdout + c.stdout

    def listed(self, pointer):
        """(sequence, {name: [version]}, digest) of one of the two lists."""
        d = self.site / TARGET
        digest = (d / pointer).read_text().strip()
        body = json.loads((d / "snapshots" / digest / "channel.json").read_bytes())["body"]
        names = {}
        for e in body["entries"]:
            b = e["descriptor"]["body"]
            names.setdefault(b["name"], []).append(b["version"])
        return int(body["sequence"]), {k: sorted(v) for k, v in names.items()}, digest


class User:
    """old: with apkg 1.0, whose commands name the root and the source."""
    def __init__(self, name, client, root, old=False):
        self.name, self.client, self.root, self.old = name, client, root, old

    def apkg(self, command, *args):
        cmd = ["--root", self.root, "--plain", command, *args]
        if self.old:
            cmd = {"update": ["source-refresh", self.root], "search": ["source-search", self.root, *args],
                   "install": ["source-install", self.root, *args, "--yes"]}[command]
        r = run(self.client, *cmd, ok=False)
        return r.returncode, " ".join((r.stdout + r.stderr).split())

    def start(self, cat, base):
        r = run(self.client, "setup", self.root, "--target", TARGET, "--policy", cat.site / "policy-apps.json",
                "--address", f"{base}/packages", "--yes", ok=False)
        check(r.returncode == 0, f"{self.name}: AROS Packages set up", r.stdout + r.stderr)

    def owb(self):
        # apkg 1.0 keeps the author's drawer inside the package's.
        found = list((self.root / "owb").rglob("ReadMe"))
        return found[0].read_text().strip() if found else None

    def refresh(self):
        code, said = self.apkg("update")
        good = code == 0 and "refused" not in said and "could not be" not in said
        check(good, f"{self.name}: the list is updated", said)

    def everyday(self, expect):
        """Update, then upgrade everything: what must be there afterwards.
        apkg 1.0's shell command upgrades one package at a time."""
        self.refresh()
        code, said = self.apkg("install", "owb") if self.old else self.apkg("upgrade", "--all")
        check(self.owb() == expect, f"{self.name}: OWB after upgrading: {expect or 'not installed'}",
              f"{self.owb()} ({code}) {said}")


def story(engine, work, base):
    old = source("v1.0.0-r4", work / "src/v1.0")
    run("make", "-s", "-C", old / "engine", "build/apkg")
    pinned = source(PINNED, work / "src/pinned")
    run("make", "-s", "-C", pinned / "engine", "build/apkg")
    o8 = source("v0.8.8", work / "src/v0.8.8")
    lib = o8 / "src/libpkg"
    run(os.environ.get("CC", "cc"), "-std=gnu99", "-I", lib, "-o", work / "plan088", HERE / "tests/levels/plan088.c",
        *(lib / f"{n}.c" for n in ("relations", "entries", "json", "listing", "app", "req", "err", "upgrade")))
    new, one = engine / "build/apkg", old / "engine/build/apkg"
    cat = Catalogue(work, engine, base)

    def client08(name, *installed):
        return run(work / "plan088", cat.index / "index-v3.json", name, *installed, ok=False).stdout.strip()

    print("== A channel as it is published today")
    cat.release("calm", "1.0")
    cat.publish(pinned, pinned / "engine")
    before = (cat.site / TARGET / "current").read_text()
    check(not (cat.site / TARGET / "current-1.1").exists(), "it has one list")
    fan, calm, stays, moves = (User(n, c, work / "roots" / n.split()[0], c == one) for n, c in (
        ("asks (1.1)", new), ("never-asks (1.1)", new), ("stays (1.0)", one), ("moves (1.0, then 1.1)", one)))
    for u in (fan, calm, stays, moves):
        u.start(cat, base)
        u.refresh()

    print("== OWB comes as Experimental")
    check(cat.release("owb", "12.0", 42, "experimental").returncode == 0, "the author submits it")
    check((cat.index / "manifests/owb.x86_64.v1.experimental.toml").is_file(), "it has a manifest of its own")
    cat.publish()
    check((cat.site / TARGET / "current").read_text() == before, "apkg 1.0's list is untouched, byte for byte")
    first, full = cat.listed("current"), cat.listed("current-1.1")
    check(first[1] == {"calm": ["1.0"]} and full[1] == {"calm": ["1.0"], "owb": ["12.0"]} and full[0] > first[0],
          "the full list has it, later in the same sequence", f"{first} {full}")
    page = (cat.site / "README.md").read_text()
    check(f"| owb | Experimental | 12.0 revision 42 | none | {TARGET} |" in page, "the AROS Packages page lists it", page)
    for u in (fan, calm, stays, moves):
        u.refresh()
    for u in (fan, calm):
        check("[Experimental]" in u.apkg("search", "owb")[1], f"{u.name}: finds it, marked", u.apkg("search", "owb")[1])
        code, said = u.apkg("install", "owb")
        check(code and "install --experimental owb" in said and u.owb() is None,
              f"{u.name}: a plain install is refused and says how", said)
    code, said = fan.apkg("install", "--experimental", "owb")
    check(fan.owb() == "12.0", f"{fan.name}: installs it knowingly", said)
    view = run(engine / "build/test_pm_view", fan.root, "info", "owb", ok=False)
    check("state installed" in view.stdout and "version 12.0" in view.stdout, "PkgManager's view of it: installed, 12.0",
          view.stdout + view.stderr)
    view = run(engine / "build/test_pm_view", calm.root, "info", "owb", ok=False)
    check("state available" in view.stdout, "PkgManager's view for the other user: available", view.stdout + view.stderr)
    code, said = stays.apkg("search", "owb")
    check("12.0" not in said, f"{stays.name}: does not see it", said)
    code, said = stays.apkg("install", "calm")
    check((stays.root / "calm").is_dir(), f"{stays.name}: installs the stable program", said)
    check("newer apkg" in client08("owb"), "arospkg 0.8.8 refuses it before a download", client08("owb"))
    check(client08("calm") == "installs calm 1.0", "arospkg 0.8.8 installs the stable program", client08("calm"))

    print("== What apkg 1.0 would do with the full list")
    d = cat.site / TARGET
    keep = (d / "current").read_bytes()
    (d / "current").write_bytes((d / "current-1.1").read_bytes())
    code, said = stays.apkg("update")
    check("refused" in said, f"{stays.name}: refuses the whole channel: this is why there are two", said)
    (d / "current").write_bytes(keep)
    stays.refresh()

    print("== The next Experimental one")
    cat.release("owb", "12.1", 1, "experimental")
    cat.publish()
    fan.everyday("12.1")
    calm.everyday(None)

    print("== A stable OWB beside the Experimental one")
    cat.release("owb", "11.0")
    cat.publish()
    check(cat.listed("current")[1]["owb"] == ["11.0"] and cat.listed("current-1.1")[1]["owb"] == ["11.0", "12.1"],
          "each list has what it should")
    check("| owb | Experimental | 12.1 revision 1 | 11.0 revision 1 |" in (cat.site / "README.md").read_text(),
          "the AROS Packages page shows both")
    check(client08("owb") == "installs owb 11.0", "arospkg 0.8.8 installs the stable one", client08("owb"))
    for u in (calm, stays, moves):
        u.refresh()
        code, said = u.apkg("install", "owb")
        check(u.owb() == "11.0", f"{u.name}: a plain install takes the stable one", said)
    fan.everyday("12.1")
    moves.client, moves.old = new, False
    moves.everyday("11.0")
    check("12.1, Experimental" in moves.apkg("show", "owb")[1], f"{moves.name}: on 1.1 now, sees the other one too",
          moves.apkg("show", "owb")[1])

    print("== A newer stable one")
    cat.release("owb", "13.0")
    said = cat.publish()
    check("the file can go" in said, "the maintainers are told the Experimental manifest is over", said)
    first, full = cat.listed("current"), cat.listed("current-1.1")
    check(first == full and first[1]["owb"] == ["13.0"], "both lists are one again", f"{first} {full}")
    for u in (fan, calm, stays, moves):
        u.everyday("13.0")
    listed = run(new, "--root", fan.root, "list", "--json").stdout
    check(next(r for r in json.loads(listed)["rows"] if r["id"] == "owb")["maturity"] == "stable",
          f"{fan.name}: is on Stable now", listed)
    (cat.index / "manifests/owb.x86_64.v1.experimental.toml").unlink()
    cat.publish()
    check(cat.listed("current") == first, "removing that manifest changes nothing")

    print("== Another Experimental one, and stable updates")
    cat.release("owb", "14.0", 1, "experimental")
    cat.publish()
    for u in (fan, calm, stays, moves):
        u.everyday("13.0")
    cat.release("owb", "13.1")
    cat.publish()
    for u in (fan, calm, stays, moves):
        u.everyday("13.1")
    # A root 1.1 has installed a package into is not one apkg 1.0 can read,
    # whatever the channel; one that 1.1 only updated is.
    said = run(one, "source-refresh", moves.root, ok=False)
    check("not valid" not in said.stdout + said.stderr and "signed channel refused" in said.stdout,
          "back on apkg 1.0 after an update from the full list: the shorter, older one is refused",
          said.stdout + said.stderr)

    print("== What cannot be published by mistake")
    r = cat.release("owb", "14.0", 1)
    check(r.returncode and "need a new revision" in r.stdout + r.stderr,
          "the same version and revision on another level is refused", r.stdout + r.stderr)
    f = cat.index / "manifests/owb.x86_64.v1.toml"
    stable = f.read_text()
    f.write_text((cat.index / "manifests/owb.x86_64.v1.experimental.toml").read_text())
    r = run(sys.executable, HERE / "tools/ci_check_index.py", cat.index, "--use-local-copies", cat.uploads, ok=False)
    check(r.returncode and "the stable manifest, if there is one, stays" in " ".join(r.stdout.split()),
          "an Experimental release in the stable manifest's file is refused", r.stdout + r.stderr)
    f.write_text(stable)

    print("== The Experimental one withdrawn")
    (cat.index / "manifests/owb.x86_64.v1.experimental.toml").unlink()
    (cat.index / "aros-packages.toml").write_text(
        f'[[withdrawn]]\nid = "owb"\ntarget = "{TARGET}"\nmaturity = "experimental"\nreason = "test"\n')
    cat.publish()
    first, full = cat.listed("current"), cat.listed("current-1.1")
    check(first == full and first[1]["owb"] == ["13.1"], "the stable one stays", f"{first} {full}")
    for u in (fan, calm, stays, moves):
        u.everyday("13.1")
    said = run(one, "source-refresh", moves.root, ok=False)
    check(said.returncode == 0 and "refused" not in said.stdout, "and the next publication serves that apkg 1.0 again",
          said.stdout + said.stderr)
    check("None at the moment" in (cat.site / "README.md").read_text(), "the AROS Packages page says there is none")


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--engine-source", required=True, type=Path)
    ap.add_argument("--keep", action="store_true", help="keep the working drawer and name it")
    a = ap.parse_args()
    engine = a.engine_source.resolve()
    for n in ("apkg", "test_pm_view"):
        if not (engine / "build" / n).is_file():
            sys.exit(f"build it first: make -C {engine} build/{n}")
    for ref in ("v1.0.0-r4", "v0.8.8", PINNED):
        if subprocess.run(["git", "cat-file", "-e", ref + "^{commit}"], cwd=HERE, capture_output=True).returncode:
            print(f"SKIP: {ref} is not in this clone (git fetch --tags --unshallow)")
            return
    work = Path(tempfile.mkdtemp(prefix="channel-levels-")).resolve()
    try:
        (work / "www").mkdir()
        (work / "roots").mkdir()
        with serve(work / "www") as base:
            story(engine, work, base)
    finally:
        if a.keep:
            print(work)
        else:
            shutil.rmtree(work, ignore_errors=True)
    if fails:
        print("\n".join(["FAILED:"] + fails))
        sys.exit(1)
    print("CHANNEL LEVELS: Experimental to Stable, beside apkg 1.0 and arospkg 0.8.8, as documented")


if __name__ == "__main__":
    main()
