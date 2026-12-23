# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Tomasz Staniak
"""The commands people type, on a root taken over from arospkg 0.8: the
drawer is not named, a plain change needs no digest, and exit codes are
0.8's (0 done, 5 usage or unanswered, 10 failed)."""
import hashlib
import json
import unittest
import test_takeover
from support import *
from test_channel import CHANNEL
from test_migrate_move import TARGET_V11
from test_sources import cli


def everything(root):
    """Every file under root with its bytes."""
    return {str(p.relative_to(root)): p.read_bytes() for p in sorted(root.rglob('*')) if p.is_file()}


class Classic(test_takeover.Takeover):
    def setUp(self):
        super().setUp()
        self.ok(self.take())
        self.confirmed('policy', self.root, self.policy)

    def run_(self, *args, code=0):
        r = cli('--root', self.root, *args)
        self.assertEqual(r.returncode, code, r.stdout + r.stderr)
        return r.stdout + r.stderr

    def test_the_everyday_commands(self):
        with test_takeover.serve(self.repo) as (url, _):
            self.ok(cli('source-add', self.root, 'main', f'{url}/{TARGET_V11}', CHANNEL, '--yes'))
            out = self.run_('update')
            self.assertIn('main: ', out)
            self.assertIn('Updated the package catalogue: ', out)
            self.assertIn('1 update available for installed packages', out)
            listed = self.run_('list')
            self.assertEqual([x.split()[0] for x in listed.splitlines()], ['local', 'newer', 'same'])
            self.assertEqual(len(json.loads(self.run_('list', '--json'))['rows']), 3)
            out = self.run_('outdated')
            self.assertIn('newer', out)
            self.assertNotIn('same ', out)
            answer = json.loads(self.run_('outdated', '--json'))
            self.assertEqual([(x['id'], x['state']) for x in answer['packages'] if x['newer']], [('newer', 'available')])
            self.assertEqual((answer['installed'], answer['newer'], answer['ready']), (3, 1, 1))
            # One the sources do not offer is a row of --all, with the reason.
            self.assertRegex(self.run_('outdated', '--all'), r'local +02-2024\S* +- +not in the catalogue')
            found = json.loads(self.run_('search', 'newer', '--json'))['rows']
            self.assertEqual([(x['id'], x['version'], x['installed']) for x in found], [('newer', '2.0', True)])
            self.assertRegex(self.run_('show', 'newer'), r'installed: +1\.0')
            self.assertRegex(self.run_('show', 'newer'), r'upgrade: +available, 1\.0\S* -> 2\.0')
            # A plan is shown and nothing changes.
            self.run_('upgrade', 'newer', '--dry-run')
            self.assertEqual((self.root / 'newer/program').read_bytes(), b'newer 1.0')
            out = self.run_('upgrade', '--all')
            self.assertIn('Upgraded newer 2.0', out)
            self.assertIn('Upgraded 1 of 1.', out)
            self.assertEqual((self.root / 'newer/program').read_bytes(), b'newer 2.0')
            self.assertEqual((self.root / 'newer/scores').read_bytes(), b'100')
            self.assertIn('everything installed is current', self.run_('upgrade', '--all'))
            self.assertIn('Rolled back newer 1.0', self.run_('rollback', 'newer'))
            self.assertIn('Upgraded newer 2.0', self.run_('upgrade', 'newer'))
            self.assertIn('nothing to upgrade to', self.run_('upgrade', 'newer', code=10))
            self.assertIn('already installed', self.run_('install', 'newer', code=10))
            self.assertRegex(self.run_('verify', 'newer'), r'newer: 2 as installed, 1 changed locally, 0 missing, 1 not')
            self.assertEqual(json.loads(self.run_('info', 'newer'))['version'], '2.0')
            # One name that fails does not keep the next from being done.
            self.s.offer(self.s.main, 'fresh', '1.0', b'fresh')
            self.run_('update')
            self.run_('install', 'nosuch', 'fresh', code=10)
            self.assertIn('fresh', self.run_('list'))
            news = json.loads(self.run_('recent', '--since-last-update', '--json'))
            self.assertEqual([(x['id'], x['kind']) for x in news['items']], [('fresh', 'new-application')])
            self.assertIn('Removed fresh', self.run_('remove', 'fresh'))
            self.assertIn('local', self.run_('remove', 'newer', code=10))
            self.run_('remove', 'local', 'newer')
            self.assertEqual((self.root / 'newer/scores').read_bytes(), b'100')
        self.assertIn('no unresolved transactions', self.run_('doctor'))
        self.assertIn('not installed', self.run_('remove', 'newer', code=10))
        self.run_('install', code=5)
        self.run_('list', '--nonsense', code=5)
        self.assertEqual(sorted(x.split()[0] for x in self.run_('list').splitlines()), ['same'])

    def test_all_with_a_name_is_refused_and_changes_nothing(self):
        # "remove same --all" once removed every package that had an update.
        self.ok(cli('source-add', self.root, 'main', self.s.main, CHANNEL, '--yes'))
        self.run_('remove', 'local')
        self.assertIn('newer', self.run_('outdated'))
        before = everything(self.root)
        for command in ('remove', 'install', 'rollback', 'upgrade'):
            for extra in ([], ['--dry-run'], ['--yes']):
                for args in ([command, 'same', '--all'], [command, '--all', 'same'], ['--all', command, 'same']):
                    with self.subTest(args=args + extra):
                        said = self.run_(*args, *extra, code=5)
                        self.assertIn('--all', said)
                        self.assertEqual(everything(self.root), before)
        for command in ('remove', 'install', 'rollback', 'list', 'search', 'recent', 'verify', 'doctor', 'update'):
            with self.subTest(command=command):
                self.run_(command, '--all', code=5)
                self.assertEqual(everything(self.root), before)
        # The two forms that mean something.
        self.assertIn('same', self.run_('outdated', '--all'))
        self.run_('upgrade', '--all', '--dry-run')
        self.assertEqual((self.root / 'newer/program').read_bytes(), b'newer 1.0')
        self.assertIn('Upgraded newer 2.0', self.run_('upgrade', '--all'))
        self.assertEqual((self.root / 'same/program').read_bytes(), b'same 1.0')

    def test_help_needs_no_drawer(self):
        import subprocess, os
        for words in (['--help'], ['install', '--help'], ['import', '--help'], ['place', '--help'],
                      ['--root', self.d / 'none', 'list', '--help'], ['verify', '--help'], ['run', '--help']):
            with self.subTest(words=words):
                r = subprocess.run([str(test_takeover.clients.CLI), *map(str, words)], capture_output=True, text=True,
                                   env=dict(os.environ, APKG_TEST_ROOT=str(self.d / 'none')))
                self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
                self.assertIn('  apkg place ' if words[0] == 'place' else 'Usage: apkg', r.stdout)
        self.assertFalse((self.d / 'none').exists())
        self.assertIn('migrate move', cli('migrate', '--help').stdout)

    def test_history_and_archives_do_not_grow_with_each_release(self):
        self.ok(cli('source-add', self.root, 'main', self.s.main, CHANNEL, '--yes'))
        counts = []
        for v in range(1, 8):
            self.s.offer(self.s.main, 'fresh', f'{v}.0', b'release %d' % v)
            self.run_('update')
            self.run_('install' if v == 1 else 'upgrade', 'fresh')
            store = [p for p in self.d.rglob('*') if self.s.main not in p.parents]
            counts.append((len([p for p in store if p.parent.name == 'archives']),
                           len([p for p in store if p.parent.name == 'objects'])))
        self.assertLessEqual(counts[-1][0], len(self.run_('list').split()))
        self.assertEqual(counts[-1], counts[-3])
        self.run_('rollback', 'fresh')
        self.assertEqual((self.root / 'fresh/Drawer/program').read_bytes(), b'release 6')

    def test_a_download_that_is_not_what_was_signed(self):
        self.ok(cli('source-add', self.root, 'main', self.s.main, CHANNEL, '--yes'))
        self.s.offer(self.s.main, 'fresh', '1.0', b'fresh')
        self.run_('update')
        good = {p: p.read_bytes() for p in (self.s.main / 'archives').iterdir()}
        for p, data in good.items():
            p.write_bytes(data[:-1] + bytes([data[-1] ^ 1]))
        def kept():
            return [p for p in self.d.rglob('*.rejected')]
        self.assertNotIn('Kept the rejected', self.run_('install', 'fresh', code=10))
        self.assertEqual(kept(), [])
        self.assertFalse((self.root / 'fresh').exists())
        said = self.run_('--keep-rejected', 'install', 'fresh', code=10)
        self.assertIn('It was NOT installed', said)
        [file] = kept()
        self.assertIn(hashlib.sha256(file.read_bytes()).hexdigest(), said)
        self.assertIn(file.name.split('.')[0], said)
        # It is taken for no archive, and a whole download installs.
        for p, data in good.items():
            p.write_bytes(data)
        self.run_('install', 'fresh')
        self.run_('remove', 'fresh')
        # An archive kept here that went bad is fetched again, as in 0.8.
        store = file.parent / (file.name.split('.')[0] + '.pkg')
        store.write_bytes(b'x' * len(store.read_bytes()))
        self.run_('install', 'fresh')
        self.assertIn('0 changed', self.run_('verify', 'fresh'))

    def test_the_form_with_the_drawer_named_is_unchanged(self):
        self.assertIn('Confirmation required', cli('remove', self.root, 'local').stderr)
        self.assertTrue((self.root / 'local/tool').exists())
        # A package another one needs stays, and the reason is said.
        self.assertIn('local', self.run_('remove', 'same', code=10))


class BeforeImport(test_takeover.Takeover):
    """A root arospkg 0.8 still manages: read as it is, imported only with
    the user's agreement."""

    def run_(self, *args, code=0):
        r = cli('--root', self.root, *args)
        self.assertEqual(r.returncode, code, r.stdout + r.stderr)
        return r.stdout + r.stderr

    READING = (['list'], ['list', '--json'], ['info', 'same'], ['show', 'same'], ['verify', 'newer'], ['doctor'],
               ['open', 'same'], ['--help'], ['--help-all'], ['--version'], ['--about'],
               ['remove', 'same', '--dry-run'], ['rollback', 'newer', '--dry-run'])

    def test_reading_imports_nothing(self):
        before = everything(self.root)
        for args in self.READING:
            with self.subTest(args=args):
                self.run_(*args)
                self.assertEqual(everything(self.root), before)
        # Neither does the question whether something can be started.
        self.assertIn('no-description', self.run_('run', '--check', 'same', code=5))
        # Without a catalogue these say so, and still change nothing.
        for args in (['search'], ['outdated'], ['recent'], ['upgrade', '--all', '--dry-run']):
            with self.subTest(args=args):
                r = cli('--root', self.root, *args)
                self.assertIn(r.returncode, (0, 10), r.stdout + r.stderr)
                self.assertEqual(everything(self.root), before)
        self.assertEqual(sorted(self.run_('list').split()), ['arospkg', 'local', 'newer', 'same'])

    def test_not_now_is_kept_and_can_be_taken_back(self):
        self.assertIn('apkg', self.run_('import', '--later'))
        before = everything(self.root)
        for args in (['remove', 'local'], ['remove', 'same'], ['remove', 'same', '--yes']):
            with self.subTest(args=args):
                self.assertIn('import', self.run_(*args, code=5))
                self.assertEqual(everything(self.root), before)
        for args in self.READING:
            self.run_(*args)
        self.assertEqual(everything(self.root), before)
        # 0.8 itself reads only its registry, which is as it was.
        self.assertTrue((self.root / 'db/installed/same.json').exists())
        self.run_('import', '--target', TARGET_V11)
        self.assertFalse((self.root / '.apkg-import-later').exists())
        self.assertEqual(sorted(self.run_('list').split()), ['local', 'newer', 'same'])
        self.assertIn('nothing to import', self.run_('import'))
        self.assertIn('Removed local', self.run_('remove', 'local'))

    def test_nothing_to_change_imports_nothing(self):
        before = everything(self.root)
        for args, said in ((['remove', 'nosuch'], 'not installed'), (['rollback', 'same'], 'nothing to roll back to'),
                           (['upgrade', 'nosuch'], 'not installed'), (['frobnicate'], 'unknown command')):
            with self.subTest(args=args):
                self.assertIn(said, self.run_(*args, code=5 if args[0] == 'frobnicate' else 10))
                self.assertEqual(everything(self.root), before)

    def test_wrong_options_do_not_import(self):
        before = everything(self.root)
        for args in (['remove', 'same', '--all'], ['install', 'same', '--all'], ['rollback', 'arospkg', '--all'],
                     ['upgrade', 'same', '--all', '--dry-run'], ['list', '--all']):
            with self.subTest(args=args):
                r = cli('--root', self.root, *args)
                self.assertEqual(r.returncode, 5, r.stdout + r.stderr)
                self.assertEqual(everything(self.root), before)


# Only this class's own tests; the takeover's run in test_takeover.
for case in (Classic, BeforeImport):
    for name in dir(test_takeover.Takeover):
        if name.startswith('test_') and name not in case.__dict__:
            setattr(case, name, None)


if __name__ == '__main__':
    unittest.main()
