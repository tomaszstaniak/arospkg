# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Tomasz Staniak
"""Where applications are installed: this time, for one application, for a
category, for all others. Installed applications are not moved."""
import json
import os
import subprocess
import unittest
from pathlib import Path
import test_client as clients
from support import *
from test_channel import CHANNEL
from test_migrate_move import TARGET_V11
from test_sources import cli, policy_two
from test_takeover import Takeover

WORKER = Path(__file__).resolve().parents[2] / 'build/test_pm_common'


class Places(unittest.TestCase):
    tearDown, ok, confirmed, take = Takeover.tearDown, Takeover.ok, Takeover.confirmed, Takeover.take

    def setUp(self):
        Takeover.setUp(self)
        self.ok(self.take())
        self.confirmed('policy', self.root, self.policy)
        # Two volumes; a word processor and what it needs.
        self.x, self.y = self.d / 'VolumeX', self.d / 'VolumeY'
        self.x.mkdir(), self.y.mkdir()
        self.rules = self.d / 'user' / 'places'
        self.rules.parent.mkdir()
        self.s.offer(self.s.main, 'spell', '1.0', b'spell 1.0')
        self.s.offer(self.s.main, 'wordcraft', '1.0', b'wordcraft 1.0', depends=['spell'])
        self.s.offer(self.s.main, 'gridcraft', '1.0', b'gridcraft 1.0')
        self.ok(cli('source-add', self.root, 'main', self.s.main, CHANNEL, '--yes'))

    def apkg(self, *args, code=0, rules=None, root=None):
        """The default drawer, as a user types it."""
        env = dict(os.environ, APKG_TEST_PLACES=str(rules or self.rules), APKG_TEST_ROOT=str(root or self.root),
                   APKG_TEST_VOLUMES=str(self.d))
        r = subprocess.run([str(clients.CLI), *map(str, args)], capture_output=True, text=True, timeout=60, env=env)
        said = r.stdout + r.stderr
        self.assertEqual(r.returncode, code, said)
        return said

    def flat(self, *args, **more):
        return ' '.join(self.apkg(*args, **more).split())

    def names(self, **more):
        return self.apkg('list', **more).split()

    def test_what_decides(self):
        X, Y, Z = self.x / 'Text', self.y / 'Office', self.x / 'Once'
        (self.x / 'All').mkdir()
        self.apkg('place', '--default', self.x / 'All')
        self.apkg('place', '--category', 'util', Y)
        self.apkg('place', 'WordCraft', X)
        shown = self.apkg('place')
        self.assertIn(f'wordcraft goes to {X}', shown)
        self.assertIn(f'the category util goes to {Y}', shown)
        self.assertIn(f'other applications go to {self.x / "All"}', shown)
        # A preview says where and why, and makes nothing.
        said = self.flat('install', 'wordcraft', '--dry-run')
        self.assertIn('your rule for wordcraft', said)
        self.assertFalse(X.exists())
        # The rule for the application, before that for its category.
        self.assertIn('your rule for wordcraft', self.flat('install', 'wordcraft', '--yes'))
        self.assertEqual((X / 'wordcraft/program').read_bytes(), b'wordcraft 1.0')
        # What it needs is beside it, so that the place works by itself.
        self.assertTrue((X / 'spell').exists())
        self.assertIn('your rule for the category util', self.flat('install', 'gridcraft'))
        self.assertTrue((Y / 'gridcraft').exists())
        self.apkg('remove', 'gridcraft')
        self.assertIn('as you asked', self.flat('install', 'gridcraft', '--to', Z))
        self.assertTrue((Z / 'gridcraft').exists())
        self.assertFalse((self.root / 'gridcraft').exists() or (self.root / 'wordcraft').exists())
        # That once was once.
        self.apkg('remove', 'gridcraft')
        self.apkg('place', '--category', 'util', '--forget')
        self.assertIn('your default location', self.flat('install', 'gridcraft'))
        self.assertTrue((self.x / 'All/gridcraft').exists())
        self.apkg('remove', 'gridcraft')
        self.apkg('place', '--forget')
        self.apkg('install', 'gridcraft')
        self.assertTrue((self.root / 'gridcraft').exists())
        self.apkg('remove', 'gridcraft')
        # Asked for once and remembered.
        self.assertIn('From now on gridcraft', self.apkg('install', 'gridcraft', '--to', Z, '--remember'))
        self.apkg('remove', 'gridcraft')
        self.apkg('install', 'gridcraft')
        self.assertTrue((Z / 'gridcraft').exists())
        # The longest category that fits.
        self.apkg('place', '--category', 'util/tools', Y)
        self.apkg('place', '--category', 'ut', Y)
        self.apkg('place', 'gridcraft', '--forget')
        self.apkg('remove', 'gridcraft')
        self.apkg('install', 'gridcraft')
        self.assertTrue((self.root / 'gridcraft').exists())

    def test_life_in_another_place(self):
        X = self.x / 'Office/Text'
        self.apkg('install', 'gridcraft', '--to', X)
        self.assertEqual(self.names(), ['gridcraft', 'local', 'newer', 'same'])
        self.assertEqual([x['id'] for x in json.loads(self.apkg('list', '--json'))['rows']], ['gridcraft', 'local', 'newer', 'same'])
        self.assertIn(str(X / 'gridcraft'), self.apkg('show', 'gridcraft').replace('\n', ''))
        self.assertIn('as installed, 0 changed', self.apkg('verify', 'gridcraft'))
        self.assertIn(str(X / 'gridcraft'), self.flat('open', 'gridcraft'))
        self.assertIn('no-description', self.apkg('run', '--check', 'gridcraft', code=5))
        self.assertIn('already installed', self.apkg('install', 'gridcraft', code=10))
        self.assertIn('already installed', self.apkg('install', 'gridcraft', '--to', self.y, code=10))
        (X / 'gridcraft/mine').write_bytes(b'mine')
        self.s.offer(self.s.main, 'gridcraft', '2.0', b'gridcraft 2.0')
        self.apkg('update')
        # A rule for another drawer moves nothing.
        self.apkg('place', 'gridcraft', self.y)
        self.assertIn('gridcraft', self.apkg('outdated'))
        rows = {x['id']: x for x in json.loads(self.apkg('outdated', '--json'))['packages']}
        self.assertEqual((rows['gridcraft']['state'], rows['newer']['state']), ('available', 'available'))
        said = self.apkg('upgrade', '--all')
        self.assertIn('Upgraded gridcraft 2.0', said)
        self.assertIn('Upgraded 2 of 2.', said)
        self.assertEqual((X / 'gridcraft/program').read_bytes(), b'gridcraft 2.0')
        self.assertEqual([p.name for p in self.y.iterdir()], [])
        self.apkg('rollback', 'gridcraft')
        self.assertEqual((X / 'gridcraft/program').read_bytes(), b'gridcraft 1.0')
        self.assertIn('would upgrade', self.apkg('upgrade', 'gridcraft', '--dry-run', '--fetch'))
        said = self.apkg('remove', 'gridcraft')
        self.assertIn('mine (not installed by apkg)', said)
        self.assertEqual((X / 'gridcraft/mine').read_bytes(), b'mine')
        self.assertEqual(self.names(), ['local', 'newer', 'same'])
        self.assertIn(f'place     {X}', self.apkg('doctor'))

    def test_a_volume_that_is_away(self):
        X = self.x / 'Text'
        self.apkg('install', 'gridcraft', '--to', X, '--remember')
        away = self.d / 'Shelf'
        self.x.rename(away)
        main = {p: p.read_bytes() for p in self.root.rglob('*') if p.is_file()}
        for command in ('install', 'upgrade', 'remove', 'verify', 'rollback', 'open', 'run', 'show', 'info'):
            with self.subTest(command=command):
                said = self.flat(command, 'gridcraft', code=10)
                self.assertIn('is not available', said)
                self.assertIn('Text', said)
        # Not installed a second time, nor anywhere else.
        self.apkg('install', 'gridcraft', '--to', self.y, code=10)
        self.assertEqual({p: p.read_bytes() for p in self.root.rglob('*') if p.is_file()}, main)
        self.assertFalse(self.x.exists())
        self.assertEqual(list(self.y.iterdir()), [])
        self.assertIn(f'{X} (not available): gridcraft', self.apkg('place'))
        self.assertIn('not available now; it holds gridcraft', self.apkg('doctor'))
        self.assertIn(f'Not available now: gridcraft (in {X})', self.apkg('list'))
        self.assertIn('Not available now: gridcraft', self.apkg('outdated'))
        # The others are managed as ever, and one new to that place says so.
        self.assertIn('Upgraded newer', self.apkg('upgrade', '--all'))
        self.assertIn('No updates for the other packages', self.flat('upgrade', '--all'))
        for name in ('local', 'newer', 'same'):
            self.apkg('remove', name)
        self.assertNotIn('nothing installed', self.apkg('list'))
        self.assertNotIn('No packages are installed', self.apkg('outdated'))
        self.apkg('place', 'wordcraft', X)
        said = self.flat('install', 'wordcraft', '--yes', code=10)
        self.assertIn('that location is not available', said)
        self.assertIn('Make its volume available', said)
        self.assertFalse((self.root / 'wordcraft').exists())
        away.rename(self.x)
        self.assertIn('gridcraft', self.names())
        self.assertIn('as installed', self.apkg('verify', 'gridcraft'))
        # Gone for good: the user says so.
        self.x.rename(away)
        self.apkg('place', '--leave', X)
        self.apkg('place', 'gridcraft', '--forget')
        self.apkg('install', 'gridcraft')
        self.assertTrue((self.root / 'gridcraft').exists())
        self.assertTrue((away / 'Text/gridcraft').exists())

    def test_the_next_user(self):
        X = self.x / 'Text'
        self.apkg('place', 'gridcraft', X)
        self.apkg('install', 'gridcraft')
        other = self.d / 'other-user'
        self.assertIn('all applications go to', self.apkg('place', rules=other))
        self.assertIn('gridcraft', self.names(rules=other))
        self.assertIn('already installed', self.apkg('install', 'gridcraft', rules=other, code=10))
        self.apkg('install', 'spell', rules=other)
        self.assertTrue((self.root / 'spell').exists())
        self.apkg('remove', 'gridcraft', rules=other)
        self.assertNotIn('gridcraft', self.names())
        # A drawer named with --root is what the command is about.
        self.ok(cli('--root', self.root, 'install', 'gridcraft'))
        self.assertTrue((self.root / 'gridcraft').exists())

    def test_a_place_follows_the_main_drawer(self):
        X = self.x / 'Text'
        self.apkg('install', 'gridcraft', '--to', X)
        states = lambda root: [(r[1], r[4]) for r in (l.split('\t') for l in cli('source-list', root).stdout.splitlines())
                               if len(r) > 4]
        self.assertEqual(states(X), [('main', 'enabled')])
        self.ok(cli('source-disable', self.root, 'main'))
        self.assertEqual(states(X), [('main', 'disabled')])
        self.ok(cli('source-enable', self.root, 'main'))
        self.assertEqual(states(X), [('main', 'enabled')])
        # Whom the main drawer trusts now.
        before = json.dumps(json.loads((X / '.apkg/state').read_text())['body']['policy'], sort_keys=True)
        (self.d / 'policy3.json').write_bytes(policy_two(second_author=True))
        self.confirmed('policy', self.root, self.d / 'policy3.json')
        self.apkg('update')
        trusted = lambda root: json.dumps(json.loads((root / '.apkg/state').read_text())['body']['policy'], sort_keys=True)
        self.assertEqual(trusted(self.root), trusted(X))
        self.assertNotEqual(trusted(X), before)
        self.ok(cli('source-remove', self.root, 'main', '--yes'))
        self.assertEqual(states(X), [])
        self.assertEqual(self.names(), ['gridcraft', 'local', 'newer', 'same'])

    def test_in_the_window(self):
        """PkgManager's worker: an installation elsewhere, Refresh and Update
        all over two drawers; what a user declines leaves no place behind."""
        def worker(*args):
            env = dict(os.environ, APKG_TEST_VOLUMES=str(self.d))
            r = subprocess.run([str(WORKER), *map(str, args)], capture_output=True, text=True, timeout=120, env=env)
            self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
            return r.stdout
        X = self.x / 'Office'
        said = worker(self.root, 'wordcraft', 59, X, 0)
        self.assertRegex(said, r'^status 16 outcome 0 previews 1 ')
        self.assertFalse((X / 'wordcraft').exists())
        self.assertNotIn(str(X), self.apkg('place'))
        said = worker(self.root, 'wordcraft', 59, X, 1)
        self.assertRegex(said, r'^status 0 outcome \d previews 1 ')
        self.assertTrue((X / 'wordcraft').exists() and (X / 'spell').exists())
        self.assertIn('wordcraft', self.names())
        said = worker(self.root, 'gridcraft', 59, self.root / 'inside', 1)
        self.assertIn('cannot be inside the main application drawer', said)
        self.s.offer(self.s.main, 'wordcraft', '2.0', b'wordcraft 2.0', depends=['spell'])
        self.s.offer(self.s.main, 'spell', '2.0', b'spell 2.0')
        self.assertEqual(worker(self.root, '-', 61), 'status 0 note \n')
        said = worker(self.root, f'newer={self.root},spell={X},wordcraft={X}', 60)
        self.assertIn('status 0 previews 1 n 3 done 3 failed 0', said)
        self.assertEqual((X / 'wordcraft/program').read_bytes(), b'wordcraft 2.0')
        self.assertEqual((X / 'spell/program').read_bytes(), b'spell 2.0')
        self.assertIn('spell wordcraft', (self.root / '.apkg-places').read_text())

    def test_what_is_no_place(self):
        before = {p: p.read_bytes() for p in self.root.rglob('*') if p.is_file()}
        old = self.d / 'old'
        from test_migrate_move import legacy
        legacy(old, 'thing', '1.0', {'program': b'x'})
        for place, why in ((self.root / 'Text', 'cannot be inside the main application drawer'), ('Text', 'full path'),
                           (old, 'arospkg 0.8 manages'), (self.d / 'nowhere/Text', 'not available')):
            with self.subTest(place=place):
                said = self.flat('install', 'gridcraft', '--to', place, code=10)
                self.assertIn(why, said)
                self.assertNotIn('belongs to another package', said)
                self.assertNotIn('may no longer offer it', said)
        self.assertEqual({p: p.read_bytes() for p in self.root.rglob('*') if p.is_file()}, before)
        self.assertFalse((self.root / 'Text').exists() or (old / '.apkg').exists())
        self.apkg('install', 'gridcraft', '--to', self.x)
        self.assertIn('cannot be inside another location', self.flat('install', 'spell', '--to', self.x / 'Sub', code=10))
        # The main drawer by its name is the main drawer.
        self.apkg('install', 'spell', '--to', str(self.root) + '/')
        self.assertTrue((self.root / 'spell').exists())
        for bad in (['list', '--to', self.x], ['install', 'spell', '--remember'], ['place', 'a'], ['list', '--forget'],
                    ['place', 'a', 'b', 'c']):
            self.apkg(*bad, code=5)
        self.apkg('place', 'gridcraft', '--forget', code=10)

    def test_a_drawer_with_applications_becomes_a_place(self):
        mine = self.x / 'Mine'
        self.apkg('install', 'spell', '--to', mine)
        self.apkg('place', '--leave', mine)
        self.assertNotIn('spell', self.names())
        self.apkg('install', 'gridcraft', '--to', mine)
        self.assertEqual([x for x in self.names() if x in ('spell', 'gridcraft')], ['gridcraft', 'spell'])

    def test_an_installation_cut_off_there(self):
        X = self.x / 'Text'
        self.apkg('install', 'gridcraft', '--to', X)
        # What the list of the main drawer missed is noted by the next change.
        noted = self.root / '.apkg-places'
        noted.write_text(f'{X}\t\n')
        self.apkg('install', 'spell')
        self.assertIn('gridcraft', noted.read_text())


if __name__ == '__main__':
    unittest.main()
