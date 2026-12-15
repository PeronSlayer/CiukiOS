"""Round 16: exact repository pins cover only zero-output magic-less data."""
import bz2
import gzip
import json
import lzma
from pathlib import Path
import sys
import unittest
from unittest.mock import patch

sys.path[:0] = [str(Path(__file__).resolve().parents[2] / "scripts"),
                str(Path(__file__).resolve().parent)]
import release_stable as release
from test_release_detector_round13 import alone
import test_release_detector_round15 as round15

ROOT = Path(__file__).resolve().parents[2]
FRAME = "tests/host/win32/gdi32/frames/rop16-000.bin"


class ReleaseDetectorRound16Tests(unittest.TestCase):
    # Share the fixture builder without inheriting/repeating Round 15 tests.
    setUp = round15.ReleaseDetectorRound15Tests.setUp
    audit = round15.ReleaseDetectorRound15Tests.audit

    def test_approved_gdi_frame_keeps_its_exact_repository_pin(self):
        config = json.loads((ROOT / release.PUBLIC_TEST_KEYS).read_text())
        audit = release.PayloadAudit(ROOT, [], set(), public_test_keys=config)
        audit.file(ROOT / FRAME, FRAME, self.root, scan=False, repository_path=FRAME)
        self.assertEqual(len(audit.allowlist_hits), 1)
        self.assertEqual(audit.allowlist_hits[0]["repository_path"], FRAME)
        self.assertEqual(audit.findings, [])

    def test_zero_output_before_invalid_tail_requires_an_exact_pin(self):
        for dictionary in (4096, 5000):
            for known in (False, True):
                for count in (1, 2):
                    data = alone(b"", dictionary, known) * count + b"garbage"
                    with self.subTest(dictionary=dictionary, known=known, count=count):
                        with self.assertRaisesRegex(release.Refusal, "archive"):
                            self.audit(data)
                        audit = self.audit(data, pinned=True)
                        self.assertEqual(len(audit.allowlist_hits), 1)
                        self.assertEqual(audit.findings, [])

    def test_any_output_before_decode_failure_excludes_repository_pin(self):
        for dictionary in (4096, 5000):
            for known in (False, True):
                for payload in (b"x", self.secret):
                    stream = alone(payload, dictionary, known)
                    corrupt = stream[:-1] + bytes([stream[-1] ^ 0xff])
                    with self.assertRaises(lzma.LZMAError):
                        lzma.decompress(corrupt, format=lzma.FORMAT_ALONE)
                    for data in (stream + b"garbage", stream[:-1], corrupt,
                                 alone(b"", dictionary, known) + stream + b"garbage",
                                 alone(b"", dictionary, known) + stream[:-1]):
                        with self.subTest(dictionary=dictionary, known=known,
                                          size=len(payload), prefix=data[:14].hex()), \
                                self.assertRaisesRegex(release.Refusal, "archive"):
                            self.audit(data, pinned=True)

    def test_fixed_compression_signatures_never_get_repository_exception(self):
        for payload in (b"", b"x", self.secret):
            corrupt = bytearray(gzip.compress(payload, mtime=0))
            corrupt[-8] ^= 1
            for data in (bytes(corrupt), gzip.compress(payload, mtime=0)[:-5],
                         bz2.compress(payload)[:-5], lzma.compress(payload)[:-5]):
                with self.subTest(size=len(payload), magic=data[:6].hex()), \
                        self.assertRaisesRegex(release.Refusal, "archive"):
                    self.audit(data, pinned=True)

    def test_tar_and_unsupported_signatures_never_get_repository_exception(self):
        # A damaged tar can also have an empty LZMA interpretation. Its ustar
        # signature must preclude repository eligibility before that probe.
        tar = bytearray(512)
        tar[257:262] = b"ustar"
        for data in (bytes(tar), b"PK\x03\x04damaged zip", *release.UNSUPPORTED_ARCHIVE_MAGIC):
            with self.subTest(magic=data[:8].hex()), self.assertRaisesRegex(release.Refusal, "archive"):
                self.audit(data, pinned=True)

    def test_repository_pin_never_bypasses_decoder_budgets(self):
        data = alone(b"") + b"garbage"
        for constant, budget in (("MAX_LZMA_INPUT", 14), ("MAX_LZMA_SECONDS", 0),
                                 ("MAX_LZMA_MEMORY", 1024)):
            with self.subTest(budget=constant), patch.object(release, constant, budget), \
                    self.assertRaisesRegex(release.Refusal, "archive.*limit"):
                self.audit(data, pinned=True)


if __name__ == "__main__":
    unittest.main()
