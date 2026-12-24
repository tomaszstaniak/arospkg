# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Tomasz Staniak
"""apkg migrate move and undo: a root of arospkg 0.8 becomes one of this
engine. Its packages come from their signed archives, the user's files follow
into the new drawers, and the old root stays as it was."""
import hashlib
import json
import shutil
import subprocess
import tempfile
import time
import unittest
from pathlib import Path
from support import *
import test_client as clients
from test_channel import CHANNEL
from test_http_channel import serve
from test_source_address import repository
from test_sources import Sources, cli, policy_two

TARGET_V11 = 'x86_64-aros-v11-native'
CONFLICT, POLICY, NOT_FOUND, CANCELLED, BUSY = 14, 17, 5, 16, 7


def sha(data):
    return hashlib.sha256(data).hexdigest()


def tree(root):
    return {str(p.relative_to(root)): p.read_bytes() if p.is_file() else None
            for p in sorted(root.rglob('*'))}


def legacy(root, name, version, files, revision=1, depends=None, reason='explicit', abi='v11'):
    """One package as arospkg 0.8 installs it: the archive's drawer stripped."""
    for path, data in files.items():
        (root / name / path).parent.mkdir(parents=True, exist_ok=True)
        (root / name / path).write_bytes(data)
    (root / 'db/installed').mkdir(parents=True, exist_ok=True)
    record = dict(schema=1, name=name, version=version, revision=revision, arch='x86_64', abi=abi,
                  subdir='Drawer', installed='2026-12-01T00:00:00Z', origin='https://example.invalid/a.zip',
                  archive_sha256='0' * 64, archive_size=1, reason=reason, relations_schema=1, dir=name,
                  contents=[dict(path=p, sha256=sha(d), size=len(d)) for p, d in files.items()])
    if depends:
        record['depends'] = depends
    (root / 'db/installed' / (name + '.json')).write_text(json.dumps(record))


class Move(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.d = d = Path(self.tmp.name).resolve()
        self.s = Sources(d)
        self.repo = d / 'repo'
        self.s.main = self.repo / TARGET_V11
        self.root, self.new, self.old = d / 'Packages', d / 'Packages.new', d / 'Packages.old'
        self.policy = d / 'policy.json'
        self.policy.write_bytes(policy_two())
        self.s.offer(self.s.main, 'same', '1.0', b'same 1.0')
        self.s.offer(self.s.main, 'newer', '2.0', b'newer 2.0')
        repository(self.repo, {TARGET_V11: CHANNEL})
        # The author of the test packages delivers "program" and the setting ".hidden".
        legacy(self.root, 'same', '1.0', {'program': b'same 1.0', '.hidden': b'hidden'}, revision=3)
        legacy(self.root, 'newer', '1.0', {'program': b'newer 1.0', '.hidden': b'hidden', 'gone': b'gone'})
        legacy(self.root, 'local', '0.3', {'tool': b'tool', 'doc/read': b'read'}, depends=['same >= 1.0'])
        legacy(self.root, 'arospkg', '0.8.8', {'PkgManager': b'old client'})
        (self.root / 'cache').mkdir()
        (self.root / 'cache/same.zip').write_bytes(b'zip')
        (self.root / 'same.info').write_bytes(b'my icon')
        (self.root / 'arospkg.info').write_bytes(b'client icon')

    def tearDown(self):
        self.tmp.cleanup()

    def args(self, url, *more):
        return ['migrate', 'move', self.root, '--policy', self.policy, '--target', TARGET_V11,
                '--address', url, *more]

    def move(self, url, *more):
        return cli(*self.args(url, '--yes', *more))

    def moved(self, *more):
        with serve(self.repo) as (url, _):
            result = self.move(url, *more)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        return result

    def installed(self, root=None):
        listed = json.loads(((root or self.root) / '.apkg/state').read_bytes())
        return {p['descriptor']['body']['name']: p for p in listed['body']['installed']}

    def test_preview_changes_nothing_in_the_old_drawer(self):
        before = tree(self.root)
        with serve(self.repo) as (url, _):
            result = cli(*self.args(url))
        self.assertEqual(result.returncode, CANCELLED, result.stdout + result.stderr)
        self.assertIn('same 1.0: installed again from its signed archive', result.stdout)
        self.assertIn('newer 1.0: installed as 2.0-r3 from its signed archive', result.stdout)
        self.assertIn('local 0.3: copied as it is, without updates from now on: no source offers it', result.stdout)
        self.assertIn('arospkg 0.8.8: not carried over', result.stdout)
        self.assertEqual(tree(self.root), before)
        self.assertFalse(self.old.exists())

    def test_move_installs_signed_builds_and_keeps_the_old_drawer(self):
        before = tree(self.root)
        self.moved()
        self.assertEqual(tree(self.old), before)
        self.assertFalse(self.new.exists())
        have = self.installed()
        self.assertEqual(sorted(have), ['local', 'newer', 'same'])
        self.assertIsNotNone(have['same']['signature'])
        self.assertIsNone(have['local']['signature'])
        self.assertEqual((self.root / 'same/Drawer/program').read_bytes(), b'same 1.0')
        self.assertEqual((self.root / 'newer/Drawer/program').read_bytes(), b'newer 2.0')
        self.assertEqual((self.root / 'local/doc/read').read_bytes(), b'read')
        self.assertEqual((self.root / 'same.info').read_bytes(), b'my icon')
        for absent in ('arospkg', 'arospkg.info', 'db', 'cache', 'newer/Drawer/gone'):
            self.assertFalse((self.root / absent).exists(), absent)
        checked = cli('verify', self.root, '--all')
        self.assertIn('failed=0', checked.stdout)

    def test_own_and_changed_files_follow_into_the_new_drawers(self):
        for path, data in {'same/scores/best': b'100', 'same/.hidden': b'my setting', 'same/program': b'patched',
                           'newer/program': b'my build', 'newer/.hidden': b'mine too', 'newer/gone': b'my gone',
                           'local/tool': b'my tool', 'local/extra': b'extra',
                           'Mine/readme': b'a drawer of my own', 'note': b'a file of my own'}.items():
            (self.root / path).parent.mkdir(parents=True, exist_ok=True)
            (self.root / path).write_bytes(data)
        before = tree(self.root)
        result = self.moved()
        self.assertEqual(tree(self.old), before)
        for path, data in {'same/Drawer/scores/best': b'100', 'same/Drawer/.hidden': b'my setting',
                           # the same build: the change belongs to this very file
                           'same/Drawer/program': b'patched',
                           # a newer build: the new program works, mine is beside it
                           'newer/Drawer/program': b'newer 2.0', 'newer/Drawer/program.from-0.8': b'my build',
                           'newer/Drawer/.hidden': b'mine too', 'newer/Drawer/gone': b'my gone',
                           'local/tool': b'my tool', 'local/extra': b'extra',
                           'Mine/readme': b'a drawer of my own', 'note': b'a file of my own'}.items():
            self.assertEqual((self.root / path).read_bytes(), data, path)
        self.assertIn('.from-0.8', result.stdout)

    def test_undo_restores_the_old_drawer_and_keeps_the_new_one(self):
        before = tree(self.root)
        self.moved()
        (self.root / 'same/Drawer/later').write_bytes(b'made after the move')
        undone = cli('migrate', 'undo', self.root)
        self.assertEqual(undone.returncode, 0, undone.stdout + undone.stderr)
        self.assertIn('same: 1 files of yours', undone.stdout)
        self.assertEqual(tree(self.root), before)
        kept = self.d / 'Packages.undone'
        self.assertEqual((kept / 'same/Drawer/later').read_bytes(), b'made after the move')
        self.assertFalse(self.old.exists())
        self.assertEqual(cli('migrate', 'undo', self.root).returncode, NOT_FOUND)
        self.moved()  # and it can be moved again
        self.assertEqual(cli('migrate', 'undo', self.root).returncode, 0)
        self.assertTrue((self.d / 'Packages.undone-2').exists())
        self.assertEqual(tree(self.root), before)

    def test_every_moment_between_the_two_renames_can_be_finished_or_undone(self):
        before = tree(self.root)

        def ok(result):
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        with serve(self.repo) as (url, _):
            ok(self.move(url))
            after = tree(self.root)
            self.root.rename(self.new)  # the move was cut off after its first rename
            ok(self.move(url))
            self.assertEqual(tree(self.root), after)
            self.root.rename(self.new)
            ok(cli('migrate', 'undo', self.root))
            self.assertEqual(tree(self.root), before)
            ok(self.move(url))
            self.root.rename(self.d / 'Packages.undone')  # undo was cut off
            ok(cli('migrate', 'undo', self.root))
            self.assertEqual(tree(self.root), before)

    def test_a_killed_move_leaves_the_old_drawer_and_goes_on_later(self):
        (self.root / 'same/scores').write_bytes(b'100')
        before = tree(self.root)
        with serve(self.repo) as (url, _):
            delay, kills = 0.01, 0
            while True:
                run = subprocess.Popen([str(clients.CLI), *map(str, self.args(url, '--yes'))],
                                       stdout=subprocess.DEVNULL, stderr=subprocess.PIPE)
                time.sleep(delay)
                if run.poll() is None:
                    run.kill()
                    kills += 1
                err = run.communicate()[1]
                where = self.root if (self.root / 'db').exists() else self.old
                self.assertEqual(tree(where), before)
                if run.returncode == BUSY:
                    # The killed run's curl holds the inherited lock a moment.
                    time.sleep(0.2)
                    continue
                if run.returncode >= 0:  # it came to an end by itself
                    self.assertEqual(run.returncode, 0, err)
                    break
                delay *= 1.3
        self.assertGreater(kills, 2)
        self.assertEqual(sorted(self.installed()), ['local', 'newer', 'same'])
        self.assertEqual((self.root / 'same/Drawer/scores').read_bytes(), b'100')
        self.assertIn('failed=0', cli('verify', self.root, '--all').stdout)

    def test_killed_while_the_new_drawer_is_set_up(self):
        """The first change of the new drawer is recorded before the drawer
        has an .apkg: the next run finishes it by itself."""
        before = tree(self.root)
        with serve(self.repo) as (url, _):
            for _ in range(20):
                run = subprocess.Popen([str(clients.CLI), *map(str, self.args(url, '--yes'))],
                                       stdout=subprocess.DEVNULL, stderr=subprocess.PIPE)
                while run.poll() is None:
                    if any(self.d.glob('.apkg/roots/*/transaction/ready')):
                        run.kill()
                        break
                run.communicate()
                state = cli('root-status', self.new).stdout
                if state.startswith('pending') and not (self.new / '.apkg').exists():
                    break
                if (self.root / 'db').exists():  # too late or too early: again
                    shutil.rmtree(self.new, ignore_errors=True)
                    shutil.rmtree(self.d / '.apkg', ignore_errors=True)
                else:
                    self.skipTest('the move ended before it could be stopped')
            else:
                self.skipTest('the moment was not met')
            self.assertEqual(tree(self.root), before)
            time.sleep(0.2)
            result = self.move(url)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertEqual(sorted(self.installed()), ['local', 'newer', 'same'])

    def test_cut_off_before_the_first_index_is_not_an_empty_catalogue(self):
        with serve(self.repo) as (url, _):
            self.assertEqual(cli(*self.args(url)).returncode, CANCELLED)
            kept = [p for p in self.d.rglob('*.idx') if '.apkg' in str(p)]
            self.assertTrue(kept)
            for index in kept:
                index.unlink()
            self.assertNotIn('same', cli('source-search', self.new, 'same').stdout)
            result = self.move(url)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertIn('same 1.0: installed again from its signed archive', result.stdout)

    def test_a_lost_network_leaves_the_old_drawer_in_use(self):
        before = tree(self.root)
        with serve(self.repo) as (url, _):
            self.assertEqual(cli(*self.args(url)).returncode, CANCELLED)
        # The sources are known now; their server no longer answers.
        result = self.move(url)
        self.assertNotEqual(result.returncode, 0)
        self.assertIn('is unchanged and works as before', result.stderr)
        self.assertEqual(tree(self.root), before)
        self.assertFalse(self.old.exists())

    def test_taken_name_and_repeated_move_are_refused(self):
        self.old.mkdir()
        with serve(self.repo) as (url, _):
            self.assertEqual(self.move(url).returncode, CONFLICT)
            self.old.rmdir()
            self.assertEqual(self.move(url).returncode, 0)
            self.assertEqual(self.move(url).returncode, POLICY)

    def test_names_the_engine_cannot_hold_are_reported_and_stay_behind(self):
        (self.root / 'same/zaż"łć').write_bytes(b'mine')
        result = self.moved()
        self.assertIn('not carried over: same/zaż"łć (a name cannot hold \\ : or ")', result.stdout)
        self.assertEqual((self.old / 'same/zaż"łć').read_bytes(), b'mine')

    def test_personal_files_with_names_beyond_ascii_are_carried_over(self):
        (self.root / 'same/zażółć').write_bytes(b'mine')
        result = self.moved()
        self.assertNotIn('not carried over: same/', result.stdout)
        found = [p for p in self.root.rglob('zażółć')]
        self.assertEqual([p.read_bytes() for p in found], [b'mine'])

    def test_old_paths_in_startup_files_are_named_with_the_new_place(self):
        look = self.d / 'S'
        look.mkdir()
        (look / 'User-Startup').write_text('Run SYS:packages/same/program\nPackages/sameness\nPackages/local/tool\n')
        before = tree(look)
        result = self.moved('--look-in', look)
        self.assertIn('names Packages/same: the program is now in Packages/same/Drawer', result.stdout)
        self.assertNotIn('Packages/local:', result.stdout)
        self.assertEqual(tree(look), before)


if __name__ == '__main__':
    unittest.main()
