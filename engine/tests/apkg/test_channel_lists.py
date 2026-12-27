# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Tomasz Staniak
"""One channel with two lists: "current" for apkg 1.0 and "current-1.1",
which has the Testing and Experimental releases too and is read first."""
import http.server
import tempfile
import threading
import unittest
from pathlib import Path
from support import *
from test_channel import CHANNEL
from test_file_channel import publish
from test_sources import Sources, cli, confirmed

FULL = 'current-1.1'


class Lists(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.addCleanup(self.tmp.cleanup)
        self.s = Sources(Path(self.tmp.name))
        self.main, self.root = self.s.main, self.s.root
        self.answer, self.asked = None, []
        self.release('12.0')
        test = self

        class Handler(http.server.SimpleHTTPRequestHandler):
            def __init__(self, *a):
                super().__init__(*a, directory=str(test.main))

            def log_message(self, *a):
                pass

            def do_GET(self):
                test.asked.append(self.path)
                missing = not (test.main / self.path.lstrip('/')).exists()
                if test.answer == 500 and self.path == '/' + FULL or test.answer == 403 and missing:
                    return self.send_error(test.answer)
                if test.answer == 200 and missing:
                    page = b'<html>' + b'not here ' * 40
                    self.send_response(200)
                    self.send_header('Content-Length', str(len(page)))
                    self.end_headers()
                    return self.wfile.write(page)
                super().do_GET()
        server = http.server.ThreadingHTTPServer(('127.0.0.1', 0), Handler)
        threading.Thread(target=server.serve_forever, kwargs=dict(poll_interval=0.02), daemon=True).start()
        self.addCleanup(server.server_close)
        self.addCleanup(server.shutdown)
        self.url = f'http://127.0.0.1:{server.server_port}'

    def release(self, version, maturity=None):
        """An Experimental one goes to the full list alone, as mkchannel.py
        makes it; any other to both."""
        full = self.main / FULL
        before = (self.main / 'current').read_bytes() if (self.main / 'current').exists() else None
        if full.exists():
            (self.main / 'current').write_bytes(full.read_bytes())
            full.unlink()
        self.s.offer(self.main, 'owb', version, version.encode(), maturity=maturity)
        if maturity:
            (self.main / 'current').replace(full)
            (self.main / 'current').write_bytes(before)

    def add(self, where):
        r = confirmed('source-add', self.root, 'main', where, CHANNEL)
        self.assertEqual(r.returncode, 0, r.stdout + r.stderr)

    def run_(self, *args, code=0):
        r = cli('--root', self.root, '--plain', *args)
        self.assertEqual(r.returncode, code, r.stdout + r.stderr)
        return r.stdout + r.stderr

    def program(self):
        return (self.root / 'owb/program').read_bytes()

    def test_the_full_list_is_read_from_a_drawer_and_an_address(self):
        for n, where in enumerate((self.main, self.url)):
            with self.subTest(where=where):
                if n:
                    self.setUp()
                    where = self.url
                self.add(where)
                self.run_('update')
                self.assertNotIn('Experimental', self.run_('show', 'owb'))
                # The source as it is configured finds the new list by itself.
                self.release('13.0', 'experimental')
                self.run_('update')
                self.assertIn('13.0, Experimental', self.run_('show', 'owb'))
                self.run_('install', 'owb')
                self.assertEqual(self.program(), b'12.0')
                self.run_('upgrade', '--experimental', 'owb')
                self.assertEqual(self.program(), b'13.0')

    def test_a_list_that_is_gone_is_no_way_back(self):
        self.release('13.0', 'experimental')
        self.add(self.url)
        self.run_('update')
        self.run_('install', '--experimental', 'owb')
        (self.main / FULL).unlink()
        before = (self.root / '.apkg/state').read_bytes()
        self.assertIn('main: refused', self.run_('update'))
        self.assertEqual((self.root / '.apkg/state').read_bytes(), before)
        self.assertEqual(self.program(), b'13.0')

    def test_a_server_without_it_is_read_as_before(self):
        self.add(self.url)
        for answer in (None, 403, 200):
            with self.subTest(answer=answer):
                self.answer = answer
                del self.asked[:]
                self.run_('update')
                self.assertEqual(self.asked[:2], ['/' + FULL, '/current'])
                self.assertIn('12.0', self.run_('show', 'owb'))

    def test_a_server_that_failed_is_not_one_without_it(self):
        self.release('13.0', 'experimental')
        self.add(self.url)
        self.answer = 500
        del self.asked[:]
        self.assertIn('main: could not be reached', self.run_('update', code=10))
        self.assertNotIn('/current', self.asked)

    def test_the_tool_for_one_list_leaves_such_a_channel_alone(self):
        self.release('13.0', 'experimental')
        before = (self.main / 'current').read_bytes()
        r = publish(self.s.d / 'src1/p.pkg', self.main, self.s.d / 'channel-key', CHANNEL)
        self.assertNotEqual(r.returncode, 0)
        self.assertIn('mkchannel.py', r.stdout + r.stderr)
        self.assertEqual((self.main / 'current').read_bytes(), before)


if __name__ == '__main__':
    unittest.main()
