# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Tomasz Staniak
"""PkgManager's ARexx INFO, REQUIREMENTS and OUTDATED: the fields and values
of arospkg 0.8 for installed packages and for those that are only offered."""
import json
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

    def test_a_drawer_of_08_that_was_not_imported(self):
        installed = [line.split('\t')[:2] for line in self.ask('legacy-installed').splitlines()]
        self.assertEqual([x[0] for x in installed], ['arospkg', 'local', 'newer', 'same'])
        self.ask('legacy-search', code=20)          # no catalogue yet
        index = [dict(id='newer', version='2.0', arch='x86_64', abi='v11', summary='A new one', category='util', size=10,
                      archive='newer.zip', sha256='0' * 64),
                 dict(id='fresh', version='1.0', arch='x86_64', abi='v11', summary='Fresh', category='util', size=10,
                      archive='fresh.zip', sha256='0' * 64)]
        (self.root / 'db').mkdir(exist_ok=True)
        (self.root / 'db/index.json').write_text(json.dumps(dict(schema=1, packages=index)))
        rows = {x['name']: x for x in json.loads(self.ask('legacy-search'))['results']}
        self.assertEqual({x['source'] for x in rows.values()}, {'arospkg-0.8'})
        self.assertEqual((rows['newer']['state'], rows['newer']['summary'], rows['fresh']['state']), ('upgrade', 'A new one', 'install'))
        self.assertIn('\nok ', self.ask('legacy-verify', 'newer'))
        self.assertIn('not installed', self.ask('legacy-verify', 'nosuch', code=10))
        # Read only: arospkg 0.8 still has it.
        self.assertFalse((self.root / '.apkg').exists())
        b = self.base
        b.ok(b.take())
        self.ask('legacy-installed', code=20)

    def test_without_a_catalogue(self):
        self.base.ok(self.base.take())
        self.assertEqual(self.fields('same')['state'], 'installed')
        self.assertTrue(self.ask('outdated').startswith('catalogue missing\n'))

    def test_the_parts_without_a_root(self):
        self.assertEqual(subprocess.run([VIEW], capture_output=True, text=True).stdout, 'pm_view: OK\n')


if __name__ == '__main__':
    unittest.main()
