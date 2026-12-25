# SPDX-License-Identifier: MIT
# Copyright (c) 2026 John Knipper
"""One application goes back whatever others did since, and history stays small."""
import ctypes as C
import json
import os
import shutil
import subprocess
from pathlib import Path
import tempfile
import unittest
from support import *
from test_operations import op
import test_relations as relations
from test_sources import Sources, cli, confirmed, policy_two


class RollbackPackage(unittest.TestCase):
    def setUp(self):
        self.temporary = tempfile.TemporaryDirectory()
        self.addCleanup(self.temporary.cleanup)
        t = Path(self.temporary.name).resolve()
        (t / 'work').mkdir()
        (t / 'vol').mkdir()
        self.s = Sources(t / 'work')
        self.root = t / 'vol' / 'Packages'
        self.offer('aa', '1.0')
        self.offer('bb', '1.0')
        policy = t / 'policy.json'
        policy.write_bytes(policy_two())
        self.assertEqual(cli('init', self.root, 'x86_64-aros-v11-native', policy, '--yes').returncode, 0)
        confirmed('source-add', self.root, 'main', self.s.main, 'cd' * 16)
        self.install('aa')
        self.install('bb')

    def offer(self, name, version):
        self.s.offer(self.s.main, name, version, f'{name} {version}'.encode())

    def install(self, name):
        self.assertEqual(confirmed('source-install', self.root, name).returncode, 0)

    def upgrade(self, name, version):
        self.offer(name, version)
        self.install(name)

    def back(self, name):
        r = confirmed('rollback-package', self.root, name)
        self.assertEqual(r.returncode, 0, r.stdout + r.stderr)

    def program(self, name):
        return (self.root / name / 'Drawer/program').read_bytes().decode()

    def test_a_goes_back_after_a_later_change_of_b_and_forward_again(self):
        self.upgrade('aa', '2.0')
        self.upgrade('bb', '2.0')
        (self.root / 'aa/mine').write_text('kept')
        self.assertNotEqual(cli('rollback-last', self.root, 'aa').returncode, 16)
        self.back('aa')
        self.assertEqual((self.program('aa'), self.program('bb')), ('aa 1.0', 'bb 2.0'))
        self.assertEqual((self.root / 'aa/mine').read_text(), 'kept')
        self.back('bb')
        self.assertEqual((self.program('aa'), self.program('bb')), ('aa 1.0', 'bb 1.0'))
        self.back('aa')
        self.assertEqual((self.program('aa'), self.program('bb')), ('aa 2.0', 'bb 1.0'))

    def test_a_fresh_installation_and_a_removed_one_have_no_way_back(self):
        r = cli('rollback-package', self.root, 'aa')
        self.assertEqual(r.returncode, 5, r.stdout + r.stderr)
        self.assertIn('no upgrade of this package is recorded', r.stderr)
        self.upgrade('aa', '2.0')
        self.assertEqual(cli('remove', self.root, 'aa', '--yes').returncode, 0)
        self.assertIn('not installed', cli('rollback-package', self.root, 'aa').stderr)
        self.install('aa')
        self.assertEqual(cli('rollback-package', self.root, 'aa').returncode, 5)

    def test_a_file_the_user_changed_is_kept(self):
        self.upgrade('aa', '2.0')
        self.upgrade('bb', '2.0')
        (self.root / 'aa/Drawer/program').write_bytes(b'my own')
        r = confirmed('rollback-package', self.root, 'aa')
        self.assertEqual(self.program('aa'), 'my own')

    def test_history_keeps_one_way_back_for_each_application(self):
        for version in ('2.0', '3.0', '4.0', '5.0'):
            self.upgrade('aa', version)
            self.upgrade('bb', version)
        changes = [h for h in histories(self.root) if any(
            json.loads((h / n).read_bytes())['body'].get('package_generation') for n in ('new-state',))
            and (h / 'old-state').exists() and self.packages(h)]
        self.assertEqual(len(changes), 2)
        # Only the latest change keeps the drawers it replaced.
        self.assertEqual(sum((h / 'old-0').exists() for h in changes), 1)
        self.back('aa')
        self.back('bb')
        self.assertEqual((self.program('aa'), self.program('bb')), ('aa 4.0', 'bb 4.0'))

    @staticmethod
    def packages(h):
        a, b = (json.loads((h / n).read_bytes())['body'] for n in ('old-state', 'new-state'))
        return a['installed'] != b['installed']

    def test_prune_keeps_the_way_back_and_prune_all_does_not(self):
        self.upgrade('aa', '2.0')
        self.upgrade('bb', '2.0')
        self.assertEqual(cli('prune', self.root).returncode, 0)
        self.back('aa')
        self.assertEqual(self.program('aa'), 'aa 1.0')
        self.assertEqual(cli('prune', self.root, '--all').returncode, 0)
        for name in ('aa', 'bb'):
            self.assertIn('no upgrade of this package', cli('rollback-package', self.root, name).stderr)
        self.assertEqual(cli('verify', self.root, 'aa').returncode, 0)
        self.assertEqual(cli('repair', self.root, 'aa', '--yes').returncode, 0)

    def test_a_change_that_a_later_one_ended_is_out_of_date(self):
        self.upgrade('aa', '2.0')
        ended = max((h for h in histories(self.root) if (h / 'old-0').exists()), key=lambda h: h.stat().st_mtime)
        self.upgrade('aa', '3.0')
        self.assertFalse(ended.exists())
        code, c = open_ctx(self.root, 1)
        self.assertEqual(code, 0)
        self.assertEqual(op(c, 'rollback', str(ended))[0], 8)
        # Another name was never one, nor is one in another drawer.
        self.assertEqual(op(c, 'rollback', str(ended) + 'x')[0], 1)
        self.assertEqual(op(c, 'rollback', str(self.root / ended.name))[0], 1)
        lib.apkg_close(c)

    def test_one_that_cannot_be_removed_does_not_keep_the_others(self):
        self.upgrade('aa', '2.0')
        kept = Path(self.temporary.name) / 'kept'
        shutil.copytree(max((h for h in histories(self.root) if (h / 'old-0').exists()), key=lambda h: h.stat().st_mtime), kept)
        self.upgrade('aa', '3.0')
        history = histories(self.root)[0].parent
        # Two ended changes that a commit could not remove; the name the first
        # one is moved to is taken, by something that is not a drawer.
        ended = [history / (c * 32) for c in '12']
        for h in ended:
            shutil.copytree(kept, h)
        (data_dir(self.root) / ('prepare.' + '1' * 32)).write_text('in the way')
        cli('prune', self.root)
        self.assertEqual([h.exists() for h in ended], [True, False])
        self.back('aa')
        self.assertEqual(self.program('aa'), 'aa 2.0')

    def test_missing_files_and_a_changed_record_are_refused(self):
        self.upgrade('aa', '2.0')
        self.upgrade('bb', '2.0')
        point = next(h for h in histories(self.root) if (h / 'old-state').exists() and self.packages(h)
                     and '"version":"2.0"' in (h / 'new-state').read_text() and not (h / 'old-0').exists())
        good = (point / 'old-state').read_bytes()
        (point / 'old-state').write_bytes(good.replace(b'"explicit"', b'"unrecorded"', 1) if b'"explicit"' in good else good[:-1] + b' }')
        r = cli('rollback-package', self.root, 'aa')
        self.assertNotIn(r.returncode, (0, 16), r.stdout + r.stderr)
        self.assertEqual(self.program('aa'), 'aa 2.0')

    def test_what_another_package_needs_is_not_taken_back(self):
        ctx = init(Path(self.temporary.name) / 'deps')
        root = Path(self.temporary.name) / 'deps'
        import test_operations as operations
        code, plan = relations.resolve(ctx, [relations.related('provider', version='1.0')], [])
        self.assertEqual(code, 0)
        self.assertEqual(operations.run_plan(ctx, plan), (0, 1))
        new = relations.related('provider', version='2.0')
        code, plan = relations.resolve(ctx, [new], [])
        self.assertEqual(code, 0)
        self.assertEqual(operations.run_plan(ctx, plan), (0, 1))
        req = relations.requirement('provider', '2.0')
        code, plan = relations.resolve(ctx, [relations.related('app', depends=[req])], [])
        self.assertEqual(code, 0)
        self.assertEqual(operations.run_plan(ctx, plan), (0, 1))
        lib.apkg_close(ctx)
        r = cli('rollback-package', root, 'provider')
        self.assertNotIn(r.returncode, (0, 16), r.stdout + r.stderr)
        self.assertIn('another installed package needs the newer version', r.stderr)
        self.assertIn('app', r.stderr)

    def test_a_cut_at_any_step_ends_in_one_of_the_two_versions(self):
        self.upgrade('aa', '2.0')
        self.upgrade('bb', '2.0')
        lib.apkg_client_apply.restype = C.c_int
        confirm = C.CFUNCTYPE(C.c_int, C.c_void_p, C.c_void_p, C.c_char_p)(lambda *_: 1)
        kept = Path(self.temporary.name) / 'kept'
        # cp keeps the files' Amiga attributes, which copytree does not.
        subprocess.run(['cp', '-Rp', self.root.parent, kept], check=True)
        seen = set()
        # Action 1 is a write that fails, action 2 the power going.
        for step, action in [(s, a) for s in range(1, 8) for a in (1, 2)]:
            for name in list(self.root.parent.iterdir()):
                shutil.rmtree(name)
            for name in kept.iterdir():
                subprocess.run(['cp', '-Rp', name, self.root.parent / name.name], check=True)
            pid = os.fork()
            if pid == 0:
                lib.apkg_test_fault(step, action)
                result = C.c_void_p()
                lib.apkg_client_apply(14, str(self.root).encode(), b'aa', None, confirm, None, None, C.byref(result), None)
                os._exit(98)
            died = os.waitstatus_to_exitcode(os.waitpid(pid, 0)[1])
            self.assertEqual(died, 99 if action == 2 else 98)
            self.assertEqual(cli('recover', self.root).returncode, 0)
            version = self.program('aa')
            seen.add((action, version))
            self.assertIn(version, ('aa 1.0', 'aa 2.0'), step)
            self.assertEqual(self.program('bb'), 'bb 2.0')
            for name in ('aa', 'bb'):
                r = cli('verify', self.root, name)
                self.assertEqual(r.returncode, 0, (step, action, version, r.stdout, r.stderr))
        self.assertEqual(len(seen), 4)


if __name__ == '__main__':
    unittest.main()
