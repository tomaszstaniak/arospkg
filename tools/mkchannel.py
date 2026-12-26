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

  OUT/<target>/current, current-1.1, snapshots/<sha256>/channel.json(.signature.json)
                                         current names the list for apkg 1.0,
                                         stable releases only; current-1.1 the
                                         full one, which apkg 1.1 and later
                                         read first ("Two lists" below)
  OUT/<target>/upstream/<sha256>/        how apkg 0.9 rebuilds the signed
                                         PKG/1 archive <sha256> from the
                                         author's own archive (below)
  OUT/<target>/sources.json              which manifest and upstream archive
                                         each entry was built from
  OUT/policy.json                        the trust policy a root starts with
  OUT/policy-apps.json                   the same without the system authority
  OUT/policy-combined.json               with --also-trust: policy-apps.json and
                                         the given policies of other channels
                                         (AROS Packages' is at
                                         https://apkg.cc/packages/policy-apps.json),
                                         for `apkg policy SYS:Packages FILE`
  OUT/channels.json                      the repository's name (--name), publisher
                                         (--publisher), and its channel id per target:
                                         what `apkg source-add ROOT ADDRESS` and
                                         PkgManager's Add read at the address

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
without downloading anything, and the sequence goes on from there. A build
found in any retained snapshot is reused too, so reverting a change on main
brings the earlier entries back without building them again.

Two lists. apkg 1.0 refuses a whole channel with a testing or experimental
release (maturity in the manifest) in it, so those are only in the snapshot
current-1.1 names. A program may have one release of each level at once,
each with its own manifest (mkindex.variant_file()). It is one channel for
every client: one address, id, key and sequence. A full list that differs
has a higher sequence than the stable one published with it, so a root moves
from apkg 1.0 to 1.1 with what it has accepted, while a root that has read
the full list refuses the shorter one (as an older state) until the next
publication. A testing or experimental release leaves the full list by
itself once a more stable one of the same or a newer version is published.

An entry leaves a channel in two ways only: a newer build of the same
package (and maturity, or a more stable one) replaces it, or the catalogue's
aros-packages.toml withdraws it ([[withdrawn]], a reviewed change; with
maturity = "experimental" that release alone). Whatever else happens to a package, the
last entry published for it stays, provided its upstream/ parts still
rebuild exactly the signed archive; a published package that would vanish
any other way stops the run before anything is published. What happens to
an approved manifest that does not become a new entry:

  unsupported  listed in aros-packages.toml ([[unsupported]], the manifest
               and its archive's SHA-256, with the reason): a warning. A
               new archive is tried again.
  rule         what the catalogue's own rules keep out and tell the author
               (a version apkg 0.9 cannot order, a system package waiting
               for its review in system-packages.toml): a warning.
  unavailable  the author's server did not deliver the archive (after
               retries): a warning; the previous entry stays.
  mismatch     the server delivered other bytes than the manifest names:
               nothing of them is used; the previous entry stays if its
               parts are intact (apkg 0.9 checks the author's archive
               against the SHA-256 they name, so a changed file is refused,
               never installed); an error.
  error        anything else (an unreadable manifest, an archive that
               cannot be built or rebuilt): an error, the previous entry
               stays.
  missing      a published package without an approved manifest and not
               withdrawn: kept, an error.

Members of an author's archive apkg 0.9 cannot carry, when the rest is a
working package (a program for another CPU beside the AROS one, original
game files for an Amiga, a name outside printable ASCII), are left out of
the signed archive by [[leave_out]] in aros-packages.toml: the manifest, its
archive's SHA-256, the exact paths and the reason. Each path names a member
as the archive stores it, from the archive's top, a file or a drawer (with
everything in it); a path the archive does not hold fails the build, and a
new archive needs the rule again. Nothing else changes: every other file is
signed with its own bytes, and apkg 0.9 rebuilds the archive from the
author's as before (the left-out members are simply not named). The rule is
part of what an entry is built from, so changing it builds the entry again,
and sources.json lists the paths left out. Every run names such entries.

Names are compared as text, as mkindex.member_text reads a stored name:
UTF-8 when the bytes are valid UTF-8, otherwise Latin-1 (ISO-8859-1, the
AROS file name character set), one character per byte; ZIP's CP437 default
is not used, as Amiga and AROS packers write Latin-1. A member stored with
the byte E0 is written with the character U+00E0 in the rule (in TOML the
character itself or "\\u00e0"; a backslash in a name is "\\\\"). apkg 0.9
carries printable ASCII names only (no backslash), so such a member can only
be left out, never renamed: a renamed catalog or data file is not the one
the program looks for.

Exit 0 when everything was published; 10 (PUBLISH_BUT_FAIL) when the
channels are complete and consistent and may be published, but an error
above needs a maintainer; anything else: publish nothing.
"""
import argparse
import datetime
import hashlib
import http.client
import importlib.machinery
import importlib.util
import json
import os
import re
import shutil
import stat
import subprocess
import sys
import tempfile
import time
import tomllib
import urllib.error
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
              "launch", "requires_system", "recommends", "maturity")
# apkg 1.0 refuses a whole channel that lists a package with a maturity in its
# signed description. So every channel has two lists, made in one run from the
# same manifests: `current` names a snapshot with the stable releases only,
# and CURRENT_FULL, which apkg 1.1 and later ask for first, one with all of
# them. Both are the same channel to a client: one address, one id, one key and
# one sequence, where the full list always comes after the stable one. A root
# that went from apkg 1.0 to 1.1 therefore goes on from the sequence it has
# accepted, with the source it has. Without such releases both name the same
# snapshot.
CURRENT, CURRENT_FULL = "current", "current-1.1"
# Catalogue fields apkg 0.9 has no place for yet; left out, and said so.
NOT_CARRIED = ("post_install_notes", "installs_on", "runs_on", "does_not_run_on")


TARGETS = ("x86_64-aros-v1-native", "aarch64-aros-v1-raspi", "x86_64-aros-v11-native", "i386-aros-v0-native")
RULES = "aros-packages.toml"
PUBLISH_BUT_FAIL = 10
# Seconds before each download attempt.
RETRY_WAITS = (0, 15, 60)
WARNING_CLASSES = ("unsupported", "rule", "unavailable")
ERROR_CLASSES = ("mismatch", "error", "missing")


class Unrebuildable(Exception):
    """An entry apkg 0.9 could not write again from the author's archive."""


class Unavailable(Exception):
    """The author's server did not deliver the archive."""


class Mismatch(Exception):
    """The author's server delivered other bytes than the manifest names."""
    def __init__(self, message, size, sha256):
        super().__init__(message)
        self.size, self.sha256 = size, sha256


def load_rules(index):
    """({(manifest, sha256): reason}, {(target, id, maturity): reason}) from
    the catalogue's aros-packages.toml; maturity is None for a withdrawal of
    every release. ValueError names every problem."""
    unsupported, withdrawn, _ = load_all_rules(index)
    return unsupported, withdrawn


def leave_out_path_problem(p):
    """Why `p` cannot be a [[leave_out]] path, or None."""
    if not isinstance(p, str) or not p:
        return "a path is a non-empty string"
    if p.startswith("/") or p.endswith("/") or "\0" in p:
        return f"{p!r}: a path from the archive's top, without a leading or trailing '/'"
    if any(c in ("", ".", "..") for c in p.split("/")):
        return f"{p!r}: no empty, '.' or '..' component"
    return None


def load_all_rules(index):
    """(unsupported, withdrawn, leave_out) from the catalogue's
    aros-packages.toml; leave_out is {(manifest, sha256): (paths, reason)}.
    ValueError names every problem."""
    f = index / RULES
    if not f.is_file():
        return {}, {}, {}
    try:
        data = tomllib.loads(f.read_text(encoding="utf-8"))
    except Exception as exc:
        raise ValueError(f"{RULES}: unparseable: {exc}")
    bad, unsupported, withdrawn, leave_out = [], {}, {}, {}
    for k in sorted(set(data) - {"unsupported", "withdrawn", "leave_out"}):
        bad.append(f"{RULES}: unknown table {k}")
    for n, row in enumerate(data.get("unsupported", []), 1):
        where = f"{RULES}: [[unsupported]] {n}"
        if not isinstance(row, dict) or set(row) != {"manifest", "sha256", "reason"}:
            bad.append(f"{where}: needs manifest, sha256 and reason, nothing else")
            continue
        if not isinstance(row["manifest"], str) or not re.fullmatch(r"[A-Za-z0-9._+-]+\.toml", row["manifest"]):
            bad.append(f"{where}: manifest is a file name in manifests/")
        elif not isinstance(row["sha256"], str) or not re.fullmatch(r"[0-9a-f]{64}", row["sha256"]):
            bad.append(f"{where}: sha256 is the archive's SHA-256, 64 lowercase hex digits")
        elif not isinstance(row["reason"], str) or not row["reason"].strip():
            bad.append(f"{where}: reason says why apkg 0.9 cannot carry it")
        elif (row["manifest"], row["sha256"]) in unsupported:
            bad.append(f"{where}: listed twice")
        else:
            unsupported[(row["manifest"], row["sha256"])] = row["reason"].strip()
    for n, row in enumerate(data.get("withdrawn", []), 1):
        where = f"{RULES}: [[withdrawn]] {n}"
        if not isinstance(row, dict) or set(row) - {"maturity"} != {"id", "target", "reason"}:
            bad.append(f"{where}: needs id, target and reason, and nothing else but maturity")
            continue
        if row["target"] not in TARGETS:
            bad.append(f"{where}: target is one of {', '.join(TARGETS)}")
        elif not isinstance(row["id"], str) or not row["id"]:
            bad.append(f"{where}: id is the package id")
        elif not isinstance(row["reason"], str) or not row["reason"].strip():
            bad.append(f"{where}: reason says why it was withdrawn")
        elif row.get("maturity", "stable") not in mkindex.MATURITY:
            bad.append(f"{where}: maturity is one of {', '.join(mkindex.MATURITY)}; without it every release goes")
        elif (row["target"], row["id"], row.get("maturity")) in withdrawn:
            bad.append(f"{where}: listed twice")
        else:
            withdrawn[(row["target"], row["id"], row.get("maturity"))] = row["reason"].strip()
    for n, row in enumerate(data.get("leave_out", []), 1):
        where = f"{RULES}: [[leave_out]] {n}"
        if not isinstance(row, dict) or set(row) != {"manifest", "sha256", "paths", "reason"}:
            bad.append(f"{where}: needs manifest, sha256, paths and reason, nothing else")
            continue
        paths = row["paths"]
        if not isinstance(row["manifest"], str) or not re.fullmatch(r"[A-Za-z0-9._+-]+\.toml", row["manifest"]):
            bad.append(f"{where}: manifest is a file name in manifests/")
        elif not isinstance(row["sha256"], str) or not re.fullmatch(r"[0-9a-f]{64}", row["sha256"]):
            bad.append(f"{where}: sha256 is the archive's SHA-256, 64 lowercase hex digits")
        elif not isinstance(paths, list) or not paths:
            bad.append(f"{where}: paths lists the members left out")
        elif any(leave_out_path_problem(p) for p in paths):
            bad.append(f"{where}: " + "; ".join(filter(None, map(leave_out_path_problem, paths))))
        elif len(set(paths)) != len(paths):
            bad.append(f"{where}: a path is listed twice")
        elif not isinstance(row["reason"], str) or not row["reason"].strip():
            bad.append(f"{where}: reason says why apkg 0.9 cannot carry them and why the package works without")
        elif (row["manifest"], row["sha256"]) in leave_out:
            bad.append(f"{where}: listed twice")
        elif (row["manifest"], row["sha256"]) in unsupported:
            bad.append(f"{where}: the same archive is listed as unsupported")
        else:
            leave_out[(row["manifest"], row["sha256"])] = (tuple(sorted(paths)), row["reason"].strip())
    if bad:
        raise ValueError("\n".join(bad))
    return unsupported, withdrawn, leave_out


def withdrawal(withdrawn, target, name, level):
    """Why this release was withdrawn, or None."""
    return withdrawn.get((target, name, level)) or withdrawn.get((target, name, None))


def level_of(entry):
    """How mature a signed entry's release is."""
    return entry["descriptor"]["body"].get("presentation", {}).get("maturity", "stable")


def release_of(entry):
    """A signed entry as mkindex.release_order() reads a manifest."""
    body = entry["descriptor"]["body"]
    return {"version": body["version"], "revision": int(body["revision"]), "maturity": level_of(entry)}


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


def build_digest(m, leave=()):
    """What an entry is built from: the manifest's fields that reach the
    signed description, the upstream archive, and the members left out
    ([[leave_out]]; not named when there are none, so that a build without
    one keeps the digest it always had)."""
    keep = {k: m[k] for k in BUILD_KEYS if k in m}
    keep["sha256"], keep["size"], keep["url"] = m["sha256"], m["size"], m["url"]
    if leave:
        keep["leave_out"] = sorted(leave)
    return hashlib.sha256(json.dumps(keep, sort_keys=True).encode()).hexdigest()


def system_reviews(index):
    """{(id, arch, abi, sha256)} from system-packages.toml: the archives of
    system packages a maintainer reviewed."""
    f = index / "system-packages.toml"
    if not f.is_file():
        return set()
    data = tomllib.loads(f.read_text(encoding="utf-8"))
    return {tuple(p.get(k) for k in ("id", "arch", "abi", "sha256")) for p in data.get("package", [])}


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


def fetch(url, sha256, size, cache, waits=RETRY_WAITS):
    """The author's archive, checked against the manifest's size and
    SHA-256. Unavailable when the server does not deliver it, Mismatch when
    it delivers other bytes (each tried again after `waits`)."""
    dest = cache / sha256
    if dest.is_file() and dest.stat().st_size == size and \
            hashlib.sha256(dest.read_bytes()).hexdigest() == sha256:
        return dest
    last, mismatch = "no attempt", None
    for wait in waits:
        time.sleep(wait)
        req = urllib.request.Request(url, headers={"User-Agent": "arospkg-index-channel"})
        try:
            with urllib.request.urlopen(req, timeout=300) as r:
                data = r.read(DOWNLOAD_MAX + 1)
        except urllib.error.HTTPError as exc:
            last = f"HTTP {exc.code} {exc.reason}"
            if 400 <= exc.code < 500 and exc.code not in (408, 425, 429):
                break                   # asking again changes nothing
            continue
        except (OSError, http.client.HTTPException, ValueError) as exc:
            last = f"{type(exc).__name__}: {exc}"     # DNS, refused, reset, timeout, cut short
            continue
        if len(data) > DOWNLOAD_MAX:
            raise RuntimeError(f"{url}: more than {DOWNLOAD_MAX} bytes")
        got = hashlib.sha256(data).hexdigest()
        if (len(data), got) != (size, sha256):
            mismatch = Mismatch(f"{url}: {len(data)} bytes, sha256 {got}; the manifest says {size} bytes, "
                                f"sha256 {sha256}", len(data), got)
            continue                    # once more: a transfer cut short
        cache.mkdir(parents=True, exist_ok=True)
        tmp = dest.with_name(dest.name + ".part")
        tmp.write_bytes(data)
        tmp.replace(dest)
        return dest
    if mismatch:
        raise mismatch
    raise Unavailable(f"{url}: {last}")


member_text = mkindex.member_text
zip_stored_name = mkindex.zip_stored_name


def left_out_by(name, leave):
    """The [[leave_out]] path that covers member `name` (itself, or a drawer
    above it), or None."""
    name = name.rstrip("/")
    return next((p for p in leave if name == p or name.startswith(p + "/")), None)


def unpack(archive, into, leave=()):
    """Every member of a ZIP or LHA into `into`, after the names passed the
    catalogue's rules; nothing in it is run. Regular files and drawers only.
    The members `leave` names ([[leave_out]]) are not unpacked; each must be
    in the archive."""
    names = mkindex.archive_list(archive)
    bad = [p for p in mkindex.check_members({"subdir": ""}, set(names)) if p.startswith("member ")]
    if bad or mkindex.archive_links(archive):
        raise RuntimeError("; ".join(bad) or "the archive holds a symbolic link")
    into.mkdir(parents=True)
    matched = set()
    if archive.open("rb").read(4) == b"PK\x03\x04":
        with zipfile.ZipFile(archive) as z:
            for i in z.infolist():
                hit = left_out_by(member_text(zip_stored_name(i)), leave)
                if hit:
                    matched.add(hit)
                    continue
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
    if leave and archive_format(archive) == "lha":
        # lhasa writes the stored bytes as the file name (a POSIX host keeps
        # any byte but '/' and NUL).
        for top, dirs, files in os.walk(into, topdown=True):
            for name in sorted(dirs) + sorted(files):
                p = Path(top) / name
                hit = left_out_by(member_text(os.fsencode(p.relative_to(into))), leave)
                if not hit:
                    continue
                matched.add(hit)
                if p.is_dir():
                    shutil.rmtree(p)
                    dirs.remove(name)
                else:
                    p.unlink()
    missing = sorted(set(leave) - matched)
    if missing:
        raise RuntimeError(f"{RULES} [[leave_out]] names {', '.join(map(repr, missing))}, which the archive "
                           "does not hold; the rule is for another archive")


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


def rebuild_digest(up, archive, work, sink=None):
    """(size, sha256) of the PKG/1 archive written again from upstream/<sha>/
    `up` and the author's archive alone, as apkg 0.9 writes it. With `sink`
    (a binary file), the archive's bytes are written there too."""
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
    digest = hashlib.sha256()

    class Both:
        @staticmethod
        def update(data):
            digest.update(data)
            if sink:
                sink.write(data)
    h = Both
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
    return total, digest.hexdigest()


def build_pkg(m, archive, work, engine_source, engine, key, authority, leave=()):
    """A PKG/1 archive of manifest `m` from its upstream archive, without
    the members `leave` names."""
    tree = work / "unpacked"
    unpack(archive, tree, leave)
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


def previous_head(tool, directory, channel_id, engine, channel_public, pointer=CURRENT):
    """(entries, sequence, published_on) of the list `pointer` names in
    `directory`; one that has no CURRENT_FULL yet has `current` for both."""
    cur = directory / pointer
    if pointer == CURRENT_FULL and not cur.is_file():
        cur = directory / CURRENT
    if not cur.is_file():
        return [], 0, ""
    digest = cur.read_text().strip()
    snap = directory / "snapshots" / digest
    document = (snap / "channel.json").read_bytes()
    if hashlib.sha256(document).hexdigest() != digest:
        raise SystemExit(f"{directory}: {cur.name} names {digest}, which is not its snapshot")
    seen = json.loads(run(engine, "verify-object", "channel", snap / "channel.json",
                          snap / "channel.signature.json"))
    if seen["public_key"] != channel_public:
        raise SystemExit(f"{directory}: signed with another channel key; a new key is a new channel")
    body = json.loads(document)["body"]
    if body["id"] != channel_id:
        raise SystemExit(f"{directory}: channel id {body['id']}, the keys name {channel_id}")
    return body["entries"], int(body["sequence"]), body.get("published_on", "")


def entry_digest(tool, e):
    return hashlib.sha256(tool.encode(e["descriptor"])).hexdigest()


def upstream_problem(tool, directory, entry):
    """Why upstream/<sha256>/ of `entry` cannot write again the signed
    archive it names, or None. What can be checked without the author's
    archive: the parts are there, name this archive, add up to its size,
    hold the entry's own descriptor and signature, and every object kept
    beside them has its digest."""
    sha, size = entry["archive"]["sha256"], int(entry["archive"]["size"])
    up = directory / "upstream" / sha
    try:
        doc = json.loads((up / "upstream.json").read_bytes())
        if doc.get("format") != UPSTREAM_FORMAT:
            return f"upstream/{sha}/upstream.json: unknown format"
        if doc["archive"]["sha256"] != sha or int(doc["archive"]["size"]) != size:
            return f"upstream/{sha}/upstream.json names another archive"
        src = doc["source"]
        if not (str(src["url"]).startswith(("https://", "http://")) and re.fullmatch(r"[0-9a-f]{64}", src["sha256"])
                and int(src["size"]) > 0 and src["format"] in ("zip", "lha")):
            return f"upstream/{sha}/upstream.json: no usable author's archive"
        descriptor = (up / "descriptor.json").read_bytes()
        signature = (up / "signature.json").read_bytes()
        if descriptor != tool.encode(entry["descriptor"]) or signature != tool.encode(entry["signature"]):
            return f"upstream/{sha}: descriptor or signature is not the signed entry's"
        digests = [o["sha256"] for o in doc["objects"]]
        if digests != sorted(digests) or len(set(digests)) != len(digests):
            return f"upstream/{sha}/upstream.json: objects not in digest order"
        total = 8 + 24 + len(descriptor) + 23 + len(signature) + sum(81 + int(o["size"]) for o in doc["objects"])
        if total != size:
            return f"upstream/{sha}: the parts make {total} bytes; the signed archive has {size}"
        for o in doc["objects"]:
            if "member" in o:
                continue
            data = (up / "objects" / o["sha256"]).read_bytes()
            if len(data) != int(o["size"]) or hashlib.sha256(data).hexdigest() != o["sha256"]:
                return f"upstream/{sha}/objects/{o['sha256']}: other bytes"
    except (OSError, ValueError, KeyError, TypeError, AttributeError) as exc:
        return f"upstream/{sha}: {type(exc).__name__}: {exc}"
    return None


def retained(tool, directory, engine, channel_public):
    """{descriptor digest: entry} of every signed snapshot kept in
    `directory` (the newest first wins)."""
    out = {}
    snaps = directory / "snapshots"
    if not snaps.is_dir():
        return out
    found = []
    for s in snaps.iterdir():
        doc = (s / "channel.json").read_bytes()
        if hashlib.sha256(doc).hexdigest() != s.name:
            raise SystemExit(f"{s}: not the snapshot its name says")
        seen = json.loads(run(engine, "verify-object", "channel", s / "channel.json", s / "channel.signature.json"))
        if seen["public_key"] != channel_public:
            raise SystemExit(f"{s}: signed with another channel key")
        body = json.loads(doc)["body"]
        found.append((int(body["sequence"]), body["entries"]))
    for _, entries in sorted(found, key=lambda x: x[0], reverse=True):
        for e in entries:
            out.setdefault(entry_digest(tool, e), e)
    return out


def current_names(directory, pointer=CURRENT):
    """The package names a list of a channel directory has, or None when
    there is no such list there."""
    cur = directory / pointer
    if not cur.is_file():
        return None
    body = json.loads((directory / "snapshots" / cur.read_text().strip() / "channel.json").read_bytes())["body"]
    return sorted({e["descriptor"]["body"]["name"] for e in body["entries"]})


def verify_channels(tool, out, engine, channel_public):
    """Problems of the channels in `out` as they would be published: both
    lists of each name a snapshot with that digest, signed by the channel
    key, whose entries all have intact upstream/ parts; `current` has stable
    releases only, the full list has every one of them, and comes later in
    the sequence unless it is the same snapshot. (The older snapshots
    were published before and are only read for a few minutes after a new
    one; apkg 0.9 checks whatever it rebuilds from them.)"""
    problems = []
    for directory in sorted(d for d in out.iterdir() if (d / CURRENT).is_file()):
        try:
            if not (directory / CURRENT_FULL).is_file():
                problems.append(f"{directory.name}: no {CURRENT_FULL}")
                continue
            lists = {}
            for pointer in (CURRENT, CURRENT_FULL):
                head = (directory / pointer).read_text().strip()
                channel_id = json.loads((directory / "snapshots" / head / "channel.json").read_bytes())["body"]["id"]
                entries, sequence, _ = previous_head(tool, directory, channel_id, engine, channel_public, pointer)
                lists[pointer] = ({entry_digest(tool, e): e for e in entries}, sequence, head)
            (few, first, head), (every, second, full) = lists[CURRENT], lists[CURRENT_FULL]
            for e in every.values():
                why = upstream_problem(tool, directory, e)
                if why:
                    problems.append(f"{directory.name}: {e['descriptor']['body']['name']}: {why}")
            for e in few.values():
                if level_of(e) != "stable":
                    problems.append(f"{directory.name}: {CURRENT} lists {e['descriptor']['body']['name']}, "
                                    f"a {level_of(e)} release, and apkg 1.0 would refuse the channel")
            if set(few) != {d for d, e in every.items() if level_of(e) == "stable"}:
                problems.append(f"{directory.name}: {CURRENT} and {CURRENT_FULL} do not have the same stable releases")
            if full != head and second <= first:
                problems.append(f"{directory.name}: {CURRENT_FULL} has sequence {second}, not after {first} "
                                f"of {CURRENT}")
        except (SystemExit, OSError, ValueError, KeyError, RuntimeError) as exc:
            problems.append(f"{directory.name}: {exc}")
    return problems


def point(directory, pointer, digest):
    tmp = directory / f".{pointer}.part"
    tmp.write_text(digest + "\n")
    tmp.replace(directory / pointer)


def publish(tool, engine, directory, channel_id, channel_key, entries, sequence, day, pointer):
    """A new signed snapshot of `entries`, and `pointer` naming it."""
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
    point(directory, pointer, digest)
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


def combined_policy(own, others):
    """own with the authorities and channels of the policies in others
    added, as apkg policy reads it: canonical JSON, no newline at the end."""
    merged = json.loads(json.dumps(own))
    for f in others:
        body = json.loads(Path(f).read_text())["body"]
        for kind in ("authorities", "channels"):
            have = {e["id"] for e in merged["body"][kind]}
            merged["body"][kind] += [e for e in body[kind] if e["id"] not in have]
    for kind in ("authorities", "channels"):
        merged["body"][kind].sort(key=lambda e: e["id"])
    return json.dumps(merged, sort_keys=True, separators=(",", ":"))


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
    ap.add_argument("--also-trust", action="append", default=[], type=Path, metavar="POLICY.json",
                    help="also write OUT/policy-combined.json, trusting this policy's channels and authors "
                         "too (repeat for more)")
    ap.add_argument("--name", default=NAME,
                    help="the repository's name in channels.json, which users see (default: %(default)s)")
    ap.add_argument("--publisher", help="who publishes it, in channels.json (optional)")
    ap.add_argument("--published-on", help="UTC day YYYY-MM-DD (default: today)")
    ap.add_argument("--report", type=Path, help="write what happened here as JSON")
    ap.add_argument("--restore", action="append", default=[], metavar="TARGET=SNAPSHOT",
                    help="publish the entries of this kept snapshot of TARGET again, under a new sequence "
                         "(the return to an earlier channel); nothing is built for TARGET")
    ap.add_argument("--only", action="append", metavar="ID", help="only these packages (tests)")
    ap.add_argument("--use-local-copies", metavar="DIR", type=Path, help=argparse.SUPPRESS)
    ap.add_argument("--retry-waits", help=argparse.SUPPRESS)        # tests: seconds, comma separated
    ap.add_argument("--rewrite-url", metavar="FROM=TO", help=argparse.SUPPRESS)   # tests: a local server
    a = ap.parse_args()
    # The name becomes the source's name in apkg: the same rule as source-add.
    if not re.fullmatch(r"[A-Za-z0-9](?:[A-Za-z0-9._-]| (?! ))*", a.name) or len(a.name) > 63 \
            or not a.name[-1].isalnum():
        sys.exit("--name: letters, digits, \"._-\" and single spaces, starting and ending with a "
                 "letter or digit, at most 63 characters")
    url_from, _, url_to = (a.rewrite_url or "").partition("=")
    waits = tuple(float(w) for w in a.retry_waits.split(",")) if a.retry_waits else RETRY_WAITS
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
    try:
        unsupported, withdrawn, leave_out = load_all_rules(a.index)
    except ValueError as exc:
        sys.exit(str(exc))
    restore = {}
    for r in a.restore:
        t, _, d = r.partition("=")
        if t not in ids["channels"] or not re.fullmatch(r"[0-9a-f]{64}", d) or t in restore:
            sys.exit(f"--restore {r}: TARGET=SNAPSHOT, once per target")
        restore[t] = d

    issues = []

    def issue(cls, message, target=None, manifest=None, package=None):
        issues.append({"class": cls, "target": target, "manifest": manifest, "package": package,
                       "message": message})

    # held: per target, {(package id, maturity): class} of the releases whose
    # manifest did not become a new entry; the entry the channel had stays.
    wanted, held, unreadable, listed_seen = {}, {}, set(), set()
    for name, m, problems in manifests(a.index):
        level = mkindex.maturity(m) if m else None
        target = target_of(m) if m and m.get("arch") in RUNTIME and isinstance(m.get("abi"), str) else None
        pid = m.get("id") if m and isinstance(m.get("id"), str) else None
        if a.only and pid not in a.only:
            continue
        listed = unsupported.get((name, m.get("sha256"))) if m else None
        if listed:
            listed_seen.add((name, m["sha256"]))
            issue("unsupported", f"{name}: {listed}", target, name, pid)
            if target and pid:
                held.setdefault(target, {})[pid, level] = "unsupported"
            continue
        if m is None or problems:
            issue("error", f"{name}: " + "; ".join(problems), target, name, pid)
            if target and pid:
                held.setdefault(target, {})[pid, level] = "error"
            else:
                unreadable.add(name)
            continue
        why = mkindex.file_problem(name, m)
        if why:
            issue("error", f"{name}: {why}", target, name, pid)
            held.setdefault(target, {})[pid, level] = "error"
            continue
        why = withdrawal(withdrawn, target, pid, level)
        if why:
            issue("withdrawn", f"{name}: withdrawn from {target} in {RULES} ({why}); "
                               "its approved manifest is not built", target, name, pid)
            continue
        # apkg 0.9 orders versions and accepts only those it can order. A
        # maintainer gives one for another version text in overrides/<file>
        # as apkg_version; apkg 0.8 keeps showing `version`. apkg-pack tells
        # the author so.
        if "apkg_version" in m:
            if not isinstance(m["apkg_version"], str) or not mkindex.ENGINE_VERSION.match(m["apkg_version"]):
                issue("error", f"{name}: apkg_version {m['apkg_version']!r} is not one apkg 0.9 can order",
                      target, name, pid)
                held.setdefault(target, {})[pid, level] = "error"
                continue
        elif not mkindex.ENGINE_VERSION.match(m["version"]):
            issue("rule", f"{name}: version {m['version']!r} is not one apkg 0.9 can order "
                          "(dotted numbers, optionally -rcN, -testN or -previewN, then -rN); "
                          f"a maintainer can give one in overrides/{name} as apkg_version", target, name, pid)
            held.setdefault(target, {})[pid, level] = "rule"
            continue
        if target not in ids["channels"]:
            issue("error", f"{name}: no channel for {target} in the keys", target, name, pid)
            continue
        if m.get("kind") == mkindex.SYSTEM_KIND and \
                (m["id"], m["arch"], m["abi"], m["sha256"]) not in reviewed:
            issue("rule", f"{name}: kind = \"system\" without a review of this archive in system-packages.toml; "
                          "a maintainer lists it there after checking every path", target, name, pid)
            held.setdefault(target, {})[pid, level] = "rule"
            continue
        leave, why = leave_out.get((name, m["sha256"]), ((), None))
        if leave:
            issue("notice", f"{name}: {len(leave)} member(s) of the author's archive left out by {RULES} "
                            f"({', '.join(leave)}): {why}", target, name, pid)
        wanted.setdefault(target, []).append((name, m, leave))
    for target, rows in wanted.items():
        by_id = {}
        for name, m, _ in rows:
            by_id.setdefault(m["id"], []).append((name, m))
        drop = {}
        for pid, releases in sorted(by_id.items()):
            for name, why in mkindex.same_release(releases):
                issue("error", f"{name}: {why}", target, name, pid)
                drop[name] = "error"
            for name, by in mkindex.superseded(releases):
                if name not in drop:
                    issue("notice", f"{name}: {by} is as new and more stable; nobody is offered this one, "
                                    "the file can go", target, name, pid)
                    drop[name] = "superseded"
        for name, m, _ in rows:
            if name in drop:
                held.setdefault(target, {})[m["id"], mkindex.maturity(m)] = drop[name]
        rows[:] = [row for row in rows if row[0] not in drop]
    seen = {(name, m["sha256"]) for t in wanted.values() for name, m, _ in t}
    for (name, sha) in sorted(leave_out):
        if (name, sha) not in seen and not a.only:
            issue("notice", f"{RULES}: {name} with archive {sha[:12]} has a [[leave_out]] rule, but no manifest "
                            "built now names that archive; the entry can go")
    for (name, sha), why in sorted(unsupported.items()):
        if (name, sha) not in listed_seen and not a.only:
            issue("notice", f"{RULES}: {name} with archive {sha[:12]} is listed as unsupported, but no approved "
                            "manifest names that archive now; the entry can go")

    out.mkdir(parents=True, exist_ok=True)
    summary, upstream_sizes, regressions = {}, {}, []
    for target, channel_id in sorted(ids["channels"].items()):
        directory = out / target
        directory.mkdir(parents=True, exist_ok=True)
        few, first, few_day = previous_head(tool, directory, channel_id, engine, channel_public)
        entries, second, last_day = previous_head(tool, directory, channel_id, engine, channel_public,
                                                  CURRENT_FULL)
        sequence, last_day = max(first, second), max(few_day, last_day)
        if last_day > day:
            sys.exit(f"{target}: published on {last_day}, after {day}")
        sources_file = directory / "sources.json"
        sources = json.loads(sources_file.read_text()) if sources_file.is_file() else {}
        by_digest = {entry_digest(tool, e): e for e in entries}
        kept_all = retained(tool, directory, engine, channel_public)
        prev_names = {e["descriptor"]["body"]["name"] for e in entries}
        old_by_name = {}
        for e in kept_all.values():
            old_by_name.setdefault(e["descriptor"]["body"]["name"], []).append(e)
        new_entries, new_sources, built, kept, removed, held_now = [], {}, [], [], [], {}
        mismatches = {}
        if target in restore:
            snap = directory / "snapshots" / restore[target] / "channel.json"
            if not snap.is_file():
                sys.exit(f"--restore {target}={restore[target]}: no such snapshot kept on the branch")
            for e in json.loads(snap.read_bytes())["body"]["entries"]:
                why = upstream_problem(tool, directory, e)
                if why:
                    sys.exit(f"--restore {target}: {e['descriptor']['body']['name']}: {why}")
                new_entries.append(e)
                d = entry_digest(tool, e)
                if d in sources:
                    new_sources[d] = sources[d]
            issue("restored", f"{target}: the entries of snapshot {restore[target]} published again", target)
        for name, m, leave in ([] if target in restore else wanted.get(target, [])):
            digest = build_digest(m, leave)
            # Any kept snapshot's build of the same manifest and archive, with
            # intact upstream/ parts: a revert on main costs no download.
            reuse = next((d for d, s in sources.items() if s.get("build") == digest and d in kept_all and
                          upstream_problem(tool, directory, kept_all[d]) is None), None)
            authority = ids["system_authority" if m.get("kind") == mkindex.SYSTEM_KIND else "apps_authority"]
            if reuse:
                new_entries.append(kept_all[reuse])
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
                            got = src.read_bytes()
                            raise Mismatch(f"{src.name}: not the archive the manifest names", len(got),
                                           hashlib.sha256(got).hexdigest())
                    else:
                        url = m["url"]
                        if url_from and url.startswith(url_from):
                            url = url_to + url[len(url_from):]
                        src = fetch(url, m["sha256"], m["size"], cache, waits)
                    key = keys / ("system.key" if m.get("kind") == mkindex.SYSTEM_KIND else "apps.key")
                    pkg = build_pkg(m, src, w, a.engine_source, engine, key, authority, leave)
                    entry = validated_entry(tool, a.engine_source, engine, pkg, channel_id,
                                            keys / "channel.key", w)
                    sha = entry["archive"]["sha256"]
                    up = directory / "upstream" / sha
                    if not (up / "upstream.json").is_file() or upstream_problem(tool, directory, entry):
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
                    why = upstream_problem(tool, directory, entry)
                    if why:
                        raise Unrebuildable(why)
            except Unavailable as exc:
                issue("unavailable", f"{name}: the author's archive could not be downloaded: {exc}",
                      target, name, m["id"])
                held_now[m["id"], mkindex.maturity(m)] = "unavailable"
                continue
            except Mismatch as exc:
                issue("mismatch", f"{name}: the author's archive changed: {exc}; nothing of it is published",
                      target, name, m["id"])
                held_now[m["id"], mkindex.maturity(m)] = "mismatch"
                mismatches[m["id"], mkindex.maturity(m)] = exc.sha256
                continue
            except (Unrebuildable, RuntimeError, OSError, subprocess.CalledProcessError, KeyError, ValueError) as exc:
                issue("error", f"{name}: {exc}", target, name, m["id"])
                held_now[m["id"], mkindex.maturity(m)] = "error"
                continue
            old = old_by_name.get(m["id"], [])
            old_pub = min((e.get("publication", {}) for e in old), default={},
                          key=lambda p: p.get("first_added", "9999"))
            entry["publication"] = first_days(history, m, old_pub, day)
            d = entry_digest(tool, entry)
            if d in kept_all:
                entry = kept_all[d]             # the same build: nothing changes
            new_entries.append(entry)
            dropped = [k for k in NOT_CARRIED if m.get(k)]
            new_sources[d] = {"manifest": name, "url": m["url"], "sha256": m["sha256"], "size": m["size"],
                              "build": digest, **({"not_carried": dropped} if dropped else {}),
                              **({"left_out": list(leave)} if leave else {})}
            built.append(m["id"])
        # What the channel had and this run did not replace stays, unless it
        # was withdrawn or a more stable release has caught up with it: a
        # package never leaves a channel by accident.
        replaced = {(e["descriptor"]["body"]["name"], level_of(e)) for e in new_entries}
        new_names = {n for n, _ in replaced}
        why_held = {**held.get(target, {}), **held_now}
        for d, e in ([] if target in restore else sorted(
                by_digest.items(), key=lambda x: (mkindex.MATURITY.index(level_of(x[1])), x[0]))):
            body = e["descriptor"]["body"]
            n, level = body["name"], level_of(e)
            if (n, level) in replaced:
                continue                        # this run's build of the package replaces it
            why = withdrawal(withdrawn, target, n, level)
            if why:
                removed.append(n)
                issue("withdrawn", f"{n} {body['version']} revision {body['revision']}: removed from {target} "
                                   f"({why})", target, None, n)
                continue
            if mkindex.superseded([("", release_of(e))] + [
                    ("", release_of(o)) for o in new_entries if o["descriptor"]["body"]["name"] == n]):
                issue("notice", f"{n} {body['version']} revision {body['revision']} ({level}): a more stable "
                                "release has caught up with it; no longer offered", target, None, n)
                continue
            why = upstream_problem(tool, directory, e)
            if why:
                issue("error", f"{n} {body['version']} revision {body['revision']}: the published entry "
                               f"cannot be kept, its parts are damaged: {why}", target, None, n)
                continue
            cls = why_held.get((n, level))
            if cls is None and sources.get(d, {}).get("manifest") in unreadable:
                cls = "error"
            if cls is None:
                issue("missing", f"{n} {body['version']} revision {body['revision']} is published in {target}, "
                                 "but no approved manifest builds it there and it is not withdrawn; kept. "
                                 f"Withdraw it in {RULES} or bring its manifest back", target, None, n)
                cls = "missing"
            if cls == "mismatch":
                src = json.loads((directory / "upstream" / e["archive"]["sha256"] / "upstream.json")
                                 .read_bytes())["source"]
                if src["sha256"] == mismatches.get((n, level)):
                    note = "the author's server still delivers the archive it was built from"
                else:
                    note = ("apkg 0.9 refuses to install it until the author's file is restored, "
                            "or a maintainer updates or withdraws the manifest")
                issue("mismatch", f"{n} {body['version']} revision {body['revision']} kept: its signed "
                                  f"parts are intact; {note}", target, None, n)
            new_entries.append(e)
            if d in sources:
                new_sources[d] = sources[d]
            print(f"{target}: kept {n} {body['version']} revision {body['revision']} ({cls})", flush=True)
            new_names.add(n)
        lost = sorted(prev_names - new_names - {n for (t, n, _) in withdrawn if t == target})
        if lost and target not in restore:
            regressions.append(f"{target}: {', '.join(lost)} would disappear without a withdrawal")
            summary[target] = {"channel_id": channel_id, "state": "refused", "sequence": sequence,
                               "previous": len(prev_names), "packages": len(new_names), "lost": lost}
            continue
        def other(old, new):
            return {entry_digest(tool, e): e for e in old} != {entry_digest(tool, e): e for e in new}

        # The stable list first, then the full one, each only when it has
        # something new: the full list keeps the higher sequence, and when it
        # is the stable list again, that one comes after what was read last.
        stable = [e for e in new_entries if level_of(e) == "stable"]
        levelled = [e for e in new_entries if level_of(e) != "stable"]
        state, size, anew = "unchanged", None, max(day, last_day)
        if not first or other(few, stable) or (not levelled and second > first):
            sequence += 1
            _, size = publish(tool, engine, directory, channel_id, keys / "channel.key", stable, sequence,
                              anew, CURRENT)
            first, state = sequence, "published"
        if not levelled:
            point(directory, CURRENT_FULL, (directory / CURRENT).read_text().strip())
        elif other(entries, new_entries) or second <= first:
            sequence += 1
            _, size = publish(tool, engine, directory, channel_id, keys / "channel.key", new_entries, sequence,
                              anew, CURRENT_FULL)
            state = "published"
        head = (directory / CURRENT).read_text().strip()
        # Every build a kept snapshot names keeps its source record, so an
        # earlier entry can be reused (publish_channel.py prunes both).
        for d in kept_all:
            if d in sources and d not in new_sources:
                new_sources[d] = sources[d]
        sources_file.write_text(json.dumps(new_sources, indent=1, sort_keys=True) + "\n")
        summary[target] = {"channel_id": channel_id, "state": state, "sequence": sequence, "snapshot": head,
                           "previous": len(prev_names), "packages": len(new_names), "entries": len(new_entries),
                           "built": built, "kept": len(kept), "removed": removed,
                           "held": {n if lv == "stable" else f"{n} ({lv})": c
                                    for (n, lv), c in sorted(why_held.items()) if n in new_names},
                           "full": (directory / CURRENT_FULL).read_text().strip(),
                           "levelled": sorted((release_of(e) | {"name": e["descriptor"]["body"]["name"]}
                                               for e in levelled), key=lambda x: (x["name"], x["maturity"])),
                           "lost": sorted(prev_names - new_names)}
        parts = sum(f.stat().st_size for f in (directory / "upstream").rglob("*") if f.is_file()) \
            if (directory / "upstream").is_dir() else 0
        print(f"{target}: {state}, sequence {sequence}, {len(new_names)} package(s) (before: {len(prev_names)}), "
              f"{len(built)} built ({', '.join(built) or 'none'}), {len(kept)} kept"
              + (f", withdrawn {', '.join(removed)}" if removed else "")
              + (f", {len(levelled)} testing or experimental for apkg 1.1" if levelled else "")
              + (f", channel.json {size} bytes" if size else "")
              + f", upstream/ {parts} bytes ({upstream_sizes.get(target, 0)} of them objects "
                "this run kept beside the channel)", flush=True)

    (out / "policy.json").write_bytes(tool.encode(policy(engine, keys, ids)))
    (out / "policy-apps.json").write_bytes(tool.encode(policy(engine, keys, ids, with_system=False)))
    if a.also_trust:
        (out / "policy-combined.json").write_text(combined_policy(
            policy(engine, keys, ids, with_system=False), a.also_trust))
    document = {"name": a.name, "channels": {t: ids["channels"][t] for t in sorted(ids["channels"])},
                "authorities": {"apps": ids["apps_authority"], "system": ids["system_authority"]}}
    if a.publisher:
        document["publisher"] = a.publisher
    (out / "channels.json").write_text(json.dumps(document, indent=1, sort_keys=True) + "\n")
    damaged = [] if regressions else verify_channels(tool, out, engine, channel_public)
    for i in issues:
        print(f"{i['class']}: " + (f"{i['target']}: " if i["target"] and i["target"] not in i["message"] else "")
              + i["message"])
    for r in regressions + damaged:
        print(f"refused: {r}")
    errors = [i for i in issues if i["class"] in ERROR_CLASSES]
    status = 2 if regressions or damaged else PUBLISH_BUT_FAIL if errors else 0
    if a.report:
        a.report.write_text(json.dumps({"status": status, "targets": summary, "issues": issues,
                                        "refused": regressions + damaged}, indent=1, sort_keys=True) + "\n")
    if status == 2:
        print("nothing may be published: a published package would disappear, or the channels are not "
              "consistent", flush=True)
    sys.exit(status)


if __name__ == "__main__":
    main()
