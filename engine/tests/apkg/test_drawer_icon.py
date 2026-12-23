# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Tomasz Staniak
"""ROOT/<name>.info: the icon an installed application's drawer has in
Wanderer, made from the package's own as arospkg 0.8 made it."""
import hashlib
import tempfile
import unittest
from pathlib import Path
from support import *
from test_operations import text


def files(program, icon=b'package icon', drawer='Game'):
    rows = [(drawer + '/program', program)]
    if icon is not None:
        rows.append((drawer + '.info', icon))
    out = [dict(type='directory', path=drawer, mode='493')]
    for path, data in rows:
        out.append(dict(data=data.hex(), mode='420', path=path, sha256=hashlib.sha256(data).hexdigest(),
                        size=str(len(data)), type='file'))
    return sorted(out, key=lambda f: f['path'])


class DrawerIcon(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.root = Path(self.tmp.name).resolve() / 'root'
        self.c = init(self.root)
        self.icon = self.root / 'demo.info'

    def tearDown(self):
        lib.apkg_close(self.c)
        self.tmp.cleanup()

    def install(self, contents, version='1.0', upgrade=False):
        r, s = snapshot(self.c)
        self.assertEqual(r, 0)
        body = json.loads(descriptor(files=contents))
        body['body']['version'] = version
        data = json.dumps(body, sort_keys=True, separators=(',', ':')).encode()
        r, pkg = package(self.c, data, sign(data))
        self.assertEqual(r, 0)
        p = C.c_void_p()
        make = lib.apkg_plan_upgrade if upgrade else lib.apkg_plan_install
        args = (self.c, s, pkg, C.byref(p), None) if upgrade else (self.c, s, pkg, None, C.byref(p), None)
        self.assertEqual(make(*args), 0)
        r, a = approve(self.c, p)
        self.assertEqual(execute(self.c, p, a), (0, 1))

    def remove(self):
        r, s = snapshot(self.c)
        p = C.c_void_p()
        self.assertEqual(lib.apkg_plan_remove(self.c, s, text('demo'), C.byref(p), None), 0)
        r, a = approve(self.c, p)
        self.assertEqual(execute(self.c, p, a), (0, 1))

    def test_new_install_and_removal(self):
        self.install(files(b'one'))
        self.assertEqual(self.icon.read_bytes(), b'package icon')
        self.remove()
        self.assertFalse(self.icon.exists())
        self.install(files(b'one'))
        self.assertEqual(self.icon.read_bytes(), b'package icon')

    def test_an_icon_that_was_there_is_the_users(self):
        for before in (b'my icon', b'package icon'):
            self.icon.write_bytes(before)
            self.install(files(b'one'))
            self.assertEqual(self.icon.read_bytes(), before)
            self.remove()
            self.assertEqual(self.icon.read_bytes(), before)

    def test_a_changed_icon_stays(self):
        self.install(files(b'one'))
        self.icon.write_bytes(b'snapshotted')
        self.install(files(b'two', b'new icon'), '2.0', True)
        self.assertEqual(self.icon.read_bytes(), b'snapshotted')
        self.remove()
        self.assertEqual(self.icon.read_bytes(), b'snapshotted')

    def test_update_brings_the_new_icon(self):
        self.install(files(b'one'))
        self.install(files(b'two', b'new icon'), '2.0', True)
        self.assertEqual(self.icon.read_bytes(), b'new icon')
        self.remove()
        self.assertFalse(self.icon.exists())

    def test_a_deleted_icon_is_not_made_again(self):
        self.install(files(b'one'))
        self.icon.unlink()
        self.install(files(b'two', b'new icon'), '2.0', True)
        self.assertFalse(self.icon.exists())

    def test_the_users_files_keep_the_drawer_and_its_icon(self):
        self.install(files(b'one'))
        (self.root / 'demo/Game/scores').write_bytes(b'100')
        self.remove()
        self.assertTrue((self.root / 'demo/Game/scores').exists())
        self.assertEqual(self.icon.read_bytes(), b'package icon')

    def test_a_package_without_an_icon(self):
        self.install(files(b'one', None))
        self.assertFalse(self.icon.exists())


if __name__ == '__main__':
    unittest.main()
