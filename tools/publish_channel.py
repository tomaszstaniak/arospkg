#!/usr/bin/env python3
"""Publish "AROS Packages", the signed apkg 0.9 channels, after the
catalogue was published (the publish workflow's second step).

    publish_channel.py INDEX_DIR --remote URL --engine-source APKG-FUSION
                       [--branch channel] [--cache DIR] [--keep-snapshots N]

INDEX_DIR is the catalogue as just published. The channels are made by
mkchannel.py from its manifests, continuing from the metadata on the branch
`channel`, and published there: <target>/current and current-1.1 (the
stable releases, and all of them for apkg 1.1), <target>/snapshots/,
<target>/upstream/, <target>/sources.json, policy.json, policy-apps.json,
channels.json and a README.

No package archive is published anywhere. The authors keep publishing
their ZIP and LHA archives at the addresses in the manifests; apkg 0.9
downloads one from there and writes the signed PKG/1 archive again from it
and the small files in <target>/upstream/<sha256>/ (mkchannel.py).

The branch holds one commit without history, replaced at every
publication: signed snapshots need no history, and every one is kept for
--keep-snapshots publications, with the upstream/ parts their entries
name, so a reader that saw the previous `current` (the raw file server
caches it for minutes) still finds its snapshot and can install from it.
Every published commit also gets a tag, channel-YYYYMMDD-HHMMSS (UTC), so
that it stays reachable after the branch moves on: a distribution pins the
state of the catalogue it is built from by that commit. The branch and the
tag go in one atomic push (both refs or neither), so no published state is
left without its tag.
The push names the commit it replaces (--force-with-lease), so a run that
started from an older branch is refused rather than replacing a newer
channel; only this workflow writes the branch, one run at a time.

What reaches the branch is checked before the push: mkchannel.py keeps the
last entry of every package that is not withdrawn in the catalogue's
aros-packages.toml (its exit status says whether the channels may be
published), and this step checks again, on the files about to be pushed,
that every `current` names a snapshot signed with the channel key, that
every entry of every kept snapshot has intact upstream/ parts, and that no
package the branch listed in a channel is missing from it unless withdrawn.
Anything wrong there and nothing is pushed. Errors that leave the channels
consistent (a new manifest that cannot be built, an author's archive that
changed) are published with the previous entries kept, and then fail the
step, so the run is red and names them; warnings (a listed unsupported
manifest, an author's server that did not answer) are only reported. A
table of each target before and after goes to the run's summary.

A return to an earlier channel is --restore TARGET=SNAPSHOT (the workflow's
restore_channel input): the entries of a kept snapshot are signed again
under the next sequence, since apkg 0.9 never accepts a lower one.

The signing keys come from APKG_PACKAGES_KEYS (base64 of a tar.gz of the
keys drawer, tools/make-channel-keys.sh). Without it nothing is done and
the run says so: the catalogue for apkg 0.8 is published either way. The
token for the push comes from TOKEN.
"""
import argparse
import base64
import io
import json
import os
import shutil
import subprocess
import sys
import tarfile
import tempfile
import time
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
import mkchannel  # noqa: E402
BOT = ["-c", "user.name=arospkg-index",
       "-c", "user.email=41898282+github-actions[bot]@users.noreply.github.com"]


def git(repo, *args, check=True, env=None):
    r = subprocess.run(["git", *args], cwd=repo, capture_output=True, text=True, env=env)
    if check and r.returncode:
        raise SystemExit(f"git {' '.join(a for a in args if 'x-access-token' not in a)}: {r.stderr.strip()}")
    return r


def keys_from_env(into):
    blob = os.environ.get("APKG_PACKAGES_KEYS", "").strip()
    if not blob:
        return False
    into.mkdir(mode=0o700)
    with tarfile.open(fileobj=io.BytesIO(base64.b64decode(blob)), mode="r:gz") as t:
        names = set(t.getnames())
        want = {"apps.key", "system.key", "channel.key", "identities.json"}
        if names != want:
            raise SystemExit(f"APKG_PACKAGES_KEYS holds {sorted(names)}; expected {sorted(want)}")
        for m in t.getmembers():
            if not m.isfile():
                raise SystemExit(f"APKG_PACKAGES_KEYS: {m.name} is not a file")
            (into / m.name).write_bytes(t.extractfile(m).read())
            (into / m.name).chmod(0o600)
    return True


def readme(out, repo, branch):
    base = f"https://raw.githubusercontent.com/{repo}/{branch}/"
    chans = json.loads((out / "channels.json").read_text())
    rows = "\n".join(f"| {t} | `{base}{t}/` | `{cid}` |" for t, cid in chans["channels"].items())
    levels = releases_table(out)
    return f"""# {chans['name']}

The signed apkg 0.9 channels of the catalogue in this repository, one per
AROS target. They are generated from the same reviewed manifests as
`index-v3.json` on `main`, by the publish workflow, and nothing else writes
this branch.

| Target | Endpoint | Channel id |
|---|---|---|
{rows}

## Testing and Experimental releases

{levels}

`<target>/current` names the list of stable releases, for apkg 1.0.
`<target>/current-1.1` names the full list and is what apkg 1.1 and later
read, at the same address and under the same channel id. The two are the same
snapshot while there is no testing or experimental release.

## What else is here

`policy.json` is the trust policy a root starts with: the applications
authority `{chans['authorities']['apps']}`, the system authority
`{chans['authorities']['system']}` (the only one with the `system`
permission, for system packages a maintainer reviewed) and the channel keys.
`policy-apps.json` is the same without the system authority.

No package archive is stored here. apkg 0.9 downloads the author's own ZIP
or LHA archive from the address in the catalogue and writes the signed
archive again from it and the files in `<target>/upstream/<sha256>/`, then
checks it against the signed channel entry before installing anything.
"""


def releases_table(out):
    """The testing and experimental releases on offer, for the README."""
    found = {}
    for d in sorted(p for p in out.iterdir() if (p / mkchannel.CURRENT_FULL).is_file()):
        head = (d / mkchannel.CURRENT_FULL).read_text().strip()
        entries = json.loads((d / "snapshots" / head / "channel.json").read_bytes())["body"]["entries"]
        stable = {e["descriptor"]["body"]["name"]: mkchannel.release_of(e) for e in entries
                  if mkchannel.level_of(e) == "stable"}
        for e in entries:
            r, name = mkchannel.release_of(e), e["descriptor"]["body"]["name"]
            if r["maturity"] != "stable":
                now = stable.get(name)
                key = (name, r["maturity"], f"{r['version']} revision {r['revision']}",
                       f"{now['version']} revision {now['revision']}" if now else "none")
                found.setdefault(key, []).append(d.name)
    if not found:
        return "None at the moment: every package here is a stable release."
    return ("They are installed only by those who ask for one: `apkg install --testing NAME`, "
            "`apkg install --experimental NAME`, or a confirmation in PkgManager (apkg 1.1).\n\n"
            "| Package | Status | Version | Stable release | Targets |\n|---|---|---|---|---|\n" +
            "\n".join(f"| {n} | {lv.capitalize()} | {v} | {st} | {', '.join(t)} |"
                      for (n, lv, v, st), t in sorted(found.items())))


def prune(target_dir, keep):
    """Keep the newest `keep` snapshots (by sequence) of each list and the
    ones published now, and the upstream/ parts and source records of the
    archives they name."""
    snaps = {True: [], False: []}
    for s in (target_dir / "snapshots").iterdir():
        try:
            body = json.loads((s / "channel.json").read_bytes())["body"]
            seq, full = int(body["sequence"]), any(mkchannel.level_of(e) != "stable" for e in body["entries"])
        except (OSError, ValueError, KeyError):
            seq, full = -1, False
        snaps[full].append((seq, s))
    current = {(target_dir / p).read_text().strip() for p in (mkchannel.CURRENT, mkchannel.CURRENT_FULL)}
    for rows in snaps.values():
        for _, s in sorted(rows, reverse=True)[keep:]:
            if s.name not in current:
                shutil.rmtree(s)
    named, entries = set(), []
    for s in (target_dir / "snapshots").iterdir():
        for e in json.loads((s / "channel.json").read_bytes())["body"]["entries"]:
            named.add(e["archive"]["sha256"])
            entries.append(e)
    if (target_dir / "upstream").is_dir():
        for d in (target_dir / "upstream").iterdir():
            if d.name not in named:
                shutil.rmtree(d)
    return entries


def prune_sources(target_dir, tool, entries):
    f = target_dir / "sources.json"
    if f.is_file():
        keep = {mkchannel.entry_digest(tool, e) for e in entries}
        sources = json.loads(f.read_text())
        f.write_text(json.dumps({d: s for d, s in sources.items() if d in keep}, indent=1, sort_keys=True) + "\n")


def withdrawn_releases(index_dir):
    try:
        return mkchannel.load_rules(index_dir)[1]
    except ValueError as exc:
        raise SystemExit(str(exc))


def lost_packages(before_dir, out, withdrawn, restored):
    """Per target, the packages a list on the branch had before and does not
    have now, without a withdrawal."""
    lost = {}
    for d in sorted(p for p in before_dir.iterdir() if (p / "current").is_file()):
        if d.name in restored:
            continue
        gone = set()
        for pointer, levels in ((mkchannel.CURRENT, ("stable",)), (mkchannel.CURRENT_FULL, mkchannel.mkindex.MATURITY)):
            before = set(mkchannel.current_names(d, pointer) or [])
            now = set(mkchannel.current_names(out / d.name, pointer) or [])
            gone |= {n for n in before - now
                     if not any(mkchannel.withdrawal(withdrawn, d.name, n, lv) for lv in levels)}
        gone = sorted(gone)
        if gone:
            lost[d.name] = gone
    return lost


def step_summary(report, lost, problems, pushed):
    """Markdown for the run's summary page."""
    lines = ["## AROS Packages channels", ""]
    if problems or lost:
        lines += ["**Not published.**", ""] + [f"- {p}" for p in problems] + \
                 [f"- {t}: {', '.join(n)} would disappear without a withdrawal" for t, n in lost.items()] + [""]
    elif pushed is not None:
        lines += ["Published." if pushed else "Unchanged.", ""]
    lines += ["| Target | State | Packages before | Packages now | Built | Reused | Kept back | Withdrawn |",
              "|---|---|---|---|---|---|---|---|"]
    for t, s in sorted(report.get("targets", {}).items()):
        held = ", ".join(f"{n} ({c})" for n, c in s.get("held", {}).items()) or "-"
        lines.append(f"| {t} | {s['state']} | {s.get('previous', '-')} | {s.get('packages', '-')} | "
                     f"{len(s.get('built', []))} | {s.get('kept', '-')} | {held} | "
                     f"{', '.join(s.get('removed', [])) or '-'} |")
    levelled = [(t, x) for t, s in sorted(report.get("targets", {}).items()) for x in s.get("levelled", [])]
    if levelled:
        lines += ["", "### Testing and Experimental releases, for apkg 1.1 and later", ""] + \
                 [f"- {t}: {x['name']} {x['version']} revision {x['revision']} ({x['maturity']})" for t, x in levelled]
    groups = [("Errors (the run fails; the previous entries stay)", mkchannel.ERROR_CLASSES),
              ("Warnings", mkchannel.WARNING_CLASSES), ("Notes", ("withdrawn", "restored", "notice"))]
    for title, classes in groups:
        rows = [i for i in report.get("issues", []) if i["class"] in classes]
        if rows:
            lines += ["", f"### {title}", ""] + [f"- {i['class']}: {i['message']}" for i in rows]
    return "\n".join(lines) + "\n"


def annotate(report):
    for i in report.get("issues", []):
        level = "error" if i["class"] in mkchannel.ERROR_CLASSES else \
            "warning" if i["class"] in mkchannel.WARNING_CLASSES else "notice"
        print(f"::{level}::AROS Packages {i['class']}: {i['message']}", flush=True)


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("index_dir", type=Path)
    ap.add_argument("--remote", required=True)
    ap.add_argument("--repo", help="OWNER/NAME for the README (default: from --remote)")
    ap.add_argument("--engine-source", required=True, type=Path)
    ap.add_argument("--branch", default="channel")
    ap.add_argument("--cache", default=".cache/channel-archives")
    ap.add_argument("--keep-snapshots", type=int, default=8)
    ap.add_argument("--restore", action="append", default=[], metavar="TARGET=SNAPSHOT",
                    help="publish a kept snapshot's entries again under a new sequence (mkchannel.py --restore)")
    ap.add_argument("--retry-waits", help=argparse.SUPPRESS)
    ap.add_argument("--use-local-copies", help=argparse.SUPPRESS)
    ap.add_argument("--published-on", help=argparse.SUPPRESS)
    ap.add_argument("--rewrite-url", help=argparse.SUPPRESS)
    a = ap.parse_args()
    repo = a.repo or a.remote.rstrip("/").removesuffix(".git").split("github.com/")[-1]
    env = dict(os.environ)
    push_url = a.remote
    if env.get("TOKEN") and a.remote.startswith("https://"):
        push_url = "https://x-access-token:" + env["TOKEN"] + "@" + a.remote[len("https://"):]
    summary_file = env.get("GITHUB_STEP_SUMMARY")
    work = Path(tempfile.mkdtemp(prefix="publish-channel-"))
    try:
        keys = work / "keys"
        if not keys_from_env(keys):
            print("APKG_PACKAGES_KEYS is not set: the AROS Packages channels are not published", flush=True)
            return
        withdrawn = withdrawn_releases(a.index_dir)
        engine_source = a.engine_source.resolve()
        engine = engine_source / "build/apkg"
        tool = mkchannel.load_channel_tool(engine_source)
        channel_public = mkchannel.public_key(engine, keys / "channel.key")
        out = work / "branch"
        out.mkdir()
        git(out, "init", "-q")
        before = git(out, "ls-remote", "--heads", a.remote, a.branch).stdout.split()
        before = before[0] if before else None
        before_dir = work / "before"
        before_dir.mkdir()
        if before:
            git(out, "fetch", "-q", "--depth", "1", a.remote, f"refs/heads/{a.branch}")
            git(out, "checkout", "-q", "FETCH_HEAD")
            # The branch as it was, to compare with what is about to be pushed.
            shutil.copytree(out, before_dir, dirs_exist_ok=True, ignore=shutil.ignore_patterns(".git"))
        report_file = work / "report.json"
        # The checks read untrusted archives: no token in their environment.
        clean = {k: v for k, v in env.items() if k not in ("TOKEN", "GH_TOKEN", "APKG_PACKAGES_KEYS")}
        cmd = [sys.executable, str(HERE / "mkchannel.py"), "--index", str(a.index_dir),
               "--engine-source", str(engine_source), "--keys", str(keys), "--out", str(out),
               "--cache", a.cache, "--report", str(report_file)]
        for r in a.restore:
            cmd += ["--restore", r]
        for opt in ("retry_waits", "use_local_copies", "published_on", "rewrite_url"):
            if getattr(a, opt):
                cmd += ["--" + opt.replace("_", "-"), getattr(a, opt)]
        r = subprocess.run(cmd, env=clean)
        report = json.loads(report_file.read_text()) if report_file.is_file() else {}
        annotate(report)
        problems = list(report.get("refused", []))
        if r.returncode not in (0, mkchannel.PUBLISH_BUT_FAIL):
            problems.append(f"mkchannel.py stopped (exit {r.returncode}); the reasons are above")
        lost = {}
        if not problems:
            # A channel published before the upstream/ parts had its archives
            # here; none is kept.
            for d in out.glob("*/archives"):
                shutil.rmtree(d)
            for d in out.iterdir():
                if (d / "current").is_file():
                    prune_sources(d, tool, prune(d, a.keep_snapshots))
            problems += mkchannel.verify_channels(tool, out, engine, channel_public)
            lost = lost_packages(before_dir, out, withdrawn, {x.partition("=")[0] for x in a.restore})
        shutil.rmtree(keys)
        if problems or lost:
            if summary_file:
                Path(summary_file).open("a").write(step_summary(report, lost, problems, None))
            for t, names in lost.items():
                print(f"::error::AROS Packages: {t}: {', '.join(names)} would disappear without a withdrawal",
                      flush=True)
            for p in problems:
                print(f"::error::AROS Packages: {p}", flush=True)
            raise SystemExit("nothing published: the channels on the branch stay as they were")
        (out / "README.md").write_text(readme(out, repo, a.branch))
        git(out, "checkout", "-q", "--orphan", "next")
        git(out, "add", "-A")
        pushed = True
        if before and git(out, "write-tree").stdout.strip() == \
                git(out, "rev-parse", "FETCH_HEAD^{tree}").stdout.strip():
            print("AROS Packages channels unchanged", flush=True)
            pushed = False
        else:
            git(out, *BOT, "commit", "-q", "-m", "AROS Packages channels")
            # The branch and its tag in one atomic push: both refs or neither.
            # The lease refuses a branch that moved since this run read it;
            # a tag of that name already there refuses the push too. Either
            # way nothing changes, the run fails, and the next run publishes
            # and tags the newer state.
            # One tag per second: a run that ends within the second of the
            # last tag waits for the next one.
            for _ in range(5):
                tag = "channel-" + time.strftime("%Y%m%d-%H%M%S", time.gmtime())
                if not git(out, "ls-remote", "--tags", a.remote, f"refs/tags/{tag}").stdout.strip():
                    break
                time.sleep(1)
            commit = git(out, "rev-parse", "HEAD").stdout.strip()
            lease = f"--force-with-lease=refs/heads/{a.branch}:{before or ''}"
            p = git(out, "push", "--atomic", "--porcelain", lease, push_url, f"{commit}:refs/heads/{a.branch}",
                    f"{commit}:refs/tags/{tag}", check=False, env=env)
            if p.returncode:
                said = " ".join(ln.strip() for ln in (p.stdout + p.stderr).splitlines()
                                if ln.startswith(("!", "error")) and "x-access-token" not in ln)
                raise SystemExit(f"channel push refused, nothing pushed: neither {a.branch} nor the tag {tag} "
                                 f"moved ({said or 'no reason given'}); {a.branch} may have moved since this run "
                                 "read it, or the tag exists; the next run publishes from the branch as it is")
            print(f"published the AROS Packages channels on {a.branch}, tagged {tag} ({commit})", flush=True)
        if summary_file:
            Path(summary_file).open("a").write(step_summary(report, {}, [], pushed))
        if r.returncode == mkchannel.PUBLISH_BUT_FAIL:
            raise SystemExit("published with the previous entries kept, but errors need a maintainer: "
                             "see the errors above and the run summary")
    finally:
        shutil.rmtree(work, ignore_errors=True)


if __name__ == "__main__":
    main()
