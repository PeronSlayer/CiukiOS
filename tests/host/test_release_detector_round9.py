"""Round 9: inspect complete key streams, containers and raw ZIP names."""
import bz2
import gzip
import io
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
import zipfile

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "scripts"))
sys.path.insert(0, str(Path(__file__).resolve().parent))
import release_stable as release
from test_release_key_privacy import key_body, mpi


def packet(tag, body, framing):
    if framing == "new":
        return bytes([0xc0 | tag, 255]) + len(body).to_bytes(4, "big") + body
    return bytes([0x80 | (tag << 2) | 2]) + len(body).to_bytes(4, "big") + body


def containers(data):
    """Direct input and every supported tar/ZIP/single-file wrapper."""
    yield "direct", data
    for mode in ("w", "w:gz", "w:bz2", "w:xz"):
        stream = io.BytesIO()
        with tarfile.open(fileobj=stream, mode=mode) as archive:
            entry = tarfile.TarInfo("upstream/data.bin")
            entry.size = len(data)
            archive.addfile(entry, io.BytesIO(data))
        yield mode, stream.getvalue()
    stream = io.BytesIO()
    with zipfile.ZipFile(stream, "w", zipfile.ZIP_DEFLATED) as archive:
        archive.writestr("upstream/data.bin", data)
    yield "zip", stream.getvalue()
    for name, compress in (("gzip", gzip.compress), ("bzip2", bz2.compress),
                           ("xz", lzma.compress),
                           ("lzma", lambda b: lzma.compress(b, format=lzma.FORMAT_ALONE))):
        yield name, compress(data)


class ReleaseDetectorRound9Tests(unittest.TestCase):
    def setUp(self):
        temporary = tempfile.TemporaryDirectory()
        self.addCleanup(temporary.cleanup)
        self.root = Path(temporary.name)

    def audit(self, data, *, scan=False):
        path = self.root / "input.dat"
        path.write_bytes(data)
        audit = release.PayloadAudit(self.root, [], set())
        audit.file(path, path.name, self.root, scan=scan)
        return audit

    def assert_wrapped_secret_refused(self, data):
        # Also nest each wrapper inside another format, under an unrelated name.
        for kind, wrapped in containers(data):
            outer = io.BytesIO()
            with zipfile.ZipFile(outer, "w") as archive:
                archive.writestr("renamed.dat", wrapped)
            for nested, payload in ((False, wrapped), (True, outer.getvalue())):
                with self.subTest(kind=kind, nested=nested), \
                     self.assertRaisesRegex(release.Refusal, "private key"):
                    self.audit(payload)

    def test_dummy_primary_does_not_hide_later_secret_packets(self):
        public = key_body()[:6] + mpi(3233) + mpi(17)
        # GnuPG: usage 254, cipher 0, private S2K type 101, hash 0,
        # GNU extension mode 1 (dummy) or 2 (smartcard serial number).
        stubs = (public + b"\xfe\x00\x65\x00GNU\x01",
                 public + b"\xfe\x00\x65\x00GNU\x02\x03abc")
        for framing in ("old", "new"):
            for stub in stubs:
                prefix = packet(5, stub, framing) + packet(13, b"disposable test", framing)
                self.assertFalse(release.binary_secret_key(io.BytesIO(prefix)))
                self.audit(prefix)  # A stub alone contains no private material.
                for secret_tag in (5, 7):
                    for secret_framing in ("old", "new"):
                        with self.subTest(framing=framing, stub=stub[-4:].hex(),
                                          tag=secret_tag, secret_framing=secret_framing):
                            self.assert_wrapped_secret_refused(
                                prefix + packet(secret_tag, key_body(), secret_framing))

    @unittest.skipUnless(shutil.which("gpg") and shutil.which("gpgconf"), "GnuPG tools unavailable")
    def test_disposable_gpg_secret_subkey_exports_all_containers(self):
        # No repository keyring is opened. Reframe the real export in both
        # header formats as well as checking GnuPG's native framing.
        home = self.root / "gnupg"
        home.mkdir(mode=0o700)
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
            gpg("--quick-generate-key", "CiukiOS disposable round9", "rsa2048", "sign", "1d")
            listing = gpg("--with-colons", "--list-keys").decode()
            fingerprint = next(row.split(":")[9] for row in listing.splitlines() if row.startswith("fpr:"))
            gpg("--quick-add-key", fingerprint, "rsa2048", "encr", "1d")
            data = gpg("--export-secret-subkeys", fingerprint)
            self.assert_wrapped_secret_refused(data)
            records, offset = [], 0
            while offset < len(data):
                header = data[offset]
                offset += 1
                if header & 0x40:
                    tag, length = header & 63, data[offset]
                    offset += 1
                    if 192 <= length < 224:
                        length = ((length - 192) << 8) + data[offset] + 192
                        offset += 1
                    elif length == 255:
                        length = int.from_bytes(data[offset:offset + 4], "big")
                        offset += 4
                    else:
                        self.assertLess(length, 224, "no partial key packets expected")
                else:
                    tag, kind = (header >> 2) & 15, header & 3
                    self.assertLess(kind, 3)
                    width = 1 << kind
                    length = int.from_bytes(data[offset:offset + width], "big")
                    offset += width
                body = data[offset:offset + length]
                self.assertEqual(len(body), length)
                records.append((tag, body))
                offset += length
            self.assertEqual(records[0][0], 5)
            self.assertIn(b"GNU\x01", records[0][1])
            self.assertIn(7, [tag for tag, _ in records])
            for framing in ("old", "new"):
                self.assert_wrapped_secret_refused(b"".join(packet(t, b, framing) for t, b in records))
                # Round 11: unknown non-critical extensions must not stop the
                # walker between this real GNU dummy and the secret subkey.
                extended = records[:1] + [(60, b"public extension")] + records[1:]
                self.assert_wrapped_secret_refused(b"".join(
                    packet(t, b, "new" if t == 60 else framing) for t, b in extended))
            self.audit(gpg("--export", fingerprint))
        finally:
            subprocess.run(["gpgconf", "--homedir", str(home), "--kill", "gpg-agent"],
                           check=True, capture_output=True)

    def test_lzma_alone_recurses_with_known_unknown_sizes_and_properties(self):
        secret = packet(7, key_body(), "new")
        for lc, lp, pb in ((3, 0, 2), (0, 0, 0), (0, 4, 4), (4, 0, 1)):
            for dictionary in (4096, 3 * 4096, 1 << 20):
                for data in (b"public patch", secret):
                    compressed = lzma.compress(data, format=lzma.FORMAT_ALONE, filters=[
                        dict(id=lzma.FILTER_LZMA1, dict_size=dictionary, lc=lc, lp=lp, pb=pb)])
                    for known in (False, True):
                        body = compressed[:5] + (len(data).to_bytes(8, "little") if known else compressed[5:13]) + compressed[13:]
                        self.assertEqual(lzma.decompress(body), data)
                        for kind, wrapped in containers(body):
                            with self.subTest(lc=lc, lp=lp, pb=pb, dictionary=dictionary, known=known, kind=kind):
                                if data == secret:
                                    with self.assertRaisesRegex(release.Refusal, "private key"):
                                        self.audit(wrapped)
                                else:
                                    audit = self.audit(wrapped, scan=True)
                                    self.assertIn(release.hashlib.sha256(data).hexdigest(), audit.installed)
        # A complete identifying header with damaged data must still fail closed.
        for broken in (compressed[:14], compressed[:-1], compressed[:14] + b"broken"):
            with self.subTest(broken=broken.hex()), self.assertRaisesRegex(release.Refusal, "archive"):
                self.audit(broken)

    def test_unsupported_magic_refused_and_suffix_alone_passes(self):
        # fx-relaudit: cabinets and common ar archives are read; damaged ones
        # are refused by their readers in every wrapping, like the others.
        for magic, refusal in ((b"7z\xbc\xaf\x27\x1c", "unsupported archive"),
                               (b"Rar!\x1a\x07", "unsupported archive"),
                               (b"MSCF", "unreadable cabinet archive"), (b"\x60\xea", "unsupported archive"),
                               (b"LZIP", "unsupported archive"), (b"\x1f\x9d", "unsupported archive"),
                               (b"!<arch>\n", "invalid ar member header"), (b"!<thin>\n", "unsupported archive")):
            for kind, wrapped in containers(magic + b"unsupported data"):
                with self.subTest(magic=magic.hex(), kind=kind), \
                     self.assertRaisesRegex(release.Refusal, refusal):
                    self.audit(wrapped)
        path = self.root / "input"
        path.write_bytes(b"plain public text")
        for suffix in (".lzma", ".7z", ".rar", ".cab", ".arj", ".lz", ".Z", ".DEB"):
            release.PayloadAudit(self.root, [], set()).file(path, "TEST" + suffix, self.root, scan=False)

    def test_lzma_small_dictionary_headers_cannot_bypass_the_guard(self):
        # liblzma's auto decoder accepts these headers and normalizes the
        # dictionary up to 4 KiB. Do not exclude them just to avoid ICO matches.
        secret = packet(7, key_body(), "new")
        original = lzma.compress(secret, format=lzma.FORMAT_ALONE, filters=[
            dict(id=lzma.FILTER_LZMA1, dict_size=4096)])
        for dictionary in (0, 1, 2, 3, 256):
            for known in (False, True):
                body = (original[:1] + dictionary.to_bytes(4, "little")
                        + (len(secret).to_bytes(8, "little") if known else original[5:13]) + original[13:])
                self.assertEqual(lzma.decompress(body), secret)
                with self.subTest(dictionary=dictionary, known=known):
                    self.assert_wrapped_secret_refused(body)

    def test_lzma_properties_without_range_initialization_are_data(self):
        # A real ICO corpus prefix has plausible .lzma properties and sizes,
        # but cannot initialize an LZMA range coder (first byte must be zero).
        self.audit(bytes.fromhex("00000100000120200300000000e901000015000000008040000000000800801b"))

    def zip_names(self, local, central, *, directory=False):
        self.assertEqual(len(local), len(central))
        placeholder = b"n" * (len(local) - int(directory)) + (b"/" if directory else b"")
        stream = io.BytesIO()
        with zipfile.ZipFile(stream, "w") as archive:
            archive.writestr(placeholder.decode(), b"" if directory else b"public")
        data = bytearray(stream.getvalue())
        offset = data.index(b"PK\x01\x02")
        data[30:30 + len(local)] = local
        data[offset + 46:offset + 46 + len(central)] = central
        return bytes(data)

    def test_zip_raw_names_reject_nul_controls_in_both_headers(self):
        for control in (0, 1, 9, 10, 13, 31, 127):
            for directory in (False, True):
                unsafe = b"safe" + bytes([control]) + b"hidden" + (b"/" if directory else b"")
                clean = unsafe.replace(bytes([control]), b"_")
                for local, central in ((unsafe, unsafe), (unsafe, clean), (clean, unsafe)):
                    for nested in (False, True):
                        data = self.zip_names(local, central, directory=directory)
                        if nested:
                            data = dict(containers(data))["w:xz"]
                        with self.subTest(control=control, directory=directory, local=local, central=central, nested=nested), \
                             self.assertRaisesRegex(release.Refusal, "ZIP.*(name|header)|control-character"):
                            self.audit(data)

    def test_zip_raw_header_mismatches_refused_even_for_directories(self):
        for directory in (False, True):
            for local, central in ((b"other", b"clean"), (b"../xx", b"clean")):
                if directory:
                    local, central = local + b"/", central + b"/"
                with self.subTest(directory=directory, local=local), \
                     self.assertRaisesRegex(release.Refusal, "ZIP.*(name|header)"):
                    self.audit(self.zip_names(local, central, directory=directory))

    def test_zip_header_name_encoding_mismatch_refused(self):
        for directory in (False, True):
            name = b"plain/" if directory else b"plain"
            for central in (False, True):
                data = bytearray(self.zip_names(name, name, directory=directory))
                # Identical ASCII text, different interpretation flags.
                offset = data.index(b"PK\x01\x02") + 9 if central else 7
                data[offset] ^= 8  # bit 11, UTF-8
                with self.subTest(directory=directory, central=central), \
                     self.assertRaisesRegex(release.Refusal, "ZIP.*encoding mismatch"):
                    self.audit(data)

    def test_zip_unicode_controls_are_refused_without_rejecting_cp437_letters(self):
        for control in (128, 133, 159):
            for directory in (False, True):
                stream = io.BytesIO()
                with zipfile.ZipFile(stream, "w") as archive:
                    archive.writestr("bad" + chr(control) + "name" + ("/" if directory else ""), b"")
                with self.subTest(control=control, directory=directory), \
                     self.assertRaisesRegex(release.Refusal, "control-character ZIP name"):
                    self.audit(stream.getvalue())

    def test_zip_valid_names_encodings_zip64_and_preamble(self):
        for preamble in (b"", b"self extracting preamble\n"):
            stream = io.BytesIO(preamble)
            stream.seek(0, 2)
            with zipfile.ZipFile(stream, "w", zipfile.ZIP_DEFLATED) as archive:
                archive.writestr("empty/", b"")
                archive.writestr("plain.txt", b"public")
                archive.writestr("unicode/caf\u00e9.txt", b"public")
                with archive.open("zip64.txt", "w", force_zip64=True) as entry:
                    entry.write(b"public")
            if preamble:  # Round 17: ignored ZIP prefixes require refusal.
                with self.assertRaisesRegex(release.Refusal, "ZIP archive prefix"):
                    self.audit(stream.getvalue())
            else:
                self.assertEqual(self.audit(stream.getvalue()).findings, [])
        self.audit(self.zip_names(b"caf\x82.txt", b"caf\x82.txt"))  # CP437


if __name__ == "__main__":
    unittest.main()
