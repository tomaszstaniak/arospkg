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
