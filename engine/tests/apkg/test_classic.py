# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Tomasz Staniak
"""The commands people type, on a root taken over from arospkg 0.8: the
drawer is not named, a plain change needs no digest, and exit codes are
0.8's (0 done, 5 usage or unanswered, 10 failed)."""
import hashlib
import json
import os
import re
import subprocess
import tempfile
import unittest
from unittest.mock import patch
import test_client as clients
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
            info = json.loads(self.run_('info', 'newer'))
            self.assertEqual(info['version'], '2.0')
            # Two fields of 0.8's record, kept for scripts that read them.
            self.assertIn(info['icon']['state'], ('installed', 'kept-existing', 'none'))
            # One name that fails does not keep the next from being done.
            self.s.offer(self.s.main, 'fresh', '1.0', b'fresh')
            self.run_('update')
            self.run_('install', 'nosuch', 'fresh', code=10)
            self.assertIn('fresh', self.run_('list'))
            news = json.loads(self.run_('recent', '--since-last-update', '--json'))
            self.assertEqual([(x['id'], x['kind']) for x in news['items']], [('fresh', 'new-application')])
            removed = self.run_('remove', 'fresh')
            self.assertIn('Removed fresh', removed)
            self.assertNotIn('Installing files', removed)
            self.assertIn('local', self.run_('remove', 'newer', code=10))
            self.run_('remove', 'local', 'newer')
            self.assertEqual((self.root / 'newer/scores').read_bytes(), b'100')
        self.assertIn('no unresolved transactions', self.run_('doctor'))
        self.assertIn('not installed', self.run_('remove', 'newer', code=10))
        self.run_('install', code=5)
        self.run_('list', '--nonsense', code=5)
        self.assertEqual(sorted(x.split()[0] for x in self.run_('list').splitlines()), ['same'])

    def test_what_0_8_accepted(self):
        self.ok(cli('source-add', self.root, 'main', self.s.main, CHANNEL, '--yes'))
        self.run_('update')
        # A name in another case is the installed one.
        self.assertIn('upgraded newer 2.0', self.run_('upgrade', 'Newer').lower())
        self.assertIn('rolled back newer 1.0', self.run_('rollback', 'NEWER').lower())
        self.assertIn('removed local', self.run_('remove', 'Local').lower())
        self.assertNotIn('local', self.run_('list'))
        # Any text may be looked for.
        for text in ('a/b', 'a:b'):
            r = cli('--root', self.root, 'search', text)
            self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
        r = cli('--maturity', 'stable', '--root', self.root, 'search', 'newer')
        self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
        self.assertIn('newer', r.stdout)

    def test_a_long_list_of_kept_files_ends_with_a_number(self):
        for i in range(13):
            (self.root / f'newer/mine{i}').write_text('x')
        said = self.run_('remove', 'local', 'newer')
        self.assertNotIn('listed in', said)
        self.assertIn('more', said)

    def test_remove_does_not_read_the_catalogue(self):
        # A removal needs the installed records only. Reading and checking the
        # whole catalogue took longer than the removal itself on AROS.
        with test_takeover.serve(self.repo) as (url, _):
            self.ok(cli('source-add', self.root, 'main', f'{url}/{TARGET_V11}', CHANNEL, '--yes'))
            self.run_('update')
        kept = list(self.root.parent.rglob('.apkg/**/sources/*.idx'))
        self.assertTrue(kept)
        def read():
            """Whether the commands since mark() read the catalogue: a file
            read after its time of access was set back has a new one."""
            return any(p.stat().st_atime > 1 for p in kept)

        def mark():
            for p in kept:
                os.utime(p, (1, p.stat().st_mtime))
        mark()
        self.run_('search', 'newer')
        if not read():
            self.skipTest('this volume keeps no times of access')
        mark()
        out = self.run_('remove', 'local')
        self.assertIn('Removing local 02-2024', out)
        self.assertIn('Removed local 02-2024', out)
        self.assertFalse(read())
        self.assertEqual(sorted(x.split()[0] for x in self.run_('list').splitlines()), ['newer', 'same'])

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

    def test_an_update_without_changes_says_so_and_forgets_the_last_news(self):
        self.ok(cli('source-add', self.root, 'main', self.s.main, CHANNEL, '--yes'))
        self.run_('update')
        self.s.offer(self.s.main, 'fresh', '1.0', b'fresh')
        first = self.run_('update')
        self.assertIn('main: updated', first)
        news = lambda: json.loads(self.run_('recent', '--since-last-update', '--json'))['items']
        self.assertEqual([x['id'] for x in news()], ['fresh'])
        def tail(said):
            return said[said.index('Updated the package catalogue'):].splitlines()[0]
        again = self.run_('update')
        self.assertIn('main: nothing new', again)
        self.assertEqual(tail(again), tail(first))
        self.assertEqual(news(), [])
        self.assertIn('fresh', self.run_('search', 'fresh'))

    def test_an_unchanged_catalogue_is_checked_but_not_written_again(self):
        with test_takeover.serve(self.repo) as (url, _):
            self.ok(cli('source-add', self.root, 'main', f'{url}/{TARGET_V11}', CHANNEL, '--yes'))
            self.run_('update')
            index, = [p for p in self.d.rglob('*.idx') if p.parent.name == 'sources']
            facts = index.with_suffix('.at')
            os.utime(index, (1000, 1000))
            facts.write_text(re.sub(r'fetched=\d+', 'fetched=1', facts.read_text()))
            self.assertIn('main: nothing new', self.run_('update'))
            self.assertEqual(index.stat().st_mtime, 1000)
            self.assertGreater(int(facts.read_text().split('\n')[0].split('=')[1]), 1000)
            # The kept file is trusted only after it was read and verified.
            whole = index.read_bytes()
            index.write_bytes(whole[:-200] + b'X' + whole[-199:])
            self.assertIn('main: updated', self.run_('update'))
            self.assertEqual(index.read_bytes(), whole)
            # Something new is fetched as before.
            self.s.offer(self.s.main, 'fresh', '1.0', b'fresh')
            self.assertIn('main: updated', self.run_('update'))
            self.assertIn('fresh', self.run_('search', 'fresh'))
        # No server: the kept catalogue stays in use and says why.
        said = self.run_('update', code=10)
        self.assertIn('no software source could be reached', said)
        self.assertNotIn('Updated the package catalogue', said)
        self.assertIn('fresh', self.run_('search', 'fresh'))
        # As JSON: one object, the error.
        r = cli('--root', self.root, 'update', '--json')
        self.assertEqual(r.returncode, 10)
        self.assertIn('no software source could be reached', json.dumps(json.loads(r.stdout)), r.stderr)

    def kept(self, kind):
        return [p for p in self.d.rglob('*') if self.s.main not in p.parents and p.parent.name == kind]

    def test_history_does_not_grow_with_each_release(self):
        self.ok(cli('source-add', self.root, 'main', self.s.main, CHANNEL, '--yes'))
        counts = []
        for v in range(1, 8):
            self.s.offer(self.s.main, 'fresh', f'{v}.0', b'release %d' % v)
            self.run_('update')
            self.run_('install' if v == 1 else 'upgrade', 'fresh')
            counts.append(len(self.kept('objects')))
        self.assertEqual(counts[-1], counts[-3])
        self.run_('rollback', 'fresh')
        self.assertEqual((self.root / 'fresh/program').read_bytes(), b'release 6')

    def test_downloads_are_kept_up_to_the_limit_of_the_user(self):
        setting = self.d / 'downloads'
        with patch.dict(os.environ, APKG_TEST_DOWNLOADS=str(setting)):
            self.ok(cli('source-add', self.root, 'main', self.s.main, CHANNEL, '--yes'))
            for n in ('one', 'two', 'six'):
                self.s.offer(self.s.main, n, '1.0', os.urandom(600_000))
            self.run_('update')
            self.assertIn('Downloaded archives: 0, 0 bytes of at most 128.0 MiB', self.run_('cache'))
            said = self.run_('install', 'one')
            self.assertIn('Downloading ', said)
            self.assertNotIn('cached', said)
            self.run_('install', 'two')
            self.assertRegex(self.run_('cache'), r'Downloaded archives: 2, 1\.1 MiB of')
            # Installed again: the same archive, with a word that says so.
            self.run_('remove', 'one')
            said = self.run_('install', 'one')
            self.assertIn('Using cached archive', said)
            self.assertNotIn('Downloading', said)
            # Used last is kept longest, whichever was downloaded first.
            def archive(name):
                return next(p for p in self.kept('archives')
                            if p.read_bytes().find(b'"name":"%s"' % name.encode()) > 0)
            one, two = archive('one'), archive('two')
            os.utime(two, (1_000_000_000, 1_000_000_000))
            os.utime(one, (900_000_000, 900_000_000))
            self.run_('remove', 'one')
            self.run_('install', 'one')
            self.assertGreater(one.stat().st_mtime, 1_600_000_000)
            self.assertIn('Removed 1 downloaded archive, ', self.run_('cache', '--limit', '1'))
            self.assertEqual(self.kept('archives'), [one])
            self.assertEqual(setting.read_text(), '1\n')
            # The next change keeps to it by itself. Files are dated in whole
            # seconds, and both installations may fall into one.
            os.utime(one, (1_600_000_000, 1_600_000_000))
            self.run_('install', 'six')
            self.assertEqual(len(self.kept('archives')), 1)
            self.assertFalse(one.exists())
            # Rollback and repair do not need the downloads.
            self.s.offer(self.s.main, 'one', '2.0', b'new')
            self.run_('update')
            old = (self.root / 'one/program').read_bytes()
            self.run_('upgrade', 'one')
            self.assertIn('Removed ', self.run_('cache', '--clear'))
            self.assertEqual(self.kept('archives'), [])
            self.assertIn('There were no downloaded archives.', self.run_('cache', '--clear'))
            self.run_('rollback', 'one')
            self.assertEqual((self.root / 'one/program').read_bytes(), old)
            answer = json.loads(self.run_('cache', '--limit', '0', '--json'))
            self.assertEqual((answer['files'], answer['limit']), (0, 0))
            self.run_('upgrade', 'one')
            self.assertEqual(self.kept('archives'), [])
            for bad in ('-1', 'x', '1M', '70000'):
                self.assertIn('takes a number of MiB', self.run_('cache', '--limit', bad, code=5))
            self.run_('cache', '--clear', '--limit', '1', code=5)
            self.run_('list', '--clear', code=5)
            self.assertEqual(setting.read_text(), '0\n')
            # A setting that cannot be read as a number is the usual limit.
            setting.write_text('lots\n')
            self.assertEqual(json.loads(self.run_('cache', '--json'))['limit'], 128 << 20)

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

    def test_what_only_apkg_1_has_says_who_manages_the_drawer(self):
        before = everything(self.root)
        for args in (['sources'], ['sources', '--json'], ['sources', 'disable', 'AROS Archives'], ['cache'], ['cache', '--clear']):
            with self.subTest(args=args):
                said = self.run_(*args, code=10)
                self.assertIn('managed by arospkg 0.8', said)
                self.assertIn('import', said)
                self.assertEqual(everything(self.root), before)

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
        self.assertIn('Nothing to import', self.run_('import'))
        self.assertIn('Removed local', self.run_('remove', 'local'))

    CHANGES = (['remove', 'local'], ['remove', 'local', '--yes'], ['rollback', 'newer'], ['rollback', 'newer', '--yes'],
               ['install', 'local'], ['upgrade', 'newer', '--yes'], ['sources', 'enable', 'AROS Archives'],
               ['sources', 'enable', 'AROS Archives', '--yes'])

    def test_a_script_does_not_import_by_changing_something(self):
        """Input or output that is no terminal is no consent, and neither is
        --yes: in 0.8 it agreed to a plan that changes other packages."""
        before = everything(self.root)
        for args in self.CHANGES:
            with self.subTest(args=args):
                r = cli('--root', self.root, *args)
                self.assertIn(r.returncode, (5, 10), r.stdout + r.stderr)
                self.assertEqual(everything(self.root), before)
        r = cli('--root', self.root, 'remove', 'local', '--yes')
        self.assertEqual((r.returncode, r.stdout), (5, ''))
        self.assertRegex(r.stderr, r'apkg.* import')
        r = cli('--root', self.root, 'remove', 'local', '--json')
        self.assertEqual(r.returncode, 5, r.stdout + r.stderr)
        self.assertIn('import', json.loads(r.stdout)['error'])
        for args in (['import', '--dry-run'], ['sources', 'enable', 'AROS Archives', '--dry-run']):
            self.assertIn('--dry-run', self.run_(*args, code=5))
            self.assertEqual(everything(self.root), before)
        # What a script says once, and may say on every run.
        self.run_('import', '--target', TARGET_V11)
        self.assertIn('Nothing to import', self.run_('import'))
        self.assertIn('Removed local', self.run_('remove', 'local'))

    def asked(self, answer, *args, out=None):
        """The command in a terminal; its output may go elsewhere."""
        import pty
        ours, theirs = pty.openpty()
        p = subprocess.Popen([str(clients.CLI), '--root', str(self.root), *args], stdin=theirs,
                             stdout=out or theirs, stderr=out or theirs)
        os.close(theirs)
        os.write(ours, answer)
        said = b''
        while True:
            try: part = os.read(ours, 4096)
            except OSError: break
            if not part: break
            said += part
        os.close(ours)
        return p.wait(), said.decode()

    def test_a_terminal_is_asked_also_with_yes_and_no_is_kept(self):
        before = everything(self.root)
        with tempfile.TemporaryFile() as out:       # apkg remove local >file
            code, said = self.asked(b'y\n', 'remove', 'local', out=out)
            self.assertEqual(code, 5, said)
            self.assertNotIn('[y/N]', said)
            self.assertEqual(everything(self.root), before)
        code, said = self.asked(b'n\n', 'remove', 'local', '--yes')
        self.assertEqual(code, 5, said)
        self.assertIn('Import now? [y/N]', said)
        self.assertIn('Not imported.', said)
        code, said = self.asked(b'y\n', 'remove', 'local')
        self.assertEqual(code, 5, said)
        self.assertNotIn('[y/N]', said)
        self.assertTrue((self.root / 'db/installed/local.json').exists())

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
