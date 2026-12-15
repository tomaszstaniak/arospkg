#!/usr/bin/env python3
"""Make "AROS Packages", the signed apkg 0.9 channels of the catalogue, from
the same reviewed manifests as index-v3.json.

    mkchannel.py --index AROSPKG-INDEX --engine-source APKG-FUSION \
                 --keys KEYS --out CHANNELS [--cache DIR] [--published-on DAY]

An author publishes a ZIP (or LHA) and a manifest, and never runs apkg 0.9's
tools: this does it for them. apkg 0.9 installs PKG/1 archives only, so for
every approved manifest the archive at `url` is downloaded, checked against
the manifest's size and SHA-256, unpacked into a private drawer (the subdir
of an application, the system tree of kind = "system"), and built into a
PKG/1 archive with apkg-fusion's own tools/apkg-build, signed by the
catalogue. The author's archive stays the input and is never changed.

Two signing authorities, in KEYS (tools/make-channel-keys.sh):

  apps.key     every application, tool and data package. The policy grants
               it no system permission: apkg 0.9 refuses any of its packages
               that would write outside its own drawer.
  system.key   kind = "system" packages, and only those a maintainer has
               listed in the catalogue's system-packages.toml with the
               SHA-256 of the archive reviewed. Its policy entry carries
               "permissions": ["system"].
  channel.key  signs each channel snapshot.

One channel per apkg target (x86_64-aros-v1-native, aarch64-aros-v1-raspi,
x86_64-aros-v11-native, i386-aros-v0-native), each a directory of OUT:

  OUT/<target>/current, snapshots/<sha256>/channel.json(.signature.json)
  OUT/<target>/upstream/<sha256>/        how apkg 0.9 rebuilds the signed
                                         PKG/1 archive <sha256> from the
                                         author's own archive (below)
  OUT/<target>/sources.json              which manifest and upstream archive
                                         each entry was built from
  OUT/policy.json                        the trust policy a root starts with
  OUT/policy-apps.json                   the same without the system authority
  OUT/channels.json                      targets, channel ids, display name

The PKG/1 archives are not published. PKG/1 as apkg-build writes it is
one byte sequence for one content (descriptor.json, signature.json, then
each object once, in digest order), so apkg 0.9 writes the signed archive
again from the author's ZIP or LHA, downloaded from its own address, and
checks it against the size and SHA-256 the signed channel entry names.
upstream/<sha256>/ holds what it needs for that:

  upstream.json     the author's archive (url, format, size, sha256), the
                    signed archive (sha256, size) and every object in digest
                    order with its size and the member of the author's
                    archive that holds its bytes
  descriptor.json   the signed archive's first two members, byte for byte
  signature.json
  objects/<sha256>  the few objects no member holds: what apkg-build writes
                    itself (Package.arospkg.toml, application.json)

Each one is checked here before it is published: the archive written again
from these parts and the author's archive must have the signed digest;
otherwise the entry is left out and named.

OUT holds the previous publication's metadata (current, snapshots/ and
sources.json, as the workflow fetches them from the branch `channel`): an
entry whose manifest and upstream archive did not change is kept as it is,
without downloading anything, and the sequence goes on from there. An entry
whose manifest was removed or replaced by a newer version is dropped.
Left out, and named, without failing: what apkg 0.9 cannot carry as it is
(a version it cannot order, programs for another CPU in an application's
drawer) and system packages waiting for their review. Exit 1 when an
approved manifest could not be built for another reason (a download, a
broken archive); the others are published all the same.
"""
import argparse
import datetime
import hashlib
import importlib.machinery
import importlib.util
import json
import os
import shutil
import stat
import subprocess
import sys
import tempfile
import tomllib
import urllib.request
import zipfile
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
import mkindex  # noqa: E402

NAME = "AROS Packages"
RUNTIME = {"x86_64": "native", "i386": "native", "aarch64": "raspi"}
DOWNLOAD_MAX = 1024 * 1024 * 1024
# What tools/apkg-build reads; the rest of a catalogue manifest is the
# catalogue's own business (review state, publication data, test claims).
BUILD_KEYS = ("id", "version", "apkg_version", "revision", "summary", "category", "license", "kind", "arch", "abi",
              "subdir", "icon", "depends", "depends_checked", "conflicts", "replaces", "config",
              "launch", "requires_system", "recommends")
# Catalogue fields apkg 0.9 has no place for yet; left out, and said so.
NOT_CARRIED = ("post_install_notes", "installs_on", "runs_on", "does_not_run_on")


class Unrebuildable(Exception):
    """An entry apkg 0.9 could not write again from the author's archive."""


def target_of(m):
    return f"{m['arch']}-aros-{m['abi']}-{RUNTIME[m['arch']]}"


def load_channel_tool(source):
    path = str(source / "tools/apkg-channel")
    loader = importlib.machinery.SourceFileLoader("apkg_channel", path)
    spec = importlib.util.spec_from_loader("apkg_channel", loader)
    module = importlib.util.module_from_spec(spec)
    loader.exec_module(module)
    return module


def run(*cmd):
    r = subprocess.run([str(c) for c in cmd], capture_output=True, text=True)
    if r.returncode:
        what = Path(str(cmd[1] if str(cmd[0]) == sys.executable else cmd[0])).name
        raise RuntimeError(f"{what}: {(r.stderr + r.stdout).strip()}")
    return r.stdout


def public_key(engine, key):
    return json.loads(run(engine, "key-public", key))["public_key"]


def build_digest(m):
    """What an entry is built from: the manifest's fields that reach the
    signed description, and the upstream archive."""
    keep = {k: m[k] for k in BUILD_KEYS if k in m}
    keep["sha256"], keep["size"], keep["url"] = m["sha256"], m["size"], m["url"]
    return hashlib.sha256(json.dumps(keep, sort_keys=True).encode()).hexdigest()


def system_reviews(index):
    """{(id, arch, abi): sha256} from system-packages.toml: the system
    packages a maintainer reviewed, each for the archive bytes reviewed."""
    f = index / "system-packages.toml"
    if not f.is_file():
        return {}
    data = tomllib.loads(f.read_text(encoding="utf-8"))
    out = {}
    for p in data.get("package", []):
        out[(p.get("id"), p.get("arch"), p.get("abi"))] = p.get("sha256")
    return out


def manifests(index):
    """The approved manifests with their overrides, as mkindex.py reads them;
    (file name, manifest, problems)."""
    for f in sorted((index / "manifests").glob("*.toml")):
        try:
            m = tomllib.loads(f.read_text(encoding="utf-8"))
        except Exception as exc:
            yield f.name, None, [f"unparseable: {exc}"]
            continue
        ov = mkindex.overrides_for(f)
        if isinstance(ov, str):
            yield f.name, None, [ov]
            continue
        m = {**m, **(ov or {})}
        if m.get("status") != "approved" or m.get("excluded"):
            continue
        yield f.name, m, mkindex.check(m)


def fetch(url, sha256, size, cache):
    dest = cache / sha256
    if dest.is_file() and dest.stat().st_size == size and \
            hashlib.sha256(dest.read_bytes()).hexdigest() == sha256:
        return dest
    req = urllib.request.Request(url, headers={"User-Agent": "arospkg-index-channel"})
    with urllib.request.urlopen(req, timeout=300) as r:
        data = r.read(DOWNLOAD_MAX + 1)
    if len(data) != size or hashlib.sha256(data).hexdigest() != sha256:
        raise RuntimeError(f"{url}: {len(data)} bytes, sha256 {hashlib.sha256(data).hexdigest()}; "
                           f"the manifest says {size} bytes, sha256 {sha256}")
    cache.mkdir(parents=True, exist_ok=True)
    tmp = dest.with_name(dest.name + ".part")
    tmp.write_bytes(data)
    tmp.replace(dest)
    return dest


def unpack(archive, into):
    """Every member of a ZIP or LHA into `into`, after the names passed the
    catalogue's rules; nothing in it is run. Regular files and drawers only."""
    names = mkindex.archive_list(archive)
    bad = [p for p in mkindex.check_members({"subdir": ""}, set(names)) if p.startswith("member ")]
    if bad or mkindex.archive_links(archive):
        raise RuntimeError("; ".join(bad) or "the archive holds a symbolic link")
    into.mkdir(parents=True)
    if archive.open("rb").read(4) == b"PK\x03\x04":
        with zipfile.ZipFile(archive) as z:
            for i in z.infolist():
                dest = into / i.filename
                if i.is_dir():
                    dest.mkdir(parents=True, exist_ok=True)
                    continue
                dest.parent.mkdir(parents=True, exist_ok=True)
                with z.open(i) as src, open(dest, "xb") as out:
                    shutil.copyfileobj(src, out, 65536)
    else:
        subprocess.run(["lha", "-xqw=" + str(into), str(archive)], check=True, capture_output=True)
    readable(into)


def readable(into):
    """apkg 0.8 installs every file as rwed; the same here, whatever the
    archive's host recorded. Links, devices and the like are refused. A
    drawer is opened before it is read: an archive may record one that its
    owner cannot list."""
    into.chmod(0o755)
    for top, dirs, files in os.walk(into, topdown=True):
        for name in dirs + files:
            p = Path(top) / name
            st = p.lstat()
            if not (stat.S_ISDIR(st.st_mode) or stat.S_ISREG(st.st_mode)):
                raise RuntimeError(f"{p.relative_to(into)}: not a regular file or drawer")
            p.chmod(0o755)


def author_toml(m):
    """The manifest as tools/apkg-build reads it."""
    keep = {k: m[k] for k in BUILD_KEYS if k in m}
    if "apkg_version" in keep:
        keep["version"] = keep.pop("apkg_version")
    if isinstance(m.get("source"), dict) and m["source"].get("repository"):
        keep["source"] = {"repository": m["source"]["repository"]}
    if keep.get("kind") == mkindex.SYSTEM_KIND:
        keep.pop("subdir", None)            # the drawer is the root itself
    lines, tables = [], []
    for k, v in keep.items():
        if isinstance(v, dict):
            tables += ["", f"[{k}]"] + [f"{a} = {json.dumps(b)}" for a, b in v.items()]
        elif isinstance(v, list) and v and isinstance(v[0], dict):
            for r in v:
                tables += ["", f"[[{k}]]"] + [f"{a} = {json.dumps(b)}" for a, b in r.items()]
        else:
            lines.append(f"{k} = {json.dumps(v)}")
    return "\n".join(lines + tables) + "\n"


UPSTREAM_FORMAT = "apkg-upstream-1"
EXTRA_MAX = 1024 * 1024          # one object kept beside the channel (apkg reads 1 MiB)
EXTRAS_MAX = 4 * 1024 * 1024     # all of one archive's
LHA_MAX = 64 * 1024 * 1024       # apkg 0.9 holds an LHA archive in memory


def pkg_members(pkg):
    """[(name, offset, size)] of a PKG/1 archive."""
    out = []
    with open(pkg, "rb") as f:
        head = f.read(8)
        if head[:4] != b"PKG\1" or int.from_bytes(head[4:], "big") != pkg.stat().st_size:
            raise RuntimeError("not a PKG/1 archive")
        at = 8
        while at < pkg.stat().st_size:
            f.seek(at)
            n = int.from_bytes(f.read(4), "big")
            name = f.read(n + 1)[:-1].decode()
            size = int.from_bytes(f.read(4), "big")
            out.append((name, at + 9 + n, size))
            at += 9 + n + size
    return out


def archive_format(archive):
    head = archive.open("rb").read(8)
    if head[:2] == b"PK":
        return "zip"
    if len(head) >= 7 and head[2:3] == b"-" and head[6:7] == b"-":
        return "lha"
    raise RuntimeError("the author's archive is neither ZIP nor LHA")


def zip_name(info):
    """A member's name as apkg 0.9's ZIP reader writes it: the stored bytes.
    Only names whose bytes JSON carries as they are: ASCII, or UTF-8 marked
    as such."""
    if info.flag_bits & 0x800 or info.filename.isascii():
        return info.filename
    return None


def member_digests(archive, tree):
    """{sha256: member} for the files of the author's archive. ZIP: read from
    the archive; LHA: from its unpacked tree (unpack())."""
    out = {}
    if archive_format(archive) == "zip":
        with zipfile.ZipFile(archive) as z:
            for i in z.infolist():
                name = zip_name(i)
                if i.is_dir() or name is None:
                    continue
                h = hashlib.sha256()
                with z.open(i) as f:
                    for chunk in iter(lambda: f.read(65536), b""):
                        h.update(chunk)
                out.setdefault(h.hexdigest(), name)
    else:
        for p in sorted(tree.rglob("*")):
            rel = p.relative_to(tree).as_posix()
            if p.is_file() and rel.isascii():
                out.setdefault(hashlib.sha256(p.read_bytes()).hexdigest(), rel)
    return out


def upstream_parts(m, pkg, archive, tree, into):
    """upstream/<sha256>/ of the built archive `pkg` in `into`; (extra
    objects, their bytes)."""
    members = pkg_members(pkg)
    if [n for n, _, _ in members[:2]] != ["descriptor.json", "signature.json"]:
        raise RuntimeError("the PKG/1 archive does not start with its descriptor and signature")
    names = [n for n, _, _ in members[2:]]
    if any(not n.startswith("objects/") for n in names) or names != sorted(names):
        raise RuntimeError("the PKG/1 archive's objects are not in digest order")
    fmt = archive_format(archive)
    if fmt == "lha" and m["size"] > LHA_MAX:
        raise RuntimeError(f"an LHA archive of {m['size']} bytes; apkg 0.9 reads LHA archives up to {LHA_MAX}")
    have = member_digests(archive, tree)
    into.mkdir(parents=True)
    objects, extras, extra_bytes = [], 0, 0
    with open(pkg, "rb") as f:
        for name, offset, size in members:
            f.seek(offset)
            if name in ("descriptor.json", "signature.json"):
                (into / name).write_bytes(f.read(size))
                continue
            sha = name.removeprefix("objects/")
            row = {"sha256": sha, "size": str(size)}
            if sha in have:
                row["member"] = have[sha]
            else:
                if size > EXTRA_MAX:
                    raise RuntimeError(f"object {sha} ({size} bytes) is in no member of the author's archive")
                (into / "objects").mkdir(exist_ok=True)
                (into / "objects" / sha).write_bytes(f.read(size))
                extras += 1
                extra_bytes += size
            objects.append(row)
    if extra_bytes > EXTRAS_MAX:
        raise RuntimeError(f"{extra_bytes} bytes of objects in no member of the author's archive")
    doc = {"format": UPSTREAM_FORMAT,
           "archive": {"sha256": hashlib.sha256(pkg.read_bytes()).hexdigest(), "size": str(pkg.stat().st_size)},
           "source": {"url": m["url"], "format": fmt, "size": str(m["size"]), "sha256": m["sha256"]},
           "objects": objects}
    # Canonical, as every apkg object: sorted keys, no spaces, numbers as
    # decimal strings; apkg 0.9 reads nothing else.
    (into / "upstream.json").write_bytes(json.dumps(doc, ensure_ascii=False, sort_keys=True,
                                                    separators=(",", ":")).encode())
    return extras, extra_bytes


def rebuild_digest(up, archive, work):
    """(size, sha256) of the PKG/1 archive written again from upstream/<sha>/
    `up` and the author's archive alone, as apkg 0.9 writes it."""
    doc = json.loads((up / "upstream.json").read_text())
    if doc.get("format") != UPSTREAM_FORMAT:
        raise RuntimeError("upstream.json: unknown format")
    if hashlib.sha256(archive.read_bytes()).hexdigest() != doc["source"]["sha256"]:
        raise RuntimeError("not the author's archive upstream.json names")
    fmt = doc["source"]["format"]
    tree = None
    if fmt == "lha":
        tree = work / "rebuild-lha"
        subprocess.run(["lha", "-xqw=" + str(tree), str(archive)], check=True, capture_output=True)
        readable(tree)
    descriptor = (up / "descriptor.json").read_bytes()
    signature = (up / "signature.json").read_bytes()
    h = hashlib.sha256()
    total = 8 + 24 + len(descriptor) + 23 + len(signature) + sum(81 + int(o["size"]) for o in doc["objects"])
    h.update(b"PKG\1" + total.to_bytes(4, "big"))
    for name, data in (("descriptor.json", descriptor), ("signature.json", signature)):
        h.update(len(name).to_bytes(4, "big") + name.encode() + b"\0" + len(data).to_bytes(4, "big") + data)
    z = zipfile.ZipFile(archive) if fmt == "zip" else None
    try:
        for o in doc["objects"]:
            name = "objects/" + o["sha256"]
            h.update(len(name).to_bytes(4, "big") + name.encode() + b"\0" + int(o["size"]).to_bytes(4, "big"))
            if "member" not in o:
                data = (up / name).read_bytes()
            elif z:
                data = z.read(o["member"])
            else:
                data = (tree / o["member"]).read_bytes()
            if len(data) != int(o["size"]) or hashlib.sha256(data).hexdigest() != o["sha256"]:
                raise RuntimeError(f"{o.get('member', name)}: not the bytes of object {o['sha256']}")
            h.update(data)
    finally:
        if z:
            z.close()
    return total, h.hexdigest()


def build_pkg(m, archive, work, engine_source, engine, key, authority):
    """A PKG/1 archive of manifest `m` from its upstream archive."""
    tree = work / "unpacked"
    unpack(archive, tree)
    stage = work / "stage"
    stage.mkdir()
    sub = m.get("subdir") or ""
    if m.get("kind") == mkindex.SYSTEM_KIND:
        drawer = stage / "System"
        src = tree / sub if sub else tree
        shutil.copytree(src, drawer, ignore=shutil.ignore_patterns(".arospkg") if not sub else None)
        toml = stage / "System.arospkg.toml"
    else:
        drawer = stage / sub
        shutil.copytree(tree / sub, drawer)
        app = drawer / mkindex.APP_FILE
        if app.is_file() and "launch" in m:
            # The catalogue compares what the drawer says about starting the
            # program (mkindex.app_description_problems); apkg-build wants
            # the file it would write itself, byte for byte, and a
            # maintainer's later requires_system makes them differ. Checked
            # here as the catalogue checks it, then written by apkg-build.
            why = mkindex.app_description_problems(m, app.read_bytes(), f"{sub}/{mkindex.APP_FILE}")
            if why:
                raise RuntimeError("; ".join(why))
            app.unlink()
        if m.get("icon"):
            shutil.copy2(tree / m["icon"], stage / m["icon"])
        toml = stage / f"{sub}.arospkg.toml"
    toml.write_text(author_toml(m), encoding="utf-8")
    out = work / "package.pkg"
    run(sys.executable, engine_source / "tools/apkg-build", drawer, "--output", out, "--sign", key,
        "--authority", authority, "--runtime", RUNTIME[m["arch"]], "--engine", engine)
    return out


def validated_entry(tool, engine_source, engine, pkg, channel_id, channel_key, work):
    """The channel entry of `pkg`, as apkg-channel makes it: the archive is
    verified by the engine in a private validation root on the way."""
    stage = work / "channel"
    run(sys.executable, engine_source / "tools/apkg-channel", pkg, "--directory", stage,
        "--id", channel_id, "--sign", channel_key, "--engine", engine)
    head = (stage / "current").read_text().strip()
    entries = json.loads((stage / "snapshots" / head / "channel.json").read_bytes())["body"]["entries"]
    entry = entries[0]
    entry.pop("publication", None)
    return entry


def previous_head(tool, directory, channel_id, engine, channel_public):
    """(entries, sequence, published_on) of the channel in `directory`."""
    cur = directory / "current"
    if not cur.is_file():
        return [], 0, ""
    digest = cur.read_text().strip()
    snap = directory / "snapshots" / digest
    document = (snap / "channel.json").read_bytes()
    if hashlib.sha256(document).hexdigest() != digest:
        raise SystemExit(f"{directory}: current names {digest}, which is not its snapshot")
    seen = json.loads(run(engine, "verify-object", "channel", snap / "channel.json",
                          snap / "channel.signature.json"))
    if seen["public_key"] != channel_public:
        raise SystemExit(f"{directory}: signed with another channel key; a new key is a new channel")
    body = json.loads(document)["body"]
    if body["id"] != channel_id:
        raise SystemExit(f"{directory}: channel id {body['id']}, the keys name {channel_id}")
    return body["entries"], int(body["sequence"]), body.get("published_on", "")


def publish(tool, engine, directory, channel_id, channel_key, entries, sequence, day):
    """A new signed snapshot of `entries`, and current pointing at it."""
    key = lambda e: hashlib.sha256(tool.encode(e["descriptor"])).digest()   # noqa: E731
    entries = sorted(entries, key=key)
    doc = tool.encode({"body": {"entries": entries, "id": channel_id, "sequence": str(sequence),
                                "published_on": day},
                       "format": "apkg-json-1", "requires": [], "schema": "1", "type": "channel"})
    if len(doc) > tool.META_MAX:
        raise SystemExit(f"{directory.name}: the channel would be {len(doc)} bytes; apkg reads {tool.META_MAX}")
    with tempfile.TemporaryDirectory() as t:
        f = Path(t) / "channel.json"
        f.write_bytes(doc)
        run(engine, "channel-validate", f)
        envelope = tool.encode(json.loads(run(engine, "sign-object", channel_key, "channel", f)))
    digest = hashlib.sha256(doc).hexdigest()
    snap = directory / "snapshots" / digest
    snap.mkdir(parents=True, exist_ok=True)
    (snap / "channel.json").write_bytes(doc)
    (snap / "channel.signature.json").write_bytes(envelope)
    tmp = directory / ".current.part"
    tmp.write_text(digest + "\n")
    tmp.replace(directory / "current")
    return digest, len(doc)


def policy(engine, keys, ids, with_system=True):
    auths = [{"id": ids["apps_authority"],
              "keys": [{"algorithm": "ed25519", "public_key": public_key(engine, keys / "apps.key")}]}]
    if with_system:
        auths.append({"id": ids["system_authority"], "permissions": ["system"],
                      "keys": [{"algorithm": "ed25519", "public_key": public_key(engine, keys / "system.key")}]})
    chan = public_key(engine, keys / "channel.key")
    return {"body": {"authorities": sorted(auths, key=lambda a: a["id"]),
                     "channels": [{"id": c, "keys": [{"algorithm": "ed25519", "public_key": chan}]}
                                  for c in sorted(ids["channels"].values())]},
            "format": "apkg-json-1", "requires": [], "schema": "1", "type": "policy"}


def first_days(history, m, old_pub, day):
    """publication dates: the catalogue's own first dates (history.json),
    else those the previous snapshot gave this application and target."""
    var = (history.get("variants") or {}).get(f"{m['id']}/{m['arch']}/{m['abi']}", {}).get("first_added")
    app = (history.get("apps") or {}).get(m["id"], {}).get("first_added")
    var = var or old_pub.get("first_added") or day
    app = app or old_pub.get("app_first_added") or var
    return {"app_first_added": min(app, var), "first_added": var}


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--index", required=True, type=Path, help="an arospkg-index checkout")
    ap.add_argument("--engine-source", required=True, type=Path,
                    help="apkg-fusion source with build/apkg, tools/apkg-build and tools/apkg-channel")
    ap.add_argument("--keys", required=True, type=Path, help="the keys drawer (make-channel-keys.sh)")
    ap.add_argument("--out", required=True, type=Path, help="the channels, with the previous metadata")
    ap.add_argument("--cache", type=Path, default=Path(".cache/channel-archives"))
    ap.add_argument("--published-on", help="UTC day YYYY-MM-DD (default: today)")
    ap.add_argument("--only", action="append", metavar="ID", help="only these packages (tests)")
    ap.add_argument("--use-local-copies", metavar="DIR", type=Path, help=argparse.SUPPRESS)
    a = ap.parse_args()
    engine = a.engine_source / "build/apkg"
    tool = load_channel_tool(a.engine_source)
    keys, out, cache = a.keys.resolve(), a.out.resolve(), a.cache.resolve()
    if keys == out or out in keys.parents:
        sys.exit("the keys drawer must be outside the published channels")
    ids = json.loads((keys / "identities.json").read_text())
    day = a.published_on or datetime.datetime.now(datetime.timezone.utc).date().isoformat()
    history_file = a.index / "history.json"
    history = json.loads(history_file.read_text()) if history_file.is_file() else {}
    reviewed = system_reviews(a.index)
    channel_public = public_key(engine, keys / "channel.key")

    # held: per target, the packages whose new manifest could not be built;
    # the build the channel had stays until the new one can replace it.
    wanted, failed, left_out, held = {}, [], [], {}
    for name, m, problems in manifests(a.index):
        if m is None or problems:
            failed.append((name, "; ".join(problems)))
            continue
        if a.only and m["id"] not in a.only:
            continue
        target = target_of(m)
        # apkg 0.9 orders versions and accepts only those it can order. A
        # maintainer gives one for another version text in overrides/<file>
        # as apkg_version; apkg 0.8 keeps showing `version`.
        if "apkg_version" in m:
            if not isinstance(m["apkg_version"], str) or not mkindex.ENGINE_VERSION.match(m["apkg_version"]):
                left_out.append((name, f"apkg_version {m['apkg_version']!r} is not one apkg 0.9 can order"))
                held.setdefault(target, set()).add(m["id"])
                continue
        elif not mkindex.ENGINE_VERSION.match(m["version"]):
            left_out.append((name, f"version {m['version']!r} is not one apkg 0.9 can order "
                                 "(dotted numbers, optionally -rcN, -testN or -previewN, then -rN); "
                                 f"a maintainer can give one in overrides/{name} as apkg_version"))
            held.setdefault(target, set()).add(m["id"])
            continue
        if target not in ids["channels"]:
            failed.append((name, f"no channel for {target} in the keys"))
            continue
        if m.get("kind") == mkindex.SYSTEM_KIND and reviewed.get((m["id"], m["arch"], m["abi"])) != m["sha256"]:
            left_out.append((name, "kind = \"system\" without a review of this archive in system-packages.toml; "
                                 "a maintainer lists it there after checking every path"))
            held.setdefault(target, set()).add(m["id"])
            continue
        wanted.setdefault(target, []).append((name, m))

    out.mkdir(parents=True, exist_ok=True)
    summary, upstream_sizes = {}, {}
    for target, channel_id in sorted(ids["channels"].items()):
        directory = out / target
        directory.mkdir(parents=True, exist_ok=True)
        entries, sequence, last_day = previous_head(tool, directory, channel_id, engine, channel_public)
        if last_day > day:
            sys.exit(f"{target}: published on {last_day}, after {day}")
        sources_file = directory / "sources.json"
        sources = json.loads(sources_file.read_text()) if sources_file.is_file() else {}
        by_digest = {hashlib.sha256(tool.encode(e["descriptor"])).hexdigest(): e for e in entries}
        old_by_name = {}
        for d, e in by_digest.items():
            old_by_name.setdefault(e["descriptor"]["body"]["name"], []).append(e)
        new_entries, new_sources, built, kept = [], {}, [], []
        for name, m in wanted.get(target, []):
            digest = build_digest(m)
            # Kept only with its upstream/ parts; a channel published before
            # them builds the entry again.
            reuse = next((d for d, s in sources.items() if s.get("build") == digest and d in by_digest and
                          (directory / "upstream" / by_digest[d]["archive"]["sha256"] / "upstream.json").is_file()),
                         None)
            authority = ids["system_authority" if m.get("kind") == mkindex.SYSTEM_KIND else "apps_authority"]
            if reuse:
                new_entries.append(by_digest[reuse])
                new_sources[reuse] = sources[reuse]
                kept.append(m["id"])
                continue
            try:
                with tempfile.TemporaryDirectory(prefix="mkchannel-") as w:
                    w = Path(w)
                    local = a.use_local_copies / m["url"].rsplit("/", 1)[-1] if a.use_local_copies else None
                    if local and local.is_file():
                        src = local
                        if hashlib.sha256(src.read_bytes()).hexdigest() != m["sha256"]:
                            raise RuntimeError(f"{src.name}: not the archive the manifest names")
                    else:
                        src = fetch(m["url"], m["sha256"], m["size"], cache)
                    key = keys / ("system.key" if m.get("kind") == mkindex.SYSTEM_KIND else "apps.key")
                    pkg = build_pkg(m, src, w, a.engine_source, engine, key, authority)
                    entry = validated_entry(tool, a.engine_source, engine, pkg, channel_id,
                                            keys / "channel.key", w)
                    sha = entry["archive"]["sha256"]
                    up = directory / "upstream" / sha
                    if not (up / "upstream.json").is_file():
                        stage = w / "upstream"
                        try:
                            extras, extra_bytes = upstream_parts(m, pkg, src, w / "unpacked", stage)
                            size, again = rebuild_digest(stage, src, w)
                        except (RuntimeError, OSError, KeyError, zipfile.BadZipFile,
                                subprocess.CalledProcessError) as exc:
                            raise Unrebuildable(f"cannot be rebuilt from the author's archive: {exc}")
                        if (size, again) != (int(entry["archive"]["size"]), sha):
                            raise Unrebuildable("the archive written again from the author's archive has "
                                                f"{size} bytes, SHA-256 {again}; the signed one {sha}")
                        if up.exists():
                            shutil.rmtree(up)
                        up.parent.mkdir(parents=True, exist_ok=True)
                        shutil.move(str(stage), str(up))
                        upstream_sizes[target] = upstream_sizes.get(target, 0) + extra_bytes
            except Unrebuildable as exc:
                left_out.append((name, str(exc)))
                held.setdefault(target, set()).add(m["id"])
                continue
            except (RuntimeError, OSError, subprocess.CalledProcessError, KeyError, ValueError) as exc:
                # What apkg 0.9 refuses by design is left out and named; anything
                # else (a download, a broken archive) fails the run.
                (left_out if "executable CPU" in str(exc) else failed).append((name, str(exc)))
                held.setdefault(target, set()).add(m["id"])
                continue
            old = old_by_name.get(m["id"], [])
            old_pub = min((e.get("publication", {}) for e in old), default={},
                          key=lambda p: p.get("first_added", "9999"))
            entry["publication"] = first_days(history, m, old_pub, day)
            d = hashlib.sha256(tool.encode(entry["descriptor"])).hexdigest()
            if d in by_digest:
                entry = by_digest[d]            # the same build: nothing changes
            new_entries.append(entry)
            dropped = [k for k in NOT_CARRIED if m.get(k)]
            new_sources[d] = {"manifest": name, "url": m["url"], "sha256": m["sha256"], "size": m["size"],
                              "build": digest, **({"not_carried": dropped} if dropped else {})}
            built.append(m["id"])
        for d, e in by_digest.items():
            if e["descriptor"]["body"]["name"] in held.get(target, ()) and e not in new_entries:
                new_entries.append(e)
                if d in sources:
                    new_sources[d] = sources[d]
                print(f"{target}: kept {e['descriptor']['body']['name']} {e['descriptor']['body']['version']} "
                      f"revision {e['descriptor']['body']['revision']} until its new manifest can be built")
        same = sorted(by_digest) == sorted(hashlib.sha256(tool.encode(e["descriptor"])).hexdigest()
                                           for e in new_entries) and \
            all(by_digest[hashlib.sha256(tool.encode(e["descriptor"])).hexdigest()] == e for e in new_entries)
        if same and sequence:
            head, size = (directory / "current").read_text().strip(), None
            state = "unchanged"
        else:
            head, size = publish(tool, engine, directory, channel_id, keys / "channel.key", new_entries,
                                 sequence + 1, max(day, last_day))
            sequence += 1
            state = "published"
        sources_file.write_text(json.dumps(new_sources, indent=1, sort_keys=True) + "\n")
        removed = sorted(set(old_by_name) - {m["id"] for _, m in wanted.get(target, [])} - held.get(target, set()))
        summary[target] = {"channel_id": channel_id, "state": state, "sequence": sequence, "snapshot": head,
                           "packages": len(new_entries), "built": built, "kept": len(kept), "removed": removed}
        parts = sum(f.stat().st_size for f in (directory / "upstream").rglob("*") if f.is_file()) \
            if (directory / "upstream").is_dir() else 0
        print(f"{target}: {state}, sequence {sequence}, {len(new_entries)} package(s), "
              f"{len(built)} built ({', '.join(built) or 'none'}), {len(kept)} kept"
              + (f", dropped {', '.join(removed)}" if removed else "")
              + (f", channel.json {size} bytes" if size else "")
              + f", upstream/ {parts} bytes ({upstream_sizes.get(target, 0)} of them objects "
                "this run kept beside the channel)", flush=True)

    (out / "policy.json").write_bytes(tool.encode(policy(engine, keys, ids)))
    (out / "policy-apps.json").write_bytes(tool.encode(policy(engine, keys, ids, with_system=False)))
    (out / "channels.json").write_text(json.dumps({
        "name": NAME, "channels": {t: ids["channels"][t] for t in sorted(ids["channels"])},
        "authorities": {"apps": ids["apps_authority"], "system": ids["system_authority"]}},
        indent=1, sort_keys=True) + "\n")
    for name, why in left_out:
        print(f"left out of the channel: {name}: {why}")
    for name, why in failed:
        print(f"not in the channel: {name}: {why}")
    if failed:
        sys.exit(1)


if __name__ == "__main__":
    main()
