#!/bin/sh
# Shows what apkg-fusion changed since the commit engine/ was imported from
# (engine/IMPORT.md), as a patch that applies under engine/.
#
#   tools/update-engine.sh <new apkg-fusion commit> [patch file]
set -eu
new=$1; out=${2:-engine-update.patch}
here=$(cd "$(dirname "$0")/.." && pwd)
old=$(sed -n 's/^| Commit | `\([0-9a-f]*\)` |$/\1/p' "$here/engine/IMPORT.md")
[ -n "$old" ] || { echo "engine/IMPORT.md names no commit" >&2; exit 1; }
git -C "$here" fetch -q https://github.com/pomaros/apkg-fusion "$new"
git -C "$here" log --oneline "$old..FETCH_HEAD"
git -C "$here" diff "$old" FETCH_HEAD -- . ':!AGENTS.md' ':!docs/agents.md' ':!skills' > "$out"
echo "Patch: $out (git apply --directory=engine --3way $out), then set the commit in engine/IMPORT.md."
