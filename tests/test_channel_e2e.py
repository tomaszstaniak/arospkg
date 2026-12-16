#!/usr/bin/env python3
"""AROS Packages from end to end on the host: throwaway keys, a catalogue
with a test application, a test system package and (optionally) real
manifests, the signed channels mkchannel.py makes from it, and installing
from them with apkg 0.9's own command line into temporary roots.

    tests/test_channel_e2e.py --engine-source APKG-FUSION
        [--index AROSPKG-INDEX --real ID.ARCH.ABI ...] [--system-zip ZIP --system-manifest TOML]
        [--keep DIR]

APKG-FUSION is an apkg-fusion checkout with build/apkg built (make build/apkg)
that rebuilds channel archives from authors' archives (upstream/). The
channels hold no package archive: apkg downloads each author's ZIP, the test
ones from a server on this host. --real copies those manifests from an
arospkg-index checkout; their archives come from their real addresses. --system-zip adds a system package of your own (a manifest
kept apart, as apkg-pack check --manifest takes it), reviewed for the test.
Nothing here signs with a real key or publishes anything; the roots are
directories on the host, never a system. Exit 1 on any failure.
"""
import argparse
import contextlib
import functools
import hashlib
import http.server
import json
import shutil
import subprocess
import sys
import tempfile
import threading
import tomllib
import zipfile
from pathlib import Path

HERE = Path(__file__).resolve().parents[1]
TARGET = "x86_64-aros-v1-native"
fails = []


def elf(machine=62, text=b"Hello"):
    h = bytearray(64); h[:4] = b"\x7fELF"; h[4] = 2; h[5] = 1
    h[18:20] = machine.to_bytes(2, "little")
    return bytes(h) + b"\0" * 64 + b"$VER: " + text + b" 1.0 (15.12.2026)\0"


def zip_of(path, members):
    with zipfile.ZipFile(path, "w") as z:
        for name, data in members:
            if name.endswith("/"):
                z.writestr(zipfile.ZipInfo(name), b"")
            else:
                z.writestr(name, data)
    return path


def run(*cmd, ok=True, cwd=None):
    r = subprocess.run([str(c) for c in cmd], capture_output=True, text=True, cwd=cwd)
    if ok and r.returncode:
        raise SystemExit(f"FAILED {' '.join(map(str, cmd))}:\n{r.stdout}{r.stderr}")
    return r


def apkg(engine, *args, ok=True):
    """An engine command that previews, then runs with the digest it named."""
    r = run(engine, *args, ok=False)
    out = r.stdout + r.stderr
    digest = None
    for line in out.splitlines():
        if "--confirm" in line:
            digest = line.split("--confirm", 1)[1].split()[0]
    if r.returncode == 0 and digest is None:
        return r
    if digest is None:
        if ok:
            raise SystemExit(f"FAILED apkg {' '.join(map(str, args))}:\n{out}")
        return r
    r = run(engine, *args, "--confirm", digest, ok=False)
    if ok and r.returncode:
        raise SystemExit(f"FAILED apkg {' '.join(map(str, args))} --confirm:\n{r.stdout}{r.stderr}")
    return r


@contextlib.contextmanager
def serve(directory):
    """The authors' archives over HTTP on this host, as AROS Archives or a
    GitHub release serves them: apkg 0.9 downloads them from there."""
    class Quiet(http.server.SimpleHTTPRequestHandler):
        def log_message(self, *args):
            pass
    server = http.server.ThreadingHTTPServer(("127.0.0.1", 0), functools.partial(Quiet, directory=str(directory)))
    thread = threading.Thread(target=server.serve_forever, daemon=True)
    thread.start()
    try:
        yield f"http://127.0.0.1:{server.server_port}"
    finally:
        server.shutdown()
        server.server_close()


def install_system(engine, root, endpoint, channel, name, policy, work, ok=True):
    """A system package goes in through the root's system source: staged
    into a mirror drawer, then applied (apkg 0.9 refuses it from an
    application source)."""
    run(engine, "system-source", root, endpoint, channel, "--package", name)
    stage = work / f"stage-{root.name}"
    stage.mkdir(exist_ok=True)
    r = run(engine, "system-stage", root, stage, ok=False)
    if r.returncode == 0:
        r = run(engine, "system-boot", root, stage, "--policy", policy, "--yes", ok=False)
    if ok and r.returncode:
        raise SystemExit(f"FAILED system package {name}:\n{r.stdout}{r.stderr}")
    return r


def manifest_text(fields):
    lines = []
    for k, v in fields.items():
        lines.append(f"{k} = {json.dumps(v)}")
    return "\n".join(lines) + "\n"


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--engine-source", required=True, type=Path)
    ap.add_argument("--index", type=Path, help="an arospkg-index checkout, for --real")
    ap.add_argument("--real", action="append", default=[], metavar="ID.ARCH.ABI")
    ap.add_argument("--system-zip", type=Path)
    ap.add_argument("--system-manifest", type=Path)
    ap.add_argument("--keep", type=Path, help="work here and leave it (default: a temporary directory)")
    a = ap.parse_args()
    src = a.engine_source.resolve()
    engine = src / "build/apkg"
    if not engine.is_file():
        sys.exit(f"{engine}: build it first (make -C {src} build/apkg)")
    work = a.keep.resolve() if a.keep else Path(tempfile.mkdtemp(prefix="channel-e2e-"))
    if a.keep:
        if work.exists():
            sys.exit(f"{work} exists; give a new directory")
        work.mkdir(parents=True)
    try:
        (work / "uploads").mkdir()
        with serve(work / "uploads") as base:
            scenario(a, src, engine, work, base)
    finally:
        if not a.keep:
            shutil.rmtree(work, ignore_errors=True)
    if fails:
        print("\n".join(fails))
        sys.exit(1)
    print("CHANNEL E2E: keys, channels, application and system package installed, upgraded, refused where "
          "the policy says so")


def scenario(a, src, engine, work, base):
    keys = work / "keys"
    run("bash", HERE / "tools/make-channel-keys.sh", src, keys)
    ids = json.loads((keys / "identities.json").read_text())
    index, uploads, out = work / "index", work / "uploads", work / "channels"  # uploads: served at base
    (index / "manifests").mkdir(parents=True)

    # The test application and the test system package, as an author
    # publishes them: a ZIP and a manifest kept apart.
    hello = zip_of(uploads / "hello-1.0.zip", [
        ("Hello/", b""), ("Hello/Hello", elf()), ("Hello/Hello.info", b"\xe3\x10" + b"\0" * 76),
        ("Hello/ReadMe", b"Hello\n"), ("Hello/Prefs", b"colour=blue\n"), ("Hello.info", b"\xe3\x10" + b"\0" * 76)])
    app = {"id": "hello", "version": "1.0", "revision": 1, "summary": "Test application", "kind": "app",
           "arch": "x86_64", "abi": "v1", "subdir": "Hello", "icon": "Hello.info", "depends": [],
           "depends_checked": True, "config": ["Prefs"],
           "post_install_notes": ["Shown by apkg 0.8 only."]}
    sysm = {"id": "hellosys", "version": "1.0", "revision": 1, "summary": "Test system package",
            "kind": "system", "arch": "x86_64", "abi": "v1", "depends_checked": True,
            "config": ["Prefs/Env-Archive/SYS/hellosys.prefs"]}
    # The system package keeps its root in a drawer of the archive here,
    # with a ReadMe beside it that is not installed.
    hellosys = zip_of(uploads / "hellosys-1.0.zip", [
        ("HelloSys/", b""), ("HelloSys/C/", b""), ("HelloSys/C/HelloSys", elf(text=b"HelloSys")),
        ("HelloSys/Libs/", b""), ("HelloSys/Libs/hellosys.library", elf()),
        ("HelloSys/Prefs/", b""), ("HelloSys/Prefs/Env-Archive/", b""), ("HelloSys/Prefs/Env-Archive/SYS/", b""),
        ("HelloSys/Prefs/Env-Archive/SYS/hellosys.prefs", b"greeting=hello\n"), ("ReadMe.txt", b"not installed\n")])
    sysm["subdir"] = "HelloSys"

    def author_files(m, z, name):
        f = work / f"{name}.toml"
        f.write_text(manifest_text(m))
        r = run(sys.executable, HERE / "tools/apkg-pack", "check", "--manifest", f, z, ok=False)
        if r.returncode:
            fails.append(f"apkg-pack check --manifest {name}: {r.stdout}{r.stderr}")
        return f

    def submit(f, z, url):
        r = run(sys.executable, HERE / "tools/apkg-pack", "submit", url, "--manifest", f, "--index", index,
                "--use-local-copy", z, ok=False)
        if r.returncode:
            fails.append(f"apkg-pack submit {f.name}: {r.stdout}{r.stderr}")

    submit(author_files(app, hello, "hello"), hello, "https://example.invalid/hello-1.0.zip")
    submit(author_files(sysm, hellosys, "hellosys"), hellosys, "https://example.invalid/hellosys-1.0.zip")

    if a.system_zip:
        m = tomllib.loads(a.system_manifest.read_text())
        url = f"https://example.invalid/{a.system_zip.name}"
        shutil.copy(a.system_zip, uploads / a.system_zip.name)
        submit(a.system_manifest, a.system_zip, url)
    for name in a.real:
        shutil.copy(a.index / "manifests" / f"{name}.toml", index / "manifests")

    def review_system():
        rows = []
        for f in sorted((index / "manifests").glob("*.toml")):
            m = tomllib.loads(f.read_text())
            if m.get("kind") == "system":
                rows.append(f'[[package]]\nid = "{m["id"]}"\narch = "{m["arch"]}"\nabi = "{m["abi"]}"\n'
                            f'sha256 = "{m["sha256"]}"\n')
        (index / "system-packages.toml").write_text("\n".join(rows))

    def make_channels(day, expect=0):
        r = run(sys.executable, HERE / "tools/mkchannel.py", "--index", index, "--engine-source", src,
                "--keys", keys, "--out", out, "--cache", work / "cache", "--published-on", day,
                "--use-local-copies", uploads, ok=False)
        print(r.stdout + r.stderr, end="")
        if r.returncode != expect:
            fails.append(f"mkchannel exit {r.returncode}, expected {expect}")
        # No archive is published: apkg 0.9 downloads each author's archive.
        # The test ones (example.invalid) are served here instead.
        if list(out.glob("*/archives/*")):
            fails.append("mkchannel published package archives")
        for f in out.glob("*/upstream/*/upstream.json"):
            doc = json.loads(f.read_bytes())
            name = doc["source"]["url"].rsplit("/", 1)[-1]
            if doc["source"]["url"].startswith("https://example.invalid/") and (uploads / name).is_file():
                doc["source"]["url"] = f"{base}/{name}"
                f.write_bytes(json.dumps(doc, ensure_ascii=False, sort_keys=True, separators=(",", ":")).encode())
        return r.stdout + r.stderr

    # 1. A system package nobody reviewed stays out of the channel.
    text = make_channels("2026-12-15")
    if "hellosys" not in text or "system-packages.toml" not in text:
        fails.append("an unreviewed system package must be left out and named")
    review_system()
    text = make_channels("2026-12-15")
    endpoint = out / TARGET
    channel = ids["channels"][TARGET]
    # 2. The same catalogue again: nothing new is signed.
    text = make_channels("2026-12-15")
    if f"{TARGET}: unchanged" not in text:
        fails.append("an unchanged catalogue must leave the channel unchanged")

    # 3. Install the application into an application root, as apkg 0.9 would
    # into SYS:Packages, and the system package into a system root.
    apps_root, sys_root = work / "roots/Packages", work / "roots/System"
    apps_root.parent.mkdir()
    for root in (apps_root, sys_root):
        run(engine, "init", root, TARGET, out / "policy.json", "--yes")
        apkg(engine, "source-add", root, "aros-packages", endpoint, channel)
    apkg(engine, "source-install", apps_root, "hello")
    if not (apps_root / "hello").is_dir():
        fails.append(f"hello: not installed as a drawer of the root: {sorted(p.name for p in apps_root.iterdir())}")
    found = sorted(str(p.relative_to(apps_root)) for p in apps_root.rglob("*") if "hello" in str(p).lower())
    print("application root:", "\n  ".join([""] + found))
    install_system(engine, sys_root, endpoint, channel, "hellosys", out / "policy.json", work)
    for p in ("C/HelloSys", "Libs/hellosys.library", "Prefs/Env-Archive/SYS/hellosys.prefs"):
        if not (sys_root / p).is_file():
            fails.append(f"hellosys: {p} not placed in the system root")
    if (sys_root / "ReadMe.txt").exists() or (sys_root / "HelloSys").exists():
        fails.append("hellosys: something outside its subdir was installed")
    if a.system_zip:
        m = tomllib.loads(a.system_manifest.read_text())
        r = install_system(engine, sys_root, endpoint, channel, m["id"], out / "policy.json", work, ok=False)
        if r.returncode:
            fails.append(f"{m['id']}: {r.stdout}{r.stderr}")
        else:
            print(f"{m['id']}: installed, " + str(sum(1 for p in sys_root.rglob('*') if p.is_file())) +
                  " files in the system root")
    roots = {}
    for name in a.real:
        m = tomllib.loads((index / "manifests" / f"{name}.toml").read_text())
        target = f"{m['arch']}-aros-{m['abi']}-{'raspi' if m['arch'] == 'aarch64' else 'native'}"
        if target not in roots:
            roots[target] = work / "roots" / f"Packages-{target}"
            run(engine, "init", roots[target], target, out / "policy.json", "--yes")
            apkg(engine, "source-add", roots[target], "aros-packages", out / target, ids["channels"][target])
        r = apkg(engine, "source-install", roots[target], m["id"], ok=False)
        if r.returncode:
            fails.append(f"{m['id']}: {r.stdout}{r.stderr}")
        else:
            print(f"{m['id']}: installed from the {target} channel")

    # The archive apkg wrote from the author's archive is the one
    # tools/upstream-pkg.py writes, byte for byte (offline copies, tests).
    for cached in sorted((work / "roots").glob("*.apkg-archives/*.pkg")):
        up = endpoint / "upstream" / cached.stem
        doc = json.loads((up / "upstream.json").read_text())
        archive = uploads / doc["source"]["url"].rsplit("/", 1)[-1]
        written = work / f"upstream-pkg-{cached.stem}.pkg"
        r = run(sys.executable, HERE / "tools/upstream-pkg.py", up, archive, written, ok=False)
        if r.returncode or written.read_bytes() != cached.read_bytes():
            fails.append(f"upstream-pkg.py {cached.stem}: not the archive apkg wrote: {r.stdout}{r.stderr}")
        else:
            print(f"upstream-pkg.py writes the archive apkg wrote: {cached.stem}")
        written.unlink(missing_ok=True)

    # 4. A root that trusts only the application authority refuses the
    # system package: application publishers have no system permission.
    narrow = work / "roots/Narrow"
    run(engine, "init", narrow, TARGET, out / "policy-apps.json", "--yes")
    apkg(engine, "source-add", narrow, "aros-packages", endpoint, channel, ok=False)
    r = install_system(engine, narrow, endpoint, channel, "hellosys", out / "policy-apps.json", work, ok=False)
    if r.returncode == 0:
        fails.append("a root without the system authority installed a system package")
    else:
        print("root without the system authority: hellosys refused:",
              (r.stdout + r.stderr).strip().splitlines()[-1])

    # 5. A new revision of both: the edited configuration stays, the rest is
    # replaced. The system review names the archive bytes, so the new one
    # is left out until it is reviewed again.
    (sys_root / "Prefs/Env-Archive/SYS/hellosys.prefs").write_text("greeting=edited\n")
    (apps_root / "hello").exists() and [p for p in (apps_root / "hello").rglob("Prefs")] and \
        [p.write_text("colour=red\n") for p in (apps_root / "hello").rglob("Prefs")]
    hello2 = zip_of(uploads / "hello-1.0-r2.zip", [
        ("Hello/", b""), ("Hello/Hello", elf(text=b"Hello2")), ("Hello/Hello.info", b"\xe3\x10" + b"\0" * 76),
        ("Hello/ReadMe", b"Hello again\n"), ("Hello/Prefs", b"colour=blue\n"), ("Hello.info", b"\xe3\x10" + b"\0" * 76)])
    hellosys2 = zip_of(uploads / "hellosys-1.0-r2.zip", [
        ("HelloSys/", b""), ("HelloSys/C/", b""), ("HelloSys/C/HelloSys", elf(text=b"HelloSys2")),
        ("HelloSys/Prefs/", b""), ("HelloSys/Prefs/Env-Archive/", b""), ("HelloSys/Prefs/Env-Archive/SYS/", b""),
        ("HelloSys/Prefs/Env-Archive/SYS/hellosys.prefs", b"greeting=hello again\n")])
    submit(author_files({**app, "revision": 2}, hello2, "hello2"), hello2, "https://example.invalid/hello-1.0-r2.zip")
    submit(author_files({**sysm, "revision": 2}, hellosys2, "hellosys2"), hellosys2,
           "https://example.invalid/hellosys-1.0-r2.zip")
    text = make_channels("2026-12-16")
    if "hellosys" not in text:
        fails.append("a new system archive must wait for its own review")
    if "kept hellosys 1.0 revision 1" not in text:
        fails.append("the reviewed build must stay in the channel while the new one waits")
    review_system()
    make_channels("2026-12-16")
    apkg(engine, "source-install", apps_root, "hello")
    install_system(engine, sys_root, endpoint, channel, "hellosys", out / "policy.json", work)
    prefs = (sys_root / "Prefs/Env-Archive/SYS/hellosys.prefs").read_text()
    if prefs != "greeting=edited\n":
        fails.append(f"hellosys upgrade: the edited configuration was replaced: {prefs!r}")
    if (sys_root / "Libs/hellosys.library").exists():
        fails.append("hellosys upgrade: a file the new version dropped is still there")
    if b"HelloSys2" not in (sys_root / "C/HelloSys").read_bytes():
        fails.append("hellosys upgrade: C/HelloSys was not replaced")
    head = (endpoint / "current").read_text().strip()
    for e in json.loads((endpoint / "snapshots" / head / "channel.json").read_bytes())["body"]["entries"]:
        body = e["descriptor"]["body"]
        if body["name"] in ("hello", "hellosys") and e.get("publication", {}).get("first_added") != "2026-12-15":
            fails.append(f"{body['name']} revision {body['revision']}: first_added "
                         f"{e.get('publication')}, expected the first day, 2026-12-15")
    show = run(engine, "list", sys_root, ok=False).stdout + run(engine, "list", apps_root, ok=False).stdout
    print(show.strip())
    for line in ("hellosys", "hello"):
        if line not in show:
            fails.append(f"{line} not listed after the upgrade")
    news = run(engine, "recent", apps_root, endpoint, channel, ok=False)
    print((news.stdout + news.stderr).strip()[:600])


if __name__ == "__main__":
    main()
