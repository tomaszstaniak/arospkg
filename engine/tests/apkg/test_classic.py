# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Tomasz Staniak
"""The commands people type, on a root taken over from arospkg 0.8: the
drawer is not named, a plain change needs no digest, and exit codes are
0.8's (0 done, 5 usage or unanswered, 10 failed)."""
import json
import unittest
import test_takeover
from support import *
from test_channel import CHANNEL
from test_migrate_move import TARGET_V11
from test_sources import cli


class Classic(test_takeover.Takeover):
    def setUp(self):
        super().setUp()
        self.ok(self.take())
        self.confirmed('policy', self.root, self.policy)

    def run_(self, *args, code=0):
        r = cli(*args, '--root', self.root)
        self.assertEqual(r.returncode, code, r.stdout + r.stderr)
        return r.stdout + r.stderr

    def test_the_everyday_commands(self):
        with test_takeover.serve(self.repo) as (url, _):
            self.ok(cli('source-add', self.root, 'main', f'{url}/{TARGET_V11}', CHANNEL, '--yes'))
            self.assertIn('main: ', self.run_('update'))
            listed = self.run_('list')
            self.assertEqual([x.split()[0] for x in listed.splitlines()], ['local', 'newer', 'same'])
            self.assertEqual(len(json.loads(self.run_('list', '--json'))['rows']), 3)
            out = self.run_('outdated')
            self.assertIn('newer', out)
            self.assertNotIn('same ', out)
            self.assertEqual([x['id'] for x in json.loads(self.run_('outdated', '--json'))['rows']], ['newer'])
            self.assertIn('[newer version]', self.run_('search', 'newer'))
            self.assertIn('Installed: 1.0', self.run_('show', 'newer'))
            # A plan is shown and nothing changes.
            self.run_('upgrade', 'newer', '--dry-run')
            self.assertEqual((self.root / 'newer/program').read_bytes(), b'newer 1.0')
            self.assertIn('Updated newer 2.0', self.run_('upgrade', '--all'))
            self.assertEqual((self.root / 'newer/program').read_bytes(), b'newer 2.0')
            self.assertEqual((self.root / 'newer/scores').read_bytes(), b'100')
            self.assertIn('up to date', self.run_('upgrade', '--all'))
            self.assertIn('Rolled back newer 1.0', self.run_('rollback', 'newer'))
            self.assertIn('Updated newer 2.0', self.run_('upgrade', 'newer'))
            self.run_('verify', 'newer')
            self.assertIn('"version":"2.0"', self.run_('info', 'newer'))
            # One name that fails does not keep the next from being done.
            self.s.offer(self.s.main, 'fresh', '1.0', b'fresh')
            self.run_('update')
            self.run_('install', 'nosuch', 'fresh', code=10)
            self.assertIn('fresh', self.run_('list'))
            self.assertIn('Removed fresh', self.run_('remove', 'fresh'))
            self.assertIn('needs it: local', self.run_('remove', 'newer', code=10))
            self.run_('remove', 'local', 'newer')
            self.assertEqual((self.root / 'newer/scores').read_bytes(), b'100')
        self.assertIn('no problems', self.run_('doctor'))
        self.assertIn('is not installed', self.run_('remove', 'newer', code=10))
        self.run_('install', code=5)
        self.run_('list', '--nonsense', code=5)
        self.assertEqual(sorted(x.split()[0] for x in self.run_('list').splitlines()), ['same'])

    def test_the_form_with_the_drawer_named_is_unchanged(self):
        self.assertIn('Confirmation required', cli('remove', self.root, 'local').stderr)
        self.assertTrue((self.root / 'local/tool').exists())
        # A package another one needs stays, and the reason is said.
        self.assertIn('local', self.run_('remove', 'same', code=10))


# Only this class's own tests; the takeover's run in test_takeover.
for name in dir(test_takeover.Takeover):
    if name.startswith('test_') and name not in Classic.__dict__:
        setattr(Classic, name, None)


if __name__ == '__main__':
    unittest.main()
