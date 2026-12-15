"""Round 13: inspect every LZMA stream and refuse partial key packets."""
import io
import lzma
from pathlib import Path
import random
import sys
import tempfile
import unittest
from unittest.mock import patch

sys.path[:0] = [str(Path(__file__).resolve().parents[2] / "scripts"),
                str(Path(__file__).resolve().parent)]
import release_stable as release
from test_release_detector_round9 import containers, packet
from test_release_detector_round11 import armor
from test_release_key_privacy import key_body, mpi


def alone(data, dictionary=5000, known=False):
    compressed = lzma.compress(data, format=lzma.FORMAT_ALONE, filters=[
        dict(id=lzma.FILTER_LZMA1, dict_size=4096)])
    return (compressed[:1] + dictionary.to_bytes(4, "little")
            + (len(data).to_bytes(8, "little") if known else compressed[5:13])
            + compressed[13:])


class ReleaseDetectorRound13Tests(unittest.TestCase):
    def setUp(self):
        temporary = tempfile.TemporaryDirectory()
        self.addCleanup(temporary.cleanup)
        self.root = Path(temporary.name)
        self.public = key_body()[:6] + mpi(3233) + mpi(17)
        self.stub = self.public + b"\xfe\x00\x65\x00GNU\x01"

    def audit(self, data, *, scan=False):
        path = self.root / "renamed.dat"
        path.write_bytes(data)
        audit = release.PayloadAudit(self.root, [], set())
        audit.file(path, path.name, self.root, scan=scan)
        return audit

    def assert_wrappers_refused(self, data, reason):
        for kind, wrapped in containers(data):
            with self.subTest(wrapper=kind), self.assertRaisesRegex(release.Refusal, reason):
                self.audit(wrapped)

    def decode(self, data):
        # Round 15 refuses multi-stream files at the release-policy layer.
        # Keep Round 13's bounded decoder/offset checks independently of that
        # stricter policy, including shared budgets and chunk boundaries.
        path = self.root / "decoder.dat"
        path.write_bytes(data)
        with release.open_lzma_alone(path, self.root) as decoded:
            self.assertIsNotNone(decoded)
            source, ends = decoded
            combined = source.read()
            offsets = [int.from_bytes(raw, "big") for raw in iter(lambda: ends.read(8), b"")]
            return combined, tuple(combined[start:end] for start, end in zip([0] + offsets, offsets))

    def test_benign_stream_cannot_hide_a_later_key_stream(self):
        for dictionary in (4096, 5000):
            for known in (False, True):
                for encoded in (packet(7, key_body(), "new"), armor(packet(7, key_body(), "old"))):
                    with self.subTest(dictionary=dictionary, known=known, armored=encoded.startswith(b"-")):
                        data = alone(b"public patch", dictionary, known) + alone(encoded)
                        self.assertEqual(lzma.decompress(data, format=lzma.FORMAT_ALONE), b"public patch" + encoded)
                        self.assert_wrappers_refused(data, "archive")

    def test_empty_stream_cannot_hide_a_later_key_stream(self):
        for dictionary in (4096, 5000):
            for known in (False, True):
                for kind, secret in containers(packet(7, key_body(), "new")):
                    with self.subTest(dictionary=dictionary, known=known, inner=kind):
                        data = alone(b"", dictionary, known) + alone(secret)
                        self.assertEqual(lzma.decompress(data, format=lzma.FORMAT_ALONE), secret)
                        self.assert_wrappers_refused(data, "archive")

    def test_decoder_preserves_all_streams_and_policy_refuses_multiple_streams(self):
        pieces = (b"first public patch", b"", b"last public patch")
        data = b"".join(alone(piece, known=True) for piece in pieces)
        self.assertEqual(self.decode(data), (b"".join(pieces), pieces))
        self.assert_wrappers_refused(data, "archive")
        # A key may also straddle two compressed streams. Checking streams
        # separately must not replace auditing their combined logical content.
        secret = packet(7, key_body(), "new")
        self.assert_wrappers_refused(alone(secret[:1]) + alone(secret[1:]), "archive")

    def test_later_streams_are_recursively_audited(self):
        for kind, secret in containers(packet(7, key_body(), "new")):
            with self.subTest(inner=kind):
                self.assert_wrappers_refused(alone(b"public patch") + alone(b"") + alone(secret), "archive")

    def test_stream_boundaries_across_decoder_chunks_match_python(self):
        rng = random.Random(13)
        pieces = tuple(b"public data:" + rng.randbytes(size) for size in (40000, 0, 70000))
        data = b"".join(alone(piece, known=True) for piece in pieces)
        self.assertEqual(lzma.decompress(data, format=lzma.FORMAT_ALONE), b"".join(pieces))
        self.assertEqual(self.decode(data), (b"".join(pieces), pieces))
        self.assert_wrappers_refused(data, "archive")
        # A tiny empty-stream budget demonstrates that unread buffered bytes
        # are reused, rather than charged again for every concatenated stream.
        compressed = alone(b"") * 20
        with patch.object(release, "MAX_LZMA_INPUT", len(compressed)):
            self.assertEqual(self.decode(compressed), (b"", (b"",) * 20))
            self.assert_wrappers_refused(compressed, "archive")

    def test_garbage_or_truncated_stream_after_any_complete_stream_is_refused(self):
        for dictionary in (4096, 5000):
            for first in (b"", b"public patch"):
                for known in (False, True):
                    prefix = alone(first, dictionary, known)
                    for tail in (b"garbage", alone(b"last patch")[:14], alone(b"last patch")[:-1]):
                        with self.subTest(dictionary=dictionary, first=first, known=known, tail=tail[:10].hex()):
                            self.assert_wrappers_refused(prefix + tail, "archive")

    def test_concatenated_streams_share_input_and_output_budgets(self):
        part = b"public patch" * 10
        compressed = alone(part)
        for constant, budget in (("MAX_LZMA_INPUT", len(compressed) * 2 - 1),
                                 ("MAX_LZMA_OUTPUT", len(part) * 2 - 1)):
            with self.subTest(budget=constant), patch.object(release, constant, budget):
                self.audit(compressed)
                with self.assertRaisesRegex(release.Refusal, "archive.*limit"):
                    self.audit(compressed * 2)

    def test_later_stream_memory_and_total_time_are_bounded(self):
        with self.assertRaisesRegex(release.Refusal, "archive.*limit"):
            self.audit(alone(b"public patch") + alone(b"last patch", release.MAX_LZMA_MEMORY + 5000))
        # Deterministic clock: enough budget for one real decode but not an
        # arbitrary number of empty streams. No sleep or large allocation.
        ticks = iter(i / 100 for i in range(1000))
        with patch.object(release.time, "monotonic", side_effect=lambda: next(ticks)), \
             patch.object(release, "MAX_LZMA_SECONDS", 0.1):
            with self.assertRaisesRegex(release.Refusal, "archive.*limit"):
                self.audit(alone(b"") * 20)

    def test_partial_key_packets_refused_for_all_key_tags_and_primary_formats(self):
        # Structurally valid encrypted RSA secret material exceeding 512 bytes,
        # split exactly as in the review: one partial chunk, definite remainder.
        body = self.public + b"\xfe\x09\x03\x08salt1234\x60" + b"i" * 16 + b"s" * 600
        self.assertTrue(release.secret_key_body(io.BytesIO(body), len(body)))
        for framing in ("old", "new"):
            prefix = packet(5, self.stub, framing)
            for tag in (5, 6, 7, 14):
                partial = bytes([0xc0 | tag, 233]) + body[:512] + bytes([len(body) - 512]) + body[512:]
                with self.subTest(primary=framing, tag=tag):
                    self.assert_wrappers_refused(prefix + partial, "OpenPGP")
                    self.assert_wrappers_refused(armor(prefix + partial), "private key")
                    # The partial packet itself must refuse even at byte zero.
                    self.assert_wrappers_refused(partial, "OpenPGP")

    def test_legacy_definite_keys_and_partial_noncritical_extensions_keep_working(self):
        # Legacy indeterminate bodies are a separate historical framing, not
        # modern partial lengths. Keep the existing old/new compatibility.
        for framing in ("old", "new"):
            prefix = packet(5, self.stub, framing)
            extension = b"\xfc\xe9" + b"x" * 512 + b"\x00"
            self.assertFalse(release.binary_secret_key(io.BytesIO(prefix + extension)))
            self.assert_wrappers_refused(prefix + extension + packet(7, key_body(), framing), "private key")

    def test_partial_first_key_public_fields_cross_chunk_boundaries(self):
        # A 4096-bit modulus crosses the first 512-byte chunk. Detection must
        # still identify the first key, without trusting random tag bits or
        # allocating a packet-sized buffer. Also test smaller partial chunks.
        public = key_body()[:6] + mpi(1 << 4095) + mpi(65537)
        for tag in (5, 6, 7, 14):
            for exponent in (0, 5, 9):
                size = 1 << exponent
                body = public + b"\xfe\x00\x65\x00GNU\x01"
                chunks = [body[i:i + size] for i in range(0, len(body), size)]
                partial = bytes([0xc0 | tag]) + b"".join(bytes([224 + exponent]) + c for c in chunks[:-1])
                partial += b"\xff" + len(chunks[-1]).to_bytes(4, "big") + chunks[-1]
                with self.subTest(tag=tag, exponent=exponent):
                    self.assert_wrappers_refused(partial, "OpenPGP")


if __name__ == "__main__":
    unittest.main()
