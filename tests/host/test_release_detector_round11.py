"""Round 11: noncanonical LZMA dictionaries and extensible OpenPGP streams."""
import base64
import io
import lzma
from pathlib import Path
import sys
import tempfile
import unittest
from unittest.mock import patch

sys.path[:0] = [str(Path(__file__).resolve().parents[2] / "scripts"),
                str(Path(__file__).resolve().parent)]
import release_stable as release
from test_release_detector_round9 import containers, packet
from test_release_key_privacy import key_body, mpi


def armor(data):
    encoded = base64.b64encode(data)
    return (b"-----BEGIN PGP PRIVATE KEY BLOCK-----\n\n"
            + b"\n".join(encoded[i:i + 64] for i in range(0, len(encoded), 64))
            + b"\n-----END PGP PRIVATE KEY BLOCK-----\n")


class ReleaseDetectorRound11Tests(unittest.TestCase):
    def setUp(self):
        temporary = tempfile.TemporaryDirectory()
        self.addCleanup(temporary.cleanup)
        self.root = Path(temporary.name)
        public = key_body()[:6] + mpi(3233) + mpi(17)
        self.stub = public + b"\xfe\x00\x65\x00GNU\x01"

    def audit(self, data, *, scan=False):
        path = self.root / "renamed.dat"
        path.write_bytes(data)
        audit = release.PayloadAudit(self.root, [], set())
        audit.file(path, path.name, self.root, scan=scan)
        return audit

    def assert_containers_refused(self, data, reason):
        for kind, wrapped in containers(data):
            with self.subTest(container=kind), self.assertRaisesRegex(release.Refusal, reason):
                self.audit(wrapped)

    def lzma_stream(self, data, dictionary, known=False):
        compressed = lzma.compress(data, format=lzma.FORMAT_ALONE, filters=[
            dict(id=lzma.FILTER_LZMA1, dict_size=4096)])
        # The encoder rounds dictionary sizes up. Reframe the header to test
        # what FORMAT_ALONE actually accepts, without relying on FORMAT_AUTO.
        return (compressed[:1] + dictionary.to_bytes(4, "little")
                + (len(data).to_bytes(8, "little") if known else compressed[5:13])
                + compressed[13:])

    def test_noncanonical_dictionaries_recurse_for_public_and_private_bytes(self):
        for dictionary in (4097, 5000, 8191, 12345, 65535):
            for known in (False, True):
                for data in (b"public patch", packet(7, key_body(), "new")):
                    compressed = self.lzma_stream(data, dictionary, known)
                    self.assertEqual(lzma.decompress(compressed, format=lzma.FORMAT_ALONE), data)
                    for kind, wrapped in containers(compressed):
                        with self.subTest(dictionary=dictionary, known=known, private=data != b"public patch",
                                          container=kind):
                            if data == b"public patch":
                                audit = self.audit(wrapped, scan=True)
                                self.assertIn(release.hashlib.sha256(data).hexdigest(), audit.installed)
                            else:
                                with self.assertRaisesRegex(release.Refusal, "private key"):
                                    self.audit(wrapped)

    def test_noncanonical_truncated_streams_are_refused(self):
        for known in (False, True):
            compressed = self.lzma_stream(b"public patch" * 100, 5000, known)
            for broken in (compressed[:14], compressed[:18], compressed[:-1]):
                self.assert_containers_refused(broken, "archive")

    def test_noncanonical_trailing_bytes_cannot_conceal_decoded_keys(self):
        secret = packet(7, key_body(), "new")
        for kind, wrapped in containers(secret):
            with self.subTest(inner=kind):
                # Round 13 validates the complete concatenated stream before
                # exposing output: invalid trailing bytes now refuse earlier.
                self.assert_containers_refused(self.lzma_stream(wrapped, 5000) + b"trailing data", "archive")

    def test_oversized_dictionary_is_bounded_without_classifying_invalid_data(self):
        dictionary = release.MAX_LZMA_MEMORY + 5000
        for data in (b"public patch", packet(7, key_body(), "new")):
            compressed = self.lzma_stream(data, dictionary)
            with self.assertRaisesRegex(release.Refusal, "archive.*limit"):
                self.audit(compressed)
        # A range code of UINT32_MAX is invalid even with a huge dictionary.
        # Do not allocate that dictionary or classify these opaque bytes as
        # an archive solely because a properties byte and sizes happen to fit.
        self.audit(b"\0" + dictionary.to_bytes(4, "little") + b"\xff" * 8
                   + b"\0\xff\xff\xff\xffopaque")

    def test_noncritical_packets_can_precede_the_primary_key(self):
        for framing in ("old", "new"):
            data = (packet(60, b"extension", "new") + packet(5, self.stub, framing)
                    + packet(7, key_body(), framing))
            self.assertTrue(release.binary_secret_key(io.BytesIO(data)))
            self.assert_containers_refused(data, "private key")

    def test_unknown_noncritical_packets_do_not_hide_secret_subkeys(self):
        # Legacy headers cannot encode non-critical tags (40..63). Check both
        # key framings around a modern unknown packet, plus legacy unknown
        # critical packets separately below.
        for framing in ("old", "new"):
            prefix = packet(5, self.stub, framing)
            for tag in (40, 59, 60, 63):
                extension = packet(tag, b"ignored extension", "new")
                public = prefix + extension
                self.assertFalse(release.binary_secret_key(io.BytesIO(public)))
                self.audit(public)
                data = public + packet(7, key_body(), framing)
                self.assertTrue(release.binary_secret_key(io.BytesIO(data)))
                for encoded in (data, armor(data)):
                    self.assert_containers_refused(encoded, "private key")

    def test_unknown_packets_length_encodings_and_partial_chunks(self):
        prefix = packet(5, self.stub, "new")
        suffix = packet(7, key_body(), "old")
        extensions = [b"\xfc\x00", b"\xfc\x03abc", b"\xfc\xc0\x00" + b"x" * 192,
                      packet(60, b"extension", "new"), b"\xfc\xe9" + b"x" * 512 + b"\x01y"]
        for extension in extensions:
            with self.subTest(length=extension[:6].hex()):
                data = prefix + extension + suffix
                self.assertTrue(release.binary_secret_key(io.BytesIO(data)))
                self.assert_containers_refused(data, "private key")

    def test_malformed_packet_lengths_after_a_key_are_refused(self):
        for framing in ("old", "new"):
            prefix = packet(5, self.stub, framing)
            broken = [b"\xfc", b"\xfc\xc0", b"\xfc\xff\0\0", b"\xfc\xff\xff\xff\xff\xff",
                      b"\xfc\xe9short", b"\xfc\xe9" + b"x" * 512,
                      b"\xb4", b"\xb5\0", b"\xb6\0\0", b"\xb6\xff\xff\xff\xff",
                      b"not a packet"]
            for tail in broken:
                with self.subTest(framing=framing, tail=tail[:10].hex()):
                    # No secret body is needed: accepting a malformed stream
                    # would let it terminate scanning before any later packet.
                    self.assert_containers_refused(prefix + tail, "OpenPGP")

    def test_unknown_critical_packets_fail_closed_in_both_formats(self):
        for framing, tag in (("old", 15), ("new", 39)):
            data = packet(5, self.stub, framing) + packet(tag, b"unknown", framing)
            self.assert_containers_refused(data, "OpenPGP")

    def test_lzma_probe_resource_limits_fail_closed(self):
        # Real decoder with tiny injectable budgets; no large fixtures or wait.
        data = self.lzma_stream(b"public patch" * 100, 5000)
        for constant, budget in (("MAX_LZMA_INPUT", 16), ("MAX_LZMA_OUTPUT", 16),
                                 ("MAX_LZMA_MEMORY", 1024), ("MAX_LZMA_SECONDS", 0)):
            with self.subTest(budget=constant), patch.object(release, constant, budget):
                with self.assertRaisesRegex(release.Refusal, "archive.*limit"):
                    self.audit(data)


if __name__ == "__main__":
    unittest.main()
