#!/usr/bin/env python3
"""Publish "AROS Packages", the signed apkg 0.9 channels, after the
catalogue was published (the publish workflow's second step).

    publish_channel.py INDEX_DIR --remote URL --engine-source APKG-FUSION
                       [--branch channel] [--cache DIR] [--keep-snapshots N]

INDEX_DIR is the catalogue as just published. The channels are made by
mkchannel.py from its manifests, continuing from the metadata on the branch
`channel`, and published there: <target>/current, <target>/snapshots/,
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
The push names the commit it replaces (--force-with-lease), so a run that
started from an older branch is refused rather than replacing a newer
channel; only this workflow writes the branch, one run at a time.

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
from pathlib import Path

HERE = Path(__file__).resolve().parent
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
    return f"""# {chans['name']}

The signed apkg 0.9 channels of the catalogue in this repository, one per
AROS target. They are generated from the same reviewed manifests as
`index-v3.json` on `main`, by the publish workflow, and nothing else writes
this branch.

| Target | Endpoint | Channel id |
|---|---|---|
{rows}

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


def prune(target_dir, keep):
    """Keep the newest `keep` snapshots (by sequence) and the current one,
    and the upstream/ parts of the archives they name."""
    snaps = []
    for s in (target_dir / "snapshots").iterdir():
        try:
            seq = int(json.loads((s / "channel.json").read_bytes())["body"]["sequence"])
        except (OSError, ValueError, KeyError):
            seq = -1
        snaps.append((seq, s))
    current = (target_dir / "current").read_text().strip()
    for _, s in sorted(snaps, reverse=True)[keep:]:
        if s.name != current:
            shutil.rmtree(s)
    named = set()
    for s in (target_dir / "snapshots").iterdir():
        for e in json.loads((s / "channel.json").read_bytes())["body"]["entries"]:
            named.add(e["archive"]["sha256"])
    if (target_dir / "upstream").is_dir():
        for d in (target_dir / "upstream").iterdir():
            if d.name not in named:
                shutil.rmtree(d)


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("index_dir", type=Path)
    ap.add_argument("--remote", required=True)
    ap.add_argument("--repo", help="OWNER/NAME for the README (default: from --remote)")
    ap.add_argument("--engine-source", required=True, type=Path)
    ap.add_argument("--branch", default="channel")
    ap.add_argument("--cache", default=".cache/channel-archives")
    ap.add_argument("--keep-snapshots", type=int, default=8)
    a = ap.parse_args()
    repo = a.repo or a.remote.rstrip("/").removesuffix(".git").split("github.com/")[-1]
    env = dict(os.environ)
    push_url = a.remote
    if env.get("TOKEN") and a.remote.startswith("https://"):
        push_url = "https://x-access-token:" + env["TOKEN"] + "@" + a.remote[len("https://"):]
    work = Path(tempfile.mkdtemp(prefix="publish-channel-"))
    try:
        keys = work / "keys"
        if not keys_from_env(keys):
            print("APKG_PACKAGES_KEYS is not set: the AROS Packages channels are not published", flush=True)
            return
        out = work / "branch"
        out.mkdir()
        git(out, "init", "-q")
        before = git(out, "ls-remote", "--heads", a.remote, a.branch).stdout.split()
        before = before[0] if before else None
        if before:
            git(out, "fetch", "-q", "--depth", "1", a.remote, f"refs/heads/{a.branch}")
            git(out, "checkout", "-q", "FETCH_HEAD")
        # The checks read untrusted archives: no token in their environment.
        clean = {k: v for k, v in env.items() if k not in ("TOKEN", "GH_TOKEN", "APKG_PACKAGES_KEYS")}
        r = subprocess.run([sys.executable, str(HERE / "mkchannel.py"), "--index", str(a.index_dir),
                            "--engine-source", str(a.engine_source), "--keys", str(keys), "--out", str(out),
                            "--cache", a.cache], env=clean)
        shutil.rmtree(keys)
        # A channel published before the upstream/ parts had its archives
        # here; none is kept.
        for d in out.glob("*/archives"):
            shutil.rmtree(d)
        for d in out.iterdir():
            if (d / "current").is_file():
                prune(d, a.keep_snapshots)
        (out / "README.md").write_text(readme(out, repo, a.branch))
        git(out, "checkout", "-q", "--orphan", "next")
        git(out, "add", "-A")
        if before and git(out, "write-tree").stdout.strip() == \
                git(out, "rev-parse", "FETCH_HEAD^{tree}").stdout.strip():
            print("AROS Packages channels unchanged", flush=True)
            if r.returncode:
                print("::warning::some approved manifests are not in the AROS Packages channels; the reasons are listed above", flush=True)
            return
        git(out, *BOT, "commit", "-q", "-m", "AROS Packages channels")
        lease = f"--force-with-lease=refs/heads/{a.branch}:{before or ''}"
        p = git(out, "push", "--porcelain", lease, push_url, f"HEAD:refs/heads/{a.branch}", check=False, env=env)
        if p.returncode:
            raise SystemExit(f"channel push refused ({a.branch} moved since this run read it); "
                             "the next run publishes from the newer branch")
        print(f"published the AROS Packages channels on {a.branch}", flush=True)
        if r.returncode:
            print("::warning::some approved manifests are not in the AROS Packages channels; the reasons are listed above", flush=True)
    finally:
        shutil.rmtree(work, ignore_errors=True)


if __name__ == "__main__":
    main()
