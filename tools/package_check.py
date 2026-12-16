"""The checks apkg-pack runs on a manifest and the archive it describes, and
the catalogue's pull request check runs again: one report, with every
problem numbered and each saying what is wrong, where, and how to fix it.

    report = package_check.check(manifest, "eleven.toml", data, "eleven.zip")

The manifest may be the archive's own .arospkg/manifest.toml or a separate
file beside an archive the author already publishes (AROS Archives, Aminet,
a GitHub release); nothing has to be added to the archive. The rules are
mkindex.py's and review.py's, imported, so a package that passes here is
one the catalogue accepts.

Nothing in the archive is unpacked to disk or run: member names are listed
and the first bytes of each file read.
"""
import hashlib
import io
import re
import tempfile
import zipfile
from pathlib import Path

import mkindex
import review

# The (arch, abi) pairs the catalogue carries, and what they are.
TARGETS = {
    ("x86_64", "v1"): ("mainline AROS x86_64 (ABIv1)", "x86_64-aros-v1-native"),
    ("x86_64", "v11"): ("ABIv11 distributions, x86_64", "x86_64-aros-v11-native"),
    ("aarch64", "v1"): ("AROS for the Raspberry Pi, AArch64 (ABIv1)", "aarch64-aros-v1-raspi"),
    ("i386", "v0"): ("AROS i386 (ABIv0)", "i386-aros-v0-native"),
}
APP_ROOT = "SYS:Packages"
SYSTEM_ROOT = "SYS:"
GUIDE = "docs/guide/metadata.md"

# How to fix what mkindex.check and check_members report, by the field the
# message starts with.
FIXES = {
    "id": "use lowercase letters, digits, '.', '_' or '-', starting with a letter, e.g. id = \"eleven\"",
    "version": "give the upstream version as a string, e.g. version = \"0.7\"",
    "revision": "an integer from 1, raised for every rebuild of the same version, e.g. revision = 1",
    "kind": "kind = \"app\" for a program in its own drawer, \"system\" for files that go into the system",
    "arch": "arch = \"x86_64\", \"aarch64\" or \"i386\": the CPU the programs are built for",
    "abi": "abi = \"v1\" (mainline, Raspberry Pi), \"v11\" (ABIv11 distributions) or \"v0\" (i386)",
    "depends_checked": "check which other packages it needs, list them in depends, then set depends_checked = true",
    "subdir": "name the drawer at the top of the archive that holds the files to install",
    "icon": "name the drawer icon, a member at the top of the archive such as \"MyApp.info\"",
    "launch": "see [launch] in " + GUIDE,
    "config": "list files the package installs, relative to its drawer (to the system root for kind = \"system\")",
    "member": "rename or remove that member and upload the archive again",
    "requires_system": "each [[requires_system]] has type = \"library\" and id = \"name.library\"",
    "post_install_notes": "at most 8 lines of printable ASCII, 159 characters each",
    "url": "an https:// address that will always return these exact bytes",
    "size": "leave size out; apkg-pack measures it",
    "sha256": "leave sha256 out; apkg-pack measures it",
    "status": "leave status out; the catalogue sets it",
}


class Problem:
    def __init__(self, what, where, fix):
        self.what, self.where, self.fix = what, where, fix


class Report:
    def __init__(self):
        self.problems, self.notes, self.facts = [], [], {}
        self.preview = []           # (path, what) in installation order

    def add(self, what, where, fix):
        self.problems.append(Problem(what, where, fix))


def field_of(text):
    """The manifest key a message is about: "config[1]: ..." -> config."""
    hit = re.match(r"(?:missing |status is |)([a-z_]+)(?:\[\d+\]|\.[a-z_]+)?\b", text)
    return hit.group(1) if hit else None


def explain(rep, text, manifest_name, archive_name):
    key = field_of(text)
    if text.startswith("member ") or text.startswith("subdir:") and "not" in text or "installs no" in text:
        where = f"{archive_name}"
    elif key:
        where = f"{manifest_name}, key {key}"
    else:
        where = manifest_name
    fix = FIXES.get(key) or f"see {GUIDE}"
    if key in mkindex.SYSTEM_REFUSED and "system package" in text:
        fix = f"remove {key} from the manifest"
    if text.startswith("missing "):
        fix = f"add {key} to the manifest; " + (FIXES.get(key) or f"see {GUIDE}")
    rep.add(text, where, fix)


def lha_sizes(path):
    """{file member: unpacked size} of an LHA, from lhasa's listing; the
    size is the number before the ratio and the date. Members it lists in another
    shape are left out (their size counts as 0)."""
    import re
    import subprocess
    out = subprocess.run(["lha", "lq", str(path)], capture_output=True, text=True).stdout
    line = re.compile(r" (\d+) +\S+ +[A-Z][a-z]{2} +\d{1,2} +(?:\d{2}:\d{2}|\d{4}) (.+)$")
    sizes = {}
    for ln in out.splitlines():
        hit = line.search(ln)
        if hit and not hit.group(2).endswith("/"):
            name = hit.group(2).split(" -> ", 1)[0] if ln.startswith("l") else hit.group(2)
            sizes[name] = int(hit.group(1))
    return sizes


def read_archive(data):
    """(kind, member names in order, {file member: first 64 bytes}, {member: size}, links)."""
    if data[:4] == b"PK\x03\x04":
        z = zipfile.ZipFile(io.BytesIO(data))
        infos = z.infolist()
        names = [i.filename for i in infos]
        heads, sizes = {}, {}
        import stat
        links = [i.filename for i in infos if stat.S_ISLNK(i.external_attr >> 16)]
        for i in infos:
            if not i.is_dir():
                sizes[i.filename] = i.file_size
                if i.filename not in links:
                    with z.open(i) as f:
                        heads[i.filename] = f.read(64)
        return "zip", names, heads, sizes, links
    if data[2:3] == b"-" and data[6:7] == b"-":
        with tempfile.TemporaryDirectory() as d:
            a = Path(d) / "a.lha"
            a.write_bytes(data)
            try:
                names = mkindex.archive_list(a)
            except FileNotFoundError:
                raise ValueError("an LHA archive is read with the lha command (lhasa), which is not "
                                 "installed here") from None
            files = [n for n in names if not n.endswith("/")]
            heads = review.member_heads(a, files)
            links = mkindex.archive_links(a)
            return "lha", names, heads, lha_sizes(a), links
    raise ValueError("neither a ZIP nor an LHA archive")


def check(m, manifest_name, data, archive_name, url=None):
    """Check manifest dict `m` against the archive bytes `data`. The author
    stage: url, size and sha256 may be given (they must then agree with the
    file); the catalogue fills them in when they are not."""
    rep = Report()
    size, sha = len(data), hashlib.sha256(data).hexdigest()
    rep.facts.update(size=size, sha256=sha, archive=archive_name, kind=m.get("kind"))
    rep.facts["package"] = f"{m.get('id')} {m.get('version')}" + \
        (f" revision {m['revision']}" if m.get("revision") else "") + f", kind {m.get('kind')}"
    if url or m.get("url"):
        rep.facts["url"] = url or m.get("url")

    if "size" in m and m["size"] != size:
        rep.add(f"size: the manifest says {m['size']}, the archive has {size} bytes",
                f"{manifest_name}, key size", "remove size, or give the archive it was measured on")
    if "sha256" in m and m["sha256"] != sha:
        rep.add(f"sha256: the manifest says {m['sha256']}, the archive has {sha}",
                f"{manifest_name}, key sha256", "remove sha256, or give the archive it was measured on")
    given_url = m.get("url")
    if given_url is not None and (not isinstance(given_url, str) or not given_url.startswith("https://")):
        rep.add("url: not an https:// address", f"{manifest_name}, key url", FIXES["url"])
    if url and isinstance(given_url, str) and given_url != url:
        rep.add(f"url: the manifest says {given_url}, the submission is for {url}",
                f"{manifest_name}, key url", "remove url from the manifest or submit that address")
    if "status" in m:
        rep.notes.append("status is set by the catalogue when a maintainer merges it; the value here is ignored")
    author = {k: v for k, v in m.items() if k not in mkindex.PUBLICATION_FIELDS}
    for text in mkindex.check(author, "author"):
        explain(rep, text, manifest_name, archive_name)

    arch, abi, kind = m.get("arch"), m.get("abi"), m.get("kind")
    system = kind == mkindex.SYSTEM_KIND
    if arch in mkindex.ARCHES and abi in mkindex.ABIS:
        target = TARGETS.get((arch, abi))
        if target is None:
            rep.add(f"arch/abi: {arch} with ABI {abi} is no AROS system the catalogue serves",
                    f"{manifest_name}, keys arch and abi",
                    "use x86_64 with v1 or v11, aarch64 with v1, or i386 with v0")
        else:
            rep.facts["target"] = f"{arch}/{abi}: {target[0]}"
            rep.facts["engine_target"] = target[1]
    if kind not in (None, "", "app", "tool", "data", "system"):
        rep.notes.append(f"kind {kind!r}: apkg 0.9 knows app, tool, data and system; "
                         "the AROS Packages channel will refuse it")
    if isinstance(m.get("version"), str) and not mkindex.ENGINE_VERSION.match(m["version"]):
        rep.notes.append(f"version {m['version']!r}: apkg 0.9 orders only dotted numbers such as 1.2.3, "
                         "optionally with -rc1, -test1 or -preview1; with this version the package reaches "
                         "apkg 0.8 only, not the AROS Packages channel")
    if system and "post_install_notes" in m:
        rep.notes.append("post_install_notes are shown by apkg 0.8 only; the AROS Packages channel "
                         "does not carry them yet")

    try:
        akind, names, heads, sizes, links = read_archive(data)
    except Exception as exc:
        lha_missing = "lhasa" in str(exc)
        rep.add(f"the archive cannot be read: {exc}", archive_name,
                "install lhasa (Homebrew, apt, dnf: lhasa; Windows: lhasa.exe) and run the check again"
                if lha_missing else "upload a ZIP (or LHA) archive; apkg reads no other format")
        return rep
    nameset = set(names)
    rep.facts["members"] = len(names)
    if ".arospkg/manifest.toml" in nameset and manifest_name != f"{archive_name}:.arospkg/manifest.toml":
        rep.notes.append(f"{archive_name} has its own .arospkg/manifest.toml; it is not used: "
                         f"{manifest_name} is what is checked and submitted")
    for n in links:
        rep.add(f"member {n} is a symbolic link; apkg installs none", archive_name,
                "replace the link with the file itself")
    for text in review.collisions(names):
        rep.add(text, archive_name, "AROS compares names without case: give each member its own name")
    if size > review.MAX_DOWNLOAD:
        rep.add(f"the archive is {size} bytes; apkg downloads at most {review.MAX_DOWNLOAD}",
                archive_name, "split the package")
    if akind == "zip":
        big = max(sizes.items(), key=lambda x: x[1], default=("", 0))
        if big[1] > review.MAX_MEMBER_ZIP:
            rep.add(f"member {big[0]} unpacks to {big[1]} bytes; apkg takes {review.MAX_MEMBER_ZIP}",
                    archive_name, "split the file or the package")
        if sum(sizes.values()) > review.MAX_TOTAL:
            rep.add(f"the members unpack to {sum(sizes.values())} bytes; apkg takes {review.MAX_TOTAL}",
                    archive_name, "split the package")
    for text in mkindex.check_members(author, nameset, archive_name):
        explain(rep, text, manifest_name, archive_name)
    app = (m["subdir"] + "/" if m.get("subdir") else "") + mkindex.APP_FILE
    if not system and app in nameset:
        z = zipfile.ZipFile(io.BytesIO(data)) if akind == "zip" else None
        if z:
            for text in mkindex.app_description_problems(author, z.read(app), f"{archive_name}:{app}"):
                rep.add(text, f"{archive_name}:{app}", "let apkg-pack write it, or make it say what [launch] says")

    # The CPU of the programs. ELF headers name the CPU, not the AROS ABI.
    if arch in review.ELF_MACHINE:
        inst = mkindex.installed_members(author, nameset)
        mine = {n for n in inst.values() if not n.endswith("/")}
        result, detail = review.check_cpu(author, {n: h for n, h in heads.items() if n in mine})
        if result == "failed" and not system:
            rep.add(f"arch: {detail}", f"{manifest_name}, key arch, and the programs in {archive_name}",
                    "set arch to the CPU the programs are built for, or upload the build for "
                    f"{arch}")
        elif result != "not-applicable":
            rep.notes.append(f"CPU: {detail}" + ("; a system package may carry files for another CPU"
                                                 if system else ""))
            if not system and "another CPU" in detail:
                rep.notes.append("apkg 0.9 refuses an application whose drawer holds programs for another CPU; "
                                 "this package reaches apkg 0.8 only until they are removed")
        else:
            rep.notes.append(f"CPU: {detail}")
    # Names apkg 0.9 cannot carry (apkg 0.8 installs them as they are).
    # Shown as mkindex.member_text reads them: UTF-8, else Latin-1.
    shown = {n: n for n in names}
    if akind == "zip":
        with zipfile.ZipFile(io.BytesIO(data)) as z:
            shown = {i.filename: mkindex.member_text(mkindex.zip_stored_name(i)) for i in z.infolist()}
    odd = sorted({shown.get(n, n).rstrip("/") for n in mkindex.installed_members(author, nameset).values()
                  if mkindex.engine_name_problem(shown.get(n, n))})
    if odd:
        rep.notes.append(f"{len(odd)} member name(s) apkg 0.9 cannot carry ("
                         + mkindex.engine_name_problem(odd[0]) + "): "
                         + ", ".join(repr(n) for n in odd[:4]) + (", ..." if len(odd) > 4 else "")
                         + "; rename them in the archive, or this package reaches apkg 0.8 only until the "
                         "catalogue leaves them out (aros-packages.toml, [[leave_out]])")
    rep.notes.append("ABI: not visible in the files; make sure the programs were built for ABI "
                     f"{abi} ({TARGETS.get((arch, abi), ('?',))[0]})")

    # Where everything goes.
    inst = mkindex.installed_members(author, nameset)
    config = {c.lower() for c in (m.get("config") or []) if isinstance(c, str)}
    files = sorted(r for r in inst if not r.endswith("/"))
    drawers = sorted(r for r in inst if r.endswith("/"))
    rep.facts["files"] = len(files)
    rep.facts["unpacked"] = sum(sizes.get(inst[r], 0) for r in files)
    if system:
        base = SYSTEM_ROOT
        for d in drawers:
            if not any(f.lower().startswith(d.lower()) for f in files):
                rep.notes.append(f"{d} is an empty drawer in the archive; it is created on the system")
    else:
        # apkg 0.9 keeps the drawer as it is in the archive inside the
        # package's folder; apkg 0.8 put its contents in SYS:Packages/<id>/.
        folder = f"{APP_ROOT}/{m.get('id', '?')}/"
        base = folder + (f"{m['subdir']}/" if m.get("subdir") else "")
        rep.preview.append((folder, "the package's folder, owned by apkg"))
        if m.get("icon"):
            rep.preview.append((folder + m["icon"], "drawer icon"))
        if isinstance(m.get("launch"), dict):
            rep.preview.append((base + m["launch"].get("executable", "?"),
                                f"started by apkg run ({m['launch'].get('mode')})"))
        rep.notes.append(f"paths as apkg 0.9 installs them; apkg 0.8 puts the drawer's contents in "
                         f"{APP_ROOT}/{m.get('id', '?')}/ and the icon beside it")
    for d in drawers:
        if not any(f.lower().startswith(d.lower()) for f in files):
            rep.preview.append((base + d, "empty drawer"))
    for f in files:
        what = ""
        if f.lower() in config:
            what = "configuration: an edited copy is kept on update"
            if system and f.startswith("Prefs/Env-Archive/"):
                what += f" (ENVARC:{f[len('Prefs/Env-Archive/'):]})"
        rep.preview.append((base + f, what))
    if system:
        rep.notes.append("a system package is installed only by apkg 0.9 from the AROS Packages channel, "
                         "into the system volume; apkg 0.9 cannot remove one (a newer version replaces it)")
    return rep


def format_report(rep, title, show_all=False, preview_lines=24):
    out = [title, ""]
    f = rep.facts
    for k, label in (("package", "package"), ("target", "target"), ("engine_target", "apkg 0.9"),
                     ("archive", "archive"), ("size", "size"), ("sha256", "sha256"), ("url", "url")):
        if k in f:
            out.append(f"  {label:<9} {f[k]}" + (" bytes" if k == "size" else ""))
    if "files" in f:
        out.append(f"  {'installs':<9} {f['files']} files, {f['unpacked']} bytes unpacked")
    out.append("")
    if rep.problems:
        out.append(f"{len(rep.problems)} problem{'s' if len(rep.problems) != 1 else ''}:")
        out.append("")
        for i, p in enumerate(rep.problems, 1):
            out.append(f"  {i}. {p.what}")
            out.append(f"     where: {p.where}")
            out.append(f"     fix:   {p.fix}")
        out.append("")
    if rep.notes:
        out.append("Notes:")
        out += [f"  - {n}" for n in rep.notes]
        out.append("")
    if rep.preview:
        system = f.get("kind") == mkindex.SYSTEM_KIND
        out.append("Installation preview (" + ("system package: paths on the system volume"
                                              if system else "application: apkg's default root "
                                              f"{APP_ROOT}; another with --root") + "):")
        rows = rep.preview if show_all else rep.preview[:preview_lines]
        width = min(max(len(p) for p, _ in rows), 60)
        out += [f"  {p:<{width}}  {w}".rstrip() for p, w in rows]
        if len(rows) < len(rep.preview):
            out.append(f"  ... and {len(rep.preview) - len(rows)} more (--list shows every path)")
        out.append("")
    return "\n".join(out)
