"""Round 3: signing homes and private keys never belong in source packages."""
import io
import json
from pathlib import Path
import sys
import tarfile
import tempfile
import unittest
from unittest.mock import patch
import zipfile

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "scripts"))
import release_stable as release
import source_closure as closure


class ReleaseKeyPrivacyTests(unittest.TestCase):
    def setUp(self):
        temporary = tempfile.TemporaryDirectory()
        self.addCleanup(temporary.cleanup)
        self.root = Path(temporary.name)
        (self.root / "config").mkdir()

    def configure(self, directory):
        record = {"schema_version": 1, "key_id": None, "keyring_directory": directory}
        (self.root / "config/release-signing.json").write_text(json.dumps(record))
        return json.dumps(record).encode()

    def test_closure_refuses_configured_home_relative_and_absolute(self):
        for directory in ("assets/release-gnupg", "assets/../assets/release-gnupg",
                          str(self.root / "assets/release-gnupg")):
            data = {"config/release-signing.json": self.configure(directory),
                    "config/release-sources.json": b"{}", "config/release-policy.json": b"{}",
                    "assets/release-gnupg/private-keys-v1.d/grip.key": b"synthetic secret"}
            for selected in (set(data), {"config/release-signing.json"}):
                with self.subTest(directory=directory, selected=selected), \
                     patch.object(closure, "git_tree", return_value=data), \
                     patch.object(closure, "reader", return_value=data.__getitem__):
                    result = closure.repository_check(self.root, {"archives": {}}, selected=selected)
                    self.assertTrue(any("assets/release-gnupg/private-keys-v1.d/grip.key" in f
                                        for f in result["findings"]), result)

    def archive(self, members):
        # Two container levels ensure scan=False cannot hide a nested key.
        inner = io.BytesIO()
        with zipfile.ZipFile(inner, "w") as archive:
            for name, data in members.items():
                archive.writestr(name, data)
        path = self.root / "source.txz"
        with tarfile.open(path, "w:xz") as archive:
            entry = tarfile.TarInfo("upstream/nested.zip")
            entry.size = len(inner.getvalue())
            archive.addfile(entry, io.BytesIO(inner.getvalue()))
        return path

    def test_source_audit_rejects_private_keys_without_digest_exemptions(self):
        for name, data in (
            ("renamed/private-keys-v1.d/grip.key", b"synthetic binary secret"),
            ("renamed/secring.gpg", b"synthetic legacy secret"),
            ("renamed/backup.txt", b"-----BEGIN PGP PRIVATE KEY BLOCK-----\nsynthetic\n"),
            ("renamed/backup.pem", b"-----BEGIN RSA PRIVATE KEY-----\nsynthetic\n"),
            ("ciukios/.gnupg/pubring.kbx", b"home member"),
            ("ciukios/assets/release-gnupg/pubring.kbx", b"configured home member"),
        ):
            with self.subTest(name=name):
                self.configure("assets/release-gnupg")
                path = self.archive({name: data})
                sha = release.hashlib.sha256(data).hexdigest()
                audit = release.PayloadAudit(self.root, [], {sha}, {sha})
                with self.assertRaisesRegex(release.Refusal, "private.*(key|keyring)"):
                    audit.file(path, "SOURCES/UPSTREAM.TXZ", self.root, scan=False)

    def test_source_audit_rejects_external_configured_home(self):
        self.configure("/external/owner/signing-home")
        audit = release.PayloadAudit(self.root, [], set())
        path = self.archive({"backup/external/owner/signing-home/pubring.kbx": b"home"})
        with self.assertRaisesRegex(release.Refusal, "private.*keyring"):
            audit.file(path, "SOURCES/UPSTREAM.TXZ", self.root, scan=False)

    def test_source_audit_checks_directories_and_link_targets(self):
        self.configure("assets/release-gnupg")
        for kind in (tarfile.DIRTYPE, tarfile.SYMTYPE, tarfile.LNKTYPE):
            path = self.root / "metadata.txz"
            with tarfile.open(path, "w:xz") as archive:
                entry = tarfile.TarInfo("assets/release-gnupg" if kind == tarfile.DIRTYPE else "alias")
                entry.type = kind
                entry.linkname = "assets/release-gnupg/pubring.kbx" if kind != tarfile.DIRTYPE else ""
                archive.addfile(entry)
            with self.subTest(kind=kind), self.assertRaisesRegex(release.Refusal, "private.*keyring"):
                release.PayloadAudit(self.root, [], set()).file(path, "SOURCES/KEYS.TXZ", self.root, scan=False)

    def test_source_private_block_crossing_hash_chunk_boundary(self):
        path = self.root / "large-source.txt"
        path.write_bytes(b"x" * (1024 * 1024 - 10) + b"\n-----BEGIN PGP PRIVATE KEY BLOCK-----\nsynthetic\n")
        with self.assertRaisesRegex(release.Refusal, "private key in source archive"):
            release.PayloadAudit(self.root, [], set()).file(path, "source.txt", self.root, scan=False)

    def test_public_sources_and_public_key_still_pass(self):
        self.configure("assets/release-gnupg")
        path = self.archive({"examples/public.asc": b"-----BEGIN PGP PUBLIC KEY BLOCK-----\npublic\n",
                             "examples/path.txt": b"/home/user/public\n",
                             "tests/key_marker.py": b'key = b"-----BEGIN PGP PRIVATE KEY BLOCK-----\\n"\n'})
        audit = release.PayloadAudit(self.root, [], set())
        audit.file(path, "SOURCES/UPSTREAM.TXZ", self.root, scan=False)
        self.assertEqual(audit.findings, [])
        self.assertEqual(audit.installed, set())


if __name__ == "__main__":
    unittest.main()
