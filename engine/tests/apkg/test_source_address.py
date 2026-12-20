# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Tomasz Staniak
"""Software sources by one address (channels.json), the state of a root and
the setup of the applications drawer: what apkg and PkgManager share."""
import json
import shutil
import tempfile
import unittest
from pathlib import Path
from support import *
from test_channel import CHANNEL
from test_http_channel import serve
from test_sources import Sources, cli, confirmed, body, OTHER, policy_two

TARGET_V11 = 'x86_64-aros-v11-native'
TARGET, NOT_FOUND, TRUST, CONFLICT, POLICY, INTEGRITY = 13, 5, 12, 14, 17, 10


def repository(d, channels, name='Test Packages', publisher='Test publisher'):
    d.mkdir(parents=True, exist_ok=True)
    doc = dict(name=name, channels=channels)
    if publisher:
        doc['publisher'] = publisher
    (d / 'channels.json').write_text(json.dumps(doc))


def fixture(d):
    s = Sources(d)
    repo = d / 'repo'
    s.main = repo / TARGET_V11
    s.offer(s.main, 'app', '1.0', b'a')
    repository(repo, {TARGET_V11: CHANNEL, 'aarch64-aros-v1-raspi': OTHER})
    return s, repo


def names(root):
    listed = cli('source-list', root)
    return [line.split('\t')[1:4] for line in listed.stdout.splitlines() if '\t' in line]


class ByAddress(unittest.TestCase):
    def test_discover_names_the_repository_and_changes_nothing(self):
        with tempfile.TemporaryDirectory() as d:
            s, repo = fixture(Path(d))
            before = (s.root / '.apkg/state').read_bytes()
            with serve(repo) as (url, server):
                shown = cli('source-discover', s.root, url)
                self.assertEqual(shown.returncode, 0, shown.stdout + shown.stderr)
                self.assertEqual(shown.stdout.splitlines()[0].split('\t'),
                                 ['Test Packages', 'Test publisher', TARGET_V11, url + '/' + TARGET_V11, CHANNEL, '-'])
                as_json = json.loads(cli('source-discover', s.root, url + '/', '--json').stdout.split('\nstatus=')[0])
                self.assertEqual(as_json['channel'], CHANNEL)
                self.assertIsNone(as_json['listed'])
                self.assertEqual(server.requests, ['/channels.json', '/channels.json'])
            self.assertEqual((s.root / '.apkg/state').read_bytes(), before)
            self.assertFalse(Path(str(s.root) + '.apkg-sources').exists())

    def test_add_by_address_lists_the_repository_under_its_own_name(self):
        with tempfile.TemporaryDirectory() as d:
            s, repo = fixture(Path(d))
            with serve(repo) as (url, _):
                preview = cli('source-add', s.root, url)
                self.assertNotEqual(preview.returncode, 0)
                self.assertIn('Add source Test Packages', preview.stdout)
                self.assertEqual(names(s.root), [])
                added = confirmed('source-add', s.root, url)
                self.assertEqual(added.returncode, 0, added.stdout + added.stderr)
                self.assertEqual(names(s.root), [['Test Packages', CHANNEL, url + '/' + TARGET_V11]])
                again = cli('source-add', s.root, url, '--yes')
                self.assertEqual(again.returncode, CONFLICT, again.stdout + again.stderr)
                self.assertIn('already listed', again.stderr)
                listed = cli('source-discover', s.root, url + '/' + TARGET_V11)
                self.assertEqual(listed.stdout.splitlines()[0].split('\t')[5], 'Test Packages')
                found = cli('source-search', s.root, 'app')
                self.assertIn('Test Packages', found.stdout)

    def test_a_channel_elsewhere_is_named_with_its_endpoint(self):
        with tempfile.TemporaryDirectory() as d:
            s, repo = fixture(Path(d))
            shutil.move(str(repo / TARGET_V11), str(repo / 'packages'))
            with serve(repo) as (url, _):
                repository(repo, {TARGET_V11: {'endpoint': url + '/packages', 'id': CHANNEL}}, name='Kit Repo')
                added = cli('source-add', s.root, url, '--yes')
                self.assertEqual(added.returncode, 0, added.stdout + added.stderr)
                self.assertEqual(names(s.root), [['Kit Repo', CHANNEL, url + '/packages']])

    def test_a_kit_repository_is_added_by_its_channel_address(self):
        # The Distribution Kit writes channels.json into the channel itself.
        with tempfile.TemporaryDirectory() as d:
            s, repo = fixture(Path(d))
            (repo / 'channels.json').unlink()
            with serve(repo) as (url, _):
                endpoint = url + '/' + TARGET_V11
                repository(repo / TARGET_V11, {TARGET_V11: {'endpoint': endpoint, 'id': CHANNEL}}, name='Kit Repo')
                added = cli('source-add', s.root, endpoint, '--yes')
                self.assertEqual(added.returncode, 0, added.stdout + added.stderr)
                self.assertEqual(names(s.root), [['Kit Repo', CHANNEL, endpoint]])

    def test_the_old_form_and_a_name_of_ones_own_still_work(self):
        with tempfile.TemporaryDirectory() as d:
            s, repo = fixture(Path(d))
            with serve(repo) as (url, _):
                own = confirmed('source-add', s.root, 'Test Packages', s.d / 'extra-none', OTHER)
                self.assertNotEqual(own.returncode, 0)
                kept = confirmed('source-add', s.root, 'Test Packages', url + '/' + TARGET_V11, CHANNEL)
                self.assertEqual(kept.returncode, 0, kept.stdout + kept.stderr)
                self.assertEqual(cli('source-add', s.root, url, '--yes').returncode, CONFLICT)

    def test_untrusted_other_platform_and_missing_documents_are_refused(self):
        with tempfile.TemporaryDirectory() as d:
            s, repo = fixture(Path(d))
            before = (s.root / '.apkg/state').read_bytes()
            with serve(repo) as (url, _):
                other = cli('source-discover', s.root, url + '/aarch64-aros-v1-raspi')
                self.assertEqual(other.returncode, TARGET, other.stdout + other.stderr)
                # A correctly signed channel whose key this root's policy does not hold.
                repository(repo, {TARGET_V11: '01' * 16})
                shutil.copytree(repo / TARGET_V11, repo / 'untrusted')
                self.assertEqual(publish_untrusted(s, repo / TARGET_V11), 0)
                refused = cli('source-add', s.root, url, '--yes')
                self.assertEqual(refused.returncode, TRUST, refused.stdout + refused.stderr)
                repository(repo, {'aarch64-aros-v1-raspi': OTHER})
                none = cli('source-discover', s.root, url)
                self.assertEqual(none.returncode, NOT_FOUND)
                self.assertIn('no channel for this drawer', none.stderr)
                (repo / 'channels.json').unlink()
                missing = cli('source-add', s.root, url, '--yes')
                self.assertEqual(missing.returncode, NOT_FOUND)
                self.assertIn('channels.json', missing.stderr)
                (repo / 'channels.json').write_text('[1,2]')
                self.assertNotEqual(cli('source-discover', s.root, url).returncode, 0)
            self.assertEqual((s.root / '.apkg/state').read_bytes(), before)
            self.assertEqual(names(s.root), [])


def publish_untrusted(s, where):
    from test_file_channel import publish
    shutil.rmtree(where)
    return publish(s.d / 'src1' / 'p.pkg', where, s.d / 'channel-key', '01' * 16).returncode


class RootState(unittest.TestCase):
    def test_states_of_a_root(self):
        with tempfile.TemporaryDirectory() as d:
            d = Path(d)
            absent = cli('root-status', d / 'none')
            self.assertEqual(absent.returncode, 0, absent.stdout + absent.stderr)
            self.assertEqual(absent.stdout.split('\t')[0], 'absent')
            state(d / 'ready', policy=policy_two())
            ready = json.loads(cli('root-status', d / 'ready', '--json').stdout.split('\nstatus=')[0])
            self.assertEqual((ready['state'], ready['target']), ('ready', TARGET_V11))
            (d / 'bad/.apkg').mkdir(parents=True)
            (d / 'bad/.apkg/state').write_bytes(b'{not json')
            self.assertEqual(cli('root-status', d / 'bad').stdout.split('\t')[0], 'invalid')
            (d / 'old/db').mkdir(parents=True)
            legacy = cli('root-status', d / 'old').stdout.split('\t')[0]
            self.assertIn(legacy, ('legacy', 'absent'))


class Setup(unittest.TestCase):
    def test_setup_initialises_an_absent_drawer_and_adds_the_repository_once(self):
        with tempfile.TemporaryDirectory() as d:
            s, repo = fixture(Path(d))
            fresh = s.d / 'fresh'
            policy = s.d / 'policy.json'
            policy.write_bytes(policy_two())
            with serve(repo) as (url, _):
                preview = cli('setup', fresh, '--target', TARGET_V11, '--policy', policy, '--address', url)
                self.assertNotEqual(preview.returncode, 0)
                self.assertIn('repeat the command with --yes', preview.stderr)
                self.assertFalse((fresh / '.apkg/state').exists())
                done = cli('setup', fresh, '--target', TARGET_V11, '--policy', policy, '--address', url, '--yes')
                self.assertEqual(done.returncode, 0, done.stdout + done.stderr)
                self.assertEqual(body(fresh)['target'], TARGET_V11)
                self.assertEqual(names(fresh), [['Test Packages', CHANNEL, url + '/' + TARGET_V11]])
                state_before = (fresh / '.apkg/state').read_bytes()
                again = cli('setup', fresh, '--policy', policy, '--address', url, '--yes')
                self.assertEqual(again.returncode, 0, again.stdout + again.stderr)
                self.assertEqual((fresh / '.apkg/state').read_bytes(), state_before)
                self.assertEqual(len(names(fresh)), 1)

    def test_setup_leaves_a_damaged_or_customised_drawer_alone(self):
        with tempfile.TemporaryDirectory() as d:
            s, repo = fixture(Path(d))
            policy = s.d / 'policy.json'
            policy.write_bytes(policy_two())
            bad = s.d / 'bad'
            (bad / '.apkg').mkdir(parents=True)
            (bad / '.apkg/state').write_bytes(b'{not json')
            with serve(repo) as (url, _):
                refused = cli('setup', bad, '--policy', policy, '--address', url, '--yes')
                self.assertEqual(refused.returncode, INTEGRITY, refused.stdout + refused.stderr)
                self.assertEqual((bad / '.apkg/state').read_bytes(), b'{not json')
                # A ready drawer keeps its own policy: setup only adds the source.
                custom = body(s.root)['policy']
                done = cli('setup', s.root, '--policy', policy, '--address', url, '--yes')
                self.assertEqual(done.returncode, 0, done.stdout + done.stderr)
                self.assertEqual(body(s.root)['policy'], custom)
                self.assertEqual(len(names(s.root)), 1)


if __name__ == '__main__':
    unittest.main()
