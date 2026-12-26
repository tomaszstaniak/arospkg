# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Tomasz Staniak
"""AROS Archives as a source: the index, search, download and unpacking."""
import hashlib
import io
import json
import os
import subprocess
import tempfile
import unittest
import zipfile
from pathlib import Path
from unittest.mock import patch
from support import *
from test_software_sources import as_json, by_name, listing
from test_sources import Sources, cli
from test_takeover import serve

NAME = 'AROS Archives'


def packed(files):
    out = io.BytesIO()
    with zipfile.ZipFile(out, 'w', zipfile.ZIP_DEFLATED) as z:
        for name, data in files.items():
            z.writestr(name, data)
    return out.getvalue()


class Share:
    """A copy of archives.arosworld.org/share with a few archives."""

    def __init__(self, root):
        self.root, self.lines = root, []
        root.mkdir()

    def add(self, category, name, version='', data=None, summary='A program', date='20260102-03.04', size=None):
        data = packed({'Tool/Tool': b'x'}) if data is None else data
        folder = self.root / category
        folder.mkdir(parents=True, exist_ok=True)
        (folder / name).write_bytes(data)
        self.lines.append('%-20s %-40s %8d %s %-10s :%s' % (category, name, size if size is not None else len(data), date, version, summary))
        return self.write()

    def write(self, text=None):
        body = text if text is not None else '; AROS Archives\n' + '\n'.join(self.lines) + '\n'
        (self.root / 'FULLINDEX.readme').write_bytes(body.encode('latin-1'))
        return self


class Archives(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.addCleanup(self.tmp.cleanup)
        self.d = Path(self.tmp.name)
        self.s = Sources(self.d)
        self.root = self.s.root
        self.s.offer(self.s.main, 'client', '1.0', b'one')
        self.s.offer(self.s.extra, 'tool', '1.0', b't')
        self.s.add_both(self)
        self.share = Share(self.d / 'share')
        self.share.add('game/misc', 'example-1.3.x86_64-aros-v11.zip', '1.3')
        served = serve(self.share.root)
        self.url, self.server = served.__enter__()
        self.addCleanup(served.__exit__, None, None, None)
        env = patch.dict(os.environ, APKG_TEST_ARCHIVES=self.url)
        env.start()
        self.addCleanup(env.stop)

    def run_(self, *args, code=0):
        r = cli('--root', self.root, *args)
        self.assertEqual(r.returncode, code, r.stdout + r.stderr)
        return r.stdout + r.stderr

    def on(self):
        self.run_('sources', 'enable', NAME)
        self.run_('update')

    def rows(self, text='', *more):
        r = cli('archives-search', self.root, text, *more)
        self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
        return json.loads(r.stdout.splitlines()[0])

    def test_the_month_of_a_system_is_not_part_of_the_name(self):
        def add(name, date='20261222-14.20'):
            self.share.add('network/chat', name, '1.0', date=date)
        add('chat.x86_64-aros-v11-202608.zip', '20261223-14.20')
        add('chat.x86_64-aros-v11-202612.zip')
        add('chat.aarch64-aros-202612.zip')
        add('disk-202613.x86_64-aros-v11.zip')
        self.on()
        out = self.run_('show', 'chat')
        self.assertIn('built for:    x86_64/v11, the system of 2026-12', out)
        self.assertIn('chat.x86_64-aros-v11-202612.zip', out)
        self.assertIn('disk-202613', self.run_('search', 'disk'))

    def test_a_drawer_without_sources_says_how_to_get_them(self):
        new = self.d / 'New'
        r = cli('--root', new, 'sources')
        self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
        self.assertIn('has no software sources yet', r.stdout)
        self.assertFalse(new.exists())

    def test_it_is_off_until_it_is_turned_on_and_the_signed_state_never_changes(self):
        before = (self.root / '.apkg/state').read_bytes()
        self.run_('update')
        self.assertFalse(any('FULLINDEX' in p for p in self.server.requests))
        self.assertRegex(self.run_('sources'), r'AROS Archives +off +unsigned')
        self.assertEqual(listing(self.root)['archives']['enabled'], False)
        self.assertNotIn('example', self.run_('search', 'example', '--plain'))
        self.assertIn('not enabled', self.run_('download', 'example', code=10))
        self.on()
        self.assertRegex(self.run_('sources'), r'AROS Archives +on +unsigned')
        self.assertEqual(listing(self.root)['archives']['index'], 'kept')
        self.assertIn('example', self.run_('search', 'example', '--plain'))
        # The list of the signed sources is as it was, for scripts too.
        self.assertEqual([x['name'] for x in listing(self.root)['sources']], ['main', 'extra'])
        self.run_('sources', 'disable', NAME)
        self.assertNotIn('example', self.run_('search', 'example', '--plain'))
        self.assertEqual((self.root / '.apkg/state').read_bytes(), before)

    def test_a_refresh_reads_the_index_only_and_keeps_the_last_good_one(self):
        self.on()
        self.assertEqual([p for p in self.server.requests if 'x86_64' in p], [])
        self.assertEqual(by_name(cli('source-refresh', self.root))[NAME][1], 'unchanged')
        self.share.add('game/misc', 'second.x86_64-aros-v11.zip', '2')
        self.assertEqual(by_name(cli('source-refresh', self.root, NAME))[NAME][1], 'updated')
        self.assertEqual(len(self.rows()['archives']), 2)
        self.share.write('<html><body>Maintenance</body></html>\n')
        report = {x['name']: x for x in as_json(cli('source-refresh', self.root, '--json'))['sources']}
        self.assertEqual((report[NAME]['result'], report[NAME]['sequence']), ('refused', None))
        (self.share.root / 'FULLINDEX.readme').unlink()
        self.assertEqual(by_name(cli('source-refresh', self.root))[NAME][1], 'offline')
        self.assertEqual(len(self.rows()['archives']), 2)

    def test_what_an_index_line_says(self):
        add = self.share.add
        add('utility', 'folio-v0.7.x86_64-aros-v11.lha', 'v0.7', summary='Zeigt B\xfccher')
        add('audio/edit', 'tracker.x86_64-aros-v11.zip', '2.8.2', date='20250213-15.55')
        add('audio/edit', 'tracker.x86_64-aros-v11.tar', '2.8.1', date='20250601-15.55')
        add('emulation', 'vm-1.9.0-1.x86_64-aros-v11.zip', '1.9.0-1')
        # 1.9.0-1 and 2026.3.0 have no order of their own: the later upload is newer.
        add('emulation', 'vm-2026.3.0.x86_64-aros-v11.zip', '2026.3.0', date='20260813-06.01')
        add('utility', 'mainline.x86_64-aros.zip', '1')
        add('utility', 'old.i386-aros.zip', '1')
        add('utility', 'untagged.zip', '0')
        add('utility', 'lib2.x86_64-aros-v11.zip', '2')
        add('utility', 'cab1.11.x86_64-aros-v11.zip', '1.11')
        self.on()
        rows = {(x['name'], x['abi']): x for x in self.rows('', '--all')['archives']}
        own = {x['name']: x for x in self.rows()['archives']}
        self.assertEqual(sorted(own), ['cab', 'example', 'folio', 'lib2', 'tracker', 'vm'])
        self.assertEqual(self.rows()['hidden'], '3')
        self.assertEqual((own['folio']['format'], own['folio']['summary']), ('lha', 'Zeigt B\xfccher'))
        self.assertEqual((own['tracker']['version'], own['vm']['version']), ('2.8.2', '2026.3.0'))
        self.assertEqual(own['example']['uploaded'], '2026-01-02')
        for x in own.values():
            self.assertEqual((x['signature'], x['maturity'], x['source'], x['compatible']), ('none', None, NAME, 'yes'))
        self.assertEqual(rows['mainline', 'v1']['compatible'], 'no')
        self.assertEqual(rows['old', 'v0']['compatible'], 'no')
        self.assertEqual((rows['untagged', None]['compatible'], rows['untagged', None]['version']), ('unknown', None))

    def test_whose_programs_an_archive_has(self):
        """The marks in use beside the plain ones, and what is no program."""
        cases = {
            ('utility', 'pen.x86-64-aros-v11.zip'): ('pen', 'x86_64', 'v11', 'yes'),
            ('utility', 'digi.x86-64_aros-v11.zip'): ('digi', 'x86_64', 'v11', 'yes'),
            ('utility', 'clone.x86-64-v11-aros.zip'): ('clone', 'x86_64', 'v11', 'yes'),
            ('development/cross', 'x86_64-aros-gcc-4.5.2-mingw64-bin.zip'): ('x86_64-aros-gcc-4.5.2-mingw64-bin', 'host', None, 'no'),
            ('development/cross', 'arm-aros-gcc-4.5.2-macosx-x86_64-bin.tar.bz2'): (None, 'host', None, 'no'),
            ('development/cross', 'gcc.x86_64-aros-v11.lha'): ('gcc', 'x86_64', 'v11', 'yes'),
            ('game/fps', 'quake.src-aros.tgz'): ('quake', 'source', None, 'no'),
            ('game/fps', 'duke.src.lha'): ('duke', 'source', None, 'no'),
            ('game', 'whack_arosx86.lha'): ('whack', 'i386', 'v0', 'no'),
            ('graphics', 'icon.m68k-aros.lha'): ('icon', 'm68k', None, 'no'),
            ('graphics/icon', 'blue.zip'): ('blue', None, None, 'data'),
            ('document/manual', 'guide.pdf'): ('guide.pdf', None, None, 'data'),
            ('graphics/icon', 'tool.i386-aros.zip'): ('tool', 'i386', 'v0', 'no'),
            ('graphics/misc', 'viewer.zip'): ('viewer', None, None, 'unknown'),
        }
        for category, name in cases:
            self.share.add(category, name, '0')
        # Before x86_64 had two ABIs the mark said nothing about them.
        self.share.add('library', 'early.x86_64-aros-lib.zip', '0', date='20100109-06.50')
        self.share.add('library', 'late.x86_64-aros.zip', '0', date='20260109-06.50')
        self.on()
        found = {x['file']: x for x in self.rows('', '--all')['archives']}
        for (category, name), (id, cpu, abi, fits) in cases.items():
            with self.subTest(name):
                x = found[name]
                self.assertEqual((x['cpu'], x['abi'], x['compatible']), (cpu, abi, fits))
                if id:
                    self.assertEqual(x['name'], id)
        self.assertEqual([(found[n]['abi'], found[n]['compatible']) for n in ('early.x86_64-aros-lib.zip', 'late.x86_64-aros.zip')],
                         [(None, 'unknown'), ('v1', 'no')])
        # Data is for every system, so it is listed; it is no application.
        self.assertIn('blue', {x['name'] for x in self.rows()['archives']})
        self.assertIn('icons, a theme or a document', self.run_('show', 'blue'))
        self.assertIn('no program to install', self.run_('install', 'blue', '--yes', code=10))
        self.assertIn('source code', self.run_('install', 'duke', '--yes', code=10))

    def test_lines_that_could_leave_the_address_or_the_drawer_are_not_taken(self):
        for category, name in (('../x', 'a.zip'), ('a//b', 'a.zip'), ('a', '..'), ('a', 'x:y.zip'), ('a', 'x/../../y.zip'),
                               ('a', 'x?y.zip'), ('a', '%2e.zip'), ('a', '"q".zip')):
            self.share.lines.append(f'{category} {name} 5 20260102-03.04 1 :bad')
        for n in range(40):
            self.share.lines.append(f'game good{n}.x86_64-aros-v11.zip 5 20260102-03.04 1 :fine')
        self.share.write()
        self.on()
        self.assertEqual(len(self.rows('', '--all')['archives']), 41)

    def test_one_search_for_all_sources_and_a_name_that_two_of_them_have(self):
        self.share.add('utility', 'client.x86_64-aros-v11.zip', '9.0')
        self.on()
        rows = {x['id']: x for x in json.loads(self.run_('search', '', '--json'))['rows']}
        self.assertEqual(sorted(rows), ['archives/client', 'client', 'example', 'tool'])
        self.assertEqual((rows['client']['source'], rows['client']['version']), ('main', '1.0'))
        self.assertEqual((rows['archives/client']['source'], rows['archives/client']['kind']), (NAME, 'archive'))
        self.assertIn('[AROS Archives]', self.run_('search', 'example', '--plain'))
        # The plain name stays the signed source's.
        shown = self.run_('show', 'client')
        self.assertIn('1.0', shown.splitlines()[0])
        self.assertIn('apkg show archives/client', shown)
        shown = self.run_('show', 'archives/client')
        self.assertIn('signature:    none', shown)
        self.assertIn('release:      not stated', shown)
        # As apkg prints it, without --root: a name, not a drawer.
        said = subprocess.run([str(ROOT / "build/apkg"), '--plain', 'show', 'archives/client'], capture_output=True, text=True,
                              env=dict(os.environ, APKG_TEST_ROOT=str(self.root)))
        self.assertIn('signature:    none', said.stdout, said.stderr)
        # Updates do not come from here.
        self.assertEqual(json.loads(self.run_('outdated', '--json'))['newer'], 0)

    def test_download_and_unpacking(self):
        data = packed({'Tool.info': b'i', 'Tool/Tool': b'program', 'Tool/Data/a': b'1'})
        self.share.add('utility', 'tool2.x86_64-aros-v11.zip', '1', data)
        self.on()
        to = self.d / 'to'; to.mkdir()
        out = self.run_('download', 'tool2', '--to', to)
        self.assertEqual((to / 'tool2.x86_64-aros-v11.zip').read_bytes(), data)
        self.assertIn(hashlib.sha256(data).hexdigest(), out)
        self.assertIn('its author cannot be verified', out)
        self.assertIn('already exists', self.run_('download', 'tool2', '--to', to, code=10))
        self.run_('extract', 'tool2', '--to', to)
        self.assertEqual((to / 'tool2/Tool/Data/a').read_bytes(), b'1')
        self.assertEqual(sorted(p.name for p in to.iterdir()), ['tool2', 'tool2.x86_64-aros-v11.zip'])
        self.assertIn('already exists', self.run_('extract', 'tool2', '--to', to, code=10))
        self.assertIn('no such drawer', self.run_('download', 'tool2', '--to', to / 'absent', code=10))
        self.assertIn('no archive of this name', self.run_('download', 'absent', code=10))

    def test_a_bad_archive_leaves_nothing_behind(self):
        self.share.add('a', 'escape.x86_64-aros-v11.zip', '1', packed({'ok': b'1', '../out': b'2'}))
        self.share.add('a', 'volume.x86_64-aros-v11.zip', '1', packed({'ram:x/y': b'2'}))
        self.share.add('a', 'longer.x86_64-aros-v11.zip', '1', size=20)
        self.share.add('a', 'shorter.x86_64-aros-v11.zip', '1', size=2000)
        self.share.add('a', 'noise.x86_64-aros-v11.zip', '1', b'no archive at all')
        self.share.add('a', 'other.x86_64-aros-v11.rar', '1', b'Rar!')
        self.on()
        to = self.d / 'to'; to.mkdir()
        for name, why in (('escape', 'unsafe member path'), ('volume', 'unsafe member path'), ('longer', "size does not match"),
                          ('shorter', "size does not match"), ('noise', 'not a ZIP or LHA'), ('other', 'download')):
            with self.subTest(name):
                said = self.run_('extract', name, '--to', to, code=10)
                self.assertIn(why, said)
                self.assertNotIn('doctor', said)
                self.assertEqual(list(to.iterdir()), [])
        self.assertFalse((self.d / 'out').exists())
        self.run_('download', 'other', '--to', to)


if __name__ == '__main__':
    unittest.main()
