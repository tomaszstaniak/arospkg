#!/usr/bin/env python3
"""How AROS Packages is published when something goes wrong: a catalogue,
throwaway keys, the authors' archives on a server on this host that can
fail on purpose, and publish_channel.py pushing to a local bare repository
as the workflow pushes to the branch `channel`.

    tests/test_channel_publish.py --engine-source APKG-FUSION

APKG-FUSION is an apkg-fusion checkout with build/apkg built. Checked, one
publication after another:

  unsupported  a manifest listed in aros-packages.toml is a warning
  unavailable  the author's server answers 503: the previous entry stays,
               a warning, the run passes
  mismatch     the server delivers other bytes: nothing of them is used,
               the previous entry stays, the run fails
  error        a new manifest that cannot be built: the run fails after
               publishing the rest, the previous entries stay
  missing      a manifest removed without a withdrawal: the entry stays,
               the run fails
  withdrawn    [[withdrawn]] in aros-packages.toml removes the entry
  restore      --restore publishes an earlier snapshot under a new sequence,
               and the next run returns to the manifests without downloads
  damaged      a published entry whose parts are damaged and cannot be
               built again: nothing is pushed
  levels       an experimental release is listed for apkg 1.1 only, and goes
               when a more stable one that caught up with it is published
  atomic       the branch and its tag are one push: a refused tag leaves
               the branch where it was, a refused branch gets no tag

and, alone, fetch(), the rules of aros-packages.toml and how [[leave_out]]
reads a member's stored name.

Nothing here signs with a real key or publishes anything. Exit 1 on any
failure.
"""
import argparse
import base64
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
sys.path.insert(0, str(HERE / "tools"))
import mkchannel  # noqa: E402

TARGET = "x86_64-aros-v1-native"
BASE = "https://example.invalid/"
fails = []


def check(cond, what):
    print(("ok   " if cond else "FAIL ") + what, flush=True)
    if not cond:
        fails.append(what)


def elf(machine=62, text=b"Hello"):
    h = bytearray(64); h[:4] = b"\x7fELF"; h[4] = 2; h[5] = 1
    h[18:20] = machine.to_bytes(2, "little")
    return bytes(h) + b"\0" * 64 + b"$VER: " + text + b" 1.0 (16.12.2026)\0"


def app_zip(name, text, machine=62):
    b = io.BytesIO()
    d = name.capitalize()
    with zipfile.ZipFile(b, "w") as z:
        z.writestr(zipfile.ZipInfo(d + "/"), b"")
        z.writestr(f"{d}/{d}", elf(machine, text))
        z.writestr(f"{d}/ReadMe", text + b"\n")
        z.writestr(f"{d}.info", b"\xe3\x10" + b"\0" * 76)
    return b.getvalue()


class Server:
    """The authors' archives. `files` maps a path to bytes; `status` to an
    HTTP status to answer instead; `other` to other bytes to deliver."""
    def __init__(self):
        self.files, self.status, self.other, self.hits = {}, {}, {}, {}
        srv = self

        class H(http.server.BaseHTTPRequestHandler):
            def do_GET(self):
                path = self.path.lstrip("/")
                srv.hits[path] = srv.hits.get(path, 0) + 1
                code = srv.status.get(path)
                if isinstance(code, list):          # one status per attempt, then the file
                    code = code.pop(0) if code else None
                data = srv.other.get(path, srv.files.get(path))
                if code or data is None:
                    self.send_response(code or 404)
                    self.end_headers()
                    return
                self.send_response(200)
                self.send_header("Content-Length", str(len(data)))
                self.end_headers()
                self.wfile.write(data)

            def log_message(self, *args):
                pass
        self.httpd = http.server.ThreadingHTTPServer(("127.0.0.1", 0), H)
        threading.Thread(target=self.httpd.serve_forever, daemon=True).start()
        self.base = f"http://127.0.0.1:{self.httpd.server_port}/"

    def close(self):
        self.httpd.shutdown()
        self.httpd.server_close()


def manifest(index, pid, revision, data, server, machine_note=""):
    name = f"{pid}-{revision}.zip"
    server.files[name] = data
    d = pid.capitalize()
    text = "\n".join([
        'status = "approved"', f'id = "{pid}"', 'version = "1.0"', f"revision = {revision}",
        f'summary = "Test {pid}"', 'kind = "app"', 'arch = "x86_64"', 'abi = "v1"', f'subdir = "{d}"',
        f'icon = "{d}.info"', "depends = []", "depends_checked = true", f'url = "{BASE}{name}"',
        f"size = {len(data)}", f'sha256 = "{hashlib.sha256(data).hexdigest()}"']) + "\n"
    f = index / "manifests" / f"{pid}.x86_64.v1.toml"
    f.write_text(text)
    return f


def channel_state(remote, work):
    """{name: revision} of `current` on the branch, its sequence and digest."""
    d = work / "look"
    shutil.rmtree(d, ignore_errors=True)
    r = subprocess.run(["git", "clone", "-q", "--branch", "channel", str(remote), str(d)], capture_output=True)
    if r.returncode:
        return {}, 0, None
    cur = (d / TARGET / "current").read_text().strip()
    body = json.loads((d / TARGET / "snapshots" / cur / "channel.json").read_bytes())["body"]
    return ({e["descriptor"]["body"]["name"]: int(e["descriptor"]["body"]["revision"]) for e in body["entries"]},
            int(body["sequence"]), cur)


def unit_tests(work):
    """fetch() and load_rules() alone."""
    srv = Server()
    try:
        data = b"x" * 100
        sha = hashlib.sha256(data).hexdigest()
        srv.files["a"] = data
        srv.status["a"] = [503, 502]
        got = mkchannel.fetch(srv.base + "a", sha, 100, work / "c1", waits=(0, 0, 0))
        check(got.read_bytes() == data and srv.hits["a"] == 3, "fetch: two 5xx answers, then the file")
        srv.status["b"] = 404
        try:
            mkchannel.fetch(srv.base + "b", sha, 100, work / "c2", waits=(0, 0, 0))
            check(False, "fetch: 404 raises Unavailable")
        except mkchannel.Unavailable as exc:
            check(srv.hits["b"] == 1 and "404" in str(exc), "fetch: 404 is Unavailable, not asked again")
        srv.files["c"] = b"y" * 100
        try:
            mkchannel.fetch(srv.base + "c", sha, 100, work / "c3", waits=(0, 0))
            check(False, "fetch: other bytes raise Mismatch")
        except mkchannel.Mismatch as exc:
            check(exc.sha256 == hashlib.sha256(b"y" * 100).hexdigest() and not (work / "c3" / sha).exists(),
                  "fetch: other bytes are a Mismatch with their digest, and are not kept")
        try:
            mkchannel.fetch("http://127.0.0.1:9/none", sha, 100, work / "c4", waits=(0,))
            check(False, "fetch: a refused connection raises Unavailable")
        except mkchannel.Unavailable:
            check(True, "fetch: a refused connection is Unavailable")
    finally:
        srv.close()
    idx = work / "rules"
    idx.mkdir()
    (idx / "aros-packages.toml").write_text('[[unsupported]]\nmanifest = "a.toml"\nsha256 = "abc"\nreason = "x"\n'
                                            '[[withdrawn]]\nid = "b"\ntarget = "nowhere"\nreason = "x"\n')
    try:
        mkchannel.load_rules(idx)
        check(False, "load_rules refuses a bad sha256 and an unknown target")
    except ValueError as exc:
        check("sha256" in str(exc) and "target" in str(exc), "load_rules names a bad sha256 and an unknown target")
    sha = "0" * 64
    for body, what in [
            ('paths = []', "an empty paths list"),
            ('paths = ["/Abs"]', "a path with a leading '/'"),
            ('paths = ["A/../B"]', "a '..' component"),
            ('paths = ["A", "A"]', "a path listed twice"),
            ('paths = ["A"]\nextra = 1', "an unknown key")]:
        (idx / "aros-packages.toml").write_text(f'[[leave_out]]\nmanifest = "a.toml"\nsha256 = "{sha}"\n'
                                                f'{body}\nreason = "x"\n')
        try:
            mkchannel.load_all_rules(idx)
            check(False, f"load_all_rules refuses {what}")
        except ValueError as exc:
            check("[[leave_out]] 1" in str(exc), f"load_all_rules refuses {what}")
    (idx / "aros-packages.toml").write_text(
        f'[[unsupported]]\nmanifest = "a.toml"\nsha256 = "{sha}"\nreason = "x"\n'
        f'[[leave_out]]\nmanifest = "a.toml"\nsha256 = "{sha}"\npaths = ["A/B"]\nreason = "x"\n')
    try:
        mkchannel.load_all_rules(idx)
        check(False, "load_all_rules refuses an archive both unsupported and with members left out")
    except ValueError as exc:
        check("unsupported" in str(exc), "load_all_rules refuses an archive both unsupported and with members left out")
    (idx / "aros-packages.toml").write_text(
        f'[[leave_out]]\nmanifest = "a.toml"\nsha256 = "{sha}"\n'
        'paths = ["A/B_68k", "A/Catalogs/\u00edslenska", "A/catal\u00e0\\\\x.catalog"]\nreason = " x "\n')
    _, _, leave = mkchannel.load_all_rules(idx)
    check(leave == {("a.toml", sha): (("A/B_68k", "A/Catalogs/\u00edslenska", "A/catal\u00e0\\x.catalog"), "x")},
          f"load_all_rules reads [[leave_out]], paths sorted: {leave}")
    check(mkchannel.load_rules(idx) == ({}, {}), "load_rules still answers (unsupported, withdrawn)")

    # One mapping of stored names to text: UTF-8 when the bytes are UTF-8,
    # otherwise Latin-1, byte for byte (never ZIP's CP437 default).
    check(mkchannel.member_text(b"A/\xc3\xadslenska") == "A/\u00edslenska", "member_text: UTF-8 bytes read as UTF-8")
    check(mkchannel.member_text(b"A/\xedslenska") == "A/\u00edslenska", "member_text: other bytes read as Latin-1")
    # The bytes SkandalfoClock's ZIP stores for its Catalan catalog, which
    # zipfile shows as CP437 ("catal\u00df\u00bd...").
    check(mkchannel.member_text(b"C/catal\xe1\xabx.catalog") == "C/catal\u00e1\u00abx.catalog",
          "member_text: E1 AB (not UTF-8) is Latin-1 \u00e1\u00ab")
    b = io.BytesIO()
    with zipfile.ZipFile(b, "w") as z:
        z.writestr("Plain/ReadMe", b"r")
        z.writestr("Plain/\u00edslenska.ct", b"u")            # zipfile stores it as UTF-8, flagged
    raw = b.getvalue().replace(b"Plain/ReadMe", b"Plain/\xedeadMe")   # a Latin-1 name, unflagged
    with zipfile.ZipFile(io.BytesIO(raw)) as z:
        names = [mkchannel.member_text(mkchannel.zip_stored_name(i)) for i in z.infolist()]
    check(names == ["Plain/\u00edeadMe", "Plain/\u00edslenska.ct"],
          f"zip_stored_name: the stored bytes of a flagged and an unflagged name: {names}")
    check(mkchannel.left_out_by("A/Catalogs/\u00edslenska/x.catalog", ("A/Catalogs/\u00edslenska",)) ==
          "A/Catalogs/\u00edslenska" and mkchannel.left_out_by("A/Catalogs/\u00edslenskaX", ("A/Catalogs/\u00edslenska",))
          is None, "left_out_by: a drawer covers what is in it, not a name it begins")


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--engine-source", required=True, type=Path)
    a = ap.parse_args()
    src = a.engine_source.resolve()
    if not (src / "build/apkg").is_file():
        sys.exit(f"{src}/build/apkg: build it first (make -C {src} build/apkg)")
    work = Path(tempfile.mkdtemp(prefix="channel-publish-"))
    try:
        unit_tests(work)
        scenario(src, work)
    finally:
        shutil.rmtree(work, ignore_errors=True)
    if fails:
        print("\n".join(["FAILED:"] + fails))
        sys.exit(1)
    print("CHANNEL PUBLISH: every failure class keeps or removes entries as documented")


def scenario(src, work):
    keys = work / "keys"
    subprocess.run(["bash", str(HERE / "tools/make-channel-keys.sh"), str(src), str(keys)], check=True,
                   stdout=subprocess.DEVNULL)
    blob = io.BytesIO()
    with tarfile.open(fileobj=blob, mode="w:gz") as t:
        for n in ("apps.key", "system.key", "channel.key", "identities.json"):
            t.add(keys / n, arcname=n)
    remote = work / "remote.git"
    subprocess.run(["git", "init", "-q", "--bare", str(remote)], check=True)
    index = work / "index"
    (index / "manifests").mkdir(parents=True)
    srv = Server()
    env = {**os.environ, "APKG_PACKAGES_KEYS": base64.b64encode(blob.getvalue()).decode()}
    env.pop("GITHUB_STEP_SUMMARY", None)
    summary = work / "summary.md"

    def publish(*extra, day="2026-12-16"):
        if summary.exists():
            summary.unlink()
        r = subprocess.run([sys.executable, str(HERE / "tools/publish_channel.py"), str(index),
                            "--remote", str(remote), "--repo", "test/test", "--engine-source", str(src),
                            "--cache", str(work / "cache"), "--retry-waits", "0,0", "--published-on", day,
                            "--rewrite-url", f"{BASE}={srv.base}", *extra],
                           env={**env, "GITHUB_STEP_SUMMARY": str(summary)}, capture_output=True, text=True)
        out = r.stdout + r.stderr
        if os.environ.get("VERBOSE"):
            print(out)
        return r.returncode, out

    try:
        # 1. Four applications and one listed as unsupported (an i386
        # program in an x86_64 drawer).
        for pid in ("alpha", "beta", "gamma", "delta"):
            manifest(index, pid, 1, app_zip(pid, pid.encode() + b"1"), srv)
        odd = app_zip("odd", b"odd1", machine=3)
        manifest(index, "odd", 1, odd, srv)
        (index / "aros-packages.toml").write_text(
            '[[unsupported]]\nmanifest = "odd.x86_64.v1.toml"\n'
            f'sha256 = "{hashlib.sha256(odd).hexdigest()}"\n'
            'reason = "an i386 program in the x86_64 drawer; apkg 0.9 refuses another CPU"\n')
        code, out = publish()
        state, seq1, snap1 = channel_state(remote, work)
        check(code == 0, f"first publication passes ({code})")
        check(sorted(state) == ["alpha", "beta", "delta", "gamma"], f"four packages published: {state}")
        check("::warning::AROS Packages unsupported" in out and "odd.x86_64.v1.toml" in out,
              "a listed unsupported manifest is a warning")
        check(summary.is_file() and "| x86_64-aros-v1-native | published | 0 | 4 |" in summary.read_text(),
              "the run summary has the table of counts")
        tags = subprocess.run(["git", "-C", str(remote), "for-each-ref", "--format=%(refname:short) %(objectname)",
                               "refs/tags/channel-*"], capture_output=True, text=True).stdout.split()
        head = subprocess.run(["git", "-C", str(remote), "rev-parse", "channel"], capture_output=True,
                              text=True).stdout.strip()
        check(len(tags) == 2 and tags[1] == head, f"the published commit has a channel-* tag: {tags}")

        # 2. Unavailable: alpha revision 2, its server answers 503.
        manifest(index, "alpha", 2, app_zip("alpha", b"alpha2"), srv)
        srv.status["alpha-2.zip"] = 503
        code, out = publish()
        state, seq, _ = channel_state(remote, work)
        check(code == 0, f"an unavailable server does not fail the run ({code})")
        check(state.get("alpha") == 1, f"alpha revision 1 stays while revision 2 cannot be downloaded: {state}")
        check("::warning::AROS Packages unavailable" in out and "HTTP 503" in out,
              "an unavailable server is a warning naming the answer")

        # 3. Mismatch: beta revision 2, the server delivers other bytes.
        manifest(index, "beta", 2, app_zip("beta", b"beta2"), srv)
        srv.other["beta-2.zip"] = app_zip("beta", b"tampered")
        code, out = publish()
        state, seq, _ = channel_state(remote, work)
        check(code != 0, "a changed author's archive fails the run")
        check(state.get("beta") == 1, f"beta revision 1 stays: {state}")
        check("::error::AROS Packages mismatch" in out and "kept: its signed parts are intact" in out,
              "a changed archive is an error, and the kept entry is said to be intact")
        check(len(state) == 4, "nothing disappeared")

        # 4. A new validation error: a new manifest whose program is for
        # another CPU, not listed. alpha's server is back meanwhile.
        del srv.status["alpha-2.zip"]
        manifest(index, "epsilon", 1, app_zip("epsilon", b"eps", machine=40), srv)
        code, out = publish()
        state, seq, _ = channel_state(remote, work)
        check(code != 0, "a new manifest that cannot be built fails the run")
        check(state.get("alpha") == 2, f"the rest is published all the same (alpha revision 2): {state}")
        check("epsilon" not in state and "::error::AROS Packages error" in out and "epsilon" in out,
              "the new error names the manifest")

        # 5. Missing: gamma's manifest is removed without a withdrawal.
        (index / "manifests" / "gamma.x86_64.v1.toml").unlink()
        code, out = publish()
        state, seq, _ = channel_state(remote, work)
        check(code != 0 and state.get("gamma") == 1, f"a removed manifest keeps its entry and fails: {state}")
        check("::error::AROS Packages missing" in out, "the missing package is an error")

        # 6. Withdrawn: gamma listed in [[withdrawn]]; the other errors fixed.
        (index / "aros-packages.toml").write_text(
            (index / "aros-packages.toml").read_text() +
            f'\n[[withdrawn]]\nid = "gamma"\ntarget = "{TARGET}"\nreason = "the author withdrew it"\n')
        (index / "manifests" / "epsilon.x86_64.v1.toml").unlink()
        del srv.other["beta-2.zip"]
        code, out = publish()
        state, seq6, _ = channel_state(remote, work)
        check(code == 0, f"a clean run passes again ({code})")
        check(sorted(state) == ["alpha", "beta", "delta"] and state["beta"] == 2,
              f"gamma withdrawn, beta revision 2 published: {state}")

        # 7. Restore: the first snapshot again, under a new sequence; then
        # an ordinary run returns to the manifests without downloading
        # anything (each build is still on the branch).
        code, out = publish("--restore", f"{TARGET}={snap1}")
        state, seq7, _ = channel_state(remote, work)
        check(code == 0 and seq7 > seq6 and state == {"alpha": 1, "beta": 1, "gamma": 1, "delta": 1},
              f"--restore publishes the first snapshot's entries again, sequence {seq7}: {state}")
        hits = dict(srv.hits)
        code, out = publish()
        state, seq, _ = channel_state(remote, work)
        check(code == 0 and state == {"alpha": 2, "beta": 2, "delta": 1} and srv.hits == hits,
              f"the next run returns to the manifests without a download: {state}")

        # 8. Damaged: delta's parts are damaged on the branch and its new
        # revision cannot be downloaded: delta cannot be kept, so nothing
        # is pushed.
        d = work / "damage"
        subprocess.run(["git", "clone", "-q", "--branch", "channel", str(remote), str(d)], check=True)
        cur = (d / TARGET / "current").read_text().strip()
        for e in json.loads((d / TARGET / "snapshots" / cur / "channel.json").read_bytes())["body"]["entries"]:
            if e["descriptor"]["body"]["name"] == "delta":
                (d / TARGET / "upstream" / e["archive"]["sha256"] / "signature.json").write_bytes(b"{}")
        g = ["git", "-c", "user.name=t", "-c", "user.email=t@t"]
        subprocess.run(g + ["-C", str(d), "commit", "-qam", "damage"], check=True)
        subprocess.run(["git", "-C", str(d), "push", "-q", "origin", "channel"], check=True,
                       capture_output=True)

        def tip():
            return subprocess.run(["git", "-C", str(remote), "rev-parse", "channel"], capture_output=True,
                                  text=True).stdout
        before = tip()
        manifest(index, "delta", 2, app_zip("delta", b"delta2"), srv)
        srv.status["delta-2.zip"] = 503
        code, out = publish()
        check(code != 0 and before == tip(), "a package that would disappear stops the publication")
        check("would disappear without a withdrawal" in out and "Not published" in summary.read_text(),
              "the refusal names the package, in the log and the summary")
        code, out = publish("--restore", f"{TARGET}={snap1}")
        check(code != 0 and before == tip(), "a snapshot with damaged parts is not restored")
        # Its server back: delta revision 2 is built and published.
        del srv.status["delta-2.zip"]
        code, out = publish()
        state, seq, _ = channel_state(remote, work)
        check(code == 0 and state.get("delta") == 2, f"delta revision 2 replaces the damaged entry: {state}")

        # 9. Levels: an experimental alpha that a newer stable one has caught
        # up with stays on offer for as long as that one is not published.
        full = work / "look" / TARGET

        def levels():
            channel_state(remote, work)
            head = (full / "current-1.1").read_text().strip()
            body = json.loads((full / "snapshots" / head / "channel.json").read_bytes())["body"]
            return sorted((mkchannel.level_of(e), int(e["descriptor"]["body"]["revision"])) for e in body["entries"]
                          if e["descriptor"]["body"]["name"] == "alpha")
        plain = index / "manifests/alpha.x86_64.v1.toml"
        stable = plain.read_text()
        manifest(index, "alpha", 3, app_zip("alpha", b"alpha3"), srv)
        (index / "manifests/alpha.x86_64.v1.experimental.toml").write_text(
            plain.read_text() + 'maturity = "experimental"\n')
        plain.write_text(stable)
        code, out = publish()
        state, seq, _ = channel_state(remote, work)
        check(code == 0 and state["alpha"] == 2 and levels() == [("experimental", 3), ("stable", 2)],
              f"an experimental release is in the full list only: {state} {levels()}")
        manifest(index, "alpha", 4, app_zip("alpha", b"alpha4"), srv)
        srv.status["alpha-4.zip"] = 503
        code, out = publish()
        check(code == 0 and levels() == [("experimental", 3), ("stable", 2)],
              f"it stays while the newer stable one cannot be downloaded: {levels()}")
        mixed = (full / "current-1.1").read_text().strip()
        del srv.status["alpha-4.zip"]
        code, out = publish()
        state, seq, _ = channel_state(remote, work)
        check(code == 0 and state["alpha"] == 4 and levels() == [("stable", 4)] and
              (full / "current").read_text() == (full / "current-1.1").read_text(),
              f"and goes once that one is published: {state} {levels()}")
        # Going back to a full list: the experimental release returns to it,
        # and apkg 1.0's list gets the stable ones only.
        code, out = publish("--restore", f"{TARGET}={mixed}")
        state, back, _ = channel_state(remote, work)
        check(code == 0 and back > seq and state["alpha"] == 2 and levels() == [("experimental", 3), ("stable", 2)],
              f"--restore of a full list keeps the levels apart: {state} {levels()}")
        code, out = publish()
        check(code == 0 and levels() == [("stable", 4)], f"and the next run returns to the manifests: {levels()}")

        # 10. Atomic: the branch and its tag are one push. A remote that
        # refuses the tag keeps the branch as it was; one that refuses the
        # branch gets no tag; then both arrive together.
        def tags():
            return subprocess.run(["git", "-C", str(remote), "tag", "-l", "channel-*"], capture_output=True,
                                  text=True).stdout.split()
        hook = remote / "hooks" / "update"
        # A global core.hooksPath would hide the repository's own hooks.
        subprocess.run(["git", "-C", str(remote), "config", "core.hooksPath", str(remote / "hooks")], check=True)
        for refused, rev in (("refs/tags/", 3), ("refs/heads/", 4)):
            hook.write_text(f'#!/bin/sh\ncase "$1" in {refused}*) echo "refused by test" >&2; exit 1;; esac\n')
            hook.chmod(0o755)
            before, before_tags = tip(), tags()
            manifest(index, "delta", rev, app_zip("delta", b"delta%d" % rev), srv)
            code, out = publish()
            check(code != 0 and before == tip() and before_tags == tags() and "nothing pushed" in out,
                  f"a remote that refuses {refused}... changes neither the branch nor the tags")
        hook.unlink()
        before_tags = tags()
        code, out = publish()
        state, seq, _ = channel_state(remote, work)
        new = sorted(set(tags()) - set(before_tags))
        tagged = subprocess.run(["git", "-C", str(remote), "rev-parse", f"{new[0]}^{{commit}}"], capture_output=True,
                                text=True).stdout if new else ""
        check(code == 0 and state.get("delta") == 4 and len(new) == 1 and tagged == tip(),
              f"then the branch and one new tag arrive together: {new}")
    finally:
        srv.close()


if __name__ == "__main__":
    main()
