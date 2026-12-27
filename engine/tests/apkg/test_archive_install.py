# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Tomasz Staniak
"""Installing an archive of AROS Archives: the whole life of the application."""
import json
import os
import subprocess
import time
import test_client as clients
import unittest
from pathlib import Path
from test_archives import Archives as Base, NAME, packed
from test_sources import cli


VIEW = Path(__file__).resolve().parents[2] / 'build/test_pm_view'


def program(cpu=62, body=b''):
    return b'\x7fELF\x02\x01\x01' + bytes(9) + b'\x01\x00' + bytes([cpu, 0]) + bytes(44) + body


ICON = b'\xe3\x10\x00\x01' + bytes(44) + b'\x03' + bytes(20)
DOCUMENT = b'\xe3\x10\x00\x01' + bytes(44) + b'\x04' + bytes(20)


def drawer(name='Viewer', body=b'1', **more):
    files = {f'{name}.info': b'drawer icon', f'{name}/{name}': program(body=body), f'{name}/{name}.info': ICON,
             f'{name}/Readme': b'about ' + body, f'{name}/Readme.info': DOCUMENT, f'{name}/Data/table': b'data'}
    files.update({f'{name}/{k}': v for k, v in more.items()})
    return packed(files)


class Install(Base):
    # The tests of the source itself are in the other file.
    pass


for _name in [n for n in dir(Base) if n.startswith('test')]:
    setattr(Install, _name, None)


class Life(Install):
    def offer(self, version='1.0', body=b'1', date='20260102-03.04', name='viewer', data=None):
        self.share.lines = [x for x in self.share.lines if f' {name}.' not in x]
        self.share.add('graphics/viewer', f'{name}.x86_64-aros-v11.zip', version, data or drawer(body=body), date=date)
        self.on()

    def install(self, name='viewer', code=0, yes=True):
        return self.run_(*(['--yes'] if yes else []), 'install', name, code=code)

    def there(self):
        return sorted(p.name for p in self.root.iterdir() if not p.name.startswith('.'))

    def state(self):
        return (self.root / '.apkg/state').read_bytes()

    def test_an_application_from_install_to_remove(self):
        self.offer()
        before = self.state()
        said = self.install(yes=False, code=5)
        self.assertIn('not signed', said)
        self.assertIn('--yes', said)
        self.assertEqual(self.state(), before)
        self.install()
        d = self.root / 'viewer'
        self.assertEqual(self.there(), ['viewer', 'viewer.info'])
        self.assertEqual((self.root / 'viewer.info').read_bytes(), b'drawer icon')
        self.assertEqual((d / 'Data/table').read_bytes(), b'data')
        start = json.loads((d / 'application.json').read_text())
        self.assertEqual(start['launch'], {'executable': 'Viewer', 'mode': 'workbench'})
        self.assertRegex(self.run_('verify', 'viewer'), '6 as installed, 0 changed locally, 0 missing')
        shown = self.run_('show', 'viewer')
        self.assertIn('none (viewer.x86_64-aros-v11.zip from AROS Archives, SHA-256', shown)
        self.assertIn('viewer', self.run_('list'))
        # Damaged files are found and brought back without the network.
        (d / 'Viewer').write_bytes(b'broken')
        self.assertRegex(self.run_('verify', 'viewer'), '1 changed locally')
        r = cli('repair', self.root, 'viewer', '--yes')
        self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
        self.assertEqual((d / 'Viewer').read_bytes(), program(body=b'1'))
        self.run_('remove', 'viewer')
        self.assertEqual(self.there(), [])
        self.install()
        self.assertTrue((d / 'Viewer').is_file())

    def test_a_dry_run_changes_nothing_and_an_old_leftover_goes(self):
        self.offer()
        before = self.state()
        r = cli('--root', self.root, '--plain', '--dry-run', 'install', 'viewer')
        self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
        self.assertIn('Would download', ' '.join(r.stdout.split()))
        self.assertEqual(self.state(), before)
        base = self.root.with_name('root.apkg-sources')
        for name, age in (('work-0011223344556677', 90000), ('work-8899aabbccddeeff', 60)):
            (base / name / 'files').mkdir(parents=True)
            (base / name / 'files/x').write_bytes(b'x')
            os.utime(base / name, (time.time() - age,) * 2)
        self.install()
        self.assertEqual([p.name for p in base.glob('work-*')], ['work-8899aabbccddeeff'])

    def test_the_users_files_stay_through_update_rollback_and_remove(self):
        self.offer()
        self.install()
        d = self.root / 'viewer'
        (d / 'mine').write_bytes(b'mine')
        (d / 'Data/table').write_bytes(b'edited')
        self.assertIn('nothing to upgrade', self.run_('upgrade', 'viewer', code=10))
        self.offer('1.1', b'2', '20260202-03.04')
        rows = {x['id']: x for x in json.loads(self.run_('outdated', '--json'))['packages']}
        self.assertIn('not signed', json.dumps(rows['viewer']))
        self.assertEqual((rows['viewer']['state'], rows['viewer']['newer'], rows['viewer']['available_version']), ('confirm', True, '1.1'))
        self.assertIn('viewer', self.run_('outdated'))
        # All at once tells of it and leaves it; --yes is no answer for it.
        for yes in ([], ['--yes'], ['--dry-run']):
            said = ' '.join(self.run_(*yes, 'upgrade', '--all').split())
            self.assertIn('viewer 1.0 -> 1.1', said)
            self.assertIn('not signed', said)
            if yes != ['--dry-run']:
                self.assertIn('apkg upgrade viewer', said)
            self.assertEqual((d / 'Readme').read_bytes(), b'about 1')
        self.run_('upgrade', 'viewer')
        self.assertEqual((d / 'Readme').read_bytes(), b'about 2')
        self.assertEqual((d / 'mine').read_bytes(), b'mine')
        self.assertEqual((d / 'Data/table').read_bytes(), b'edited')
        self.run_('rollback', 'viewer')
        self.assertEqual((d / 'Readme').read_bytes(), b'about 1')
        self.assertEqual((d / 'mine').read_bytes(), b'mine')
        self.run_('remove', 'viewer')
        self.assertEqual(sorted(p.name for p in d.rglob('*') if p.is_file()), ['mine', 'table'])

    def test_all_at_once_asks_about_each_unsigned_one(self):
        self.run_('install', 'tool')
        self.offer()
        self.install()
        self.offer(name='second')
        self.install('second')
        self.offer('1.1', b'2', '20260202-03.04')
        self.offer('1.1', b'2', '20260202-03.04', name='second')
        self.s.offer(self.s.extra, 'tool', '2.0', b'newer')
        self.on()
        counts = json.loads(self.run_('outdated', '--json'))
        self.assertEqual([counts[k] for k in ('newer', 'ready', 'blocked', 'confirm')], [3, 1, 0, 2])
        said, code = self.typed('n\ny\n', 'upgrade', '--all')
        self.assertEqual(code, 0, said)
        # The signed one without a question, then one question for each.
        self.assertLess(said.index('Upgraded tool'), said.index('Upgrade it? [y/N]'))
        self.assertEqual(said.count('Upgrade it? [y/N]'), 2)
        self.assertEqual((self.root / 'second/Readme').read_bytes(), b'about 1')
        self.assertEqual((self.root / 'viewer/Readme').read_bytes(), b'about 2')
        self.assertIn('What is left', said)
        self.assertEqual([x['id'] for x in json.loads(self.run_('outdated', '--json'))['packages'] if x['newer']], ['second'])

    def typed(self, answers, *args):
        """At a console, with what the user types."""
        import pty
        ours, theirs = pty.openpty()
        p = subprocess.Popen([str(clients.CLI), '--root', str(self.root), *args], stdin=theirs, stdout=theirs, stderr=theirs)
        os.close(theirs)
        os.write(ours, answers.encode())
        out = b''
        while True:
            try:
                part = os.read(ours, 4096)
            except OSError:
                break
            if not part:
                break
            out += part
        os.close(ours)
        return out.decode('utf-8', 'replace'), p.wait()

    def test_a_version_without_order_is_taken_by_name_only(self):
        self.offer('02/2026')
        self.install()
        self.offer('March', b'2', '20260302-03.04')
        rows = {x['id']: x for x in json.loads(self.run_('outdated', '--json'))['packages']}
        self.assertIn('cannot be compared', json.dumps(rows['viewer']))
        self.assertEqual((rows['viewer']['state'], rows['viewer']['newer']), ('confirm', True))
        self.run_('upgrade', 'viewer')
        self.assertEqual((self.root / 'viewer/Readme').read_bytes(), b'about 2')

    def test_no_source_takes_the_place_of_another(self):
        # tool is offered by a signed source and by AROS Archives.
        self.offer(name='tool', data=drawer('Tool'), version='9.0')
        self.run_('install', 'tool')
        self.assertIn('another source', self.install('archives/tool', code=10))
        self.assertEqual(self.there(), ['tool'])
        self.run_('remove', 'tool')
        self.install('archives/tool')
        self.assertTrue((self.root / 'tool/Tool').is_file())
        listed = {x['id']: x['source'] for x in json.loads(self.run_('list', '--json'))['rows']}
        self.assertEqual(listed['tool'], 'AROS Archives')
        state = self.state()
        self.s.offer(self.s.extra, 'tool', '99.0', b'newer')
        self.on()
        for args in (('install', 'tool'), ('upgrade', '--all'), ('upgrade', 'tool')):
            with self.subTest(args):
                cli('--root', self.root, *args)
                self.assertEqual(self.state().count(b'"source":"archive"'), state.count(b'"source":"archive"'))
                self.assertTrue((self.root / 'tool/Tool').is_file())
        # Under the plain engine command too.
        r = cli('source-install', self.root, 'tool', '--yes')
        self.assertNotEqual(r.returncode, 0)
        self.assertTrue((self.root / 'tool/Tool').is_file())
        self.run_('remove', 'tool')
        self.run_('install', 'tool')
        self.assertFalse((self.root / 'tool/Tool').exists())

    def test_what_apkg_does_not_install(self):
        x = program()
        cases = {
            'installer': ({'T/Install': b'; script', 'T/Install.info': DOCUMENT, 'T/T': x}, 'its own installer'),
            'named-installer': ({'T/Install-T': b'; script', 'T/T': x,
                                 'T/Install-T.info': DOCUMENT + b'\0\0\0\x18SYS:Utilities/Installer\0'}, 'its own installer'),
            'handler': ({'T/T': x, 'T/L/foo-handler': x}, "files for system drawers"),
            'library': ({'lib/foo.library': x, 'include/foo.h': b''}, 'no program'),
            'documents': ({'Readme': b'text'}, 'no program'),
            'foreign': ({'T/T': program(3)}, 'another processor'),
        }
        for name, (files, why) in cases.items():
            with self.subTest(name):
                self.offer(name=name, data=packed(files))
                before = self.state()
                said = ' '.join(self.install(name, code=10).split())
                self.assertIn(why, said)
                self.assertEqual((self.state(), self.there()), (before, []))
                self.assertEqual([p.name for p in self.root.rglob('work-*')], [])
        # They can still be taken as they are.
        to = self.d / 'to'; to.mkdir()
        self.run_('extract', 'installer', '--to', to)
        self.assertEqual((to / 'installer/T/Install').read_bytes(), b'; script')

    def test_which_program_is_started(self):
        x = program()
        cases = {
            # A document called INSTALL is no installer.
            'text': ({'INSTALL': b'how to', 'T/T': x, 'T/T.info': ICON}, 'T/T'),
            'console': ({'T/dump': x, 'T/Readme': b''}, 'dump'),
            'named': ({'N/Named': x, 'N/Named.info': ICON, 'N/Helper': x, 'N/Helper.info': ICON}, 'Named'),
            'other-cpu': ({'O/Other': x, 'O/Other.info': ICON, 'O/Other.68k': b'\0\0\x03\xf3' + bytes(60)}, 'Other'),
            'project': ({'P/P': x, 'P/P.info': ICON, 'P/Q': x, 'P/Q.info': DOCUMENT}, 'P'),
            'several': ({'S/One': x, 'S/One.info': ICON, 'S/Two': x, 'S/Two.info': ICON}, None),
            'described': ({'D/D': x, 'D/E': x, 'D/application.json': b'{"schema":1}'}, 'its own'),
        }
        for name, (files, starts) in cases.items():
            with self.subTest(name):
                self.offer(name=name, data=packed(files))
                said = self.install(name)
                found = list((self.root / name).rglob('application.json'))
                if starts == 'its own':
                    self.assertEqual(found[0].read_bytes(), b'{"schema":1}')
                elif starts:
                    self.assertEqual(json.loads(found[0].read_text())['launch']['executable'], starts)
                else:
                    self.assertEqual(found, [])
                    self.assertIn('does not say which program', said)
                self.run_('verify', name)

    def test_the_place_is_the_users_choice(self):
        self.offer()
        place = self.d / 'Programs'; place.mkdir()
        self.run_('--yes', 'install', 'viewer', '--to', place)
        self.assertTrue((place / 'viewer/Viewer').is_file())
        self.assertEqual(self.there(), [])
        self.offer('1.1', b'2', '20260202-03.04')
        self.run_('upgrade', 'viewer')
        self.assertEqual((place / 'viewer/Readme').read_bytes(), b'about 2')
        self.run_('remove', 'viewer')
        self.assertFalse((place / 'viewer').exists())

    def test_the_record_stays_when_the_source_is_turned_off(self):
        self.offer()
        self.install()
        self.assertIn('AROS Archives: 1.0, uploaded 2026-01-02', self.run_('--plain', 'show', 'viewer'))
        self.run_('sources', 'disable', NAME)
        self.assertIn('AROS Archives is disabled', self.run_('--plain', 'show', 'viewer'))
        self.assertIn('its requirements are not known', self.run_('requires', 'viewer', code=10))
        self.run_('verify', 'viewer')
        self.assertIn('not enabled', self.run_('upgrade', 'viewer', code=10))
        self.run_('remove', 'viewer')
        self.assertEqual(self.there(), [])

    def rows(self, *args):
        r = subprocess.run([VIEW, self.root, 'archives', *args], capture_output=True, text=True, timeout=60)
        self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
        return {x['name']: x for x in json.loads(r.stdout)['results']}

    def test_the_rows_of_the_window(self):
        self.assertEqual(self.rows(), {})
        self.offer()
        self.offer(name='tool', data=drawer('Tool'), version='9.0')
        self.share.add('utility', 'packed.x86_64-aros-v11.rar', '1', b'x')
        self.share.add('utility', 'lone.i386-aros.zip', '1', b'x')
        self.on()
        rows = self.rows()
        self.assertEqual({k: v['state'] for k, v in rows.items() if k in ('viewer', 'archives/tool', 'packed', 'lone')},
                         {'viewer': 'archive', 'archives/tool': 'archive', 'packed': 'archive-format'})
        self.assertEqual(self.rows('all')['lone']['state'], 'archive-unavailable')
        self.run_('install', 'tool')
        self.assertEqual(self.rows()['archives/tool']['state'], 'archive-other')
        self.install()
        self.assertEqual(self.rows()['viewer']['state'], 'archive-current')
        self.offer('1.1', b'2', '20260202-03.04')
        self.assertEqual(self.rows()['viewer']['state'], 'archive-update')
        self.assertEqual(self.rows()['viewer']['installed_version'], '1.0')
        self.run_('sources', 'disable', NAME)
        self.assertEqual({k: v['state'] for k, v in self.rows().items()}, {'viewer': 'archive-gone'})

    def test_the_window_downloads_and_unpacks(self):
        self.offer()
        to = self.d / 'to'; to.mkdir()
        get = lambda *a: subprocess.run([VIEW, self.root, 'get', *a], capture_output=True, text=True, timeout=60)
        r = get('viewer', to)
        self.assertEqual(r.returncode, 0, r.stdout)
        self.assertRegex(r.stdout, r'Downloaded to .*viewer\.x86_64-aros-v11\.zip\. SHA-256: [0-9a-f]{64}')
        self.assertEqual(get('viewer', to, 'unpack').returncode, 0)
        self.assertTrue((to / 'viewer/Viewer/Viewer').is_file())
        self.assertEqual(get('nothing', to).returncode, 10)
        for unpack in ('', 'unpack'):    # cancelled: nothing of it stays
            new = self.d / f'new{unpack}'; new.mkdir()
            self.assertEqual(get('viewer', new, unpack, 'cancel').returncode, 0)
            self.assertEqual(list(new.iterdir()), [])

    def test_json_needs_the_decision_too(self):
        self.offer()
        refusal = json.loads(self.run_('install', 'viewer', '--json', code=5))
        self.assertEqual(refusal['ok'], False)
        self.assertEqual(json.loads(self.run_('install', 'viewer', '--json', '--yes'))['source'], NAME)


del Install, Base

if __name__ == '__main__':
    unittest.main()
