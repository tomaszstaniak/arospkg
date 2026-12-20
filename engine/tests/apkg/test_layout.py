# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Tomasz Staniak
"""Layout 2 (docs/fusion/layout.md): one home per volume instead of data
beside every root, identified by root_id, with the earlier layout kept."""
import json
import os
import shutil
import tempfile
import unittest
from pathlib import Path
from support import *
from test_sources import cli, confirmed, policy_two

TARGET_V11 = 'x86_64-aros-v11-native'
CONFLICT, POLICY = 14, 17


def init(root, policy):
    r = cli('init', root, TARGET_V11, policy, '--yes')
    assert r.returncode == 0, r.stdout + r.stderr
    return r


def body(root):
    return json.loads((root / '.apkg/state').read_bytes())['body']


def drawer(root):
    r = cli('root-data', root)
    assert r.returncode == 0, r.stdout + r.stderr
    return Path(r.stdout.strip())


def status(root):
    return cli('root-status', root).stdout.split('\t')[0]


class Layout(unittest.TestCase):
    def setUp(self):
        self.t = tempfile.TemporaryDirectory()
        self.d = Path(self.t.name).resolve()
        self.vol = self.d / 'vol'
        self.vol.mkdir()
        self.policy = self.d / 'policy.json'
        self.policy.write_bytes(policy_two())

    def tearDown(self):
        self.t.cleanup()

    def test_a_new_root_keeps_its_data_in_the_home_and_nothing_beside_it(self):
        apps = self.vol / 'Packages'
        init(apps, self.policy)
        self.assertEqual(body(apps)['layout'], '2')
        self.assertEqual(sorted(p.name for p in self.vol.iterdir()), ['.apkg', 'Packages'])
        self.assertEqual((self.vol / '.apkg/layout').read_text(), 'apkg-layout-2\n')
        d = drawer(apps)
        self.assertEqual(d.parent, self.vol / '.apkg/roots')
        self.assertEqual(d.name, body(apps)['root_id'])
        self.assertEqual((d / 'root').read_text(), 'apkg-root-binding-1\nPackages\n')
        self.assertEqual(len(list((d / 'history').iterdir())), 1)
        self.assertEqual(cli('system-source', apps, 'https://x.invalid/a', '01' * 16).returncode, 0)
        self.assertTrue((d / 'sources').is_dir())
        self.assertEqual(sorted(p.name for p in self.vol.iterdir()), ['.apkg', 'Packages'])

    def test_several_roots_share_one_home_with_a_drawer_each(self):
        for name in ('Packages', 'Games', 'Work'):
            init(self.vol / name, self.policy)
        drawers = {drawer(self.vol / n) for n in ('Packages', 'Games', 'Work')}
        self.assertEqual(len(drawers), 3)
        self.assertEqual(sorted(p.name for p in self.vol.iterdir()), ['.apkg', 'Games', 'Packages', 'Work'])
        self.assertEqual(len(list((self.vol / '.apkg/roots').iterdir())), 3)

    def test_a_root_of_the_earlier_layout_stays_beside(self):
        old = self.vol / 'Old'
        state(old, policy=policy_two(), target=TARGET_V11)
        self.assertNotIn('layout', body(old))
        r = cli('system-source', old, 'https://x.invalid/a', '01' * 16)
        self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
        self.assertTrue((self.vol / 'Old.apkg-sources').is_dir())
        self.assertFalse((self.vol / '.apkg').exists())
        self.assertNotEqual(cli('root-data', old).returncode, 0)

    def test_an_unknown_layout_is_refused(self):
        apps = self.vol / 'Packages'
        init(apps, self.policy)
        raw = (apps / '.apkg/state').read_text().replace('"layout":"2"', '"layout":"3"')
        (apps / '.apkg/state').write_text(raw)
        self.assertEqual(status(apps), 'invalid')
        self.assertNotEqual(cli('source-add', apps, 'x', self.d / 'none', '01' * 16, '--yes').returncode, 0)
        self.assertNotEqual(confirmed('policy', apps, self.policy).returncode, 0)

    def test_the_homes_own_root_is_absent_pending_or_damaged_never_fresh_by_guess(self):
        init(self.vol / 'Packages', self.policy)
        # Only another root's data in VOL/.apkg: VOL itself is not set up.
        self.assertEqual(status(self.vol), 'absent')
        # Data bound to VOL without a state: damaged, not fresh.
        own = self.vol / '.apkg/roots' / ('ab' * 16)
        own.mkdir()
        (own / 'root').write_text('apkg-root-binding-1\n\n')
        self.assertEqual(status(self.vol), 'invalid')
        r = cli('init', self.vol, TARGET_V11, self.policy, '--yes')
        self.assertNotEqual(r.returncode, 0)
        self.assertFalse((self.vol / '.apkg/state').exists())
        # With a journal: an initialization to recover.
        (own / 'transaction').mkdir()
        self.assertEqual(status(self.vol), 'pending')
        shutil.rmtree(own)
        self.assertEqual(status(self.vol), 'absent')
        # Without the marker an .apkg without state is damaged, as before.
        bare = self.vol / 'Bare'
        (bare / '.apkg').mkdir(parents=True)
        self.assertEqual(status(bare), 'invalid')

    def test_the_homes_own_root_is_set_up_into_the_existing_home(self):
        init(self.vol / 'Packages', self.policy)
        apps_drawer = drawer(self.vol / 'Packages')
        before = sorted(p.name for p in apps_drawer.iterdir())
        (self.vol / 'S').mkdir()
        init(self.vol, self.policy)
        self.assertEqual(status(self.vol), 'ready')
        self.assertEqual(body(self.vol)['layout'], '2')
        self.assertEqual(sorted(p.name for p in self.vol.iterdir()), ['.apkg', 'Packages', 'S'])
        self.assertEqual(sorted(p.name for p in (self.vol / '.apkg').iterdir()), ['layout', 'roots', 'state'])
        self.assertEqual(sorted(p.name for p in apps_drawer.iterdir()), before)
        self.assertEqual((drawer(self.vol) / 'root').read_text(), 'apkg-root-binding-1\n\n')

    def test_a_moved_root_keeps_its_drawer_and_its_binding_follows(self):
        apps = self.vol / 'Packages'
        init(apps, self.policy)
        d = drawer(apps)
        moved = self.vol / 'Apps'
        apps.rename(moved)
        self.assertEqual(drawer(moved), d)
        self.assertEqual(cli('system-source', moved, 'https://x.invalid/a', '01' * 16).returncode, 0)
        r = confirmed('source-add', moved, 'mine', self.d / 'nothing', '01' * 16)
        self.assertNotEqual(r.returncode, 0)  # no such channel; the binding moved anyway
        self.assertEqual((d / 'root').read_text(), 'apkg-root-binding-1\nApps\n')

    def test_a_copy_on_the_same_volume_is_refused_until_renewed(self):
        apps = self.vol / 'Packages'
        init(apps, self.policy)
        d = drawer(apps)
        copy = self.vol / 'Copy'
        shutil.copytree(apps, copy)
        other = self.d / 'other-policy.json'
        other.write_bytes(policy_two(second_author=True))
        r = confirmed('policy', copy, other)
        self.assertEqual(r.returncode, CONFLICT, r.stdout + r.stderr)
        self.assertIn('root-renew', r.stderr)
        self.assertEqual(sorted(p.name for p in d.iterdir()), sorted(p.name for p in drawer(apps).iterdir()))
        original_history = sorted(p.name for p in (d / 'history').iterdir())
        r = cli('root-renew', copy, '--yes')
        self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
        # Nothing of the copy's renewal lands in the original's drawer.
        self.assertEqual(sorted(p.name for p in (d / 'history').iterdir()), original_history)
        self.assertTrue(set(original_history) <= {p.name for p in (drawer(copy) / 'history').iterdir()})
        self.assertNotEqual(body(copy)['root_id'], body(apps)['root_id'])
        self.assertNotEqual(drawer(copy), d)
        self.assertEqual((d / 'root').read_text(), 'apkg-root-binding-1\nPackages\n')
        self.assertEqual((drawer(copy) / 'root').read_text(), 'apkg-root-binding-1\nCopy\n')

    def test_renewal_moves_the_roots_own_drawer_and_an_interrupted_one_is_taken_up(self):
        apps = self.vol / 'Packages'
        init(apps, self.policy)
        old = drawer(apps)
        history = sorted(p.name for p in (old / 'history').iterdir())
        r = cli('root-renew', apps, '--yes')
        self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
        new = drawer(apps)
        self.assertEqual(new.name, body(apps)['root_id'])
        self.assertFalse(old.exists())
        self.assertTrue(set(history) <= {p.name for p in (new / 'history').iterdir()})
        # A renewal stopped between its drawer and its state: the drawer is
        # found by its binding and moved back to the state's identity.
        other = new.parent / ('cd' * 16)
        new.rename(other)
        self.assertEqual(drawer(apps), other)
        self.assertEqual(cli('system-source', apps, 'https://x.invalid/a', '01' * 16).returncode, 0)
        self.assertEqual(drawer(apps), new)
        self.assertFalse(other.exists())

    def test_forget_removes_only_the_identity_record(self):
        apps = self.vol / 'Packages'
        init(apps, self.policy)
        r = cli('root-renew', apps, '--if-copied', '--yes')
        self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
        record = drawer(apps) / 'identity'
        self.assertTrue(record.is_file())
        state_before = (apps / '.apkg/state').read_bytes()
        self.assertEqual(cli('root-renew', apps, '--forget').returncode, 0)
        self.assertFalse(record.exists())
        self.assertEqual((apps / '.apkg/state').read_bytes(), state_before)
        self.assertEqual(cli('root-renew', apps, '--forget').returncode, 0)

    def test_prune_removes_orphaned_drafts_only(self):
        apps = self.vol / 'Packages'
        init(apps, self.policy)
        d = drawer(apps)
        orphan = d / ('prepare.' + 'ef' * 16)
        (orphan / 'tree').mkdir(parents=True)
        keep = d / 'prepare.notanid'
        keep.mkdir()
        r = cli('prune', apps)
        self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
        self.assertFalse(orphan.exists())
        self.assertTrue(keep.exists())
        self.assertTrue((d / 'history').is_dir())


if __name__ == '__main__':
    unittest.main()
