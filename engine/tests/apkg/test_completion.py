# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Tomasz Staniak
"""An operation on applications ends without reading its trees once more.
What that must not cost: recovery reads them all, a drawer put in the place
of ours is seen, and a damaged or foreign object is refused before anything
is installed."""
import os
import shutil
import subprocess
import tempfile
import unittest
from pathlib import Path
from support import *
import test_client as clients
from test_channel import CHANNEL
from test_file_channel import command
from test_operations import install, op, run_plan, text
from test_payload import archive, blob, desc, import_package
from test_sources import Sources, confirmed

NUMBERLESS = bool(os.environ.get('APKG_TEST_NO_OBJECT_NUMBERS'))


class Completion(unittest.TestCase):
    def tearDown(self):
        lib.apkg_test_fault(0, 0)

    def repair(self, d):
        root = Path(d) / 'root'
        c = init(root)
        install(c, descriptor())
        (root / 'demo/hello').write_text('damage')
        code, p = op(c, 'repair')
        self.assertEqual(code, 0)
        code, a = approve(c, p)
        self.assertEqual(code, 0)
        return root, c, p, a

    def close(self, c, p, a):
        lib.apkg_approval_free(a)
        lib.apkg_plan_free(p)
        lib.apkg_close(c)

    def test_recovery_after_the_decision_reads_every_file(self):
        # Same length and same time: only the contents tell.
        for where in ('live', 'backup'):
            with self.subTest(where=where), tempfile.TemporaryDirectory() as d:
                root, c, p, a = self.repair(d)
                pid = os.fork()
                if pid == 0:
                    lib.apkg_test_fault(4, 2)
                    execute(c, p, a)
                    os._exit(98)
                self.assertEqual(os.waitstatus_to_exitcode(os.waitpid(pid, 0)[1]), 99)
                file = root / 'demo/hello' if where == 'live' else journal(root) / 'old-0/hello'
                good, when = file.read_bytes(), file.stat()
                file.write_bytes(bytes([good[0] ^ 1]) + good[1:])
                os.utime(file, ns=(when.st_atime_ns, when.st_mtime_ns))
                self.assertEqual(recover(c), (9, 3))
                self.assertTrue(journal(root).exists())
                file.write_bytes(good)
                self.assertEqual(recover(c), (0, 1))
                self.assertEqual((root / 'demo/hello').read_text(), 'hello\n')
                self.close(c, p, a)

    def test_a_drawer_exchanged_after_the_decision_is_seen(self):
        for where in ('live', 'backup'):
            with self.subTest(where=where), tempfile.TemporaryDirectory() as d:
                root, c, p, a = self.repair(d)
                ours = Path(d) / 'ours'
                seen = []

                @EVENT_FN
                def event(user, ptr):
                    if ptr.contents.phase == 4 and not seen:
                        tree = root / 'demo' if where == 'live' else journal(root) / 'old-0'
                        seen.append((tree, (journal(root) / 'decision').exists()))
                        tree.rename(ours)
                        shutil.copytree(ours, tree)
                        if NUMBERLESS:  # no two drawers alike there
                            (tree / 'hello').write_text('other')
                    return 0
                observer = Observer(event, None, None)
                self.assertEqual(execute(c, p, a, C.byref(observer)), (9, 3))
                self.assertEqual(len(seen), 1)
                self.assertTrue(seen[0][1])
                self.assertEqual(recover(c), (9, 3))
                shutil.rmtree(seen[0][0])
                ours.rename(seen[0][0])
                self.assertEqual(recover(c), (0, 1))
                self.close(c, p, a)

    def test_an_installation_from_a_source_refuses_a_damaged_stored_object(self):
        with tempfile.TemporaryDirectory() as d:
            s = Sources(Path(d))
            s.offer(s.main, 'app', '1.0', b'contents')
            self.assertEqual(confirmed('source-add', s.root, 'main', s.main, CHANNEL).returncode, 0)
            sha = hashlib.sha256(b'contents').hexdigest()
            objects = store_dir(s.root, 'objects')
            objects.mkdir(parents=True, exist_ok=True)
            (objects / sha).write_bytes(b'Contents')
            before = (s.root / '.apkg/state').read_bytes()
            r = confirmed('source-install', s.root, 'app')
            self.assertEqual(r.returncode, 10, r.stdout + r.stderr)
            self.assertFalse((s.root / 'app').exists())
            self.assertEqual((s.root / '.apkg/state').read_bytes(), before)

    def test_an_installation_from_a_source_refuses_another_processor(self):
        with tempfile.TemporaryDirectory() as d:
            s = Sources(Path(d))
            binary = bytearray(64)
            binary[:7] = b'\x7fELF\x02\x01\x01'
            binary[18:20] = (183).to_bytes(2, 'little')
            program = Path(d) / 'program'
            program.write_bytes(binary)
            entry = blob('program', program)
            pkg = archive(Path(d) / 'wrong.pkg', desc([entry], name='app'), [('objects/' + entry['blob'], program)])
            # The publisher refuses such an archive itself; this channel's did not.
            engine = Path(d) / 'engine'
            engine.write_text('#!/bin/sh\n[ "$1" = archive-check ] && exec cat "%s"\nexec "%s" "$@"\n'
                              % (Path(d) / 'checked', clients.CLI))
            engine.chmod(0o755)
            raw = desc([entry], name='app')
            (Path(d) / 'checked').write_bytes(b'{"descriptor":' + raw + b',"signature":' + sign(raw) + b'}')
            words = command(pkg, s.main, s.d / 'channel-key')
            words[-1] = str(engine)
            r = subprocess.run(words, capture_output=True, text=True)
            self.assertEqual(r.returncode, 0, r.stderr)
            self.assertEqual(confirmed('source-add', s.root, 'main', s.main, CHANNEL).returncode, 0)
            r = confirmed('source-install', s.root, 'app')
            self.assertEqual(r.returncode, 13, r.stdout + r.stderr)
            self.assertFalse((s.root / 'app').exists())

    def test_how_often_each_file_is_read(self):
        """The cost of an operation is these reads, times the files: more of
        them is a decision, not an accident."""
        with tempfile.TemporaryDirectory() as d:
            root = Path(d) / 'root'
            c = init(root)
            def package_of(version):
                files, objects = [dict(path='drawer', type='directory')], []
                for i in range(20):
                    source = Path(d) / ('%s-%d' % (version, i))
                    source.write_bytes(b'%s file %d' % (version.encode(), i))
                    files.append(blob('drawer/f%02d' % i, source))
                    objects.append(('objects/' + files[-1]['blob'], source))
                code, pkg = import_package(c, archive(Path(d) / 'p.pkg', desc(files, version), objects))
                self.assertEqual(code, 0)
                return pkg

            def reads(make, pkg=None):
                code, s = snapshot(c)
                p = C.c_void_p()
                lib.apkg_test_hashed(1)
                code = make(c, s, pkg if pkg else text('demo'), C.byref(p), None)
                self.assertEqual(code, 0)
                self.assertEqual(run_plan(c, p), (0, 1))
                lib.apkg_plan_free(p)
                lib.apkg_snapshot_free(s)
                return lib.apkg_test_hashed(1) / 20
            first, second = package_of('1.0'), package_of('2.0')
            code, s = snapshot(c)
            code, p = install_plan(c, s, first)
            self.assertEqual((code, run_plan(c, p)), (0, (0, 1)))
            lib.apkg_plan_free(p)
            lib.apkg_snapshot_free(s)
            # Upgrade: the stored new object, the stored old one for the way
            # back, the old tree for the plan, before the change and before
            # it is moved, the new tree when it is ready, and both trees right
            # before the decision. Removal: the same without the new tree.
            self.assertEqual(reads(lib.apkg_plan_upgrade, second), 12 if NUMBERLESS else 8)
            self.assertEqual(reads(lib.apkg_plan_remove), 7 if NUMBERLESS else 5)
            lib.apkg_package_free(first)
            lib.apkg_package_free(second)
            lib.apkg_close(c)


if __name__ == '__main__':
    unittest.main()
