#!/bin/bash
# Makes the keys of "AROS Packages", the signed apkg 0.9 channels of the
# catalogue (tools/mkchannel.py), and the trust policy that names them.
#
#   make-channel-keys.sh <apkg-fusion-source> <drawer>
#
# The drawer gets:
#   apps.key        signs every application, tool and data package
#   system.key      signs kind = "system" packages a maintainer reviewed
#   channel.key     signs the channel snapshots
#   identities.json the two authority ids and one channel id per target
#   policy.json     what a root trusts: both authorities (the system one
#                   with "permissions": ["system"]) and the channels
#   policy-apps.json the same without the system authority
#
# and the private parts are printed as base64 of a tar.gz: the value of the
# catalogue's GitHub Actions secret APKG_PACKAGES_KEYS. Keep the drawer
# offline as well. A lost channel key means new channels that every system
# has to trust anew; a lost authority key means its packages cannot be
# updated under the same authority. Keys are never replaced: an existing
# drawer is refused.
set -eu
[ $# -eq 2 ] || { echo "usage: $0 <apkg-fusion-source> <drawer>" >&2; exit 2; }
apkg=$1; drawer=$2
here=$(cd "$(dirname "$0")" && pwd)
[ -x "$apkg/build/apkg" ] || make -s -C "$apkg" build/apkg
[ ! -e "$drawer" ] || { echo "$drawer exists; keys are never replaced" >&2; exit 1; }
umask 077
mkdir -m 700 "$drawer"
for k in apps system channel; do
  "$apkg/build/apkg" keygen "$drawer/$k.key" >/dev/null
done
python3 - "$drawer/identities.json" <<'PY'
import json, secrets, sys
targets = ["x86_64-aros-v1-native", "aarch64-aros-v1-raspi", "x86_64-aros-v11-native", "i386-aros-v0-native"]
json.dump({"apps_authority": secrets.token_hex(16), "system_authority": secrets.token_hex(16),
           "channels": {t: secrets.token_hex(16) for t in targets}}, open(sys.argv[1], "w"), indent=1)
PY
python3 - "$here" "$apkg" "$drawer" <<'PY'
import json, sys
from pathlib import Path
here, apkg, drawer = map(Path, sys.argv[1:])
sys.path.insert(0, str(here))
import mkchannel
tool = mkchannel.load_channel_tool(apkg)
ids = json.loads((drawer / "identities.json").read_text())
engine = apkg / "build/apkg"
(drawer / "policy.json").write_bytes(tool.encode(mkchannel.policy(engine, drawer, ids)))
(drawer / "policy-apps.json").write_bytes(tool.encode(mkchannel.policy(engine, drawer, ids, with_system=False)))
PY
chmod 600 "$drawer"/*
COPYFILE_DISABLE=1 tar -czf - -C "$drawer" apps.key system.key channel.key identities.json | base64 | tr -d '\n'
echo
