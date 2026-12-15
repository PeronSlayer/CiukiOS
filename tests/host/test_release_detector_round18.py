"""Round 18: a zero end block cannot establish a tar archive."""
import io
import json
import lzma
from pathlib import Path
import sys
import tarfile
import unittest
from unittest.mock import patch

sys.path[:0] = [str(Path(__file__).resolve().parents[2] / "scripts"),
                str(Path(__file__).resolve().parent)]
import release_stable as release
from test_release_detector_round9 import containers, packet
from test_release_key_privacy import key_body
from test_release_detector_round13 import alone
import test_release_detector_round15 as round15

ROOT = Path(__file__).resolve().parents[2]


def tar_data(mode=tarfile.USTAR_FORMAT):
    stream = io.BytesIO()
    with tarfile.open(fileobj=stream, mode="w", format=mode) as archive:
        entry = tarfile.TarInfo("public.txt")
        entry.size = 6
        archive.addfile(entry, io.BytesIO(b"public"))
    return stream.getvalue()


def checksum(data):
    data[148:156] = b"        "
    data[148:156] = ("%06o\0 " % sum(data[:512])).encode()
    return bytes(data)


class ReleaseDetectorRound18Tests(unittest.TestCase):
    setUp = round15.ReleaseDetectorRound15Tests.setUp
    audit = round15.ReleaseDetectorRound15Tests.audit

    def recognized(self, data):
        path = self.root / "probe.bin"
        path.write_bytes(data)
        return release.readable_tar(path)

    def test_only_a_valid_first_header_selects_tar(self):
        for mode in (tarfile.USTAR_FORMAT, tarfile.GNU_FORMAT, tarfile.PAX_FORMAT):
            data = tar_data(mode)
            with self.subTest(format=mode):
                self.assertTrue(self.recognized(data))
                # The first header suffices for dispatch, even if the body
                # is truncated: the archive reader must then refuse it.
                self.assertTrue(self.recognized(data[:512]))
                with self.assertRaises((release.Refusal, tarfile.TarError)):
                    self.audit(data[:512])
                damaged = bytearray(data)
                damaged[0] ^= 1
                self.assertFalse(self.recognized(damaged))
        v7 = bytearray(tar_data())
        v7[257:512] = b"\0" * 255
        self.assertTrue(self.recognized(checksum(v7)))
        self.audit(checksum(v7))
        for start, end in ((100, 108), (108, 116), (116, 124), (124, 136), (136, 148)):
            broken = bytearray(v7)
            broken[start:end] = b"z" * (end - start)
            self.assertFalse(self.recognized(checksum(broken)))
        unknown = bytearray(tar_data())
        unknown[257:265] = b"unknown!"
        self.assertFalse(self.recognized(checksum(unknown)))
        for data in (b"", b"\0" * 511, b"\0" * 512, b"\0" * 10240,
                     b"\0" * 512 + tar_data(), tar_data()[:511]):
            with self.subTest(prefix=data[:8], size=len(data)):
                self.assertFalse(self.recognized(data))

    def test_ten_real_gdi_frames_pass_without_exceptions(self):
        for number in (0, 2, 6, 8, 10, 14, 24, 25, 26, 30):
            name = f"tests/host/win32/gdi32/frames/text-align-{number}.bin"
            path = ROOT / name
            with self.subTest(path=name):
                self.assertEqual(path.read_bytes()[:512], b"\0" * 512)
                self.assertFalse(release.readable_tar(path))
                audit = release.PayloadAudit(ROOT, [], set(), public_test_keys={
                    "schema_version": 1, "keys": [], "compressed_fixtures": []})
                audit.file(path, name, self.root, scan=False, repository_path=name)
                self.assertEqual(audit.allowlist_hits, [])
                self.assertEqual(audit.findings, [])

    def test_real_wine_aac_data_passes_without_exceptions(self):
        # Inspect the unchanged pinned source archive; no extraction into
        # the repository or new permanent fixture copy is needed.
        config = json.loads((ROOT / "config/cd-components.json").read_text())
        for name, version in (("WINE100.TXZ", "10.0"), ("WINE90.TXZ", "9.0")):
            with self.subTest(archive=name):
                row = config["archives"][name]
                path = ROOT / row["file"]
                if not path.is_file():
                    self.skipTest(f"pinned {name} source archive unavailable")
                pin = json.loads((ROOT / row["pin"]).read_text())
                for part in row["key"].split("."):
                    pin = pin[part]
                self.assertEqual(release.digest(path), pin)
                with tarfile.open(path, "r:xz") as archive:
                    data = archive.extractfile(f"wine-{version}/dlls/mf/tests/aacdecdata.bin").read()
                self.assertEqual(data[:512], b"\0" * 512)
                self.assertFalse(self.recognized(data))
                self.assertEqual(self.audit(data).allowlist_hits, [])

    def test_zero_blocks_do_not_change_recognized_lzma_stream_policy(self):
        # FORMAT_ALONE can decode eighteen zeros as a degenerate empty
        # stream. Once an ordinary header establishes LZMA, even a whole
        # zero block after it must keep the Round 15/16 refusal.
        self.assertEqual(lzma.decompress(b"\0" * 18, format=lzma.FORMAT_ALONE), b"")
        for data in (alone(b"public") + b"\0" * 522,
                     alone(b"") + b"\0" * 522 + alone(self.secret)):
            for kind, wrapped in containers(data):
                with self.subTest(wrapper=kind), self.assertRaises(release.Refusal):
                    self.audit(wrapped)
        for constant, budget in (("MAX_LZMA_INPUT", 14), ("MAX_LZMA_SECONDS", 0),
                                 ("MAX_LZMA_MEMORY", 1024)):
            with patch.object(release, constant, budget), self.assertRaises(release.Refusal):
                self.audit(alone(self.secret))

    def test_raw_keys_after_zero_blocks_still_receive_the_key_detector(self):
        for framing in ("old", "new"):
            for tag in (5, 7):
                secret = packet(tag, key_body(), framing)
                for blocks in (1, 2, 5):
                    data = b"\0" * (512 * blocks) + secret
                    for kind, wrapped in containers(data):
                        with self.subTest(framing=framing, tag=tag, blocks=blocks, wrapper=kind):
                            self.assertTrue(release.binary_secret_key(io.BytesIO(data)))
                            with self.assertRaisesRegex(release.Refusal, "private key"):
                                self.audit(wrapped)

    def test_real_tar_tails_remain_refused_in_every_wrapper(self):
        for mode in (tarfile.USTAR_FORMAT, tarfile.GNU_FORMAT, tarfile.PAX_FORMAT):
            data = tar_data(mode)
            for tail in (b"ignored bytes", self.secret, b"\0" * 512 + self.secret):
                for kind, wrapped in containers(data + tail):
                    with self.subTest(format=mode, wrapper=kind, tail=tail[:8]):
                        with self.assertRaises(release.Refusal):
                            self.audit(wrapped)
            with self.assertRaises(release.Refusal):
                self.audit(data[:1024] + self.secret)


if __name__ == "__main__":
    unittest.main()
