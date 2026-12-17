"""fx-updatedist round 2: the update host of scripts/test/https_fixture.py, the server side of the QEMU case
"CiukiOS Update by host name" (build/codex/updatedist-qemu.md). A per-run synthetic CA (the test anchor) signs
a ciukios.com leaf that the TLS listener presents for that SNI only; /updates/ serves a release tree with
single byte ranges (RFC 9110 14.1.2, 14.2, 14.4, 15.5.17) and can cut the first whole download of a package,
which the client then resumes with 206. Loopback only, no QEMU.
SPDX-License-Identifier: GPL-2.0-only"""
import http.client
import os
from pathlib import Path
import shutil
import socket
import ssl
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / 'scripts/test'))
import https_fixture  # noqa: E402

CERTS = ROOT / 'tests/suites/fixtures/f6-browser'
OUT = ROOT / 'build/host'


@unittest.skipUnless(shutil.which('openssl'), 'needs openssl')
class UpdateHostTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        OUT.mkdir(parents=True, exist_ok=True)
        cls.dir = Path(tempfile.mkdtemp(prefix='update-fixture-', dir=OUT))
        cls.certs = cls.dir / 'certs'
        cls.ca_id = https_fixture.update_certificates(cls.certs)
        cls.tree = cls.dir / 'updates'
        (cls.tree / 'qemu/packages').mkdir(parents=True)
        (cls.tree / 'qemu/feed.txt').write_bytes(b'format=1\nchannel=qemu\n')
        cls.package = bytes((i * 7 + 3) & 255 for i in range(200_000))
        (cls.tree / 'qemu/packages/p.cup').write_bytes(cls.package)
        (cls.tree / 'qemu/packages/q.cup').write_bytes(cls.package[:150_000])
        (cls.tree / 'qemu/empty.txt').write_bytes(b'')
        (cls.tree / 'qemu/.hidden').write_bytes(b'x')
        (cls.dir / 'outside.txt').write_bytes(b'secret')
        os.symlink(cls.dir / 'outside.txt', cls.tree / 'qemu/link.txt')
        cls.fixture = https_fixture.FixtureServer(CERTS, updates=cls.tree, update_certs=cls.certs,
                                                  update_cut=70_000).start()
        cls.trusting = ssl.create_default_context(cafile=str(cls.certs / 'ca.pem'))

    @classmethod
    def tearDownClass(cls):
        cls.fixture.stop()
        shutil.rmtree(cls.dir, ignore_errors=True)

    def get(self, path, headers=None, host='ciukios.com', context=None, method='GET'):
        raw = socket.create_connection(('127.0.0.1', self.fixture.https_port), timeout=10)
        tls = (context or self.trusting).wrap_socket(raw, server_hostname=host)
        try:
            connection = http.client.HTTPConnection(host)
            connection.sock = tls
            connection.request(method, path, headers={'Host': host, **(headers or {})})
            response = connection.getresponse()
            try:
                body = response.read()
            except http.client.IncompleteRead as cut:
                body = cut.partial
            return response.status, dict(response.getheaders()), body
        finally:
            tls.close()

    def test_anchor_and_server_name(self):
        self.assertRegex(self.ca_id, r'^[0-9a-f]{64}$')
        der = (self.certs / 'FIXTURE.CER').read_bytes()
        self.assertEqual(der, ssl.PEM_cert_to_DER_cert((self.certs / 'ca.pem').read_text()))
        status, headers, body = self.get('/updates/qemu/feed.txt')
        self.assertEqual((status, body, headers['Accept-Ranges']), (200, b'format=1\nchannel=qemu\n', 'bytes'))
        self.assertEqual(headers['Content-Type'], 'text/plain; charset=utf-8')
        with self.assertRaises(ssl.SSLCertVerificationError):        # not a public root
            self.get('/updates/qemu/feed.txt', context=ssl.create_default_context())
        f6 = ssl.create_default_context(cafile=str(CERTS / 'ca.pem'))
        with self.assertRaises(ssl.SSLCertVerificationError):        # the f6 browser CA does not vouch for it
            self.get('/updates/qemu/feed.txt', context=f6)
        self.assertEqual(self.get('/page', host='fixture.test', context=f6)[0], 200)   # f6 names unchanged
        with self.assertRaises(ssl.SSLCertVerificationError):        # any other name: the self-signed certificate
            self.get('/updates/qemu/feed.txt', host='updates.ciukios.com')

    def test_ranges(self):
        size = len(self.package)
        cases = {
            'bytes=0-9': (206, 0, 9), 'bytes=100-': (206, 100, size - 1), 'bytes=-5': (206, size - 5, size - 1),
            'bytes=-999999': (206, 0, size - 1), 'bytes=199990-300000': (206, 199990, size - 1),
            'bytes = 10 - 19': (206, 10, 19),
        }
        for asked, (code, first, last) in cases.items():
            with self.subTest(range=asked):
                status, headers, body = self.get('/updates/qemu/packages/p.cup', {'Range': asked})
                self.assertEqual(status, code)
                self.assertEqual(headers['Content-Range'], 'bytes %d-%d/%d' % (first, last, size))
                self.assertEqual((int(headers['Content-Length']), body), (last - first + 1, self.package[first:last + 1]))
        for asked in ('bytes=%d-' % size, 'bytes=-0', 'bytes=999999-'):
            with self.subTest(range=asked):
                status, headers, body = self.get('/updates/qemu/packages/p.cup', {'Range': asked})
                self.assertEqual((status, headers['Content-Range'], body), (416, 'bytes */%d' % size, b''))
        for asked in ('bytes=0-1,5-6', 'bytes=9-3', 'items=0-1', 'bytes=-', 'bytes=x-1'):   # ignored: whole file
            with self.subTest(range=asked):
                status, headers, body = self.get('/updates/qemu/feed.txt', {'Range': asked})
                self.assertEqual((status, 'Content-Range' in headers, body), (200, False, b'format=1\nchannel=qemu\n'))
        status, headers, body = self.get('/updates/qemu/empty.txt', {'Range': 'bytes=0-'})
        self.assertEqual((status, body, headers['Content-Length']), (200, b'', '0'))
        status, headers, body = self.get('/updates/qemu/feed.txt', method='HEAD')
        self.assertEqual((status, headers['Content-Length'], body), (200, '22', b''))

    def test_refused_paths(self):
        for path in ('/updates/', '/updates/qemu', '/updates/qemu/', '/updates/qemu/../../outside.txt',
                     '/updates/qemu/%2e%2e/%2e%2e/outside.txt', '/updates/qemu/.hidden', '/updates/qemu/link.txt',
                     '/updates/qemu//feed.txt', '/updates/qemu/packages\\p.cup', '/updates/qemu/none.cup'):
            with self.subTest(path=path):
                self.assertEqual(self.get(path)[0], 404)

    def test_interrupted_package_resumes(self):
        """The first whole GET of a package stops at the cut; the rest arrives as one 206 range."""
        status, headers, first = self.get('/updates/qemu/packages/q.cup')
        size = 150_000
        self.assertEqual((status, int(headers['Content-Length']), len(first)), (200, size, 70_000))
        status, headers, rest = self.get('/updates/qemu/packages/q.cup', {'Range': 'bytes=%d-' % len(first)})
        self.assertEqual((status, headers['Content-Range']), (206, 'bytes 70000-149999/150000'))
        self.assertEqual(first + rest, self.package[:size])
        status, _, again = self.get('/updates/qemu/packages/q.cup')      # cut once per package
        self.assertEqual((status, again), (200, self.package[:size]))
        records = [r for r in self.fixture.snapshot()['requests'] if r.get('update') == 'qemu/packages/q.cup']
        self.assertEqual([(r['status'], r['bytes'], r['cut'], r['sni']) for r in records],
                         [(200, 70_000, True, 'ciukios.com'), (206, 80_000, False, 'ciukios.com'),
                          (200, size, False, 'ciukios.com')])

    def test_helpers(self):
        self.assertIsNone(https_fixture.byte_range(None, 10))
        self.assertIsNone(https_fixture.byte_range('bytes=0-', 0))
        self.assertEqual(https_fixture.byte_range('bytes=0-', 10), (0, 9))
        self.assertEqual(https_fixture.byte_range('bytes=10-', 10), 'unsatisfiable')
        self.assertIsNone(https_fixture.byte_range('bytes=' + '9' * 19 + '-', 10))   # longer than 18 digits
        with self.assertRaises(ValueError):
            https_fixture.FixtureServer(CERTS, updates=self.tree)          # the update host needs its certificates
        with self.assertRaises(ValueError):
            https_fixture.FixtureServer(CERTS, updates=self.tree, update_certs=self.certs, update_cut=0)


if __name__ == '__main__':
    unittest.main()
