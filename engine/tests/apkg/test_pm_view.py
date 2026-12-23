# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Tomasz Staniak
"""PkgManager's ARexx INFO, REQUIREMENTS and OUTDATED: the fields and values
of arospkg 0.8 for installed packages and for those that are only offered."""
import subprocess
import unittest
from pathlib import Path
import test_takeover
from test_channel import CHANNEL
from test_migrate_move import TARGET_V11
from test_sources import cli

VIEW = Path(__file__).resolve().parents[2] / 'build/test_pm_view'
FIELDS = ('id version revision state installedversion installedrevision summary category arch abi kind size requires '
          'canupgrade canrollback compatibility requirements').split()


class Answers(unittest.TestCase):
    def setUp(self):
        self.base = test_takeover.Takeover('test_everything_stays_where_it_is')
        self.base.setUp()
        self.addCleanup(self.base.doCleanups)
        self.addCleanup(self.base.tearDown)
        self.root = self.base.root

    def ask(self, *args, code=0):
        r = subprocess.run([VIEW, self.root, *args], capture_output=True, text=True, timeout=60)
        self.assertEqual(r.returncode, code, r.stdout + r.stderr)
        return r.stdout[:-1]

    def fields(self, name):
        rows = [line.partition(' ') for line in self.ask('info', name).split('\n')]
        self.assertEqual([r[0] for r in rows], FIELDS)
        return {r[0]: r[2] for r in rows}

    def test_installed_and_offered(self):
        b = self.base
        b.ok(b.take())
        b.confirmed('policy', self.root, b.policy)
        b.s.offer(b.s.main, 'fresh', '1.0', b'fresh')
        with test_takeover.serve(b.repo) as (url, _):
            b.ok(cli('source-add', self.root, 'main', f'{url}/{TARGET_V11}', CHANNEL, '--yes'))
            b.ok(cli('--root', self.root, 'update'))
        fresh = self.fields('fresh')
        self.assertEqual((fresh['id'], fresh['version'], fresh['state']), ('fresh', '1.0', 'available'))
        self.assertEqual((fresh['installedversion'], fresh['installedrevision']), ('', ''))
        self.assertEqual((fresh['arch'], fresh['abi']), ('x86_64', 'v11'))
        self.assertGreater(int(fresh['size']), 0)
        self.assertEqual((fresh['canupgrade'], fresh['canrollback']), ('0', '0'))
        self.assertEqual((fresh['compatibility'], fresh['requirements']), ('native', 'none'))
        newer = self.fields('newer')
        self.assertEqual((newer['state'], newer['version'], newer['installedversion']), ('installed', '2.0', '1.0'))
        self.assertEqual((newer['canupgrade'], newer['canrollback']), ('1', '0'))
        local = self.fields('local')
        self.assertEqual((local['state'], local['installedversion'], local['canupgrade']), ('installed', '02-2024', '0'))
        # One field is its bare value, the same as in the whole answer.
        for name, whole in (('fresh', fresh), ('newer', newer), ('local', local)):
            for field in FIELDS:
                self.assertEqual(self.ask('info', name, field), whole[field], (name, field))
        self.ask('info', 'fresh', 'nosuch', code=98)
        self.assertEqual(self.ask('info', 'nosuch', code=10), 'NOTFOUND nosuch is neither in the catalogue nor installed')
        self.assertEqual(self.ask('requirements', 'fresh'), '')
        self.assertEqual(self.ask('requirements', 'local', code=10), 'NOTFOUND local is not in the catalogue')
        lines = dict(line.partition(' ')[::2] for line in self.ask('outdated').split('\n'))
        self.assertEqual(list(lines), 'catalogue updated stale installed newer ready blocked packages'.split())
        self.assertEqual((lines['catalogue'], lines['installed'], lines['newer'], lines['ready'], lines['packages']),
                         ('ok', '3', '1', '1', 'newer'))
        self.assertRegex(lines['updated'], r'^\d{4}-\d\d-\d\d \d\d:\d\d$')

    def test_without_a_catalogue(self):
        self.base.ok(self.base.take())
        self.assertEqual(self.fields('same')['state'], 'installed')
        self.assertTrue(self.ask('outdated').startswith('catalogue missing\n'))

    def test_the_parts_without_a_root(self):
        self.assertEqual(subprocess.run([VIEW], capture_output=True, text=True).stdout, 'pm_view: OK\n')


if __name__ == '__main__':
    unittest.main()
