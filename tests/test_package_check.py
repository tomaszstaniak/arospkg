"""apkg-pack check --manifest and submit --manifest: a manifest kept apart
from an archive the author already publishes, kind = "system" with config,
the numbered report and the installation preview; the catalogue's own
check (ci_check_index.py) giving the same verdict, refusing a system
package nobody reviewed, and mkindex.py leaving system packages out of the
files apkg 0.8 reads. Host only."""
import hashlib, io, json, os, shutil, struct, subprocess, sys, tempfile, zipfile
from pathlib import Path

HERE = Path(__file__).resolve().parents[1]
PACK = [sys.executable, str(HERE / "tools/apkg-pack")]
fails = []


def run(*args):
    r = subprocess.run(PACK + [str(a) for a in args], capture_output=True, text=True)
    return r.returncode, r.stdout + r.stderr


def elf(machine=62):
    h = bytearray(64); h[:4] = b"\x7fELF"; h[4] = 2; h[5] = 1; h[18:20] = machine.to_bytes(2, "little")
    return bytes(h)


def zipped(members):
    b = io.BytesIO()
    with zipfile.ZipFile(b, "w") as z:
        for n, data in members:
            z.writestr(n, data)
    return b.getvalue()


def toml(fields):
    return "".join(f"{k} = {json.dumps(v)}\n" for k, v in fields.items())


SYSTEM = zipped([("C/", b""), ("C/Tool", elf()), ("Libs/", b""), ("Libs/old.library", elf(3)),
                 ("Prefs/", b""), ("Prefs/Env-Archive/", b""), ("Prefs/Env-Archive/SYS/", b""),
                 ("Prefs/Env-Archive/SYS/Tool.prefs", b"x=1\n")])
SYS_M = {"id": "systool", "version": "1.0", "revision": 1, "summary": "A system tool", "kind": "system",
         "arch": "x86_64", "abi": "v1", "depends_checked": True, "config": ["Prefs/Env-Archive/SYS/Tool.prefs"]}
APP = zipped([("Demo/", b""), ("Demo/Demo", elf()), ("Demo/ReadMe", b"hi\n"), ("Demo.info", b"icon")])
APP_M = {"id": "demo", "version": "2.0", "kind": "app", "arch": "x86_64", "abi": "v11", "subdir": "Demo",
         "icon": "Demo.info", "depends": [], "depends_checked": True}

with tempfile.TemporaryDirectory() as d:
    d = Path(d)
    (d / "sys.zip").write_bytes(SYSTEM)
    (d / "app.zip").write_bytes(APP)

    # A system package: ok, measured, previewed on the system volume.
    (d / "sys.toml").write_text(toml(SYS_M))
    code, out = run("check", "--manifest", d / "sys.toml", d / "sys.zip")
    sha = hashlib.sha256(SYSTEM).hexdigest()
    if code or f"sha256    {sha}" not in out or "SYS:C/Tool" not in out \
            or "(ENVARC:SYS/Tool.prefs)" not in out or "x86_64-aros-v1-native" not in out:
        fails.append(f"system package: {code} {out}")
    if "for another CPU" not in out:
        fails.append(f"a system package may hold files for another CPU, and the report says so: {out}")

    # An application with no .arospkg/manifest.toml in its archive.
    (d / "app.toml").write_text(toml(APP_M))
    code, out = run("check", "--manifest", d / "app.toml", d / "app.zip")
    if code or "SYS:Packages/demo/Demo/ReadMe" not in out or "SYS:Packages/demo/Demo.info" not in out:
        fails.append(f"application: {code} {out}")

    # A member stored with a Latin-1 name (no UTF-8 flag), as Amiga packers
    # write them: apkg 0.8 installs it, apkg 1.0 cannot carry it, and the
    # report shows the name read as Latin-1, not as ZIP's CP437 default.
    latin = APP.replace(b"Demo/ReadMe", b"Demo/R\xe9adMe")
    (d / "latin.zip").write_bytes(latin)
    code, out = run("check", "--manifest", d / "app.toml", d / "latin.zip")
    if code or "1 member name(s) apkg 1.0 cannot carry" not in out or "'Demo/R\u00e9adMe'" not in out \
            or "[[leave_out]]" not in out:
        fails.append(f"a Latin-1 member name: a note naming it as Latin-1, no problem: {code} {out}")
    code, out = run("check", "--manifest", d / "app.toml", d / "app.zip")
    if "cannot carry" in out:
        fails.append(f"ASCII names need no note: {out}")

    # Every problem numbered, with where and how to fix it.
    bad = {**SYS_M, "id": "SysTool", "abi": "v11", "arch": "aarch64", "icon": "x.info",
           "config": ["Prefs/Env-Archive/SYS/Missing.prefs", "C/"], "sha256": "0" * 64}
    (d / "bad.toml").write_text(toml(bad))
    code, out = run("check", "--manifest", d / "bad.toml", d / "sys.zip")
    for want in ("1. ", "2. ", "3. ", "where: bad.toml, key id", "fix:   use lowercase",
                 "aarch64 with ABI v11 is no AROS system", "icon: a system package has no drawer",
                 "fix:   remove icon", "Missing.prefs is not a file in sys.zip", "'C/' ends in '/'",
                 "sha256: the manifest says"):
        if want not in out:
            fails.append(f"numbered report lacks {want!r}: {out}")
    if code == 0:
        fails.append("a manifest with problems must fail")

    # Reserved names, an application whose programs are for another CPU.
    (d / "db.zip").write_bytes(zipped([("db/x", b"1"), (".apkg-x/y", b"2")]))
    code, out = run("check", "--manifest", d / "sys.toml", d / "db.zip")
    if code == 0 or "reserved for apkg" not in out:
        fails.append(f"reserved system names: {out}")
    (d / "arm.zip").write_bytes(zipped([("Demo/Demo", elf(183)), ("Demo.info", b"icon")]))
    code, out = run("check", "--manifest", d / "app.toml", d / "arm.zip")
    if code == 0 or "no program for x86_64" not in out:
        fails.append(f"application built for another CPU: {out}")

    # A system path in config is relative to the system volume, and the fix says so.
    (d / "abs.toml").write_text(toml({**SYS_M, "config": ["SYS:Prefs/Env-Archive/SYS/Tool.prefs"]}))
    code, out = run("check", "--manifest", d / "abs.toml", d / "sys.zip")
    if code == 0 or "relative to the system volume, without SYS:" not in out or "relative to the drawer" in out:
        fails.append(f"config naming SYS: in a system package: {out}")

    # An existing LHA archive (as on AROS Archives or Aminet), no manifest
    # inside: its members, their unpacked sizes, and a clear word when the
    # lha command (lhasa) is missing.
    def lha(members):
        out = b""
        dos = ((2026 - 1980) << 25) | (1 << 21) | (1 << 16)  # 2026-01-01 00:00
        for name, data in members:
            body = (b"-lh0-" + struct.pack("<III", len(data), len(data), dos) + bytes([0x20, 1, len(name)])
                    + name + struct.pack("<H", 0) + b"A" + struct.pack("<H", 0))
            out += bytes([len(body), sum(body) & 0xFF]) + body + data
        return out + b"\0"
    (d / "app.lha").write_bytes(lha([(b"Demo/Demo", elf()), (b"Demo/ReadMe", b"hi\n"),
                                     (b"Demo.info", b"icon")]))
    if shutil.which("lha"):
        code, out = run("check", "--manifest", d / "app.toml", d / "app.lha")
        if code or "SYS:Packages/demo/Demo/ReadMe" not in out or f"2 files, {64 + 3} bytes unpacked" not in out:
            fails.append(f"application in an LHA archive: {code} {out}")
    else:
        print("note: lha (lhasa) is not installed; the LHA listing was not tested")
    r = subprocess.run(PACK + ["check", "--manifest", str(d / "app.toml"), str(d / "app.lha")],
                       capture_output=True, text=True, env={**os.environ, "PATH": str(d / "no-such-dir")})
    if r.returncode == 0 or "install lhasa" not in r.stdout:
        fails.append(f"an LHA without lhasa: {r.stdout}{r.stderr}")

    # submit --manifest: the catalogue entry from the separate manifest.
    index = d / "index"
    (index / "manifests").mkdir(parents=True)
    code, out = run("submit", "https://example.invalid/sys.zip", "--manifest", d / "sys.toml",
                    "--use-local-copy", d / "sys.zip", "--index", index, "--dry-run")
    if code or "manifests/systool.x86_64.v1.toml" not in out or "submit/systool-x86_64-v1-1.0-r1" not in out \
            or f'sha256          = "{sha}"' not in out or "nothing sent" not in out:
        fails.append(f"submit --manifest --dry-run: {out}")
    if any((index / "manifests").iterdir()):
        fails.append("a dry run wrote a file")
    code, out = run("submit", "https://example.invalid/sys.zip", "--manifest", d / "sys.toml",
                    "--use-local-copy", d / "sys.zip", "--index", index)
    written = index / "manifests/systool.x86_64.v1.toml"
    if code or not written.is_file() or "kept apart from the archive" not in written.read_text():
        fails.append(f"submit --manifest: {out}")
    code, out = run("submit", "https://example.invalid/other.zip", "--manifest", d / "bad.toml",
                    "--use-local-copy", d / "sys.zip", "--index", index, "--dry-run")
    if code == 0 or "Nothing submitted" not in out:
        fails.append(f"submit of a manifest with problems: {out}")
    # An address that cannot be downloaded: one line that says so, no traceback.
    code, out = run("submit", "https://127.0.0.1:9/sys.zip", "--manifest", d / "sys.toml", "--index", index,
                    "--dry-run")
    if code == 0 or "cannot be downloaded" not in out or "Traceback" in out:
        fails.append(f"submit of an address that cannot be downloaded: {out}")

    # The catalogue: system packages are not in the files apkg 0.8 reads.
    (index / "manifests/demo.x86_64.v11.toml").write_text(toml({
        "status": "approved", **APP_M, "url": "https://example.invalid/app.zip", "size": len(APP),
        "sha256": hashlib.sha256(APP).hexdigest()}))
    r = subprocess.run([sys.executable, str(HERE / "tools/mkindex.py"), "--manifests", str(index / "manifests"),
                        "--out-dir", str(d / "out"), "--no-archive-check"], capture_output=True, text=True)
    v3 = json.loads((d / "out/index-v3.json").read_text()) if (d / "out/index-v3.json").is_file() else {}
    ids = [p["id"] for p in v3.get("packages", [])]
    if r.returncode or ids != ["demo"] or "AROS Packages channel only" not in r.stdout:
        fails.append(f"mkindex and a system package: {ids} {r.stdout}{r.stderr}")

    # The pull request check: the same report, and a system package needs
    # its review in system-packages.toml.
    def git(*args):
        subprocess.run(["git", "-c", "user.name=t", "-c", "user.email=t@t", *args], cwd=index, check=True,
                       capture_output=True)
    written.unlink()
    git("init", "-q"); git("add", "-A"); git("commit", "-qm", "base"); git("tag", "base")
    run("submit", "https://example.invalid/sys.zip", "--manifest", d / "sys.toml",
        "--use-local-copy", d / "sys.zip", "--index", index)
    git("add", "-A"); git("commit", "-qm", "systool")

    def ci():
        r = subprocess.run([sys.executable, str(HERE / "tools/ci_check_index.py"), str(index), "--base", "base",
                            "--use-local-copies", str(d), "--cache", str(d / "cache")], capture_output=True, text=True)
        return r.returncode, r.stdout + r.stderr
    code, out = ci()
    if code == 0 or "system-packages.toml" not in out or f'sha256 = "{sha}"' not in out:
        fails.append(f"an unreviewed system package must fail the check and say how it is reviewed: {out}")
    (index / "system-packages.toml").write_text(
        f'[[package]]\nid = "systool"\narch = "x86_64"\nabi = "v1"\nsha256 = "{sha}"\n')
    git("add", "-A"); git("commit", "-qm", "review")
    code, out = ci()
    if code or "system package, for the maintainer's review" not in out or "SYS:C/Tool" not in out:
        fails.append(f"a reviewed system package passes, with its paths shown: {out}")

if fails:
    print("\n".join(fails))
    sys.exit(1)
print("PACKAGE CHECK: external manifests, system packages, numbered problems, previews, catalogue rules")
