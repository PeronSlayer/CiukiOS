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
import struct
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


# Structurally complete, deliberately tiny RSA fixture; no real key is kept.
def mpi(value):
    bits = value.bit_length()
    return bits.to_bytes(2, "big") + value.to_bytes((bits + 7) // 8, "big")


def key_body(version=4, algorithm=1):
    if algorithm in (1, 2, 3):
        public, secret = mpi(3233) + mpi(17), b"".join(mpi(n) for n in (2753, 53, 61, 38))
    elif algorithm in (16, 17):
        public = mpi(23) * (3 if algorithm == 16 else 4)
        secret = mpi(5)
    elif algorithm in (18, 19, 22):
        public = b"\x03\x2b\x65\x70" + mpi(0x401122)
        if algorithm == 18:
            public += b"\x03\x01\x08\x07"
        secret = mpi(42)
    else:
        size = {25: 32, 26: 56, 27: 32, 28: 57}[algorithm]
        public, secret = b"p" * size, b"s" * size
    return (bytes([version]) + b"\x65\x00\x00\x00" + bytes([algorithm])
            + (len(public).to_bytes(4, "big") if version == 6 else b"") + public + b"\0" + secret
            + ((sum(secret) % 65536).to_bytes(2, "big") if version == 4 else b""))


def secret_packet(tag=5):
    body = key_body()
    return bytes([0xc0 | tag, len(body)]) + body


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
                # fx-relaudit round 2: the allowed host text is keyed by exact
                # label; even an exact allowance never hides a key.
                allowed = {"sources/upstream.txz": sha, name.casefold(): sha}
                audit = release.PayloadAudit(self.root, [], {sha}, allowed)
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
                allowed = {name.casefold(): sha, "renamed/backup.dat": sha}
                release.PayloadAudit(self.root, [], {sha}, allowed).file(source, name, self.root, scan=False)

    def test_binary_secret_key_and_subkey_packets_old_and_new(self):
        for tag in (5, 7):
            body = key_body()
            packets = [bytes([0xc0 | tag, len(body)]) + body]
            for kind, length in ((0, len(body).to_bytes(1, "big")), (1, len(body).to_bytes(2, "big")),
                                 (2, len(body).to_bytes(4, "big")), (3, b"")):
                packets.append(bytes([0x80 | (tag << 2) | kind]) + length + body)
            for packet in packets:
                with self.subTest(packet=packet.hex()):
                    self.assert_binary_key_refused(packet)

    def test_secret_subkey_after_public_packets_and_partial_lengths(self):
        secret = secret_packet(7)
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
                               ("backup.dat", secret_packet())):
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
        for name, data in (("broken.zip", b"PK\x03\x04broken"), ("broken.TBZ", b"BZh9broken"),
                           ("broken.gz", b"\x1f\x8bbroken"), ("unknown.7z", b"7z\xbc\xaf\x27\x1c"),
                           ("unknown.rar", b"Rar!\x1a\x07"), ("unknown.tar.zst", b"\x28\xb5\x2f\xfd"),
                           ("broken.tar", b"x" * 257 + b"ustar" + b"x" * 250)):
            with self.subTest(name=name), self.assertRaisesRegex(release.Refusal, "archive"):
                path = self.archive({name: data})
                release.PayloadAudit(self.root, [], set()).file(path, "source.txz", self.root, scan=False)
        # fx-relaudit: a bare cabinet or ar signature is refused by its reader.
        for data, refusal in ((b"7z\xbc\xaf\x27\x1c", "unsupported archive"),
                              (b"Rar!\x1a\x07\0", "unsupported archive"),
                              (b"MSCF", "unreadable cabinet archive"), (b"!<arch>\n", "empty ar archive")):
            with self.subTest(magic=data.hex()), self.assertRaisesRegex(release.Refusal, refusal):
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
                     b"\x89PNG\r\n\x1a\n" + b"x" * 20553 + secret_packet(),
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
                path.write_bytes(compress(secret_packet()))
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

    def test_round6_real_tracked_rasters_are_not_secret_keys(self):
        root = Path(__file__).resolve().parents[2]
        names = subprocess.check_output(
            ["git", "ls-files", "tests/host/win32/gdi32/frames/*.bin"], cwd=root, text=True).splitlines()
        negatives = []
        for name in names:
            path = root / name
            with path.open("rb") as stream:
                first = stream.read(1)[0]
            tag = first & 63 if first & 64 else (first >> 2) & 15
            if first & 128 and tag in (5, 7):
                negatives.append(name)
        self.assertEqual(len(negatives), 32)
        self.assertIn("tests/host/win32/gdi32/frames/rop-018.bin", negatives)
        audit = release.PayloadAudit(root, [], set())
        # Audit the tracked files themselves; no copied/edited raster fixtures.
        for name in negatives:
            with self.subTest(name=name):
                audit.file(root / name, name, self.root, scan=False)
        self.assertEqual(audit.findings, [])

    def test_round6_malformed_secret_headers_and_bodies_are_not_keys(self):
        valid = secret_packet()
        body = key_body()
        malformed = [bytes([tag]) for tag in (0x94, 0x95, 0x96, 0xc5, 0xc7)]
        malformed += [valid[:n] for n in range(1, len(valid))]
        malformed += [b"\xc5\xff\xff\xff\xff\xff", b"\xc5\xc0", b"\x96\0\0", b"\xc5\x01\x04"]
        # Round 13 refuses forbidden partial framing once public fields
        # identify the key, without requiring the complete secret body.
        with self.assertRaisesRegex(release.Refusal, "partial-length OpenPGP key"):
            release.binary_secret_key(io.BytesIO(b"\xc5\xe9" + body))
        for offset, value in ((0, 3), (0, 5), (5, 0), (5, 99), (5, 20)):
            changed = bytearray(body)
            changed[offset] = value
            malformed.append(bytes([0xc5, len(changed)]) + changed)
        malformed += [bytes([0xc5, len(body)]) + body[:-1] + bytes([body[-1] ^ 1]),
                      bytes([0xc5, len(body) + 1]) + body + b"x"]
        for data in malformed:
            with self.subTest(prefix=data[:12].hex(), size=len(data)):
                self.assertFalse(release.binary_secret_key(io.BytesIO(data)))

    def test_round6_480_secret_packet_probes(self):
        bodies = [key_body(v, a) for v, a in
                  ((4, 1), (6, 1), (4, 16), (4, 17), (4, 18),
                   (4, 19), (4, 22), (6, 25), (6, 27), (6, 28))]
        probes = 0
        for tag in (5, 7):
            for body in bodies:
                packets = [bytes([0x80 | tag << 2 | kind])
                           + (len(body).to_bytes(1 << kind, "big") if kind != 3 else b"") + body
                           for kind in range(4)]
                modern = bytes([0xc0 | tag, len(body)]) + body
                packets += [modern, bytes([0xc0 | tag, 255]) + len(body).to_bytes(4, "big") + body,
                            b"\xc6\x01\x04" + modern,
                            b"\xc6\xe9" + b"x" * 512 + b"\x01x" + modern]
                for packet in packets:
                    direct = self.root / "probe.bin"
                    direct.write_bytes(packet)
                    zipped = self.root / "probe.zip"
                    with zipfile.ZipFile(zipped, "w") as archive:
                        archive.writestr("probe.bin", packet)
                    nested = self.archive({"probe.bin": packet})
                    for path in (direct, zipped, nested):
                        probes += 1
                        with self.subTest(probe=probes, tag=tag, algorithm=body[5]), \
                             self.assertRaisesRegex(release.Refusal, "private key|partial-length OpenPGP key"):
                            release.PayloadAudit(self.root, [], set()).file(path, path.name, self.root, scan=False)
        self.assertEqual(probes, 480)

    def test_round6_encrypted_keys_and_two_octet_lengths(self):
        # v4 RSA public part, iterated SHA256 S2K, AES256 IV and ciphertext.
        public = key_body()[:13]
        parameters = b"\x09\x03\x08" + b"salt1234" + b"\x60" + b"v" * 16
        for usage in (254, 255):
            body = public + bytes([usage]) + parameters + b"c" * 220
            length = len(body) - 192
            packet = bytes([0xc5, 192 + (length >> 8), length & 255]) + body
            self.assertTrue(release.binary_secret_key(io.BytesIO(packet)))
        # v6 parameters have both cumulative and S2K-specific byte counts.
        public6 = key_body(6, 27)[:42]
        parameters6 = b"\x09\x0b\x03\x08" + b"salt1234" + b"\x60" + b"v" * 16
        body = public6 + bytes([254, len(parameters6)]) + parameters6 + b"c" * 52
        self.assertTrue(release.binary_secret_key(io.BytesIO(bytes([0xc5, len(body)]) + body)))
        for changed in (body[:-40], body[:43] + b"\x01" + body[44:]):
            self.assertFalse(release.binary_secret_key(io.BytesIO(bytes([0xc5, len(changed)]) + changed)))

    def test_round6_debug_script_suffix_is_not_an_archive(self):
        root = Path(__file__).resolve().parents[2]
        with tarfile.open(root / "third_party/jemm/source-e96bb6bb.tar.gz") as upstream:
            members = [m for m in upstream if m.name.upper().endswith("/TEST0C.DEB")]
            self.assertEqual(len(members), 1)
            data = upstream.extractfile(members[0]).read()
        self.assertEqual(len(data), 62)
        for name in ("TEST0C.DEB", "plain.TBZ", "plain.tar", "plain.zip", "plain.7z"):
            path = self.archive({name: data})
            release.PayloadAudit(self.root, [], set()).file(path, "source.txz", self.root, scan=False)
        # An actual ar container is read by content with or without a .deb
        # name (fx-relaudit): a damaged one is refused either way.
        for name in ("TEST0C.DEB", "opaque.bin"):
            path = self.archive({name: b"!<arch>\n" + b"x" * 64})
            with self.assertRaisesRegex(release.Refusal, "invalid ar member header"):
                release.PayloadAudit(self.root, [], set()).file(path, "source.txz", self.root, scan=False)

    def test_round6_public_test_key_requires_exact_container_member_and_bytes(self):
        data = b"-----BEGIN RSA PRIVATE KEY-----\npublic upstream test vector\n"
        member = "upstream/tests/test.key"
        path = self.root / "upstream.zip"
        with zipfile.ZipFile(path, "w") as archive:
            archive.writestr(member, data)
        original = path.read_bytes()
        row = dict(archive_sha256=release.digest(path), member=member,
                   member_sha256=release.hashlib.sha256(data).hexdigest(),
                   provenance="Disposable public upstream test fixture, version 1, tests/test.key")
        (self.root / release.PUBLIC_TEST_KEYS).write_text(json.dumps({"schema_version": 1, "keys": [row]}))
        audit = release.PayloadAudit(self.root, [], set())
        audit.file(path, "SOURCES/UPSTREAM.ZIP", self.root, scan=False)
        self.assertEqual(len(audit.allowlist_hits), 1)
        self.assertEqual(audit.allowlist_hits[0]["member_sha256"], row["member_sha256"])
        # A built revision with no exception must ignore a newer live config.
        with self.assertRaisesRegex(release.Refusal, "private key"):
            release.PayloadAudit(self.root, [], set(), public_test_keys={"schema_version": 1, "keys": []}).file(
                path, "upstream.zip", self.root, scan=False)
        # Matching upstream archive can itself be nested in another archive.
        audit.file(self.archive({"upstream.zip": original}), "source.txz", self.root, scan=False)
        self.assertEqual(len(audit.allowlist_hits), 2)
        for changed_name, changed_data, extra in ((member, data + b"x", False),
                                                 ("renamed/test.key", data, False),
                                                 (member, data, True)):
            with zipfile.ZipFile(path, "w") as archive:
                archive.writestr(changed_name, changed_data)
                if extra:
                    archive.writestr("extra.txt", b"repacked archive")
            with self.subTest(name=changed_name, extra=extra), self.assertRaisesRegex(release.Refusal, "private key"):
                release.PayloadAudit(self.root, [], set()).file(path, "upstream.zip", self.root, scan=False)
        path.write_bytes(data)
        with self.assertRaisesRegex(release.Refusal, "private key"):
            release.PayloadAudit(self.root, [], {row["member_sha256"]}).file(path, member, self.root, scan=False)
        path.write_bytes(original)
        installed = release.PayloadAudit(self.root, [], set())
        installed.file(path, "upstream.zip", self.root)
        self.assertTrue(any("private key" in f for f in installed.findings))
        self.assertEqual(installed.allowlist_hits, [])

    def test_round6_real_dropbear_test_vector_is_allowlisted(self):
        root = Path(__file__).resolve().parents[2]
        path = root / "build/downloads/dropbear/dropbear-2026.94.tar.bz2"
        if not path.is_file():
            self.skipTest("pinned Dropbear archive absent (synthetic allowlist tests still run)")
        row = json.loads((root / release.PUBLIC_TEST_KEYS).read_text())["keys"][0]
        self.assertEqual(release.digest(path), row["archive_sha256"])
        audit = release.PayloadAudit(root, [], set())
        audit.file(path, "SOURCES/DROPBEAR.TBZ", self.root, scan=False)
        rows = json.loads((root / release.PUBLIC_TEST_KEYS).read_text())["keys"]
        self.assertEqual({hit["member"] for hit in audit.allowlist_hits},
                         {r["member"] for r in rows if "archive_sha256" in r})
        self.assertEqual(len(audit.allowlist_hits), 3)

    def test_round7_real_repository_tls_keys_require_exact_path_and_bytes(self):
        root = Path(__file__).resolve().parents[2]
        rows = json.loads((root / release.PUBLIC_TEST_KEYS).read_text())
        audit = release.PayloadAudit(root, [], set())
        for leaf in ("fixture.key", "untrusted.key"):
            name = "tests/suites/fixtures/f6-browser/" + leaf
            data = (root / name).read_bytes()
            # Direct selected-source audit and the release source-tree archive.
            audit.file(root / name, "ciukios/" + name, self.root, scan=False, repository_path=name)
            source = self.root / "CIUKIOS.TXZ"
            with tarfile.open(source, "w:xz") as archive:
                entry = tarfile.TarInfo("ciukios/" + name)
                entry.size = len(data)
                archive.addfile(entry, io.BytesIO(data))
            audit.file(source, "sources/CIUKIOS.TXZ", self.root, scan=False, repository_tree=True)
            for changed_name, changed_data, configured in (
                ("renamed.key", data, rows), (name.upper(), data, rows),
                (name, data + b"x", rows), (name, data, {"schema_version": 1, "keys": []}),
            ):
                path = self.root / "copy.key"
                path.write_bytes(changed_data)
                with self.subTest(name=changed_name), self.assertRaisesRegex(release.Refusal, "private key"):
                    release.PayloadAudit(root, [], set(), public_test_keys=configured).file(
                        path, changed_name, self.root, scan=False, repository_path=changed_name)
            # Same bytes/path in an arbitrary nested archive or installed file
            # cannot inherit repository-source identity.
            with self.assertRaisesRegex(release.Refusal, "private key"):
                audit.file(self.archive({"ciukios/" + name: data}), "sources/OTHER.TXZ", self.root, scan=False)
            with self.assertRaisesRegex(release.Refusal, "private key"):
                audit.file(source, "sources/OTHER.TXZ", self.root, scan=False)
            audit.file(root / name, name, self.root, repository_path=name)
        self.assertEqual(len(audit.allowlist_hits), 4)
        self.assertEqual({h["repository_path"] for h in audit.allowlist_hits},
                         {"tests/suites/fixtures/f6-browser/" + n for n in ("fixture.key", "untrusted.key")})
        self.assertTrue(any("private key" in f for f in audit.findings))

    def test_round7_real_freedos_boot_records_are_source(self):
        root = Path(__file__).resolve().parents[2]
        audit = release.PayloadAudit(root, [], set())
        for leaf in ("boot12.bin", "boot16.bin"):
            path = root / "third_party/freedos/1.3" / leaf
            with self.subTest(leaf=leaf):
                self.assertIsNone(release.fat_volume(path))
                audit.file(path, "third_party/freedos/1.3/" + leaf, self.root, scan=False)

    def test_round7_fat_volume_size_boundaries_and_images_still_audited(self):
        # BPB declares 64 sectors, four reserved sectors and one eight-sector FAT.
        for fat32 in (False, True):
            boot = bytearray(512)
            boot[0], boot[13] = 0xeb, 1
            struct.pack_into("<H", boot, 11, 512)
            struct.pack_into("<H", boot, 14, 4)
            boot[16] = 2
            struct.pack_into("<H" if not fat32 else "<I", boot, 19 if not fat32 else 32, 64)
            struct.pack_into("<H" if not fat32 else "<I", boot, 22 if not fat32 else 36, 8)
            boot[510:] = b"\x55\xaa"
            path = self.root / "volume.bin"
            for sectors, is_volume in ((1, False), (2, False), (3, False), (12, False),
                                       (13, True), (63, True), (64, True)):
                path.write_bytes(boot + b"\0" * (512 * (sectors - 1)))
                with self.subTest(fat32=fat32, sectors=sectors):
                    self.assertEqual(release.fat_volume(path) is not None, is_volume)
                    audit = release.PayloadAudit(self.root, [], set())
                    # The ordinary audit must recurse into all image candidates,
                    # including truncated ones; never accept them as opaque source.
                    with patch.object(audit, "fat", side_effect=release.Refusal("FAT image audit reached")) as fat:
                        if is_volume:
                            with self.assertRaisesRegex(release.Refusal, "FAT image audit reached"):
                                audit.file(path, "volume.bin", self.root, scan=False)
                            fat.assert_called_once()
                        else:
                            audit.file(path, "volume.bin", self.root, scan=False)
                            fat.assert_not_called()

    def test_round7_real_freedos_fdisk_zip_is_audited_before_fat(self):
        root = Path(__file__).resolve().parents[2]
        path = root / "third_party/freedos/1.3/rescue/fdisk.zip"
        audit = release.PayloadAudit(root, [], set())
        with patch.object(release, "fat_volume", side_effect=AssertionError("archive mistaken for FAT")):
            # Only test classification at the container boundary here.
            # Recursive plain members still legitimately use fat_volume().
            with patch.object(audit, "member") as boundary:
                audit.file(path, "fdisk.zip", self.root, scan=False)
                self.assertGreater(boundary.call_count, 0)
        audit.file(path, "fdisk.zip", self.root, scan=False)
        # A self-extracting ZIP can have an incidental FAT partition signature.
        zipped = io.BytesIO()
        with zipfile.ZipFile(zipped, "w") as archive:
            archive.writestr("secret.bin", secret_packet())
        prefix = bytearray(512)
        prefix[450], prefix[510:] = 6, b"\x55\xaa"
        synthetic = self.root / "self-extracting.zip"
        synthetic.write_bytes(prefix + zipped.getvalue())
        # Round 17 refuses ignored ZIP preambles before opening their members.
        with self.assertRaisesRegex(release.Refusal, "ZIP archive prefix"):
            audit.file(synthetic, "self-extracting.zip", self.root, scan=False)

    def test_round7_posix_source_members_and_strict_cd_paths(self):
        member = "upstream/afl-bmp/id:000023,src:000000,op:flip1,pos:28,+cov.bmp"
        path = self.root / "upstream.tgz"
        with tarfile.open(path, "w:gz") as archive:
            entry = tarfile.TarInfo(member)
            entry.size = 6
            archive.addfile(entry, io.BytesIO(b"public"))
        audit = release.PayloadAudit(self.root, [], set())
        audit.file(path, "SOURCES/UPSTREAM.TGZ", self.root, scan=False)
        with self.assertRaises(release.Refusal):
            audit.file(path, "installed.tgz", self.root)
        with self.assertRaises(release.Refusal):
            release.safe_name(member)
        # Relaxing POSIX characters never exempts the member's content.
        with self.assertRaisesRegex(release.Refusal, "private key"):
            audit.file(self.archive({member: secret_packet()}), "SOURCES/UPSTREAM.TXZ", self.root, scan=False)
        for name in ("/absolute", "../outside", "a/../outside", "a/\x00bad", "a/\x01bad", "a/\x7fbad"):
            # ZIP writers truncate NUL names; use a stream/member directly.
            with self.subTest(name=name), self.assertRaises(release.Refusal):
                audit.member(io.BytesIO(b"public"), name, self.root, 1, scan=False)

    def test_round7_real_netsurf_posix_members(self):
        root = Path(__file__).resolve().parents[2]
        path = root / "build/downloads/netsurf/netsurf-all-3.11.tar.gz"
        if not path.is_file():
            self.skipTest("pinned NetSurf archive absent (synthetic POSIX tests still run)")
        # The complete real-input audit covers all members; this small regression
        # reads the exact member which failed the Round 6 guard.
        with tarfile.open(path) as archive:
            name = "netsurf-all-3.11/libnsbmp/test/afl-bmp/id:000023,src:000000,op:flip1,pos:28,+cov.bmp"
            with archive.extractfile(name) as source:
                release.PayloadAudit(root, [], set()).member(source, name, self.root, 1, scan=False)

    def compressed_fixture(self, data=b"\x1f\x8b\x08\xff"):
        member = "upstream/tests/fuzz.bmp"
        path = self.root / "upstream.zip"
        with zipfile.ZipFile(path, "w") as archive:
            archive.writestr(member, data)
        row = dict(archive_sha256=release.digest(path), member=member,
                   member_sha256=release.hashlib.sha256(data).hexdigest(), size=len(data),
                   provenance="Disposable public upstream fuzz corpus, version 1, tests/fuzz.bmp")
        config = {"schema_version": 1, "keys": [], "compressed_fixtures": [row]}
        (self.root / release.PUBLIC_TEST_KEYS).write_text(json.dumps(config))
        return path, data, config

    def test_round8_compressed_fixture_exact_match_and_nested_container(self):
        path, data, config = self.compressed_fixture()
        audit = release.PayloadAudit(self.root, [], set())
        audit.file(path, "SOURCES/UPSTREAM.ZIP", self.root, scan=False)
        self.assertEqual(audit.findings, [])
        self.assertEqual(audit.allowlist_hits, [dict(config["compressed_fixtures"][0],
            path="SOURCES/UPSTREAM.ZIP:upstream/tests/fuzz.bmp")])
        # The unchanged upstream container can be shipped inside another tarball.
        audit.file(self.archive({"upstream.zip": path.read_bytes()}), "CIUKIOS.TXZ", self.root, scan=False)
        self.assertEqual(len(audit.allowlist_hits), 2)
        self.assertTrue(audit.allowlist_hits[-1]["path"].endswith("upstream.zip:upstream/tests/fuzz.bmp"))

    def test_round8_compressed_fixture_mismatches_still_refused(self):
        path, data, config = self.compressed_fixture()
        original = path.read_bytes()
        row = config["compressed_fixtures"][0]
        # Isolate each pin by changing only that allowlist field.
        for field, value in (("archive_sha256", "0" * 64), ("member", "other/fuzz.bmp"),
                             ("member_sha256", "0" * 64), ("size", len(data) + 1)):
            altered = dict(config, compressed_fixtures=[dict(row, **{field: value})])
            with self.subTest(field=field), self.assertRaisesRegex(release.Refusal, "unreadable compressed archive"):
                release.PayloadAudit(self.root, [], set(), public_test_keys=altered).file(
                    path, "SOURCES/UPSTREAM.ZIP", self.root, scan=False)
        # Repacking, renaming and changing bytes invalidate the original pins.
        for member, body, extra in ((row["member"], data, True), ("other.bmp", data, False),
                                    (row["member"], data + b"x", False)):
            with zipfile.ZipFile(path, "w") as archive:
                archive.writestr(member, body)
                if extra:
                    archive.writestr("extra.txt", b"repacked")
            with self.subTest(member=member, extra=extra), self.assertRaisesRegex(release.Refusal, "unreadable compressed archive"):
                release.PayloadAudit(self.root, [], set()).file(path, "SOURCES/UPSTREAM.ZIP", self.root, scan=False)
        path.write_bytes(original)
        # A newer live allowlist cannot grant an exception to a built revision.
        with self.assertRaisesRegex(release.Refusal, "unreadable compressed archive"):
            release.PayloadAudit(self.root, [], set(), public_test_keys={"schema_version": 1, "keys": []}).file(
                path, "SOURCES/UPSTREAM.ZIP", self.root, scan=False)
        with self.assertRaisesRegex(release.Refusal, "unreadable compressed archive"):
            release.PayloadAudit(self.root, [], set()).file(path, "installed.zip", self.root)
        path.write_bytes(data)
        with self.assertRaisesRegex(release.Refusal, "unreadable compressed archive"):
            release.PayloadAudit(self.root, [], set()).file(path, row["member"], self.root, scan=False)
        audit = release.PayloadAudit(self.root, [], {row["member_sha256"]})
        with self.assertRaisesRegex(release.Refusal, "unreadable compressed archive"):
            audit.file(path, row["member"], self.root, 1, scan=False, container_sha="0" * 64)
        self.assertEqual(audit.allowlist_hits, [])

    def test_round8_compressed_exception_does_not_bypass_other_guards(self):
        # Exact fuzz pins do not authorize a key hidden in malformed compression.
        path, _, _ = self.compressed_fixture(b"\x1f\x8b\x08\xff\n-----BEGIN RSA PRIVATE KEY-----\nfixture\n")
        audit = release.PayloadAudit(self.root, [], set())
        with self.assertRaisesRegex(release.Refusal, "private key"):
            audit.file(path, "SOURCES/UPSTREAM.ZIP", self.root, scan=False)
        self.assertEqual(audit.allowlist_hits, [])
        # Nor may a matching valid compressed stream hide a secret after inflation.
        path, _, _ = self.compressed_fixture(gzip.compress(secret_packet(), mtime=0))
        audit = release.PayloadAudit(self.root, [], set())
        with self.assertRaisesRegex(release.Refusal, "private key"):
            audit.file(path, "SOURCES/UPSTREAM.ZIP", self.root, scan=False)
        self.assertEqual(audit.allowlist_hits, [])

    def test_round8_compressed_fixture_schema_is_strict(self):
        _, data, config = self.compressed_fixture()
        row = config["compressed_fixtures"][0]
        for field, value in (("size", True), ("size", -1), ("size", str(len(data))),
                             ("archive_sha256", "bad"), ("member_sha256", "bad"),
                             ("member", "../fuzz.bmp"), ("provenance", ""),
                             ("repository_path", "upstream/tests/fuzz.bmp")):
            altered = dict(config, compressed_fixtures=[dict(row, **{field: value})])
            with self.subTest(field=field, value=value), self.assertRaises(release.Refusal):
                release.PayloadAudit(self.root, [], set(), public_test_keys=altered)
        with self.assertRaises(release.Refusal):
            release.PayloadAudit(self.root, [], set(), public_test_keys=dict(config, compressed_fixtures={}))

    def test_round8_real_netsurf_fuzz_inputs_are_allowlisted(self):
        root = Path(__file__).resolve().parents[2]
        config = json.loads((root / release.PUBLIC_TEST_KEYS).read_text())
        rows = [r for r in config["compressed_fixtures"] if "member" in r and r["member"].startswith("netsurf-all-3.11/")]
        path = root / "build/downloads/netsurf/netsurf-all-3.11.tar.gz"
        self.assertEqual(len(rows), 18)
        self.assertEqual(sum("/afl-bmp/" in r["member"] for r in rows), 4)
        self.assertEqual(sum("/afl-ico/" in r["member"] for r in rows), 14)
        self.assertEqual(len({r["member"] for r in rows}), 18)
        pin = json.loads((root / "config/netsurf.json").read_text())["archive"]["sha256"]
        self.assertEqual({r["archive_sha256"] for r in rows}, {pin})
        if not path.is_file():
            self.skipTest("pinned NetSurf archive absent (synthetic exact-match tests still run)")
        self.assertEqual(release.digest(path), pin)
        with tarfile.open(path) as archive:
            for row in rows:
                with self.subTest(member=row["member"]):
                    data = archive.extractfile(row["member"]).read()
                    self.assertEqual(len(data), row["size"])
                    self.assertEqual(release.hashlib.sha256(data).hexdigest(), row["member_sha256"])
                    with self.assertRaises((OSError, EOFError)):
                        gzip.decompress(data)
        audit = release.PayloadAudit(root, [], set())
        audit.file(path, "SOURCES/NETSURF.TGZ", self.root, scan=False)
        self.assertEqual(audit.findings, [])
        self.assertEqual(len(audit.allowlist_hits), 18)
        self.assertEqual({r["member"] for r in audit.allowlist_hits}, {r["member"] for r in rows})


if __name__ == "__main__":
    unittest.main()
