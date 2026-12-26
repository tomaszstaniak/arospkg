# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Tomasz Staniak
"""apkg migrate takeover: a root of arospkg 0.8 goes on where it is. Nothing
is moved or downloaded; a later update brings the signed build to the same
place, and the user's files stay."""
import hashlib
import json
import re
import subprocess
import tempfile
import time
import unittest
from pathlib import Path
from support import *
import test_client as clients
from test_http_channel import serve
from test_channel import CHANNEL
from test_migrate_move import TARGET_V11, legacy, tree
from test_source_address import repository
from test_sources import Sources, cli, policy_two


class Takeover(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.d = d = Path(self.tmp.name).resolve()
        self.s = Sources(d)
        self.repo = d / 'repo'
        self.s.main = self.repo / TARGET_V11
        self.root = d / 'Packages'
        self.policy = d / 'policy.json'
        self.policy.write_bytes(policy_two())
        self.s.offer(self.s.main, 'same', '1.0', b'same 1.0')
        self.s.offer(self.s.main, 'newer', '2.0', b'newer 2.0')
        repository(self.repo, {TARGET_V11: CHANNEL})
        legacy(self.root, 'same', '1.0', {'program': b'same 1.0', '.hidden': b'hidden'}, revision=3)
        legacy(self.root, 'newer', '1.0', {'program': b'newer 1.0', '.hidden': b'hidden', 'gone': b'gone'})
        legacy(self.root, 'local', '02/2024', {'tool': b'tool', 'doc/read': b'read'}, depends=['same >= 1.0', 'newer'])
        legacy(self.root, 'arospkg', '0.8.8', {'PkgManager': b'client'})
        (self.root / 'same.info').write_bytes(b'my icon')
        (self.root / 'newer/scores').write_bytes(b'100')
        (self.root / 'newer/.hidden').write_bytes(b'my setting')

    def tearDown(self):
        self.tmp.cleanup()

    def programs(self):
        return {k: v for k, v in tree(self.root).items()
                if k.split('/')[0] not in ('db', '.apkg', '.apkg-legacy')}

    def take(self):
        return cli('migrate', 'takeover', self.root, '--target', TARGET_V11)

    def installed(self):
        listed = json.loads((self.root / '.apkg/state').read_bytes())
        return {p['descriptor']['body']['name']: p for p in listed['body']['installed']}

    def ok(self, result):
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        return result

    def test_everything_stays_where_it_is(self):
        before, registry = self.programs(), tree(self.root / 'db')
        out = self.ok(self.take()).stdout
        self.assertEqual(sorted(out.split('\n')), ['', 'kept local', 'kept newer', 'kept same'])
        self.assertEqual(self.programs(), before)
        self.assertEqual(tree(self.root / '.apkg-legacy/db'), registry)
        self.assertFalse((self.root / '.apkg-legacy/takeover').exists())
        have = self.installed()
        self.assertEqual(sorted(have), ['local', 'newer', 'same'])
        self.assertEqual(have['local']['descriptor']['body']['version'], '02-2024')
        self.assertEqual(self.ok(self.take()).stdout, 'Nothing to import.\n')

    def confirmed(self, *args):
        digest = re.search(r'--confirm ([0-9a-f]{64})', cli(*args).stderr).group(1)
        return self.ok(cli(*args, '--confirm', digest))

    def updated(self):
        self.ok(self.take())
        self.confirmed('policy', self.root, self.policy)
        return serve(self.repo)

    def test_update_brings_the_signed_build_to_the_same_place(self):
        with self.updated() as (url, _):
            self.ok(cli('source-add', self.root, 'main', f'{url}/{TARGET_V11}', CHANNEL, '--yes'))
            self.ok(cli('source-refresh', self.root))
            states = {n: cli('source-search', self.root, n).stdout for n in ('same', 'newer')}
            self.assertIn('current', states['same'])
            self.assertIn('upgrade', states['newer'])
            self.ok(cli('source-install', self.root, 'newer', '--yes'))
            self.ok(cli('source-refresh', self.root))
            self.assertIn('current', cli('source-search', self.root, 'newer').stdout)
            # A later build comes to the same place too.
            self.s.offer(self.s.main, 'newer', '3.0', b'newer 3.0')
            self.ok(cli('source-refresh', self.root))
            self.ok(cli('source-install', self.root, 'newer', '--yes'))
        d = self.root / 'newer'
        self.assertEqual((d / 'program').read_bytes(), b'newer 3.0')
        self.assertEqual((d / '.hidden').read_bytes(), b'my setting')
        self.assertEqual((d / 'scores').read_bytes(), b'100')
        self.assertFalse((d / 'gone').exists())
        self.assertFalse((d / 'Drawer').exists())
        entry = self.installed()['newer']
        self.assertIsNotNone(entry['signature'])
        self.assertEqual(entry['placement'], {'drawer': 'Drawer'})
        check = self.ok(cli('verify', self.root, 'newer')).stdout
        self.assertIn('Signature: verified', check)
        self.assertIn('ok program\n', check)
        # Rolling back returns the build before, still in its place.
        self.confirmed('rollback-last', self.root, 'newer')
        self.assertEqual((d / 'program').read_bytes(), b'newer 2.0')
        self.ok(cli('remove', self.root, 'local', '--yes'))
        self.ok(cli('remove', self.root, 'newer', '--yes'))
        self.assertEqual(sorted(p.name for p in d.iterdir()), ['.hidden', 'scores'])

    def test_the_version_08_kept_is_still_a_way_back(self):
        import zipfile
        record = self.root / 'db/installed/newer.json'
        now = json.loads(record.read_text())
        archive = self.root / 'cache/previous/newer.zip'
        archive.parent.mkdir(parents=True)
        files = {'program': b'newer 0.9', '.hidden': b'hidden', 'help/old.txt': b'old'}
        with zipfile.ZipFile(archive, 'w', zipfile.ZIP_DEFLATED) as z:
            for name, data in files.items():
                z.writestr('Drawer/' + name, data)
        # What 0.8 wrote itself, as its archive has none: ops.c, app_stage.
        described = ('{\n  "schema":1,\n  "id":"newer",\n  "version":"0.9",\n  "revision":1,\n'
                     '  "targets": [ { "os":"aros", "arch":"x86_64", "abi":"v11" } ],\n'
                     '  "requires_system": [ { "type":"library", "id":"stdc.library", "min_version":5 } ],\n'
                     '  "launch": { "executable":"program", "mode":"workbench", "working_directory":"." }\n}\n')
        files['application.json'] = described.encode()
        old = dict(now, revision=1, arch='x86_64', abi='v11',
                   requires_system=[dict(type='library', id='stdc.library', min_version=5)],
                   launch=dict(executable='program', mode='workbench', working_directory='.'),
                   version='0.9', archive_sha256=hashlib.sha256(archive.read_bytes()).hexdigest(),
                   archive_size=archive.stat().st_size,
                   contents=[dict(path=n, sha256=hashlib.sha256(d).hexdigest(), size=len(d)) for n, d in files.items()])
        (self.root / 'db/previous').mkdir()
        (self.root / 'db/previous/newer.json').write_text(json.dumps(old))
        now['previous'] = dict(registry='SYS:Packages/db/previous/newer.json',
                               archive='SYS:Packages/cache/previous/newer.zip')
        record.write_text(json.dumps(now))
        self.ok(self.take())
        good = archive.read_bytes()
        archive.write_bytes(good + b'x')
        r = cli('rollback-package', self.root, 'newer')
        self.assertIn('does not match its record', r.stderr)
        archive.write_bytes(good)
        self.assertIn('roll back:    possible', self.ok(cli('--root', self.root, 'show', 'newer')).stdout)
        self.ok(cli('--root', self.root, 'rollback', 'newer'))
        self.assertEqual((self.root / 'newer/program').read_bytes(), b'newer 0.9')
        self.assertEqual((self.root / 'newer/help/old.txt').read_bytes(), b'old')
        self.assertEqual((self.root / 'newer/application.json').read_text(), described)
        self.assertFalse((self.root / 'newer/gone').exists())
        self.assertEqual((self.root / 'newer/.hidden').read_bytes(), b'my setting')
        self.assertEqual((self.root / 'newer/scores').read_bytes(), b'100')
        self.assertEqual(self.installed()['newer']['descriptor']['body']['version'], '0.9')
        # And forward again, as in 0.8.
        self.ok(cli('--root', self.root, 'rollback', 'newer'))
        self.assertEqual((self.root / 'newer/program').read_bytes(), b'newer 1.0')
        self.assertEqual((self.root / 'newer/gone').read_bytes(), b'gone')
        self.assertIn('no upgrade of this package', cli('rollback-package', self.root, 'same').stderr)

    def test_a_program_named_like_its_drawer_stays_where_it_is(self):
        """Folio/Folio: the usual form. Its data beside it must stay beside it."""
        self.s.offer(self.s.main, 'twin', '2.0', b'twin 2.0')
        legacy(self.root, 'twin', '1.0', {'Drawer': b'the program', 'program': b'twin 1.0'})
        (self.root / 'twin/Data').mkdir()
        (self.root / 'twin/Data/key').write_bytes(b'identity')
        with self.updated() as (url, _):
            self.ok(cli('source-add', self.root, 'main', f'{url}/{TARGET_V11}', CHANNEL, '--yes'))
            self.ok(cli('source-refresh', self.root))
            self.ok(cli('source-install', self.root, 'twin', '--yes'))
        self.assertEqual((self.root / 'twin/program').read_bytes(), b'twin 2.0')
        self.assertEqual((self.root / 'twin/Data/key').read_bytes(), b'identity')
        self.assertFalse((self.root / 'twin/Drawer').is_dir())
        self.assertEqual(self.installed()['twin']['placement'], {'drawer': 'Drawer'})

    def test_removal_leaves_only_what_is_the_users(self):
        icon = self.root / 'local.info'
        icon.write_bytes(b'icon')
        row = self.root / 'db/installed/local.json'
        record = json.loads(row.read_bytes())
        record['icon'] = {'state': 'installed', 'dst': str(icon), 'size': 4,
                          'sha256': hashlib.sha256(b'icon').hexdigest()}
        row.write_bytes(json.dumps(record).encode())
        said = lambda name: self.ok(cli('--root', self.root, 'verify', name)).stdout.splitlines()[0]
        self.assertIn('drawer icon ours', said('local'))
        self.ok(self.take())
        self.assertIn('drawer icon ours', said('local'))
        self.assertIn('drawer icon kept-existing', said('same'))
        self.assertIn('drawer icon none', said('newer'))
        icon.write_bytes(b'moved')
        self.assertIn('drawer icon changed locally', said('local'))
        icon.write_bytes(b'icon')
        self.confirmed('remove', self.root, 'local')
        self.assertFalse((self.root / 'local').exists())
        self.assertFalse(icon.exists())
        self.confirmed('rollback-last', self.root, '-')
        self.assertEqual((self.root / 'local/doc/read').read_bytes(), b'read')
        self.assertEqual(icon.read_bytes(), b'icon')
        self.confirmed('remove', self.root, 'local')
        self.assertFalse(icon.exists())
        # Something of the user's keeps the drawer, and its icon with it.
        self.confirmed('remove', self.root, 'newer')
        self.assertEqual(sorted(p.name for p in (self.root / 'newer').iterdir()), ['.hidden', 'scores'])

    def test_one_bad_package_does_not_stop_the_others(self):
        (self.root / 'db/installed/newer.json').write_text('{')
        out = self.ok(self.take()).stdout
        self.assertIn('left newer the retained record is not readable JSON', out)
        self.assertEqual(sorted(self.installed()), ['local', 'same'])
        self.assertTrue((self.root / 'newer/program').exists())

    def test_no_installed_package_and_no_root(self):
        for p in (self.root / 'db/installed').iterdir():
            p.unlink()
        self.ok(self.take())
        self.assertEqual(self.installed(), {})
        self.ok(cli('migrate', 'takeover', self.d / 'none', '--target', TARGET_V11))

    def test_an_operation_of_the_old_client_is_respected(self):
        before = tree(self.root)
        for name, code in (('db/lock.owner', 7), ('db/transactions/t1', 9)):
            p = self.root / name
            p.parent.mkdir(exist_ok=True)
            p.write_bytes(b'x')
            self.assertEqual(self.take().returncode, code)
            p.unlink()
        (self.root / 'db/transactions').rmdir()
        self.assertEqual(tree(self.root), before)

    def test_back_returns_the_old_registry(self):
        before = tree(self.root)
        self.ok(self.take())
        self.ok(cli('migrate', 'back', self.root))
        now = {k: v for k, v in tree(self.root).items() if not k.startswith('.apkg-legacy')}
        self.assertEqual(now, before)
        self.ok(self.take())
        self.assertEqual(sorted(self.installed()), ['local', 'newer', 'same'])

    def test_back_first_lists_what_changed_since(self):
        self.ok(self.take())
        self.confirmed('policy', self.root, self.policy)
        self.ok(cli('source-add', self.root, 'main', self.s.main, CHANNEL, '--yes'))
        self.s.offer(self.s.main, 'fresh', '1.0', b'fresh')
        cli('--root', self.root, 'update')
        for args in (['install', 'fresh'], ['upgrade', 'newer'], ['remove', 'local']):
            self.ok(cli('--root', self.root, *args))
        before = tree(self.root)
        r = cli('migrate', 'back', self.root)
        self.assertEqual(r.returncode, 16, r.stdout + r.stderr)
        self.assertEqual(tree(self.root), before)
        for said in ('fresh was installed after the import', 'newer is now 2.0. arospkg 0.8 will list 1.0', 'local was removed after the import'):
            self.assertIn(said, r.stdout)
        self.assertNotIn('same', r.stdout)
        # The advice it gives leads to a clean return, but for the removed one.
        self.ok(cli('--root', self.root, 'rollback', 'newer'))
        self.ok(cli('--root', self.root, 'remove', 'fresh'))
        r = cli('migrate', 'back', self.root)
        self.assertNotIn('newer', r.stdout)
        self.assertNotIn('fresh', r.stdout)
        self.ok(cli('migrate', 'back', self.root, '--yes'))
        self.assertTrue((self.root / 'db/installed/newer.json').exists())

    def test_back_from_a_state_nobody_can_read(self):
        self.ok(self.take())
        (self.root / '.apkg/state').write_bytes(b'{')
        self.assertNotEqual(cli('migrate', 'back', self.root).returncode, 0)
        self.ok(cli('migrate', 'back', self.root, '--yes'))
        self.assertTrue((self.root / 'db/installed/same.json').exists())

    def test_back_after_the_package_manager_updated_itself(self):
        """Its record names what is in the drawer; nothing else in it changes."""
        def files(version):
            return {'apkg': b'apkg ' + version, 'PkgManager': b'window ' + version, 'BUILD.txt': b'build ' + version,
                    'application.json': json.dumps(dict(schema=1, id='arospkg', version=version.decode())).encode(),
                    'README.txt': b'read me'}
        legacy(self.root, 'arospkg', '1.1.0', files(b'1.1.0'), revision=2)
        record = self.root / 'db/installed/arospkg.json'
        first = json.loads(record.read_bytes()) | {'note': 'a "quoted" \\ line\nand the next', 'previous': {'registry': 'db/previous/arospkg.json'}}
        record.write_text(json.dumps(first))
        others = {p.name: p.read_bytes() for p in record.parent.iterdir() if p != record}
        self.ok(self.take())
        for name, data in files(b'1.1.1').items():
            (self.root / 'arospkg' / name).write_bytes(data)
        # Not one of the four an update replaces: this change is the user's.
        (self.root / 'arospkg/README.txt').write_bytes(b'my notes')
        self.ok(cli('migrate', 'back', self.root))
        now = json.loads(record.read_bytes())
        for entry in now['contents']:
            data = files(b'1.1.1')[entry['path']]
            self.assertEqual((entry['sha256'], entry['size']), (hashlib.sha256(data).hexdigest(), len(data)))
        self.assertEqual((now['version'], now['revision']), ('1.1.1', 0))
        self.assertEqual({k: v for k, v in now.items() if k not in ('version', 'revision', 'contents')},
                         {k: v for k, v in first.items() if k not in ('version', 'revision', 'contents')})
        self.assertEqual({p.name: p.read_bytes() for p in record.parent.iterdir() if p != record}, others)
        # Once more round: nothing left to bring up to date.
        same = record.read_bytes()
        self.ok(self.take())
        self.ok(cli('migrate', 'back', self.root))
        self.assertEqual(record.read_bytes(), same)

    def test_the_package_manager_is_no_application_after_the_import(self):
        self.ok(self.take())
        back = cli('rollback', 'arospkg', '--root', self.root, '--yes')
        self.assertEqual(back.returncode, 10)
        self.assertIn('no longer installed as a package', back.stdout)
        self.assertNotIn('migrate back', back.stdout)
        (self.root / '.apkg-legacy/db/previous').mkdir()
        (self.root / '.apkg-legacy/db/previous/arospkg.json').write_bytes(b'{}')
        back = cli('rollback', 'arospkg', '--root', self.root, '--yes')
        self.assertIn(f'apkg migrate back "{self.root}"', back.stdout)
        up = cli('upgrade', 'arospkg', '--root', self.root, '--yes')
        self.assertEqual(up.returncode, 10)
        self.assertIn('apkg self-update', up.stdout)

    def test_a_refusal_gives_the_old_registry_back(self):
        before = tree(self.root)
        lib.apkg_test_fault.argtypes = [C.c_int, C.c_int]
        # 1202: while the root is set up; 1203: while the packages are registered.
        for point in (1202, 1203, 1203):
            text, err = C.c_void_p(), C.c_void_p()
            lib.apkg_test_fault(point, 1)
            try:
                code = lib.apkg_client_takeover(str(self.root).encode(), TARGET_V11.encode(), None,
                                                C.byref(text), C.byref(err))
            finally:
                lib.apkg_test_fault(0, 0)
            self.assertNotEqual(code, 0)
            now = {k: v for k, v in tree(self.root).items() if not k.startswith('.apkg-legacy')}
            self.assertEqual(now, before)
            self.assertEqual(list((self.root / '.apkg-legacy').iterdir()), [])
        self.ok(self.take())
        self.assertEqual(sorted(self.installed()), ['local', 'newer', 'same'])

    def test_the_old_client_started_once_more(self):
        def started():
            for name in ('installed', 'transactions', 'doctor'):
                (self.root / 'db' / name).mkdir(parents=True)
        self.ok(self.take())
        started()
        # The registry it made says nothing: reading and changing go on.
        (self.root / 'db/index.json').write_bytes(b'{}')
        listed = self.ok(cli('--root', self.root, 'list')).stdout.split()
        self.assertEqual(sorted(listed), ['local', 'newer', 'same'])
        self.ok(cli('--root', self.root, 'remove', 'local'))
        self.ok(self.take())
        self.assertFalse((self.root / 'db').exists())
        self.assertEqual(sorted(self.installed()), ['newer', 'same'])
        # The same before the takeover is finished.
        (self.root / '.apkg-legacy/takeover').write_bytes(b'1\n')
        started()
        self.ok(self.take())
        self.assertFalse((self.root / 'db').exists())
        # With a package in it, it is somebody's: both stay.
        started()
        (self.root / 'db/installed/other.json').write_bytes(b'{}')
        self.assertEqual(self.take().returncode, 14)
        self.assertTrue((self.root / 'db/installed/other.json').exists())
        refused = cli('--root', self.root, 'list')
        self.assertEqual(refused.returncode, 10)
        self.assertIn('0.8 was used in this drawer again', ' '.join(refused.stdout.split()))

    def test_a_killed_takeover_is_finished_by_the_next_call(self):
        before = self.programs()
        delay, kills = 0.002, 0
        while True:
            run = subprocess.Popen([str(clients.CLI), 'migrate', 'takeover', str(self.root), '--target', TARGET_V11],
                                   stdout=subprocess.DEVNULL, stderr=subprocess.PIPE)
            killed = False
            try:
                err = run.communicate(timeout=delay)[1]
            except subprocess.TimeoutExpired:
                run.kill()
                kills, killed = kills + 1, True
                err = run.communicate()[1]
            self.assertEqual(self.programs(), before)
            if not killed:
                self.assertEqual(run.returncode, 0, err)
                break
            delay *= 1.15
        self.assertGreater(kills, 0)
        self.assertEqual(sorted(self.installed()), ['local', 'newer', 'same'])


if __name__ == '__main__':
    unittest.main()
