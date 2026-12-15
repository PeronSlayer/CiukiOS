"""Round 15: single-stream LZMA policy and opaque-only repository pins."""
import bz2
import gzip
import hashlib
import io
import lzma
from pathlib import Path
import sys
import tarfile
import tempfile
import unittest

sys.path[:0] = [str(Path(__file__).resolve().parents[2] / "scripts"),
                str(Path(__file__).resolve().parent)]
import release_stable as release
from test_release_detector_round9 import containers, packet
from test_release_detector_round11 import armor
from test_release_detector_round13 import alone
from test_release_key_privacy import key_body


class ReleaseDetectorRound15Tests(unittest.TestCase):
    def setUp(self):
        temporary = tempfile.TemporaryDirectory()
        self.addCleanup(temporary.cleanup)
        self.root = Path(temporary.name)
        self.identity = "tests/public-frame.bin"
        self.secret = packet(7, key_body(), "new")

    def audit(self, data, *, pinned=False, upstream=False):
        path = self.root / "input.bin"
        path.write_bytes(data)
        row = dict(member_sha256=hashlib.sha256(data).hexdigest(), size=len(data),
                   provenance="Generated host fixture; public test data only.")
        if upstream:
            row.update(member="upstream/frame.bin", archive_sha256="a" * 64)
        else:
            row["repository_path"] = self.identity
        config = dict(schema_version=1, keys=[], compressed_fixtures=[row] if pinned else [])
        audit = release.PayloadAudit(self.root, [], set(), public_test_keys=config,
                                     repository_sources={self.identity})
        audit.file(path, "upstream/frame.bin" if upstream else self.identity,
                   self.root, scan=False, depth=1 if upstream else 0,
                   container_sha="a" * 64 if upstream else None,
                   repository_path=None if upstream else self.identity)
        return audit

    def assert_wrappers_refused(self, data):
        for kind, wrapped in containers(data):
            with self.subTest(wrapper=kind), self.assertRaisesRegex(release.Refusal, "archive"):
                self.audit(wrapped)

    def test_key_split_across_second_and_third_streams_is_refused(self):
        for framing in ("old", "new"):
            for armored in (False, True):
                secret = packet(7, key_body(), framing)
                if armored:
                    secret = armor(secret)
                for split in (1, len(secret) // 2):
                    with self.subTest(framing=framing, armored=armored, split=split):
                        data = alone(b"public patch") + alone(secret[:split]) + alone(secret[split:])
                        self.assertEqual(lzma.decompress(data, format=lzma.FORMAT_ALONE),
                                         b"public patch" + secret)
                        self.assert_wrappers_refused(data)

    def test_unsafe_tar_split_across_second_and_third_streams_is_refused(self):
        stream = io.BytesIO()
        with tarfile.open(fileobj=stream, mode="w") as archive:
            entry = tarfile.TarInfo("../outside.txt")
            entry.size = 6
            archive.addfile(entry, io.BytesIO(b"public"))
        data = stream.getvalue()
        # Neither later stream contains a complete tar header on its own.
        split = 100
        self.assert_wrappers_refused(alone(b"public patch") + alone(data[:split]) + alone(data[split:]))
        with self.assertRaises(release.Refusal):
            self.audit(alone(data))  # Keep the unsplit path guard too.
        self.assertFalse((self.root.parent / "outside.txt").exists())

    def test_even_benign_or_empty_multi_stream_files_require_an_upstream_pin(self):
        for dictionary in (4096, 5000):
            for known in (False, True):
                for pieces in ((b"public", b"patch"), (b"", b""), (b"public", b"", b"patch")):
                    with self.subTest(dictionary=dictionary, known=known, pieces=pieces):
                        data = b"".join(alone(piece, dictionary, known) for piece in pieces)
                        self.assert_wrappers_refused(data)
                        # A repository pin cannot authorize recognized streams.
                        with self.assertRaises(release.Refusal):
                            self.audit(data, pinned=True)
                        audit = self.audit(data, pinned=True, upstream=True)
                        self.assertEqual(len(audit.allowlist_hits), 1)

    def test_repository_pin_cannot_excuse_recognized_lzma_followed_by_garbage(self):
        for dictionary in (4096, 5000):
            # Round 16 permits exact pins after empty-only magic-less probes.
            # Keep the Round 15 refusal for every nonempty decoded stream.
            for payload in (self.secret, b"", b"public patch"):
                with self.subTest(dictionary=dictionary, payload_size=len(payload)):
                    data = alone(payload, dictionary) + b"garbage"
                    if not payload:
                        self.assertEqual(len(self.audit(data, pinned=True).allowlist_hits), 1)
                        with self.assertRaisesRegex(release.Refusal, "unreadable compressed archive"):
                            self.audit(data)
                    else:
                        with self.assertRaisesRegex(release.Refusal, "unreadable compressed archive"):
                            self.audit(data, pinned=True)

    def test_repository_pin_cannot_excuse_gzip_with_invalid_crc(self):
        compressed = bytearray(gzip.compress(self.secret, mtime=0))
        compressed[-8] ^= 1
        for data in (bytes(compressed), gzip.compress(b"public patch", mtime=0)[:-5]):
            with self.subTest(size=len(data)), self.assertRaisesRegex(
                    release.Refusal, "unreadable compressed archive"):
                self.audit(data, pinned=True)

    def test_repository_pins_do_not_excuse_other_recognized_formats_or_truncation(self):
        for name, data in (("bzip2", bz2.compress(self.secret)[:-5]),
                           ("xz", lzma.compress(self.secret)[:-5]),
                           ("lzma", alone(self.secret)[:-1]),
                           ("lzma-empty", alone(b"")[:-1])):
            with self.subTest(format=name):
                if name == "lzma-empty":  # Round 16: zero output, exact pin only.
                    self.assertEqual(len(self.audit(data, pinned=True).allowlist_hits), 1)
                    with self.assertRaisesRegex(release.Refusal, "archive"):
                        self.audit(data)
                else:
                    with self.assertRaisesRegex(release.Refusal, "archive"):
                        self.audit(data, pinned=True)

    def test_single_streams_keep_recursing_and_opaque_suffixes_remain_data(self):
        self.audit(b"ordinary public test data")
        for dictionary in (4096, 5000):
            for known in (False, True):
                with self.subTest(dictionary=dictionary, known=known):
                    audit = self.audit(alone(b"public patch", dictionary, known))
                    self.assertEqual(audit.allowlist_hits, [])
                    self.assertEqual(audit.findings, [])
                    with self.assertRaisesRegex(release.Refusal, "private key"):
                        self.audit(alone(self.secret, dictionary, known), pinned=True)


if __name__ == "__main__":
    unittest.main()
