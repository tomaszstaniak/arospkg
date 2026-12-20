#!/usr/bin/env python3
"""Checks of the public documentation that need no network.

- Every relative link in the public pages points to a file or drawer that
  exists, and a link to `#anchor` names a heading or an `<a id>` of that page.
- Names that do not exist are not used: `store-prune` (apkg 1.0 calls it
  `apkg prune ROOT`), `eleven.toml` (apkg-pack 0.3.0 ships
  example-app.toml and example-system.toml), and `apkg-pack.pyz` under the
  0.3.0 release (the file there is apkg-pack-0.3.0.pyz).
- Options that apkg-pack 0.2.0 does not have (`--manifest`, `--screenshot`,
  `--caption`, `--list`) are shown only with apkg-pack-0.3.0.pyz.
- apkg 1.0 commands, which take the root as their first word, do not appear
  in the guide to the 0.8.8 client (docs/guide/using.md).
- docs/README.md names the newest release in release/notes-*.md.
- No em dash in the public pages.

Links to web addresses are not fetched here; check them by hand before a
release.
"""
import re
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent.parent

PUBLIC = [HERE / "README.md", HERE / "docs/README.md", HERE / "docs/arexx.md",
          HERE / "docs/self-update.md", *sorted((HERE / "docs/guide").glob("*.md"))]
LINKED_ONLY = [*sorted((HERE / "docs/rfc").glob("*.md")),
               *sorted((HERE / "docs/screenshots").glob("**/README.md"))]

LINK = re.compile(r"!?\[(?:[^\]\[]|\[[^\]]*\])*\]\(([^)\s]+)(?:\s+\"[^\"]*\")?\)")
HEADING = re.compile(r"^(#{1,6})\s+(.*?)\s*#*\s*$")
ANCHOR = re.compile(r"<a\s+(?:id|name)=\"([^\"]+)\"")
FENCE = re.compile(r"^\s*```")

BANNED = [
    (re.compile(r"store-prune"), "no such command: apkg 1.0 has `apkg prune ROOT`"),
    (re.compile(r"eleven\.toml"), "apkg-pack 0.3.0 ships example-app.toml and example-system.toml"),
    (re.compile(r"apkg-pack-v0\.3\.0[^/]*/apkg-pack\.pyz"), "the 0.3.0 file is apkg-pack-0.3.0.pyz"),
    (re.compile(r"apkg-pack-0\.3\.0-rc2|apkg-pack-v0\.3\.0-rc2"), "the final release is apkg-pack 0.3.0 (apkg-pack-0.3.0.pyz, tag apkg-pack-v0.3.0)"),
    (re.compile("\u2014"), "em dash"),
]
NEW_OPTIONS = re.compile(r"(--manifest|--screenshot|--caption|--list)\b")
V09_VERBS = re.compile(r"\bapkg (channel-[a-z]+|source-[a-z]+|prune|init|system-[a-z]+|root-renew|legacy) ")

fails = []


def slug(text):
    text = re.sub(r"<[^>]+>", "", text)
    text = re.sub(r"\[([^\]]*)\]\([^)]*\)", r"\1", text)
    text = text.replace("`", "").replace("*", "").strip().lower()
    text = re.sub(r"[^\w\- ]", "", text)
    return text.replace(" ", "-")


def anchors(path, cache={}):
    if path not in cache:
        seen, out, fence = {}, set(), False
        for line in path.read_text(encoding="utf-8").splitlines():
            if FENCE.match(line):
                fence = not fence
                continue
            if fence:
                continue
            out.update(ANCHOR.findall(line))
            m = HEADING.match(line)
            if m:
                s = slug(m.group(2))
                n = seen.get(s, 0)
                seen[s] = n + 1
                out.add(s if n == 0 else f"{s}-{n}")
        cache[path] = out
    return cache[path]


def prose_lines(path):
    """(number, line, inside a code block)"""
    fence = False
    for n, line in enumerate(path.read_text(encoding="utf-8").splitlines(), 1):
        if FENCE.match(line):
            fence = not fence
            yield n, line, True
            continue
        yield n, line, fence


def check_links(path):
    for n, line, code in prose_lines(path):
        if code:
            continue
        for target in LINK.findall(line):
            if re.match(r"[a-z][a-z0-9+.-]*:", target):
                continue
            where = f"{path.relative_to(HERE)}:{n}"
            file, _, frag = target.partition("#")
            dest = (path.parent / file).resolve() if file else path
            if not dest.exists():
                fails.append(f"{where}: link to a missing file: {target}")
                continue
            if frag and dest.suffix == ".md" and frag not in anchors(dest):
                fails.append(f"{where}: no heading or anchor #{frag} in {dest.relative_to(HERE)}")


def check_names(path):
    rel = path.relative_to(HERE)
    for n, line, code in prose_lines(path):
        for pat, why in BANNED:
            if pat.search(line):
                fails.append(f"{rel}:{n}: {why}: {line.strip()}")
        if code and "apkg-pack" in line and NEW_OPTIONS.search(line) \
                and "apkg-pack-0.3.0.pyz" not in line:
            fails.append(f"{rel}:{n}: apkg-pack 0.2.0 has no {NEW_OPTIONS.search(line).group(1)}; "
                         f"use apkg-pack-0.3.0.pyz: {line.strip()}")
        if rel.as_posix() == "docs/guide/using.md" and V09_VERBS.search(line):
            fails.append(f"{rel}:{n}: an apkg 1.0 command in the 0.8.8 guide: {line.strip()}")


def check_current_release():
    def key(p):
        return tuple(int(x) for x in p.stem.removeprefix("notes-").split("."))
    notes = [p for p in (HERE / "release").glob("notes-*.md")
             if re.fullmatch(r"notes-\d+\.\d+\.\d+", p.stem)]
    newest = ".".join(map(str, key(max(notes, key=key))))
    text = (HERE / "docs/README.md").read_text(encoding="utf-8")
    m = re.search(r"Current stable release: \*\*([0-9.]+)\*\*", text)
    if not m:
        fails.append("docs/README.md: no 'Current stable release: **X.Y.Z**' line")
    elif m.group(1) != newest:
        fails.append(f"docs/README.md names {m.group(1)}; release/ has notes for {newest}")


for p in PUBLIC:
    check_links(p)
    check_names(p)
for p in LINKED_ONLY:
    check_links(p)
check_current_release()

if fails:
    print("\n".join(fails))
    print(f"test_doc_links: {len(fails)} problem(s)")
    sys.exit(1)
print(f"test_doc_links: {len(PUBLIC) + len(LINKED_ONLY)} pages checked, ok")
