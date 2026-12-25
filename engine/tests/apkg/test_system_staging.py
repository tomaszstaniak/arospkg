# SPDX-License-Identifier: MIT
# Copyright (c) 2026 John Knipper
"""Signed aros-base staging, offline boot and recovery on disposable host roots."""
import ctypes as C
import os
import shutil
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest

from support import FAT, Text, journal, lib
from test_root_renew import copy, crash, renew
from test_author import build, key_fixture, author_fixture
from test_channel import CHANNEL
from test_client import cli
from test_file_channel import channel_key, publish
from test_http_channel import serve
from test_system_packages import drawer, grant, toml

TARGET = 'x86_64-aros-v1-native'
NAME = 'aros-base'


class Request(C.Structure):
    _fields_ = [('version', C.c_uint32), ('size', C.c_size_t),
                ('root', C.c_char_p), ('work', C.c_char_p),
                ('identity', C.c_char_p), ('name', C.c_char_p),
                ('observer', C.c_void_p)]


lib.apkg_client_system_stage.argtypes = [C.POINTER(Request), C.c_char_p,
                                         C.POINTER(C.c_int), C.c_void_p]
lib.apkg_client_system_boot.argtypes = [C.POINTER(Request), Text,
                                        C.POINTER(C.c_int), C.c_void_p]


def fault(root, work, policy, channel, point, action):
    q = Request(2, C.sizeof(Request), os.fsencode(root), os.fsencode(work),
                CHANNEL.encode(), NAME.encode(), None)
    outcome = C.c_int()
    buf = C.create_string_buffer(Path(policy).read_bytes())
    lib.apkg_test_fault(point, action)
    try:
        if channel:
            code = lib.apkg_client_system_stage(C.byref(q), os.fsencode(channel),
                                                C.byref(outcome), None)
        else:
            data = Text(C.cast(buf, C.c_void_p), len(buf.raw) - 1)
            code = lib.apkg_client_system_boot(C.byref(q), data, C.byref(outcome), None)
        return code, outcome.value
    finally:
        lib.apkg_test_fault(0, 0)


class Staging(unittest.TestCase):
    def ok(self, result, state=None):
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        if state:
            self.assertIn('system=' + state, result.stdout.splitlines())

    def publish(self, version):
        source = drawer(self.d, {'C/Copy': version, 'C/List': version, 'C/Wait': 'same bytes',
                                 'S/Startup': 'default-' + version}, name='sys' + version)
        # Identical bytes in every build; only the first lacks the execute bits.
        (source / 'C/Wait').chmod(0o644 if version == '1.0' else 0o755)
        manifest = toml(NAME, version, ['S/Startup']).replace('v11', 'v1')
        source.with_name(source.name + '.arospkg.toml').write_text(manifest)
        archive = self.d / (version + '.pkg')
        self.ok(build(source, archive, self.key))
        self.ok(publish(archive, self.channel, self.channel_key))

    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.d = Path(tmp.name)
        self.root, self.work, self.channel = (self.d / name for name in ('root', 'work', 'server'))
        self.root.mkdir()
        self.work.mkdir()
        self.policy = self.d / 'policy'
        self.policy.write_bytes(grant(channel=True))
        self.key = key_fixture(self.d / 'author')
        self.channel_key = channel_key(self.d / 'publisher')
        self.pending = self.work / 'Pending'
        self.state = self.root / '.apkg/state'
        self.publish('1.0')
        self.ok(cli('channel-update', self.root, self.channel, CHANNEL, NAME,
                    '--target', TARGET, '--policy', self.policy, '--yes'))
        self.journal = journal(self.root)
        self.assertEqual((self.root / 'C/Wait').stat().st_mode & 0o777, 0o644)
        (self.root / 'S/Startup').write_text('my settings')
        (self.root / 'C/User').write_text('mine')
        self.before = self.state.read_bytes()
        self.publish('2.0')

    def stage(self, source=None):
        return cli('system-stage', self.root, self.work, CHANNEL, NAME,
                   source or self.channel)

    def boot(self, root=None, name=NAME):
        return cli('system-boot', root or self.root, self.work, CHANNEL, name,
                   '--policy', self.policy, '--yes')

    def crash(self, point):
        # A separate process makes the retry independent of all in-memory state.
        program = ('from test_system_staging import fault; import sys; '
                   'fault(*sys.argv[1:], None, ' + str(point) + ', 2)')
        result = subprocess.run([sys.executable, '-c', program, self.root,
                                 self.work, self.policy], cwd=Path(__file__).parent)
        self.assertEqual(result.returncode, 99)

    def updated(self):
        self.assertFalse(self.journal.exists())
        self.assertFalse(self.pending.exists())
        for name in ('Copy', 'List'):
            self.assertEqual((self.root / 'C' / name).read_text(), '2.0')
        self.assertEqual((self.root / 'C/Wait').stat().st_mode & 0o777, 0o644 if FAT else 0o755)   # FAT keeps none
        self.assertEqual((self.root / 'S/Startup').read_text(), 'my settings')
        self.assertEqual((self.root / 'C/User').read_text(), 'mine')
        report = cli('verify', self.root, NAME, '--store', self.work / 'Store')
        self.ok(report)
        self.assertIn('changed 0\nedited 1\nmissing 0', report.stdout)

    def test_copy_requires_a_private_store_before_renewal(self):
        self.ok(self.stage(), 'staged')
        self.ok(self.boot(), 'applied')
        other, work = self.d / 'installed', self.d / 'copied-work'
        copy(self.root, other)
        shutil.copytree(self.work, work)
        before = (other / '.apkg/state').read_bytes()
        self.assertEqual(renew(other, '--if-copied', '--stage-work', work, '--yes').returncode, 14)
        self.assertEqual((other / '.apkg/state').read_bytes(), before)
        self.publish('3.0')
        self.assertEqual(cli('system-stage', other, work, CHANNEL, NAME, self.channel).returncode, 14)
        self.assertFalse((work / 'Pending').exists())
        fresh = self.d / 'new-work'
        fresh.mkdir()
        self.ok(renew(other, '--if-copied', '--stage-work', fresh, '--yes'))
        self.ok(cli('system-stage', other, fresh, CHANNEL, NAME, self.channel), 'staged')
        self.ok(cli('system-boot', other, fresh, CHANNEL, NAME,
                    '--policy', self.policy, '--yes'), 'applied')
        self.assertEqual((other / 'C/Copy').read_text(), '3.0')
        self.assertEqual((other / 'S/Startup').read_text(), 'my settings')
        self.assertEqual((other / 'C/User').read_text(), 'mine')

    def test_retry_renewal_after_decision_with_bound_work(self):
        self.ok(self.stage(), 'staged')
        self.ok(self.boot(), 'applied')
        for _ in range(2):
            self.assertEqual(crash(self.root, 4), 99)
            self.ok(cli('recover', self.root))
        for expected in ('yes', 'no'):
            result = renew(self.root, '--if-copied', '--stage-work', self.work, '--yes')
            self.ok(result)
            self.assertIn('renewed=' + expected, result.stdout)
        self.publish('3.0')
        self.ok(self.stage(), 'staged')
        self.ok(self.boot(), 'applied')

    def test_signed_http_then_boot_offline(self):
        self.ok(self.boot(), 'idle')
        with serve(self.channel) as (url, server):
            self.ok(self.stage(url), 'staged')
            self.assertTrue(any(p.startswith('/archives/') for p in server.requests))
        self.assertEqual(self.state.read_bytes(), self.before)
        record = self.pending.read_text()
        self.assertIn('name=aros-base\nversion=2.0\n', record)
        self.assertNotIn(url, record)
        self.assertEqual(self.stage().returncode, 7)
        self.assertEqual(self.pending.read_text(), record)
        applied = self.boot()
        self.ok(applied, 'applied')
        steps = [line.split()[1:3] for line in applied.stderr.splitlines()
                 if line.startswith('[update] ')]
        # The start is watched: storing the objects after the archive was read,
        # and placing them, each count from nothing to the end.
        read = max(i for i, step in enumerate(steps) if step[0] == 'fetch')
        for phase in ('check', 'apply'):
            counts = [step[1].split('/') for step in steps[read:] if step[0] == phase]
            self.assertEqual(counts[0][0], '0', phase)
            self.assertNotEqual(counts[-1][1], '0', phase)
            self.assertEqual(counts[-1][0], counts[-1][1], phase)
        self.updated()
        self.ok(self.boot(), 'idle')
        self.ok(self.stage(), 'current')
        self.assertFalse(self.pending.exists())

    def test_failures_during_download_and_publication(self):
        with serve(self.channel) as (url, server):
            server.mode = 'tamper'
            self.assertNotEqual(self.stage(url).returncode, 0)
            failed = self.stage(url + '/secret-do-not-log')
            self.assertNotEqual(failed.returncode, 0)
            self.assertNotIn('secret-do-not-log', failed.stdout + failed.stderr)
        self.assertFalse(self.pending.exists())
        for point in (1401, 1402):
            self.assertEqual(fault(self.root, self.work, self.policy,
                                   self.channel, point, 1), (6, 1))
            self.assertEqual(self.pending.exists(), point == 1402)
        self.assertEqual(self.state.read_bytes(), self.before)
        self.ok(self.boot(), 'applied')
        self.updated()

    def test_recover_twice_without_marker_or_network(self):
        self.ok(self.stage(), 'staged')
        self.channel.rename(self.d / 'offline')
        self.crash(4)
        self.assertTrue(self.journal.exists())
        self.pending.unlink()
        self.assertEqual(fault(self.root, self.work, self.policy, None, 1400, 1), (2, 2))
        self.assertEqual(self.state.read_bytes(), self.before)
        self.assertTrue(self.journal.exists())
        self.crash(203)
        self.ok(self.boot(), 'recovered')
        self.updated()

    def test_lost_objects_restored_from_local_mirror(self):
        self.ok(self.stage(), 'staged')
        self.channel.rename(self.d / 'offline')
        self.crash(4)
        objects = self.work / 'Store/objects'
        self.assertTrue(list(objects.iterdir()))
        for obj in objects.iterdir():
            obj.unlink()
        self.ok(self.boot(), 'recovered')
        self.updated()

    def test_missing_work_does_not_hide_pending_root(self):
        self.ok(self.stage(), 'staged')
        self.crash(203)
        missing = self.d / 'missing'
        self.work.rename(missing)
        result = self.boot()
        self.assertNotEqual(result.returncode, 0)
        self.assertIn('system=pending', result.stdout)
        self.assertFalse(self.work.exists())
        missing.rename(self.work)
        self.ok(self.boot(), 'recovered')
        self.updated()

    def test_before_decision_and_after_commit(self):
        self.ok(self.stage(), 'staged')
        self.crash(2)
        self.assertTrue(self.pending.exists())
        self.crash(1403)
        self.assertTrue(self.pending.exists())
        self.assertFalse(self.journal.exists())
        committed = self.state.read_bytes()
        self.ok(self.boot(), 'current')
        self.assertEqual(self.state.read_bytes(), committed)
        self.updated()

    def test_binding_policy_name_root_marker_and_replaced_snapshot(self):
        self.ok(self.stage(), 'staged')
        other = self.d / 'other'
        other.mkdir()
        self.ok(cli('init', other, TARGET, self.policy, '--yes'))
        self.assertNotEqual(self.boot(root=other).returncode, 0)
        self.assertNotEqual(self.boot(name='other').returncode, 0)
        self.policy.write_bytes(grant(system=False, channel=True))
        self.assertEqual(self.boot().returncode, 17)
        self.policy.write_bytes(grant(channel=True))
        record = self.pending.read_bytes()
        self.pending.write_bytes(record[:-1])
        changed = self.boot()
        self.assertEqual(changed.returncode, 8)
        self.assertIn('system=refused', changed.stdout.splitlines())
        self.assertIn('no longer matches', changed.stderr)
        self.pending.write_bytes(record)
        self.publish('3.0')
        self.ok(cli('channel-mirror', self.root, self.channel, CHANNEL, NAME,
                    self.work / 'Mirror'))
        changed = self.boot()
        self.assertEqual(changed.returncode, 8)
        self.assertIn('no longer matches', changed.stderr)
        self.assertEqual(self.state.read_bytes(), self.before)
        self.assertEqual(self.pending.read_bytes(), record)

    def test_corrupt_archive_and_live_root_refuse(self):
        self.ok(self.stage(), 'staged')
        self.assertEqual(fault(self.root, self.work, self.policy, None, 1400, 1), (2, 1))
        archive, = (self.work / 'Mirror/archives').glob('*.pkg')
        saved = archive.read_bytes()
        archive.write_bytes(b'broken')
        result = self.boot()
        self.assertNotEqual(result.returncode, 0)
        self.assertIn('system=refused', result.stdout)
        self.assertTrue(self.pending.exists())
        self.assertEqual(self.state.read_bytes(), self.before)
        archive.write_bytes(saved)
        self.ok(self.boot(), 'applied')
        self.updated()

    def test_work_must_be_separate_and_bundle_is_not_a_system(self):
        for path in (self.root, self.root / 'C', self.d):
            result = cli('system-stage', self.root, path, CHANNEL, NAME, self.channel)
            self.assertEqual(result.returncode, 14)
        author_fixture(self.d / 'Demo')
        manifest = self.d / 'Demo.arospkg.toml'
        manifest.write_text(manifest.read_text().replace('v11', 'v1'))
        self.ok(build(self.d / 'Demo', self.d / 'bundle.pkg', self.key))
        self.ok(publish(self.d / 'bundle.pkg', self.channel, self.channel_key))
        result = cli('system-stage', self.root, self.work, CHANNEL, 'demo', self.channel)
        self.assertEqual(result.returncode, 2, result.stderr)
        self.assertFalse(self.pending.exists())
        self.assertEqual(self.state.read_bytes(), self.before)


    def replace_root(self):
        """A new installation on the same path: a fresh root, a new identity."""
        shutil.rmtree(self.root)
        self.root.mkdir()
        self.ok(cli('channel-update', self.root, self.channel, CHANNEL, NAME,
                    '--target', TARGET, '--policy', self.policy, '--yes'))

    def test_drawer_of_a_replaced_installation(self):
        # The drawer's Store is bound to the root path by a first update.
        self.ok(self.stage(), 'staged')
        self.ok(self.boot(), 'applied')
        self.publish('3.0')
        self.ok(self.stage(), 'staged')
        old = (self.work / '.apkg-stage-root').read_text()
        self.replace_root()
        # Boot refuses the old request every time and says why.
        for _ in range(2):
            result = self.boot()
            self.assertEqual(result.returncode, 8)
            self.assertIn('system=refused', result.stdout.splitlines())
            self.assertIn('belongs to another installation', result.stderr)
            self.assertTrue(self.pending.exists())
        self.assertEqual(self.stage().returncode, 8)
        # Discarding needs --yes and removes only what the engine put there.
        (self.work / 'notes').write_text('mine')
        self.assertEqual(cli('system-discard', self.root, self.work).returncode, 1)
        self.assertTrue(self.pending.exists())
        result = cli('system-discard', self.root, self.work, '--yes')
        self.ok(result)
        self.assertIn(old, result.stdout)
        self.assertEqual(sorted(p.name for p in self.work.iterdir()), ['notes'])
        result = cli('system-discard', self.root, self.work, '--yes')
        self.ok(result)
        self.assertIn('nothing to discard', result.stdout)
        self.ok(self.boot(), 'idle')
        self.publish('4.0')
        self.ok(self.stage(), 'staged')
        self.ok(self.boot(), 'applied')
        self.assertEqual((self.root / 'C/Copy').read_text(), '4.0')

    def test_discard_refuses_a_drawer_it_cannot_prove_foreign(self):
        marker = self.work / '.apkg-stage-root'
        self.ok(self.stage(), 'staged')

        def refused(*expect):
            before = {p.name for p in self.work.iterdir()}
            result = cli('system-discard', self.root, self.work, '--yes')
            self.assertNotEqual(result.returncode, 0, result.stdout)
            for text in expect:
                self.assertIn(text, result.stderr)
            self.assertEqual({p.name for p in self.work.iterdir()}, before)
            self.assertTrue(self.pending.exists())

        # This system's own drawer.
        refused('belongs to this system')
        own = marker.read_text()
        # No owner record, or one that is not an identity.
        marker.unlink()
        refused('cannot tell which installation')
        marker.write_text('not an identity')
        refused('cannot tell which installation')
        # Another installation that still exists at another path.
        other, work = self.d / 'other', self.d / 'other-work'
        other.mkdir()
        work.mkdir()
        self.ok(cli('channel-update', other, self.channel, CHANNEL, NAME,
                    '--target', TARGET, '--policy', self.policy, '--yes'))
        self.publish('3.0')
        self.ok(cli('system-stage', other, work, CHANNEL, NAME, self.channel), 'staged')
        self.ok(cli('system-boot', other, work, CHANNEL, NAME,
                    '--policy', self.policy, '--yes'), 'applied')
        self.publish('4.0')
        self.ok(cli('system-stage', other, work, CHANNEL, NAME, self.channel), 'staged')
        result = cli('system-discard', self.root, work, '--yes')
        self.assertEqual(result.returncode, 14)
        self.assertIn('still', result.stderr)
        self.assertTrue((work / 'Pending').exists())
        # The root must not be in the middle of an operation.
        marker.write_text(own)
        self.crash(203)
        result = cli('system-discard', self.root, self.work, '--yes')
        self.assertEqual(result.returncode, 9)
        self.assertTrue(self.pending.exists())
        self.ok(self.boot(), 'recovered')

    def test_discard_refuses_the_drawer_of_an_earlier_identity(self):
        self.ok(self.stage(), 'staged')
        self.ok(self.boot(), 'applied')
        self.ok(renew(self.root, '--yes'))
        before = sorted(p.name for p in self.work.iterdir())
        result = cli('system-discard', self.root, self.work, '--yes')
        self.assertEqual(result.returncode, 14)
        self.assertIn('earlier identity', result.stderr)
        self.assertEqual(sorted(p.name for p in self.work.iterdir()), before)

    def test_renamed_root_refuses_until_its_name_returns(self):
        # The drawer's Store records the root's path; a renamed root (a
        # relabelled volume on AROS) is refused, never changed.
        self.ok(self.stage(), 'staged')
        self.ok(self.boot(), 'applied')
        self.publish('3.0')
        self.ok(self.stage(), 'staged')
        renamed = self.d / 'renamed'
        self.root.rename(renamed)
        state = (renamed / '.apkg/state').read_bytes()
        result = cli('system-boot', renamed, self.work, CHANNEL, NAME,
                     '--policy', self.policy, '--yes')
        self.assertEqual(result.returncode, 14)
        self.assertIn('system=refused', result.stdout.splitlines())
        self.assertIn('if the volume was renamed', result.stderr)
        self.assertEqual((renamed / '.apkg/state').read_bytes(), state)
        self.assertTrue(self.pending.exists())
        self.ok(cli('verify', renamed, NAME, '--store', self.work / 'Store'))
        renamed.rename(self.root)
        self.ok(self.boot(), 'applied')
        self.assertEqual((self.root / 'C/Copy').read_text(), '3.0')

    def test_progress_lines_only_when_asked(self):
        self.ok(self.stage(), 'staged')
        result = cli('system-boot', self.root, self.work, CHANNEL, NAME,
                     '--policy', self.policy, '--yes', '--progress')
        self.ok(result, 'applied')
        self.assertEqual(result.stdout.splitlines(), ['system=applied', 'status=0'])
        lines = result.stderr.splitlines()
        self.assertTrue(lines, result.stderr)
        self.assertTrue(all(line.startswith('Placing files: ') for line in lines), lines)
        self.assertTrue(lines[-1].endswith(' of ' + lines[-1].split()[-1]))
        done, total = lines[-1].split()[2], lines[-1].split()[-1]
        self.assertEqual(done, total)
        self.updated()
        self.publish('3.0')
        self.ok(self.stage(), 'staged')
        # Without it only the system log is written (stderr on this host).
        plain = self.boot()
        self.ok(plain, 'applied')
        self.assertTrue(all(line.startswith('[update] ') for line in plain.stderr.splitlines()), plain.stderr)

if __name__ == '__main__':
    unittest.main()
