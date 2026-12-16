#!/usr/bin/env python3
"""Write the PKG/1 archive of an AROS Packages entry from its upstream/
part and the author's archive, as apkg 0.9 writes it before it installs:

    upstream-pkg.py CHANNEL/upstream/<sha256> AUTHORS-ARCHIVE OUT.pkg

The result is the signed archive of the entry, byte for byte; its SHA-256
is the name of the upstream/ drawer, which the script checks. Put it in
CHANNEL/archives/<sha256>.pkg and apkg installs from the channel without
downloading the author's archive (an offline copy of a channel, a test
machine without network). Exit 1 when the archive is not the one the
entry names.
"""
import sys
import tempfile
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import mkchannel  # noqa: E402


def main():
    if len(sys.argv) != 4:
        sys.exit(__doc__.strip().split("\n\n")[1])
    up, archive, out = (Path(p) for p in sys.argv[1:])
    with tempfile.TemporaryDirectory() as work, open(out, "wb") as sink:
        size, sha = mkchannel.rebuild_digest(up, archive, Path(work), sink)
    if sha != up.name:
        out.unlink()
        sys.exit(f"{archive}: the archive written from it is {sha}, not {up.name}")
    print(f"{out}: {size} bytes, SHA-256 {sha}")


if __name__ == "__main__":
    main()
