#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Tomasz Staniak
"""root-export, repair --all and verify --all: an installed system set up
again on another volume from what its roots hold (docs/fusion/layout.md),
as a distribution installed from a USB stick onto a hard disk is."""
import hashlib
import json
import shutil
import tempfile
import unittest
from pathlib import Path
from support import *
from test_sources import Sources, cli, confirmed, policy_two
from test_layout import TARGET_V11


def tree(path):
    return sorted((str(p.relative_to(path)), hashlib.sha256(p.read_bytes()).hexdigest() if p.is_file() else '')
                  for p in path.rglob('*'))


def installed(root):
    state = json.loads((root / '.apkg/state').read_bytes())
    return {r['descriptor']['body']['name']: r['descriptor']['body']['version'] for r in state['body']['installed']}


class RootExport(unittest.TestCase):
    def setUp(self):
        self.t = tempfile.TemporaryDirectory()
        self.d = Path(self.t.name).resolve()
        (self.d / 'work').mkdir()
        self.s = Sources(self.d / 'work')
        for name in ('aa', 'bb', 'cc', 'dd'):
            self.s.offer(self.s.main, name, '1.0', (name * 400).encode())
        # The source volume: its home exists before its roots, as a kit makes it.
        self.vol = self.d / 'Stick'
        (self.vol / '.apkg').mkdir(parents=True)
        (self.vol / '.apkg/layout').write_text('apkg-layout-2\n')
        self.policy = self.d / 'policy.json'
        self.policy.write_bytes(policy_two())
        self.assertEqual(cli('init', self.vol, TARGET_V11, self.policy, '--yes').returncode, 0)
        self.apps = self.vol / 'Packages'
        self.assertEqual(cli('init', self.apps, TARGET_V11, self.policy, '--yes').returncode, 0)
        self.assertEqual(confirmed('source-add', self.apps, 'main', self.s.main, 'cd' * 16).returncode, 0)

    def tearDown(self):
        self.t.cleanup()

    def export(self, target):
        seed = target / 'System/apkg/seed'
        for part in ('system', 'apps', 'Packages'):
            (seed / part).mkdir(parents=True)
        r1 = cli('root-export', self.vol, seed / 'system', seed / 'system/state')
        r2 = cli('root-export', self.apps, seed / 'system', seed / 'apps/state')
        return seed, r1, r2

    def finish(self, target, seed):
        (seed / 'system').rename(target / '.apkg')
        (seed / 'Packages').rename(target / 'Packages')
        (seed / 'apps').rename(target / 'Packages/.apkg')
        for root in (target, target / 'Packages'):
            self.assertEqual(cli('root-renew', root, '--if-copied', '--yes').returncode, 0)
        return cli('repair', target / 'Packages', '--all', '--yes')

    def test_the_current_applications_come_back_offline_after_prune_without_private_files(self):
        for name in ('aa', 'bb', 'cc'):
            self.assertEqual(confirmed('source-install', self.apps, name).returncode, 0)
        self.s.offer(self.s.main, 'bb', '2.0', b'bb-two' * 300)
        cli('source-refresh', self.apps)
        self.assertEqual(confirmed('source-install', self.apps, 'bb').returncode, 0)
        self.assertEqual(confirmed('source-install', self.apps, 'dd').returncode, 0)
        self.assertEqual(confirmed('remove', self.apps, 'cc').returncode, 0)
        (self.apps / 'aa/Drawer/private.txt').write_text('mine')
        self.assertEqual(cli('prune', self.apps).returncode, 0)
        shutil.rmtree(self.s.main)                       # no channel from here on
        before = tree(self.vol)
        ids = set()
        for disk in ('Disk1', 'Disk2'):                  # the same stick, twice
            target = self.d / disk
            seed, r1, r2 = self.export(target)
            self.assertEqual((r1.returncode, r2.returncode), (0, 0), r1.stderr + r2.stderr)
            self.assertEqual(tree(self.vol), before)     # the source is not changed
            # Nothing of the source's own use in the seed.
            names = {p.name for p in (seed / 'system').rglob('*')}
            self.assertFalse(names & {'history', 'transaction', 'archives', 'pkgmanager', 'identity'})
            r = self.finish(target, seed)
            self.assertEqual(r.returncode, 0, r.stderr)
            self.assertEqual(installed(target / 'Packages'), {'aa': '1.0', 'bb': '2.0', 'dd': '1.0'})
            self.assertEqual(cli('verify', target / 'Packages', '--all', '--strict').returncode, 0)
            self.assertFalse((target / 'Packages/aa/Drawer/private.txt').exists())
            self.assertFalse((target / 'Packages/cc').exists())
            self.assertEqual(sorted(p.name for p in target.iterdir()), ['.apkg', 'Packages', 'System'])
            for root in (target, target / 'Packages'):
                ids.add(json.loads((root / '.apkg/state').read_bytes())['body']['root_id'])
        for root in (self.vol, self.apps):
            ids.add(json.loads((root / '.apkg/state').read_bytes())['body']['root_id'])
        self.assertEqual(len(ids), 6)

    def test_a_file_with_neither_store_nor_installed_bytes_is_named_and_nothing_is_left(self):
        self.assertEqual(confirmed('source-install', self.apps, 'aa').returncode, 0)
        self.assertEqual(cli('prune', self.apps).returncode, 0)
        data = Path(cli('root-data', self.apps).stdout.split()[0])
        shutil.rmtree(data / 'objects', ignore_errors=True)
        (self.apps / 'aa/Drawer/program').write_bytes(b'damaged')
        seed, r1, r2 = self.export(self.d / 'Disk')
        self.assertEqual(r1.returncode, 0)
        self.assertEqual(r2.returncode, 10)
        self.assertIn('neither the store nor the installed file', r2.stderr)
        self.assertIn('aa/Drawer/program (package aa)', r2.stderr)
        self.assertFalse((seed / 'apps/state').exists())
        self.assertEqual([p.name for p in (seed / 'system/roots').iterdir() if p.name.startswith('.export.')], [])
        # The refusal changed nothing on the source.
        self.assertEqual((self.apps / 'aa/Drawer/program').read_bytes(), b'damaged')

    def test_an_interrupted_change_an_earlier_layout_and_a_repeated_export_are_refused(self):
        data = Path(cli('root-data', self.apps).stdout.split()[0])
        (data / 'transaction').mkdir()
        seed, r1, r2 = self.export(self.d / 'Disk')
        self.assertEqual(r2.returncode, 9)
        self.assertIn('interrupted change', r2.stderr)
        (data / 'transaction').rmdir()
        r = cli('root-export', self.apps, seed / 'system', seed / 'apps/state')
        self.assertEqual(r.returncode, 0, r.stderr)
        r = cli('root-export', self.apps, seed / 'system', seed / 'apps/state')
        self.assertEqual(r.returncode, 14)
        # A root of the earlier layout (data beside it) is not exported.
        legacy = self.d / 'legacy' / 'Packages'
        state(legacy)
        r = cli('root-export', legacy, self.d / 'x', self.d / 'x-state')
        self.assertEqual(r.returncode, 2, r.stderr)
        self.assertIn('earlier layout', r.stderr)


if __name__ == '__main__':
    unittest.main()


class SystemRootExport(unittest.TestCase):
    def test_a_system_package_is_left_to_the_copied_files(self):
        import test_system_packages as sp
        with tempfile.TemporaryDirectory() as d:
            root, c = sp.system_root(d)
            sp.apply(self, c, sp.system([sp.folder('C'), sp.payload('C/Tool', 'tool-1')]))
            lib.apkg_close(c)
            self.assertEqual(json.loads((root / '.apkg/state').read_bytes())['body'].get('layout'), '2')
            home = Path(d) / 'Other' / '.apkg'
            home.parent.mkdir()
            r = cli('root-export', root, home, home / 'state')
            self.assertEqual(r.returncode, 0, r.stderr)
            self.assertIn('exported objects=0', r.stdout)
            self.assertTrue((home / 'state').is_file())
