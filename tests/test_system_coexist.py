#!/usr/bin/env python3
"""A system package from AROS Packages beside the system's own package, on
the host: throwaway keys, a small signed aros-base in a channel of its own
(as a distribution publishes it), a catalogue with one system package, the
AROS Packages channel mkchannel.py makes from it, and apkg 0.9's command
line on temporary roots.

    tests/test_system_coexist.py --engine-source APKG-FUSION
        [--system-zip ZIP --system-manifest TOML] [--base-maker SCRIPT] [--keep DIR]

Without --system-zip a small package laid out like Eleven is used: files in
System/<name>/, its startup in System/<name>/S/Package-Startup and its
ENVARC:SYS/Packages entry as configuration. --system-zip takes an author's
ZIP with the manifest kept apart (as apkg-pack check --manifest takes it);
revision 2 and 3 are made from a copy of it, the author's file is not
changed. --base-maker is aros-snapshots' scripts/make-system-channel.py;
without it the same package is built here with apkg-fusion's tools.

Checked: the author path (check, submit), the review gate, installing into
a root that holds aros-base with channel-update, no file owned by both,
per-file ownership and verify, source-install and remove refused, an
update of the system package alone (staged with system-stage and applied
with system-boot) that keeps an edited configuration file and a file the
user added beside its files, a file aros-base owns refused as a conflict
(also with --takeover), an aros-base update that leaves the package intact,
an aros-base that would list the package's configuration refused, and an
offline install from a mirror into a disk that apkg did not manage yet.
Nothing here signs with a real key or publishes anything. Exit 1 on any
failure.
"""
import argparse
import hashlib
import io
import json
import shutil
import subprocess
import sys
import tempfile
import tomllib
import zipfile
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
from test_channel_e2e import elf, manifest_text, run, serve, zip_of  # noqa: E402

HERE = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(HERE / "tools"))
import mkchannel  # noqa: E402

TARGET = "x86_64-aros-v1-native"
fails = []


def check(cond, what):
    print(("ok    " if cond else "FAIL  ") + what)
    if not cond:
        fails.append(what)
    return cond


def files_of(root, skip=(".apkg",)):
    """{relative path: sha256} of the regular files under root, apkg's own
    records left out."""
    out = {}
    for p in sorted(root.rglob("*")):
        rel = p.relative_to(root).as_posix()
        if p.is_file() and rel.split("/")[0] not in skip:
            out[rel] = hashlib.sha256(p.read_bytes()).hexdigest()
    return out


def base_tree(tree, version):
    """A tiny system: commands, a library, a class, ENVARC with one package
    entry of its own (Developer, as mainline has), S:Package-Startup."""
    files = {
        "C/Dir": elf(text=b"Dir " + version.encode()), "C/Copy": elf(text=b"Copy"),
        "Libs/asl.library": elf(text=b"asl.library"), "Classes/Zune/Busy.mcc": elf(text=b"Busy.mcc"),
        "Prefs/Env-Archive/SYS/Packages/Developer": b"SYS:Developer\n",
        "Prefs/Env-Archive/SYS/locale.prefs": b"FORM locale\n",
        "S/Package-Startup": b"; the system's own package startup\n", "S/Startup-Sequence": b"; startup\n",
    }
    if tree.exists():
        shutil.rmtree(tree)
    for n, d in files.items():
        (tree / n).parent.mkdir(parents=True, exist_ok=True)
        (tree / n).write_bytes(d)
    return tree


def make_base(a, src, engine, tree, version, keys, channel):
    """aros-base VERSION from TREE into CHANNEL, signed with KEYS: what
    aros-snapshots' make-system-channel.py does for a snapshot."""
    if a.base_maker:
        out = run(sys.executable, a.base_maker, "--tree", tree, "--version", version, "--apkg-source", src,
                  "--keys", keys, "--channel", channel).stdout
        return json.loads(out.strip().splitlines()[-1])["channel_id"]
    keys.mkdir(parents=True, exist_ok=True)
    ids = keys / "identities.json"
    if not ids.exists():
        run(engine, "keygen", keys / "author.key")
        run(engine, "keygen", keys / "channel.key")
        ids.write_text(json.dumps({"authority": hashlib.sha256(str(keys).encode()).hexdigest()[:32],
                                   "channel": hashlib.sha256(str(channel).encode()).hexdigest()[:32]}))
    ident = json.loads(ids.read_text())
    pub = lambda k: json.loads(run(engine, "key-public", k).stdout)["public_key"]  # noqa: E731
    policy = {"body": {"authorities": [{"id": ident["authority"], "permissions": ["system"],
                                        "keys": [{"algorithm": "ed25519", "public_key": pub(keys / "author.key")}]}],
                       "channels": [{"id": ident["channel"],
                                     "keys": [{"algorithm": "ed25519", "public_key": pub(keys / "channel.key")}]}]},
              "format": "apkg-json-1", "requires": [], "schema": "1", "type": "policy"}
    (keys / "policy.json").write_text(json.dumps(policy, sort_keys=True, separators=(",", ":")))
    names = sorted(p.relative_to(tree).as_posix() for p in tree.rglob("*") if p.is_file())
    config = [n for n in names if n.startswith("Prefs/Env-Archive/")]
    with tempfile.TemporaryDirectory(dir=channel.parent) as w:
        w = Path(w)
        shutil.copytree(tree, w / "Sys")
        (w / "Sys.arospkg.toml").write_text(
            f'id = "aros-base"\nversion = "{version}"\nrevision = 1\nsummary = "AROS system files"\n'
            f'category = "System"\nlicense = "APL"\nkind = "system"\narch = "x86_64"\nabi = "v1"\n'
            f'depends_checked = true\nconfig = {json.dumps(config)}\n')
        pkg = w / "aros-base.pkg"
        run(sys.executable, src / "tools/apkg-build", w / "Sys", "--output", pkg, "--sign", keys / "author.key",
            "--authority", ident["authority"], "--runtime", "native", "--engine", engine)
        run(sys.executable, src / "tools/apkg-channel", pkg, "--directory", channel, "--id", ident["channel"],
            "--sign", keys / "channel.key", "--engine", engine)
    return ident["channel"]


def merged_policy(tool, *files):
    """One policy that trusts every authority and channel of FILES, in the
    engine's order (as make-distribution.py merges a distribution's trust)."""
    out = None
    for f in files:
        p = json.loads(Path(f).read_bytes())
        if out is None:
            out = p
            continue
        for kind in ("authorities", "channels"):
            have = {e["id"] for e in out["body"][kind]}
            out["body"][kind] += [e for e in p["body"][kind] if e["id"] not in have]
    for kind in ("authorities", "channels"):
        out["body"][kind].sort(key=lambda e: e["id"])
    return tool.encode(out)


def synthetic_package(path):
    """A system package laid out like Eleven, with its own Package-Startup
    and ENVARC:SYS/Packages entry."""
    zip_of(path, [
        ("Prefs/", b""), ("Prefs/Env-Archive/", b""), ("Prefs/Env-Archive/SYS/", b""),
        ("Prefs/Env-Archive/SYS/Packages/", b""), ("Prefs/Env-Archive/SYS/Packages/EmuT", b"SYS:System/EmuT\n"),
        ("System/", b""), ("System/EmuT/", b""), ("System/EmuT/S/", b""),
        ("System/EmuT/S/Package-Startup", b'Assign "EmuT:" ""\nAssign "LIBST:" "EmuT:Libs"\n'),
        ("System/EmuT/Libs/", b""), ("System/EmuT/Libs/emut.library", elf(text=b"emut.library")),
        ("System/EmuT/Libs/emut.library.dbg", b"debug\n"),
        ("System/EmuT/C/", b""), ("System/EmuT/C/EmuTool", elf(text=b"EmuTool"))])
    return {"id": "emut", "version": "0.1", "revision": 1, "summary": "Test system package laid out like Eleven",
            "category": "emulation", "arch": "x86_64", "abi": "v1", "kind": "system", "depends_checked": True,
            "config": ["Prefs/Env-Archive/SYS/Packages/EmuT"]}


def revised(src_zip, dest, m, extra=()):
    """A copy of the author's ZIP with a comment added to each
    Package-Startup, each default configuration file's last line break
    added or removed, the first .dbg file dropped, and EXTRA members added."""
    prefix = (m.get("subdir", "").strip("/") + "/") if m.get("subdir") else ""
    configs = {prefix + c for c in m.get("config", [])}
    dropped = None
    with zipfile.ZipFile(src_zip) as zin, zipfile.ZipFile(dest, "w", zipfile.ZIP_DEFLATED) as zout:
        for info in zin.infolist():
            data = zin.read(info)
            if dropped is None and info.filename.endswith(".dbg"):
                dropped = info.filename
                continue
            if info.filename.endswith("/S/Package-Startup"):
                data = data + b"; revision 2\n"
            elif info.filename in configs:
                # The same setting in other bytes: an ENVARC variable is read
                # whole, so a comment line would change its value.
                data = data[:-1] if data.endswith(b"\n") else data + b"\n"
            zout.writestr(info, data)
        for name, data in extra:
            zout.writestr(prefix + name, data)
    return dropped[len(prefix):] if dropped else None


def apkg_ok(engine, *args):
    r = run(engine, *args, ok=False)
    return r.returncode, (r.stdout + r.stderr).strip()


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--engine-source", required=True, type=Path)
    ap.add_argument("--system-zip", type=Path)
    ap.add_argument("--system-manifest", type=Path)
    ap.add_argument("--base-maker", type=Path, help="aros-snapshots' scripts/make-system-channel.py")
    ap.add_argument("--keep", type=Path, help="work here and leave it (default: a temporary directory)")
    a = ap.parse_args()
    if bool(a.system_zip) != bool(a.system_manifest):
        sys.exit("--system-zip and --system-manifest go together")
    src = a.engine_source.resolve()
    engine = src / "build/apkg"
    if not engine.is_file():
        sys.exit(f"{engine}: build it first (make -C {src} build/apkg)")
    work = a.keep.resolve() if a.keep else Path(tempfile.mkdtemp(prefix="system-coexist-"))
    if a.keep:
        if work.exists():
            sys.exit(f"{work} exists; give a new directory")
        work.mkdir(parents=True)
    try:
        (work / "uploads").mkdir()
        with serve(work / "uploads") as base:
            mirror = scenario(a, src, engine, work, base)
        offline(engine, work, mirror)
    finally:
        if not a.keep:
            shutil.rmtree(work, ignore_errors=True)
    if fails:
        print("\n".join(["", "FAILED:"] + fails))
        sys.exit(1)
    print("SYSTEM COEXIST: a reviewed system package installs beside aros-base, updates on its own, "
          "keeps the user's files and refuses what aros-base owns")


def scenario(a, src, engine, work, base):
    tool = mkchannel.load_channel_tool(src)
    uploads, index, out = work / "uploads", work / "index", work / "channels"
    (index / "manifests").mkdir(parents=True)
    run("bash", HERE / "tools/make-channel-keys.sh", src, work / "keys")
    ids = json.loads((work / "keys/identities.json").read_text())
    chan = ids["channels"][TARGET]

    # The system package as its author publishes it: a ZIP and a manifest
    # kept apart.
    if a.system_zip:
        m = tomllib.loads(a.system_manifest.read_text())
        zip1 = uploads / a.system_zip.name
        shutil.copy(a.system_zip, zip1)
    else:
        zip1 = uploads / "emut-0.1.zip"
        m = synthetic_package(zip1)
    name = m["id"]
    prefix = (m.get("subdir", "").strip("/") + "/") if m.get("subdir") else ""
    with zipfile.ZipFile(zip1) as z:
        listed = sorted(n[len(prefix):] for n in z.namelist() if n.startswith(prefix) and not n.endswith("/"))
    configs = m.get("config", [])

    def author(mm, z, tag):
        f = work / f"{tag}.toml"
        f.write_text(manifest_text(mm))
        r = run(sys.executable, HERE / "tools/apkg-pack", "check", "--manifest", f, z, ok=False)
        check(r.returncode == 0, f"{tag}: apkg-pack check --manifest")
        r = run(sys.executable, HERE / "tools/apkg-pack", "submit", f"https://example.invalid/{z.name}",
                "--manifest", f, "--index", index, "--use-local-copy", z, ok=False)
        check(r.returncode == 0, f"{tag}: apkg-pack submit into the test catalogue")
        if r.returncode:
            print(r.stdout + r.stderr)

    def review():
        rows = []
        for f in sorted((index / "manifests").glob("*.toml")):
            mm = tomllib.loads(f.read_text())
            if mm.get("kind") == "system":
                rows.append(f'[[package]]\nid = "{mm["id"]}"\narch = "{mm["arch"]}"\nabi = "{mm["abi"]}"\n'
                            f'sha256 = "{mm["sha256"]}"\n')
        (index / "system-packages.toml").write_text("\n".join(rows))

    def channels(day):
        r = run(sys.executable, HERE / "tools/mkchannel.py", "--index", index, "--engine-source", src,
                "--keys", work / "keys", "--out", out, "--cache", work / "cache", "--published-on", day,
                "--use-local-copies", uploads, ok=False)
        if r.returncode:
            fails.append(f"mkchannel exit {r.returncode}: {r.stdout}{r.stderr}")
        # apkg 0.9 downloads the author's archive; the test ones from here.
        for f in out.glob("*/upstream/*/upstream.json"):
            doc = json.loads(f.read_bytes())
            n = doc["source"]["url"].rsplit("/", 1)[-1]
            if doc["source"]["url"].startswith("https://example.invalid/"):
                doc["source"]["url"] = f"{base}/{n}"
                f.write_bytes(json.dumps(doc, ensure_ascii=False, sort_keys=True, separators=(",", ":")).encode())
        return r.stdout + r.stderr

    author(m, zip1, f"{name}-r1")
    text = channels("2026-12-16")
    check(name in text and "system-packages.toml" in text, f"{name} r1 left out until it is reviewed")
    review()
    channels("2026-12-16")
    endpoint = out / TARGET

    # aros-base 1 in its own channel, and the policy of a system that trusts
    # its distribution and the AROS Packages system authority.
    bkeys, bchan = work / "base-keys", work / "base-channel"
    base_id = make_base(a, src, engine, base_tree(work / "base-tree", "1"), "20261216", bkeys, bchan)
    policy = work / "policy.json"
    policy.write_bytes(merged_policy(tool, bkeys / "policy.json", out / "policy.json"))
    root = work / "roots/System"
    root.parent.mkdir()
    rc, txt = apkg_ok(engine, "channel-update", root, bchan, base_id, "aros-base", "--policy", policy,
                      "--target", TARGET, "--yes")
    check(rc == 0, "aros-base 1 installed into a new system root with channel-update --target")
    base_files = files_of(root)

    # 1. Install with channel-update, as from a boot ISO.
    rc, txt = apkg_ok(engine, "channel-update", root, endpoint, chan, name, "--policy", policy, "--yes")
    check(rc == 0, f"{name} r1 installed with channel-update beside aros-base" + ("" if rc == 0 else f": {txt}"))
    now = files_of(root)
    placed = sorted(set(now) - set(base_files))
    check(placed == listed, f"{name}: exactly its {len(listed)} files placed, at their paths relative to SYS:")
    check(all(now[p] == base_files[p] for p in base_files), "aros-base files unchanged by the install")
    folded = {p.lower() for p in base_files}
    check(not [p for p in listed if p.lower() in folded], f"no file is listed by both {name} and aros-base")
    rc, lst = apkg_ok(engine, "list", root)
    check(rc == 0 and "aros-base" in lst and name in lst, "list shows aros-base and " + name)
    print("  " + lst.replace("\n", "\n  "))
    rc, inf = apkg_ok(engine, "info", root, name)
    check(rc == 0, f"info {name}")
    print("  " + "\n  ".join(ln for ln in inf.splitlines() if ln.split(" ")[0] in
                                ("id", "installedrevision", "kind", "authority", "files", "directories")))
    owned = {}
    for n in (name, "aros-base"):
        rc, v = apkg_ok(engine, "verify", root, n)
        check(rc == 0, f"verify {n} after the install")
        owned[n] = {ln.split(" ", 1)[1].split(" [")[0] for ln in v.splitlines()
                    if ln.split(" ")[0] in ("ok", "changed", "edited", "missing") and " " in ln
                    and not ln.split(" ", 1)[1].isdigit()}
    check(set(listed) <= owned[name] and not (owned[name] & set(base_files)),
          f"verify {name} names each of its files and none of aros-base's (per-file ownership)")

    # 2. What apkg refuses for a system package.
    rc, txt = apkg_ok(engine, "source-add", root, "AROS Packages", endpoint, chan, "--yes")
    check(rc == 0, "AROS Packages added as a source of the system root")
    rc, txt = apkg_ok(engine, "source-install", root, name, "--yes")
    check(rc != 0, f"source-install {name} refused (system packages come only from channel-update or "
          f"the system source): {txt.splitlines()[-1] if txt else ''}")
    rc, txt = apkg_ok(engine, "remove", root, name)
    check(rc != 0, f"remove {name} refused: {txt.splitlines()[-1] if txt else ''}")

    # 3. The user edits the configuration and adds a library beside the
    # package's files; revision 2 changes files and drops one.
    cfg = configs[0] if configs else None
    if cfg:
        (root / cfg).write_bytes((root / cfg).read_bytes() + b"; edited by the user\n")
    libdir = sorted({str(Path(p).parent) for p in listed if "/Libs" in "/" + p} or {str(Path(listed[0]).parent)})[0]
    user_lib = Path(libdir) / "user-added.library"
    (root / user_lib).write_bytes(elf(text=b"user-added.library"))
    edited = files_of(root)
    zip2 = uploads / (zip1.stem + "-r2.zip")
    dropped = revised(zip1, zip2, m)
    author({**m, "revision": 2}, zip2, f"{name}-r2")
    text = channels("2026-12-17")
    check(f"kept {name}" in text, f"{name} r2 waits for its review; r1 stays in the channel")
    review()
    channels("2026-12-17")

    # Update the package alone: staged while the system runs, applied from
    # another boot (system-boot), as PkgManager would need it.
    stage = work / "Update"
    stage.mkdir()
    rc, txt = apkg_ok(engine, "system-stage", root, stage, chan, name, endpoint)
    check(rc == 0 and "system=staged" in txt, f"system-stage {name} r2" + ("" if rc == 0 else f": {txt}"))
    check(files_of(root) == edited, "staging changed nothing in the root")
    rc, txt = apkg_ok(engine, "system-boot", root, stage, chan, name, "--policy", policy, "--yes")
    check(rc == 0 and "system=applied" in txt, f"system-boot applied {name} r2" + ("" if rc == 0 else f": {txt}"))
    after = files_of(root)
    if cfg:
        check(after.get(cfg) == edited[cfg], f"edited configuration {cfg} kept")
    for other in configs[1:]:
        check(after.get(other) != edited.get(other), f"unedited configuration {other} takes the new default")
    check(after.get(str(user_lib)) == edited[str(user_lib)], f"user file {user_lib} beside the package kept")
    starts = [p for p in listed if p.endswith("/S/Package-Startup")]
    check(all(after.get(p) != edited.get(p) for p in starts), "changed Package-Startup files replaced")
    if dropped:
        check(dropped not in after, f"{dropped}, dropped by r2, deleted")
    check(all(after.get(p) == base_files[p] for p in base_files), "aros-base files unchanged by the update")
    rc, _ = apkg_ok(engine, "verify", root, "aros-base")
    check(rc == 0, "aros-base verifies after the update of " + name)
    rc, txt = apkg_ok(engine, "info", root, name)
    check("installedrevision 2" in txt, f"{name} is at revision 2")

    # The offline path: a mirror of revision 2 made while the network is up,
    # used after the server has stopped (offline() below).
    mirror = work / "mirror"
    rc, txt = apkg_ok(engine, "channel-mirror", root, endpoint, chan, name, mirror)
    check(rc == 0, f"channel-mirror {name} r2 into a file channel" + ("" if rc == 0 else f": {txt}"))

    # 4. A revision that lists a file aros-base owns.
    zip3 = uploads / (zip1.stem + "-r3.zip")
    revised(zip1, zip3, m, extra=[("S/Package-Startup", b"; not mine\n")])
    author({**m, "revision": 3}, zip3, f"{name}-r3")
    review()
    channels("2026-12-18")
    before = files_of(root)
    for extra in ([], ["--takeover"]):
        rc, txt = apkg_ok(engine, "channel-update", root, endpoint, chan, name, "--policy", policy, *extra, "--yes")
        check(rc != 0 and "S/Package-Startup" in txt,
              f"r3 listing aros-base's S/Package-Startup refused{' with --takeover' if extra else ''}: "
              f"{txt.splitlines()[-1] if txt else ''}")
    check(files_of(root) == before, "nothing changed by the refused r3")

    # 5. aros-base 2 with the package installed; aros-base 3 that would
    # list the package's configuration file.
    tree2 = base_tree(work / "base-tree", "2")
    (tree2 / "Libs/new.library").write_bytes(elf(text=b"new.library"))
    make_base(a, src, engine, tree2, "20261217", bkeys, bchan)
    mine = {p: h for p, h in files_of(root).items() if p in listed or p == str(user_lib) or p == cfg}
    rc, txt = apkg_ok(engine, "channel-update", root, bchan, base_id, "aros-base", "--policy", policy, "--yes")
    check(rc == 0, "aros-base 2 installed over aros-base 1" + ("" if rc == 0 else f": {txt}"))
    after = files_of(root)
    check((root / "Libs/new.library").is_file(), "aros-base 2 placed its new file")
    check(all(after.get(p) == h for p, h in mine.items()),
          f"{name}'s files, its edited configuration and the user's file intact after aros-base 2")
    rc, _ = apkg_ok(engine, "verify", root, name)
    check(rc == 0, f"{name} verifies after the aros-base update")
    if cfg:
        tree3 = base_tree(work / "base-tree", "3")
        (tree3 / cfg).write_bytes(b"SYS:Elsewhere\n")
        make_base(a, src, engine, tree3, "20261218", bkeys, bchan)
        for extra in ([], ["--takeover"]):
            rc, txt = apkg_ok(engine, "channel-update", root, bchan, base_id, "aros-base", "--policy", policy,
                              *extra, "--yes")
            check(rc != 0 and cfg in txt, f"aros-base listing {cfg} refused{' with --takeover' if extra else ''}: "
                  f"{txt.splitlines()[-1] if txt else ''}")
        check(files_of(root).get(cfg) == mine[cfg], f"{cfg} unchanged")

    return {"mirror": mirror, "policy": policy, "chan": chan, "name": name, "zip": zip1,
            "listed": [p for p in listed if p != dropped], "apps_policy": out / "policy-apps.json",
            "prefix": prefix, "config": cfg}


def offline(engine, work, mm):
    """With no server: the mirror into a disk apkg did not manage yet, as
    from a boot ISO with the installed disk attached; then into a disk where
    the user had unpacked the package's ZIP by hand and edited its
    configuration."""
    mirror, name, policy, chan = mm["mirror"], mm["name"], mm["policy"], mm["chan"]

    def update(root, *extra):
        return apkg_ok(engine, "channel-update", root, mirror, chan, name, "--policy", policy, "--target", TARGET,
                       *extra, "--yes")

    plain = base_tree(work / "roots/Plain", "1")
    before = files_of(plain)
    rc, txt = update(plain)
    check(rc == 0, f"offline: {name} installed from the mirror into an unmanaged disk with --target"
          + ("" if rc == 0 else f": {txt}"))
    after = files_of(plain)
    check(sorted(set(after) - set(before)) == mm["listed"], "offline: exactly its files placed")
    check(all(after[p] == h for p, h in before.items()), "offline: the files already on the disk unchanged")
    rc, lst = apkg_ok(engine, "list", plain)
    check(rc == 0 and name in lst and "aros-base" not in lst,
          f"offline: the disk lists {name} only; the other system files stay unowned")
    rc, txt = update(plain)
    check(rc == 0 and files_of(plain) == after, "offline: the same command again changes nothing")

    # A disk apkg manages under a policy of its own: the command needs that
    # policy, and that policy must trust the system authority.
    narrow = work / "roots/Narrow"
    run(engine, "init", narrow, TARGET, mm["apps_policy"], "--yes")
    rc, txt = update(narrow)
    check(rc != 0, f"offline: a root with another policy refused: {txt.splitlines()[-1] if txt else ''}")
    rc, txt = apkg_ok(engine, "channel-update", narrow, mirror, chan, name, "--policy", mm["apps_policy"], "--yes")
    check(rc != 0, f"offline: a root that trusts applications only refused: {txt.splitlines()[-1] if txt else ''}")

    hand = base_tree(work / "roots/Hand", "1")
    with zipfile.ZipFile(mm["zip"]) as z:
        for n in z.namelist():
            if n.startswith(mm["prefix"]) and not n.endswith("/"):
                dest = hand / n[len(mm["prefix"]):]
                dest.parent.mkdir(parents=True, exist_ok=True)
                dest.write_bytes(z.read(n))
    if mm["config"]:
        (hand / mm["config"]).write_bytes(b"SYS:EditedByHand\n")
    before = files_of(hand)
    rc, txt = update(hand)
    check(rc != 0 and "takeover" in txt, f"offline: unpacked by hand before: refused without --takeover: "
          f"{txt.splitlines()[-1] if txt else ''}")
    rc, txt = update(hand, "--takeover")
    check(rc == 0, "offline: unpacked by hand before: installed with --takeover" + ("" if rc == 0 else f": {txt}"))
    if mm["config"]:
        check((hand / mm["config"]).read_bytes() == b"SYS:EditedByHand\n",
              f"offline: --takeover kept the edited {mm['config']}")
    rc, _ = apkg_ok(engine, "verify", hand, name)
    check(rc == 0, f"offline: {name} verifies after the takeover")


if __name__ == "__main__":
    main()
