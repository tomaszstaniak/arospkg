# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Tomasz Staniak
"""apkg_client_startable: Run is offered only for what would start."""
import json
import subprocess
import tempfile
import unittest
from pathlib import Path
from support import *
import test_client as clients
from test_author import author_fixture, build, key_fixture
from test_system import plan_install, req, wanting
from test_operations import run_plan

lib.ak_library_file_version.argtypes = [C.c_char_p, C.c_char_p]
lib.ak_library_file_version.restype = C.c_long
lib.apkg_client_startable.argtypes = [C.c_char_p, C.c_char_p, C.POINTER(C.c_void_p), C.c_void_p]
lib.apkg_client_startable.restype = C.c_int
lib.apkg_client_installed_needs.argtypes = [C.c_char_p, C.c_char_p, C.POINTER(C.c_void_p), C.c_void_p]
lib.apkg_client_installed_needs.restype = C.c_int
lib.apkg_client_requires_now.argtypes = [C.c_char_p, C.POINTER(C.c_void_p), C.c_void_p]
lib.apkg_client_requires_now.restype = C.c_int
lib.apkg_client_text_free.argtypes = [C.c_void_p]


def startable(root, name=None):
    text = C.c_void_p()
    code = lib.apkg_client_startable(str(root).encode(), name.encode() if name else None, C.byref(text), None)
    out = C.string_at(text).decode() if text else None
    lib.apkg_client_text_free(text)
    return code, out


class Startable(unittest.TestCase):
    def installed(self, d, launch):
        source = d / 'App'
        author_fixture(source, kind='app', launch=launch)
        archive = d / 'app.pkg'
        result = build(source, archive, key_fixture(d / 'key'))
        self.assertEqual(result.returncode, 0, result.stderr)
        root, _ = clients.OperationClients().setup_root_package(d, 'installed')
        clients.OperationClients().commit('install', root, archive)
        return root.resolve()

    def test_ready_then_broken(self):
        with tempfile.TemporaryDirectory() as t:
            root = self.installed(Path(t).resolve(), True)
            program = root / 'demo/program'
            code, out = startable(root)
            self.assertEqual(code, 0)
            fields = out.rstrip('\n').split('\t')
            self.assertEqual(fields[:2], ['demo', 'ready'])
            self.assertEqual(fields[2], '')
            self.assertEqual(fields[3:], [str(program), ''])
            self.assertEqual(startable(root, 'demo'), (0, out))
            # `apkg info` says how it is started, with the fields of 0.8.
            info = subprocess.run([str(clients.CLI), '--root', str(root), 'info', 'demo'], capture_output=True, text=True)
            self.assertEqual(info.returncode, 0, info.stderr)
            launch = json.loads(info.stdout)['launch']
            self.assertEqual((launch['executable'], launch['mode']), ('program', 'shell'))
            # The application's own name, when its description gives one.
            record = root / 'demo/application.json'
            app = json.loads(record.read_text())
            app['name'] = 'Demo Game'
            record.write_text(json.dumps(app))
            self.assertEqual(startable(root)[1].split('\t')[1:3], ['ready', 'Demo Game'])
            data = program.read_bytes()
            program.write_bytes(b'text')
            self.assertEqual(startable(root)[1].split('\t')[1::3], ['broken', 'it is built for another system\n'])
            program.write_bytes(data)
            record.write_text('{')
            self.assertEqual(startable(root)[1].split('\t')[1], 'broken')

    def test_no_description(self):
        with tempfile.TemporaryDirectory() as t:
            root = self.installed(Path(t).resolve(), False)
            self.assertEqual(startable(root), (0, 'demo\tnone\t\t\tthe installed package does not say how to '
                                                  'start it (no application.json)\n'))

    def test_the_version_in_a_library_file(self):
        """A library is asked for its version without opening it: opening one
        from a Shell command leaves the C library's output to the commands
        that follow (see probe_library in system.c)."""
        with tempfile.TemporaryDirectory() as t:
            f = Path(t) / 'freetype2.library'
            def version(data, name=b'freetype2.library'):
                f.write_bytes(data)
                return lib.ak_library_file_version(str(f).encode(), name)
            text = b'\0$VER: freetype2.library 7.1 (14.11.2026)\0'
            self.assertEqual(version(b'\x7fELF' + text), 7)
            for at in range(16384 - 60, 16384 + 180, 7):
                self.assertEqual(version(b'\1' * at + text + b'\2' * 40000), 7, at)
            self.assertEqual(version(b'\0freetype2.library\0freetype2.library 41.3\0'), 41)
            self.assertEqual(version(b'\0myfreetype2.library 9.9 \0'), -1)
            self.assertEqual(version(b'\0freetype2.library 9 \0'), -1)
            self.assertEqual(version(b''), -1)
            self.assertEqual(lib.ak_library_file_version(str(f).encode() + b'.none', b'freetype2.library'), -1)
        # A required library is never opened, only looked at.
        for name in ('system.c', 'bundle.c', 'needs.c', 'startable.c'):
            source = (Path(__file__).parents[2] / 'src/apkg' / name).read_text()
            self.assertNotRegex(source, r'OpenLibrary\(\(CONST_STRPTR\)\s*r->id', name)

    def test_system_requirements_of_an_installed_package(self):
        with tempfile.TemporaryDirectory() as t:
            root = Path(t).resolve() / 'root'
            c = init(root)
            try:
                lib.apkg_test_system(b'a.library=3,b.library=5')
                code, p = plan_install(c, wanting([req('a.library', 2), req('b.library', 4)]))
                self.assertEqual(code, 0)
                self.assertEqual(run_plan(c, p), (0, 1))
                lib.apkg_plan_free(p)
                # What was there at the installation may be gone now.
                lib.apkg_test_system(b'a.library=3')
                out = C.c_void_p()
                self.assertEqual(lib.apkg_client_installed_needs(str(root).encode(), b'demo', C.byref(out), None), 0)
                value = json.loads(C.string_at(out))
                lib.apkg_client_text_free(out)
                self.assertEqual([(r['id'], r['min_version'], r['state']) for r in value['requires_system']],
                                 [('a.library', '2', 'satisfied'), ('b.library', '4', 'missing')])
                # The same from a row of the search: only what is asked for.
                asked = b'[{"id":"b.library","min_version":"4","type":"library"}]'
                self.assertEqual(lib.apkg_client_requires_now(asked, C.byref(out), None), 0)
                now = json.loads(C.string_at(out))['requires_system']
                lib.apkg_client_text_free(out)
                self.assertEqual([(r['id'], r['state']) for r in now], [('b.library', 'missing')])
                self.assertNotEqual(lib.apkg_client_requires_now(b'[', C.byref(out), None), 0)
            finally:
                lib.apkg_test_system(None)
                lib.apkg_close(c)

    def test_unknown_name_and_empty_root(self):
        with tempfile.TemporaryDirectory() as t:
            root = Path(t).resolve() / 'root'
            lib.apkg_close(init(root))
            self.assertEqual(startable(root), (0, ''))
            code, out = startable(root, 'demo')
            self.assertNotEqual(code, 0)
            self.assertIsNone(out)


if __name__ == '__main__':
    unittest.main()
