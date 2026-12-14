"""Round 3: signing homes and private keys never belong in source packages."""
import bz2
import gzip
import io
import json
import lzma
import os
from pathlib import Path
import shutil
import socket
import subprocess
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

    def assert_binary_key_refused(self, data):
        # A tracked file has no special extension; archive members use the
        # same guard. Public-content hash exemptions must never hide a key.
        path = self.root / "backup.dat"
        path.write_bytes(data)
        sha = release.hashlib.sha256(data).hexdigest()
        for source, name in ((path, "assets/backup.dat"),
                             (self.archive({"renamed/backup.dat": data}), "source.txz")):
            with self.subTest(name=name), self.assertRaisesRegex(release.Refusal, "private key"):
                release.PayloadAudit(self.root, [], {sha}, {sha}).file(source, name, self.root, scan=False)

    def test_binary_secret_key_and_subkey_packets_old_and_new(self):
        for tag in (5, 7):
            packets = [bytes([0xc0 | tag, 1, 4])]
            for kind, length in ((0, b"\x01"), (1, b"\0\x01"),
                                 (2, b"\0\0\0\x01"), (3, b"")):
                packets.append(bytes([0x80 | (tag << 2) | kind]) + length + b"\x04")
            for packet in packets:
                with self.subTest(packet=packet.hex()):
                    self.assert_binary_key_refused(packet)

    def test_secret_subkey_after_public_packets_and_partial_lengths(self):
        secret = b"\xc7\x01\x04"
        prefixes = (b"\xc6\x01\x04", b"\x98\x01\x04",
                    b"\xc6\xc0\0" + b"x" * 192,
                    b"\xc6\xff\0\0\0\x01x",
                    b"\xc6\xe9" + b"x" * 512 + b"\x01x")
        for prefix in prefixes:
            with self.subTest(prefix=prefix[:6].hex()):
                self.assert_binary_key_refused(prefix + secret)

    @unittest.skipUnless(shutil.which("gpg") and shutil.which("gpgconf"), "GnuPG tools unavailable")
    def test_real_binary_secret_export_is_refused_and_public_export_passes(self):
        # Only an isolated disposable GNUPGHOME is used, never the owner's.
        with tempfile.TemporaryDirectory(prefix="ciuki-key-") as temporary:
            home = Path(temporary)
            home.chmod(0o700)
            with socket.socket(socket.AF_UNIX) as probe:
                try:
                    probe.bind(str(home / "probe"))
                except PermissionError as error:
                    self.skipTest(f"GnuPG agent Unix socket denied by sandbox: {error}")
            args = ["gpg", "--homedir", str(home), "--batch", "--pinentry-mode", "loopback", "--passphrase", ""]
            def gpg(*options):
                return subprocess.run([*args, *options], check=True, capture_output=True,
                                      stdin=subprocess.DEVNULL, env=dict(os.environ, GNUPGHOME=str(home))).stdout
            try:
                gpg("--quick-generate-key", "CiukiOS disposable privacy test", "rsa2048", "sign", "1d")
                self.assert_binary_key_refused(gpg("--export-secret-keys"))
                public = self.root / "public.gpg"
                public.write_bytes(gpg("--export"))
                release.PayloadAudit(self.root, [], set()).file(public, "public.gpg", self.root, scan=False)
            finally:
                subprocess.run(["gpgconf", "--homedir", str(home), "--kill", "gpg-agent"],
                               check=True, capture_output=True)

    def test_tbz_aliases_are_audited_recursively(self):
        for suffix in (".tbz", ".TBZ", ".tbz2", ".TbZ2"):
            for name, data in (("private-keys-v1.d/grip.key", b"private"),
                               ("backup.dat", b"\xc5\x01\x04")):
                path = self.root / ("backup" + suffix)
                with tarfile.open(path, "w:bz2") as archive:
                    entry = tarfile.TarInfo(name)
                    entry.size = len(data)
                    archive.addfile(entry, io.BytesIO(data))
                # The .tbz itself is also nested inside a source archive.
                for source in (path, self.archive({path.name: path.read_bytes()})):
                    with self.subTest(suffix=suffix, name=name), self.assertRaisesRegex(release.Refusal, "private.*key"):
                        release.PayloadAudit(self.root, [], set()).file(source, source.name, self.root, scan=False)

    def test_unopenable_archive_members_are_refused(self):
        for name in ("broken.zip", "broken.TBZ", "broken.gz", "unknown.7z", "unknown.rar", "unknown.tar.zst"):
            with self.subTest(name=name), self.assertRaisesRegex(release.Refusal, "archive"):
                path = self.archive({name: b"not a supported archive"})
                release.PayloadAudit(self.root, [], set()).file(path, "source.txz", self.root, scan=False)
        for data in (b"7z\xbc\xaf\x27\x1c", b"Rar!\x1a\x07\0", b"MSCF", b"!<arch>\n"):
            with self.subTest(magic=data.hex()), self.assertRaisesRegex(release.Refusal, "unsupported archive"):
                path = self.archive({"renamed.dat": data})
                release.PayloadAudit(self.root, [], set()).file(path, "source.txz", self.root, scan=False)

    def test_supported_archives_and_renamed_tar_are_opened(self):
        for mode, suffixes in (("w", (".tar", "")), ("w:gz", (".tar.gz", ".tgz")),
                               ("w:bz2", (".tar.bz2", ".tbz", ".tbz2")),
                               ("w:xz", (".tar.xz", ".txz"))):
            for suffix in suffixes:
                path = self.root / ("container" + suffix)
                with tarfile.open(path, mode) as archive:
                    entry = tarfile.TarInfo("public.txt")
                    entry.size = 6
                    archive.addfile(entry, io.BytesIO(b"public"))
                audit = release.PayloadAudit(self.root, [], set())
                with self.subTest(suffix=suffix):
                    audit.file(path, path.name, self.root)
                    self.assertIn(release.hashlib.sha256(b"public").hexdigest(), audit.installed)

    def test_public_binary_packets_and_unrelated_binary_pass(self):
        for data in (b"\xc6\x01\x04\xcd\x04user", b"\x98\x01\x04",
                     b"\x89PNG\r\n\x1a\n" + b"x" * 20553 + b"\xc5\x01\x04",
                     b"\xc6\xff\xff\xff\xff\xff", b"\xc6\xc0", b""):
            path = self.root / "public.dat"
            path.write_bytes(data)
            with self.subTest(prefix=data[:8].hex()):
                release.PayloadAudit(self.root, [], set()).file(path, "public.dat", self.root, scan=False)

    def test_single_file_compression_preserves_public_data_and_checks_secrets(self):
        for suffix, compress in ((".gz", gzip.compress), (".bz2", bz2.compress), (".xz", lzma.compress)):
            for name in ("source.diff" + suffix, "renamed.dat"):
                path = self.root / name
                path.write_bytes(compress(b"public patch"))
                audit = release.PayloadAudit(self.root, [], set())
                audit.file(path, name, self.root)
                self.assertIn(release.hashlib.sha256(b"public patch").hexdigest(), audit.installed)
                path.write_bytes(compress(b"\xc5\x01\x04"))
                with self.subTest(suffix=suffix, name=name), self.assertRaisesRegex(release.Refusal, "private key"):
                    release.PayloadAudit(self.root, [], set()).file(path, name, self.root, scan=False)

    def test_private_key_directory_itself_is_refused(self):
        path = self.root / "metadata.tbz"
        with tarfile.open(path, "w:bz2") as archive:
            entry = tarfile.TarInfo("backup/private-keys-v1.d")
            entry.type = tarfile.DIRTYPE
            archive.addfile(entry)
        with self.assertRaisesRegex(release.Refusal, "private.*key"):
            release.PayloadAudit(self.root, [], set()).file(path, path.name, self.root, scan=False)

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
