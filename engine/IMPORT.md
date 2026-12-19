# Where engine/ comes from

engine/ is the apkg engine, CLI and PkgManager sources of
[pomaros/apkg-fusion](https://github.com/pomaros/apkg-fusion), imported as one
commit. The full history stays in that repository.

| | |
|---|---|
| Source | https://github.com/pomaros/apkg-fusion, branch `integration-0.9.0` |
| Commit | `d0e7329f79917f4f9f13e42e1fb65608ceea7be3` |
| Authors | John Knipper, Tomasz Staniak, Gareth Davidson (see the source history) |
| Licence | MIT, [LICENSE](LICENSE); third-party code keeps its own licences under `third_party/` and `components/` |

## Left out or changed on import

- `AGENTS.md`, `docs/agents.md` and `skills/`: notes for coding assistants,
  not part of the product. Links to `docs/agents.md` were taken out of
  `docs/signing.md`, `docs/commands/port.md` and `components/pkg-guide.md`.
- `docs/history/pkg/GOAL.md`: the item about those notes.
- `components/arospkg/tests/`: five scripts that ran only on one developer's
  test machines (`gui-accept.sh`, `gui-accept2.sh`, `gui-launch.sh`,
  `gui-upgrade-accept.sh`, `upgrade-run.sh`).
- Default paths of one developer's machine in
  `components/arospkg/src/build-*.sh`, `tools/deps.py` and
  `tests/tools/hold.py`: the scripts now ask for the path.

Changes made after the import are ordinary commits in this repository and
show in `git log -- engine`.

## Updating the import

    tools/update-engine.sh <apkg-fusion commit>

The script lists the commits of apkg-fusion since the commit above, so they
can be compared with what this repository changed in engine/ since the
import, and leaves the rest to a person: apply each upstream change as a
commit here (git diff <old>..<new> | git apply --directory=engine), then
update the commit in this file.
