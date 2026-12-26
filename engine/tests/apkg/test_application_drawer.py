# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Tomasz Staniak
"""Where an application lies: the drawer its author's `subdir` names is taken
off (ROOT/<name>/program, as arospkg 0.8 installed it), what apkg 1.0
installed stays where it is, and files that are there before the package are
the user's or the distribution's."""
import json
import tempfile
import unittest
from pathlib import Path
from support import *
from test_author import author_fixture, build, key_fixture
from test_file_channel import channel_key, publish
from test_sources import CHANNEL, body, cli, confirmed, policy_two

NAME = 'dockbar'


class Drawer(unittest.TestCase):
    drawer = 'Dockbar'

    def setUp(self):
        t = tempfile.TemporaryDirectory()
        self.addCleanup(t.cleanup)
        self.d = Path(t.name).resolve()
        (self.d / 'vol').mkdir()
        self.root = self.d / 'vol/Packages'
        key_fixture(self.d / 'author-key')
        channel_key(self.d / 'channel-key')
        policy = self.d / 'policy.json'
        policy.write_bytes(policy_two())
        self.done('init', self.root, TARGET, policy, '--yes')
        self.n = 0

    def done(self, *args, code=0):
        r = cli(*args)
        self.assertEqual(r.returncode, code, r.stdout + r.stderr)
        return r.stdout + r.stderr

    def offer(self, version, files, icon=b'drawer icon', config=()):
        self.n += 1
        folder = self.d / f'src{self.n}'
        folder.mkdir()
        source = folder / self.drawer
        author_fixture(source, name=NAME, version=version, depends=[])
        for name in ('program', '.hidden', '.ameta'):
            (source / name).unlink()
        (source / 'Empty').rmdir()
        for name, data in files.items():
            (source / name).parent.mkdir(parents=True, exist_ok=True)
            (source / name).write_bytes(data)
        toml = folder / f'{self.drawer}.arospkg.toml'
        text = toml.read_text()
        text = text.replace('config = [".hidden"]', f'config = {json.dumps(list(config))}')
        if icon:
            (folder / f'{self.drawer}.info').write_bytes(icon)
            text += f'icon = "{self.drawer}.info"\n'
        toml.write_text(text)
        archive = folder / 'p.pkg'
        r = build(source, archive, self.d / 'author-key')
        self.assertEqual(r.returncode, 0, r.stderr)
        r = publish(archive, self.d / 'channel', self.d / 'channel-key')
        self.assertEqual(r.returncode, 0, r.stderr)
        if self.n == 1:
            self.assertEqual(confirmed('source-add', self.root, 'main', self.d / 'channel', CHANNEL).returncode, 0)
        else:
            self.done('source-refresh', self.root)

    def install(self, code=0):
        return self.done('source-install', self.root, NAME, '--yes', code=code)

    def entry(self):
        return next(e for e in body(self.root)['installed'] if e['descriptor']['body']['name'] == NAME)

    def whole(self):
        """The installation as apkg 1.0 left it: the list as it is signed."""
        state = self.root / '.apkg/state'
        doc = json.loads(state.read_bytes())
        for e in doc['body']['installed']:
            e.pop('placement')
        inner = self.root / NAME
        aside = self.root / 'aside'
        inner.rename(aside)
        inner.mkdir()
        aside.rename(inner / self.drawer)
        (inner / self.drawer).chmod((self.d / 'src1' / self.drawer).stat().st_mode & 0o777)
        (inner / f'{self.drawer}.info').write_bytes(b'drawer icon')
        state.write_bytes(json.dumps(doc, sort_keys=True, separators=(',', ':')).encode())
        self.done('verify', self.root, NAME, '--strict')

    def here(self, name):
        return (self.root / NAME / name).read_bytes()

    FILES = {'Dockbar': b'program 1', 'Dockbar.info': b'program icon', 'Widgets/one': b'widget'}
    NEXT = {'Dockbar': b'program 2', 'Dockbar.info': b'program icon 2', 'Widgets/one': b'widget'}

    def test_the_program_is_in_the_drawer_of_its_name(self):
        self.offer('1.0', self.FILES)
        self.install()
        self.assertEqual(self.here('Dockbar'), b'program 1')
        self.assertEqual(self.here('Dockbar.info'), b'program icon')
        self.assertEqual((self.root / f'{NAME}.info').read_bytes(), b'drawer icon')
        self.assertEqual(self.entry()['placement'], {'drawer': 'Dockbar'})
        self.done('verify', self.root, NAME, '--strict')
        # Repair, update and the way back keep the place.
        (self.root / NAME / 'Dockbar').write_bytes(b'broken')
        self.done('repair', self.root, NAME, '--yes')
        self.assertEqual(self.here('Dockbar'), b'program 1')
        (self.root / NAME / 'docks.config').write_bytes(b'mine')
        self.offer('2.0', self.NEXT, icon=b'drawer icon 2')
        self.install()
        self.assertEqual(self.here('Dockbar'), b'program 2')
        self.assertEqual((self.root / f'{NAME}.info').read_bytes(), b'drawer icon 2')
        self.assertEqual(cli('rollback-package', self.root, NAME, '--yes').returncode, 0)
        self.assertEqual(self.here('Dockbar'), b'program 1')
        self.assertEqual(self.entry()['placement'], {'drawer': 'Dockbar'})
        self.assertEqual((self.root / f'{NAME}.info').read_bytes(), b'drawer icon')
        # Removed and installed again, the program finds its settings.
        self.done('remove', self.root, NAME, '--yes')
        self.assertEqual([p.name for p in (self.root / NAME).iterdir()], ['docks.config'])
        self.install()
        self.assertEqual((self.here('Dockbar'), self.here('docks.config')), (b'program 2', b'mine'))
        self.done('verify', self.root, NAME, '--strict')

    def test_an_installation_of_1_0_stays_where_it_is(self):
        self.offer('1.0', self.FILES)
        self.install()
        self.whole()
        self.offer('2.0', self.NEXT)
        self.install()
        self.assertEqual(self.here('Dockbar/Dockbar'), b'program 2')
        self.assertNotIn('placement', self.entry())
        self.assertEqual(cli('rollback-package', self.root, NAME, '--yes').returncode, 0)
        self.assertEqual(self.here('Dockbar/Dockbar'), b'program 1')
        (self.root / NAME / 'Dockbar/docks.config').write_bytes(b'mine')
        (self.root / NAME / 'Dockbar/Dockbar').write_bytes(b'broken')
        self.done('repair', self.root, NAME, '--yes')
        self.assertEqual(self.here('Dockbar/Dockbar'), b'program 1')
        # Its settings stay after a removal, so it comes back to them.
        self.done('remove', self.root, NAME, '--yes')
        self.install()
        self.assertEqual(self.here('Dockbar/Dockbar'), b'program 2')
        self.assertEqual(self.here('Dockbar/docks.config'), b'mine')
        # With nothing left there, the next installation is a new one.
        (self.root / NAME / 'Dockbar/docks.config').unlink()
        self.done('remove', self.root, NAME, '--yes')
        self.install()
        self.assertEqual(self.here('Dockbar'), b'program 2')

    def test_a_drawer_the_distribution_made_first_takes_the_packages_protection(self):
        drawer = self.root / NAME / 'Widgets'
        drawer.mkdir(parents=True)
        (drawer / 'mine').write_bytes(b'of the distribution')
        drawer.chmod(0o700)
        self.offer('1.0', self.FILES)
        self.install()
        self.assertEqual(self.here('Widgets/one'), b'widget')
        self.assertEqual(self.here('Widgets/mine'), b'of the distribution')
        self.assertEqual(drawer.stat().st_mode, (self.d / 'src1/Dockbar/Widgets').stat().st_mode)
        self.assertIn('changed 0', self.done('verify', self.root, NAME))
        self.done('remove', self.root, NAME, '--yes')
        self.assertEqual([p.name for p in drawer.iterdir()], ['mine'])

    def test_a_file_where_the_package_has_a_drawer_refuses(self):
        (self.root / NAME).mkdir()
        (self.root / NAME / 'Widgets').write_bytes(b'a file')
        self.offer('1.0', self.FILES)
        self.assertIn('Widgets', self.install(code=14))
        self.assertEqual(self.here('Widgets'), b'a file')

    def test_a_single_inner_drawer_is_the_applications(self):
        self.offer('1.0', {'Data/program': b'one'})
        self.install()
        self.assertEqual(self.here('Data/program'), b'one')
        self.offer('2.0', {'Data/program': b'two'})
        self.install()
        self.assertEqual(self.here('Data/program'), b'two')

    def test_an_inner_drawer_of_the_same_name(self):
        self.offer('1.0', {'Dockbar/program': b'one'})
        self.install()
        self.assertEqual(self.here('Dockbar/program'), b'one')
        (self.root / NAME / 'Dockbar/mine').write_bytes(b'mine')
        self.done('remove', self.root, NAME, '--yes')
        self.install()
        self.assertEqual((self.here('Dockbar/program'), self.here('Dockbar/mine')), (b'one', b'mine'))

    def test_files_that_are_there_before_the_package(self):
        self.offer('1.0', {**self.FILES, 'prefs': b'from the author'}, config=['prefs'])
        drawer = self.root / NAME
        (drawer / 'WidgetState').mkdir(parents=True)
        (drawer / 'docks.config').write_bytes(b'distribution')
        (drawer / 'WidgetState/clock').write_bytes(b'distribution')
        (drawer / 'prefs').write_bytes(b'distribution')
        self.install()
        for name in ('docks.config', 'WidgetState/clock', 'prefs'):
            self.assertEqual(self.here(name), b'distribution')
        self.done('verify', self.root, NAME, '--strict')
        (drawer / 'docks.config').write_bytes(b'user')
        self.done('repair', self.root, NAME, '--yes')
        # A build that brings settings of its own does not take the user's.
        self.offer('2.0', {**self.NEXT, 'prefs': b'new', 'docks.config': b'from the author'},
                   config=['docks.config', 'prefs'])
        self.install()
        self.assertEqual((self.here('docks.config'), self.here('prefs')), (b'user', b'distribution'))
        self.assertEqual(self.here('Dockbar'), b'program 2')
        self.done('repair', self.root, NAME, '--yes')
        self.assertEqual((self.here('docks.config'), self.here('prefs')), (b'user', b'distribution'))
        self.done('remove', self.root, NAME, '--yes')
        self.assertEqual(sorted(p.name for p in drawer.iterdir()), ['WidgetState', 'docks.config', 'prefs'])

    def test_another_program_of_that_name_is_not_replaced(self):
        self.offer('1.0', self.FILES)
        (self.root / NAME).mkdir()
        (self.root / NAME / 'Dockbar').write_bytes(b'somebody else')
        said = self.install(code=14)
        self.assertIn(f'{NAME}/Dockbar', said)
        self.assertEqual([p.name for p in (self.root / NAME).iterdir()], ['Dockbar'])
        self.assertEqual(self.here('Dockbar'), b'somebody else')

    def test_the_drawers_icon_follows_the_rules_of_0_8(self):
        icon = self.root / f'{NAME}.info'
        icon.write_bytes(b'mine')
        self.offer('1.0', self.FILES)
        self.install()
        self.assertEqual(icon.read_bytes(), b'mine')
        self.done('remove', self.root, NAME, '--yes')
        self.assertEqual(icon.read_bytes(), b'mine')
        icon.unlink()
        self.install()
        self.assertEqual(icon.read_bytes(), b'drawer icon')
        icon.unlink()
        self.offer('2.0', self.NEXT, icon=b'other')
        self.install()
        self.assertFalse(icon.exists())

    def test_the_tool_types_somebody_set_are_kept(self):
        self.offer('1.0', self.FILES)
        self.install()
        icon = self.root / NAME / 'Dockbar.info'
        icon.write_bytes(b'icon with my tool types')
        self.assertIn('changed Dockbar.info [configuration]', self.done('verify', self.root, NAME).splitlines())
        self.done('repair', self.root, NAME, '--yes')
        self.assertEqual(icon.read_bytes(), b'icon with my tool types')
        self.offer('2.0', self.NEXT)
        self.install()
        self.assertEqual(icon.read_bytes(), b'icon with my tool types')
        icon.unlink()
        self.done('repair', self.root, NAME, '--yes')
        self.assertEqual(self.here('Dockbar.info'), self.NEXT['Dockbar.info'])

    def test_an_icon_of_the_distribution_is_there_first(self):
        self.offer('1.0', self.FILES)
        (self.root / NAME).mkdir()
        (self.root / NAME / 'Dockbar.info').write_bytes(b'icon of the distribution')
        self.install()
        self.assertEqual(self.here('Dockbar.info'), b'icon of the distribution')

    def test_an_export_holds_every_signed_file(self):
        self.offer('1.0', self.FILES)
        self.install()
        self.done('prune', self.root)
        for store in self.d.rglob('objects'):
            if store.is_dir() and store.is_relative_to(self.d / 'vol'):
                for x in store.iterdir():
                    x.unlink()
        out = self.d / 'vol/out'
        out.mkdir()
        self.done('root-export', self.root, out / 'home', out / 'state')


if __name__ == '__main__':
    unittest.main()
