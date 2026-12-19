"""Lead-approved Round 14 exceptions retain exact pins and source identity."""
import hashlib
import io
import json
from pathlib import Path
import sys
import tarfile
import tempfile
import unittest
from unittest.mock import patch
import zipfile

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / 'scripts'))
import release_stable as release

ROOT = Path(__file__).resolve().parents[2]
FRAME = 'tests/host/win32/gdi32/frames/rop16-000.bin'
UTAH = 'third_party/utah-glx-historical/utah-glx_0.0-cvs-20010702.orig.tar.gz'


class Round14Fixtures(unittest.TestCase):
    def setUp(self):
        temporary = tempfile.TemporaryDirectory()
        self.addCleanup(temporary.cleanup)
        self.scratch = Path(temporary.name)
        self.config = json.loads((ROOT / release.PUBLIC_TEST_KEYS).read_text())
        self.row = next((r for r in self.config['compressed_fixtures']
                         if r.get('repository_path') == FRAME), None)
        self.assertIsNotNone(self.row, 'Round 14 repository pin missing')
        self.data = (ROOT / FRAME).read_bytes()

    def audit(self, config=None, **kwargs):
        return release.PayloadAudit(ROOT, [], set(), public_test_keys=(
            self.config if config is None else config), **kwargs)

    def tar(self, members):
        path = self.scratch / 'source.txz'
        with tarfile.open(path, 'w:xz') as archive:
            for name, data in members.items():
                entry = tarfile.TarInfo(name)
                entry.size = len(data)
                archive.addfile(entry, io.BytesIO(data))
        return path

    def test_exact_repository_fixture_direct_and_verified_source_tree(self):
        self.assertEqual(len(self.data), 451)
        self.assertEqual(self.row['member_sha256'], hashlib.sha256(self.data).hexdigest())
        audit = self.audit()
        audit.file(ROOT / FRAME, 'ciukios/' + FRAME, self.scratch,
                   scan=False, repository_path=FRAME)
        source = self.tar({'ciukios/' + FRAME: self.data})
        audit.file(source, 'SOURCES/CIUKIOS.TXZ', self.scratch, scan=False, repository_tree=True)
        self.assertEqual(len(audit.allowlist_hits), 2)
        self.assertTrue(all(h['repository_path'] == FRAME for h in audit.allowlist_hits))
        self.assertEqual(audit.findings, [])

    def test_changed_byte_size_or_path_refused(self):
        for data, identity in ((self.data[:-1] + bytes([self.data[-1] ^ 1]), FRAME),
                               (self.data + b'x', FRAME),
                               (self.data, 'tests/host/win32/gdi32/frames/other.bin')):
            path = self.scratch / 'frame.bin'
            path.write_bytes(data)
            with self.subTest(size=len(data), identity=identity), self.assertRaisesRegex(
                    release.Refusal, 'unreadable compressed archive'):
                self.audit().file(path, identity, self.scratch, scan=False, repository_path=identity)

    def test_each_repository_pin_is_required(self):
        for field, value in (('member_sha256', '0' * 64), ('size', 452),
                             ('repository_path', 'tests/other.bin')):
            config = dict(self.config, compressed_fixtures=[dict(self.row, **{field: value})])
            with self.subTest(field=field), self.assertRaisesRegex(release.Refusal, 'unreadable compressed archive'):
                self.audit(config).file(ROOT / FRAME, FRAME, self.scratch, scan=False, repository_path=FRAME)

    def test_untracked_identity_never_grants_exception(self):
        # Simulate the built tree not containing the otherwise exactly pinned path.
        with patch.object(release, 'source_files', return_value={'ciukios/tests/other.bin': ('100644', 'oid')}):
            with self.assertRaisesRegex(release.Refusal, 'unreadable compressed archive'):
                self.audit().file(ROOT / FRAME, FRAME, self.scratch, scan=False, repository_path=FRAME)
        with self.assertRaisesRegex(release.Refusal, 'unreadable compressed archive'):
            self.audit(repository_sources=set()).file(ROOT / FRAME, FRAME, self.scratch,
                                                      scan=False, repository_path=FRAME)

    def test_archive_members_and_installed_bytes_never_get_repository_identity(self):
        source = self.tar({'ciukios/' + FRAME: self.data})
        with self.assertRaisesRegex(release.Refusal, 'unreadable compressed archive'):
            self.audit().file(source, 'upstream.txz', self.scratch, scan=False)
        nested = io.BytesIO()
        with zipfile.ZipFile(nested, 'w') as archive:
            archive.writestr('ciukios/' + FRAME, self.data)
        source = self.tar({'ciukios/tests/nested.zip': nested.getvalue()})
        with self.assertRaisesRegex(release.Refusal, 'unreadable compressed archive'):
            self.audit().file(source, 'SOURCES/CIUKIOS.TXZ', self.scratch, scan=False, repository_tree=True)
        with self.assertRaisesRegex(release.Refusal, 'unreadable compressed archive'):
            self.audit().file(ROOT / FRAME, FRAME, self.scratch, repository_path=FRAME)
        with self.assertRaisesRegex(release.Refusal, 'unreadable compressed archive'):
            self.audit({'schema_version': 1, 'keys': []}).file(
                ROOT / FRAME, FRAME, self.scratch, scan=False, repository_path=FRAME)

    def test_repository_schema_excludes_archives_keys_and_non_tests(self):
        for name in ('assets/frame.bin', 'tests/../frame.bin', '/tests/frame.bin',
                     'tests/source.TXZ', 'tests/source.zip', 'tests/source.lzma',
                     'tests/source.7z', 'tests/source.tar.gz', 'tests/fixture.KEY',
                     'tests/fixture.pem', 'tests/fixture.gpg', 'tests/id_rsa',
                     'tests/test_host_key'):
            with self.subTest(name=name), self.assertRaises(release.Refusal):
                self.audit(dict(self.config, compressed_fixtures=[dict(self.row, repository_path=name)]))
        for change in ({'size': True}, {'size': 0}, {'member_sha256': 'bad'},
                       {'provenance': ''}, {'archive_sha256': '0' * 64}, {'member': 'foo'}):
            with self.subTest(change=change), self.assertRaises(release.Refusal):
                self.audit(dict(self.config, compressed_fixtures=[dict(self.row, **change)]))

    def test_exact_repository_exception_preserves_private_key_guards(self):
        data = self.data + b'\n-----BEGIN RSA PRIVATE KEY-----\n'
        path = self.scratch / 'frame.bin'
        path.write_bytes(data)
        row = dict(self.row, member_sha256=release.digest(path), size=len(data))
        audit = self.audit(dict(self.config, compressed_fixtures=[row]))
        with self.assertRaisesRegex(release.Refusal, 'private key'):
            audit.file(path, FRAME, self.scratch, scan=False, repository_path=FRAME)
        self.assertEqual(audit.allowlist_hits, [])

    def test_real_utah_members_have_exact_upstream_pins(self):
        rows = [r for r in self.config['compressed_fixtures'] if r.get('member', '').startswith('utah-glx-')]
        self.assertEqual(len(rows), 13)
        # fx-rcpkg adds one generated-image row to the 32 earlier fixtures;
        # fx-relaudit round 2 adds six explicit pinned-payload volume rows.
        volume = [r for r in self.config['compressed_fixtures'] if 'volume_path' in r]
        self.assertEqual(len(self.config['compressed_fixtures']) - len(volume), 33)
        self.assertEqual(len(volume), 6)
        pin = json.loads((ROOT / 'third_party/utah-glx-historical/UPSTREAM.json').read_text())['archives'][0]['sha256']
        self.assertEqual({r['archive_sha256'] for r in rows}, {pin})
        path = ROOT / UTAH
        self.assertEqual(release.digest(path), pin)
        with tarfile.open(path) as archive:
            for row in rows:
                data = archive.extractfile(row['member']).read()
                self.assertEqual(len(data), row['size'])
                self.assertEqual(hashlib.sha256(data).hexdigest(), row['member_sha256'])
                fixture = self.scratch / 'member'
                fixture.write_bytes(data)
                audit = self.audit()
                audit.file(fixture, row['member'], self.scratch, depth=1, scan=False, container_sha=pin)
                self.assertEqual(audit.allowlist_hits, [dict(row, path=row['member'])])
                for field, value in (('member_sha256', '0' * 64), ('size', row['size'] + 1),
                                     ('archive_sha256', '0' * 64), ('member', row['member'] + 'x')):
                    with self.subTest(member=row['member'], field=field), self.assertRaisesRegex(
                            release.Refusal, 'unreadable compressed archive'):
                        self.audit(dict(self.config, compressed_fixtures=[dict(row, **{field: value})])).file(
                            fixture, row['member'], self.scratch, depth=1, scan=False, container_sha=pin)
        audit = self.audit()
        audit.file(path, 'SOURCES/UTAH.TGZ', self.scratch, scan=False)
        self.assertEqual(len(audit.allowlist_hits), 13)
        self.assertEqual(audit.findings, [])


if __name__ == '__main__':
    unittest.main()
