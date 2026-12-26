# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Tomasz Staniak
"""Stable, Testing and Experimental releases of a signed source."""
import json
import tempfile
import unittest
from pathlib import Path
from support import *
from test_author import author_fixture, build, key_fixture, members
from test_sources import Sources, cli


class Maturity(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.addCleanup(self.tmp.cleanup)
        self.s = Sources(Path(self.tmp.name))
        self.root = self.s.root

    def offers(self, *releases, name='owb'):
        for version, maturity in releases:
            self.s.offer(self.s.main, name, version, version.encode(), maturity=maturity)

    def start(self):
        if not (self.s.extra / 'current').exists():
            self.s.offer(self.s.extra, 'other', '1.0', b'o')
            self.s.add_both(self)
        self.run_('update')

    def run_(self, *args, code=0):
        r = cli('--root', self.root, *args)
        self.assertEqual(r.returncode, code, r.stdout + r.stderr)
        return r.stdout + r.stderr

    def program(self, name='owb'):
        return (self.root / name / 'program').read_bytes()

    def rows(self, *args):
        return {r['id']: r for r in json.loads(self.run_(*args, '--json'))['rows']}

    def test_a_manifest_that_says_nothing_or_stable_is_as_it_was(self):
        d = Path(self.tmp.name)
        for n, line in enumerate(('', 'maturity = "stable"\n', 'maturity = "testing"\n', 'maturity = "nightly"\n')):
            folder = d / f'm{n}'
            folder.mkdir()
            manifest = author_fixture(folder / 'Drawer')
            manifest.write_text(line + manifest.read_text())
            r = build(folder / 'Drawer', folder / 'p.pkg', key_fixture(folder / 'key'))
            self.assertEqual(r.returncode == 0, n != 3, r.stderr)
            if n < 3:
                said = json.loads(members(folder / 'p.pkg')['descriptor.json'])['body']['presentation']
                self.assertEqual(said.get('maturity'), 'testing' if n == 2 else None)

    def test_only_experimental_is_installed_when_asked_for(self):
        self.offers(('13.0', 'experimental'))
        self.start()
        self.assertEqual(self.rows('search')['owb']['maturity'], 'experimental')
        self.assertIn('[Experimental]', self.run_('--plain', 'search', 'owb'))
        self.assertIn('release:      Experimental', self.run_('--plain', 'show', 'owb'))
        before = (self.root / '.apkg/state').read_bytes()
        said = ' '.join(self.run_('install', 'owb', code=10).split())
        self.assertIn('Experimental release', said)
        self.assertIn('install --experimental owb', said)
        self.assertIn('Experimental', self.run_('install', '--testing', 'owb', code=10))
        # The engine keeps the rule by itself.
        self.assertIn('only an Experimental release', cli('source-install', self.root, 'owb').stderr)
        self.assertEqual((self.root / '.apkg/state').read_bytes(), before)
        self.run_('install', '--experimental', 'owb')
        self.assertEqual(self.program(), b'13.0')
        self.assertEqual(self.rows('list')['owb']['maturity'], 'experimental')
        self.assertIn('release:      Experimental', self.run_('--plain', 'show', 'owb'))

    def test_stable_is_the_choice_and_never_leaves_stable(self):
        self.offers(('12.0', None), ('13.0', 'experimental'), ('12.5', 'testing'))
        self.start()
        row = self.rows('search')['owb']
        self.assertEqual((row['version'], row['maturity']), ('12.0', 'stable'))
        self.assertIn('[Experimental: 13.0]', self.run_('--plain', 'search', '--maturity', 'experimental'))
        self.assertIn('also offered: 13.0, Experimental', self.run_('--plain', 'show', 'owb'))
        self.run_('install', 'owb')
        self.assertEqual(self.program(), b'12.0')
        for args in (('upgrade', '--all'), ('upgrade', 'owb')):
            cli('--root', self.root, *args)
            self.assertEqual(self.program(), b'12.0', args)
        self.assertNotIn('13.0', self.run_('--plain', 'outdated'))
        # From an installed Stable one it is the same word with upgrade.
        self.assertIn('upgrade --experimental owb', ' '.join(self.run_('--plain', 'show', 'owb').split()))
        self.run_('upgrade', '--all', '--experimental', code=5)
        self.run_('upgrade', '--testing', 'owb')
        self.assertEqual(self.program(), b'12.5')
        self.run_('upgrade', '--experimental', 'owb')
        self.assertEqual(self.program(), b'13.0')
        self.run_('rollback', 'owb')
        self.assertEqual(self.program(), b'12.5')
        self.run_('remove', 'owb')
        self.run_('install', 'owb')
        self.assertEqual(self.program(), b'12.0')
        self.offers(('12.1', None))
        self.run_('update')
        self.run_('upgrade', '--all')
        self.assertEqual(self.program(), b'12.1')

    def test_a_stable_release_that_was_withdrawn_does_not_make_room(self):
        self.offers(('12.0', None))
        self.start()
        self.run_('install', 'owb')
        self.s.main = self.s.d / 'second'
        self.offers(('13.0', 'experimental'))
        second = json.loads((self.root / '.apkg/state').read_bytes())
        (self.s.d / 'main').rename(self.s.d / 'gone')
        self.s.main.rename(self.s.d / 'main')
        del second
        cli('--root', self.root, 'update')
        cli('--root', self.root, 'upgrade', '--all')
        self.assertEqual(self.program(), b'12.0')

    def test_an_experimental_one_gets_its_updates_and_stable(self):
        self.offers(('13.0', 'experimental'))
        self.start()
        self.run_('install', '--experimental', 'owb')
        self.offers(('13.1', 'experimental'))
        self.run_('update')
        self.assertIn('13.1', self.run_('--plain', 'outdated'))
        self.run_('upgrade', '--all')
        self.assertEqual(self.program(), b'13.1')
        self.offers(('14.0', None), ('15.0', 'experimental'))
        self.run_('update')
        self.run_('upgrade', 'owb')
        self.assertEqual(self.program(), b'15.0')
        self.offers(('16.0', None))
        self.run_('update')
        self.run_('upgrade', '--all')
        self.assertEqual(self.program(), b'16.0')
        self.assertEqual(self.rows('list')['owb']['maturity'], 'stable')
        self.offers(('17.0', 'experimental'))
        self.run_('update')
        cli('--root', self.root, 'upgrade', '--all')
        self.assertEqual(self.program(), b'16.0')

    def test_a_testing_one_goes_no_further_than_testing(self):
        self.offers(('2.0', 'testing'))
        self.start()
        self.run_('install', '--testing', 'owb')
        self.offers(('3.0', 'experimental'), ('2.1', 'testing'))
        self.run_('update')
        self.run_('upgrade', '--all')
        self.assertEqual(self.program(), b'2.1')

    def test_what_a_stable_one_needs_is_stable(self):
        self.s.offer(self.s.main, 'lib', '1.0', b'lib1')
        self.s.offer(self.s.main, 'lib', '2.0', b'lib2', maturity='experimental')
        self.s.offer(self.s.main, 'app', '1.0', b'app', depends=['lib'])
        self.start()
        self.run_('--yes', 'install', 'app')
        self.assertEqual(self.program('lib'), b'lib1')

    def test_the_lists_are_filtered(self):
        self.offers(('13.0', 'experimental'))
        self.offers(('1.0', None), name='calm')
        self.start()
        self.assertEqual(sorted(self.rows('search', '--maturity', 'experimental')), ['owb'])
        self.assertEqual(sorted(self.rows('search', '--maturity', 'stable')), ['calm', 'other'])
        self.assertEqual(self.rows('search', '--maturity', 'unknown'), {})
        self.run_('install', 'calm')
        self.run_('install', '--experimental', 'owb')
        self.assertEqual(self.run_('list', '--maturity', 'stable'), 'calm\n')
        self.run_('list', '--maturity', 'new', code=5)
        self.run_('remove', '--experimental', 'calm', code=5)


if __name__ == '__main__':
    unittest.main()
