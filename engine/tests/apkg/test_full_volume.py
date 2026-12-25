#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Tomasz Staniak
"""A package whose archive does not fit on the root's volume is refused
with the reason, and the root stays as it was."""
import os
import shutil
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path
from support import *
from test_sources import Sources, cli, confirmed, policy_two
from test_layout import TARGET_V11


MIB = 1024 * 1024


@unittest.skipUnless(sys.platform == 'darwin' and shutil.which('hdiutil'), 'needs a small volume (hdiutil)')
class FullVolume(unittest.TestCase):
    def test_an_archive_that_does_not_fit_is_refused_with_the_reason(self):
        with tempfile.TemporaryDirectory() as t:
            t = Path(t).resolve()
            image = t / 'small.dmg'
            subprocess.run(['hdiutil', 'create', '-size', '4m', '-fs', 'HFS+', '-volname', 'apkgfull', str(image)],
                           check=True, capture_output=True)
            out = subprocess.run(['hdiutil', 'attach', '-nobrowse', '-mountrandom', str(t), str(image)],
                                 check=True, capture_output=True, text=True).stdout
            volume = Path(out.strip().split('\t')[-1].strip())
            try:
                (t / 'work').mkdir()
                s = Sources(t / 'work')
                s.offer(s.main, 'big', '1.0', os.urandom(8 * 1024 * 1024))
                root = volume / 'Packages'
                policy = t / 'policy.json'
                policy.write_bytes(policy_two())
                self.assertEqual(cli('init', root, TARGET_V11, policy, '--yes').returncode, 0)
                self.assertEqual(confirmed('source-add', root, 'main', s.main, 'cd' * 16).returncode, 0)
                state = (root / '.apkg/state').read_bytes()
                r = confirmed('source-install', root, 'big')
                self.assertEqual(r.returncode, 6)
                self.assertIn('too little free space', r.stderr + r.stdout)
                self.assertEqual((root / '.apkg/state').read_bytes(), state)
                self.assertFalse((root / 'big').exists())
            finally:
                subprocess.run(['hdiutil', 'detach', str(volume)], capture_output=True)


    def small_volume(self, t, size):
        image = t / 'small.dmg'
        subprocess.run(['hdiutil', 'create', '-size', size, '-fs', 'HFS+', '-volname', 'apkgroom', str(image)],
                       check=True, capture_output=True)
        out = subprocess.run(['hdiutil', 'attach', '-nobrowse', '-mountrandom', str(t), str(image)],
                             check=True, capture_output=True, text=True).stdout
        volume = Path(out.strip().split('\t')[-1].strip())
        self.addCleanup(subprocess.run, ['hdiutil', 'detach', '-force', str(volume)], capture_output=True)
        return volume

    def with_downloads(self):
        """A volume whose program was updated once, so that two downloads
        are kept, about 1 and 2 MiB; the older one is the smaller."""
        drawer = tempfile.TemporaryDirectory()
        self.addCleanup(drawer.cleanup)   # after the volume in it is gone
        t = Path(drawer.name).resolve()
        volume = self.small_volume(t, '14m')
        (t / 'work').mkdir()
        s = Sources(t / 'work')
        root = volume / 'Packages'
        policy = t / 'policy.json'
        policy.write_bytes(policy_two())
        self.assertEqual(cli('init', root, TARGET_V11, policy, '--yes').returncode, 0)
        s.offer(s.main, 'first', '0.9', os.urandom(MIB))
        self.assertEqual(confirmed('source-add', root, 'main', s.main, 'cd' * 16).returncode, 0)
        for version, size in (('0.9', MIB), ('1.0', 2 * MIB)):
            if version == '1.0':
                s.offer(s.main, 'first', version, os.urandom(size))
            r = confirmed('source-install', root, 'first')
            self.assertEqual(r.returncode, 0, r.stderr + r.stdout)
        self.assertEqual(sorted(p.stat().st_size // MIB for p in volume.rglob('*.pkg')), [1, 2])
        # HFS+ keeps times in whole seconds, and both may have come in one.
        older = min(volume.rglob('*.pkg'), key=lambda p: p.stat().st_size)
        os.utime(older, (older.stat().st_mtime - 60,) * 2)
        return s, volume, root

    def test_kept_downloads_give_way_to_an_installation(self):
        s, volume, root = self.with_downloads()
        # The archive, its objects and the files: three copies, which fit
        # only without the older download.
        older, newer = (p.name for p in sorted(volume.rglob('*.pkg'), key=lambda p: p.stat().st_size))
        free = shutil.disk_usage(volume).free
        s.offer(s.main, 'second', '1.0', os.urandom((free + MIB // 2) // 3))
        r = confirmed('source-install', root, 'second')
        self.assertEqual(r.returncode, 0, r.stderr + r.stdout)
        left = {p.name for p in volume.rglob('*.pkg')}
        self.assertEqual((older in left, newer in left, len(left)), (False, True, 2))
        self.assertEqual(cli('verify', root, '--all', '--strict').returncode, 0)
        # The way back needs no download.
        r = confirmed('rollback-package', root, 'first')
        self.assertEqual(r.returncode, 0, r.stderr + r.stdout)
        self.assertEqual(cli('verify', root, '--all', '--strict').returncode, 0)

    def test_downloads_stay_when_giving_them_up_would_not_help(self):
        s, volume, root = self.with_downloads()
        kept = sorted(p.name for p in volume.rglob('*.pkg'))
        state = (root / '.apkg/state').read_bytes()
        s.offer(s.main, 'huge', '1.0', os.urandom(12 * MIB))
        r = confirmed('source-install', root, 'huge')
        self.assertEqual(r.returncode, 6, r.stderr + r.stdout)
        self.assertIn('too little free space', r.stderr + r.stdout)
        self.assertEqual(sorted(p.name for p in volume.rglob('*.pkg')), kept)
        self.assertEqual((root / '.apkg/state').read_bytes(), state)

    def test_an_export_that_does_not_fit_names_the_reason_and_leaves_no_part(self):
        with tempfile.TemporaryDirectory() as t:
            t = Path(t).resolve()
            image = t / 'small.dmg'
            subprocess.run(['hdiutil', 'create', '-size', '4m', '-fs', 'HFS+', '-volname', 'apkgseed', str(image)],
                           check=True, capture_output=True)
            out = subprocess.run(['hdiutil', 'attach', '-nobrowse', '-mountrandom', str(t), str(image)],
                                 check=True, capture_output=True, text=True).stdout
            volume = Path(out.strip().split('\t')[-1].strip())
            try:
                (t / 'work').mkdir()
                s = Sources(t / 'work')
                s.offer(s.main, 'big', '1.0', os.urandom(8 * 1024 * 1024))
                stick = t / 'Stick'
                (stick / '.apkg').mkdir(parents=True)
                (stick / '.apkg/layout').write_text('apkg-layout-2\n')
                policy = t / 'policy.json'
                policy.write_bytes(policy_two())
                apps = stick / 'Packages'
                self.assertEqual(cli('init', apps, TARGET_V11, policy, '--yes').returncode, 0)
                confirmed('source-add', apps, 'main', s.main, 'cd' * 16)
                self.assertEqual(confirmed('source-install', apps, 'big').returncode, 0)
                home = volume / 'seed'
                r = cli('root-export', apps, home, volume / 'apps-state')
                self.assertEqual(r.returncode, 6)
                self.assertIn('too little free space on the destination', r.stderr)
                self.assertFalse((volume / 'apps-state').exists())
                self.assertEqual([p.name for p in (home / 'roots').iterdir()], [])
            finally:
                subprocess.run(['hdiutil', 'detach', str(volume)], capture_output=True)

if __name__ == '__main__':
    unittest.main()
