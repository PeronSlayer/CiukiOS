"""Round 17: readers must not silently discard unaudited container bytes."""
import bz2
import gzip
import io
import lzma
from pathlib import Path
import struct
import sys
import tarfile
import unittest
import zipfile

sys.path[:0] = [str(Path(__file__).resolve().parents[2] / "scripts"),
                str(Path(__file__).resolve().parent)]
import release_stable as release
from test_release_detector_round9 import containers
from test_release_detector_round13 import alone
import test_release_detector_round15 as round15


def zipped(data=b"public", *, method=zipfile.ZIP_DEFLATED, comment=b"", extra=b"", directory=False):
    stream = io.BytesIO()
    with zipfile.ZipFile(stream, "w", method) as archive:
        entry = zipfile.ZipInfo("upstream/" if directory else "upstream/data.bin")
        entry.compress_type = method
        entry.extra = extra
        entry.comment = comment
        archive.writestr(entry, data)
    return stream.getvalue()


def insert_zip_gap(data, offset, gap):
    """Keep the directory offsets valid so ZipFile really ignores the gap."""
    data = bytearray(data)
    end = data.rindex(b"PK\x05\x06")
    central = struct.unpack_from("<I", data, end + 16)[0]
    cursor = central
    while cursor < end:
        local = struct.unpack_from("<I", data, cursor + 42)[0]
        if local >= offset:
            struct.pack_into("<I", data, cursor + 42, local + len(gap))
        lengths = struct.unpack_from("<HHH", data, cursor + 28)
        cursor += 46 + sum(lengths)
    if central >= offset:
        struct.pack_into("<I", data, end + 16, central + len(gap))
    return bytes(data[:offset] + gap + data[offset:])


class ReleaseDetectorRound17Tests(unittest.TestCase):
    setUp = round15.ReleaseDetectorRound15Tests.setUp
    audit = round15.ReleaseDetectorRound15Tests.audit

    def assert_wrappers_refused(self, data):
        for kind, wrapped in containers(data):
            with self.subTest(wrapper=kind), self.assertRaises(release.Refusal):
                self.audit(wrapped)

    def test_zip_suffix_cannot_hide_split_keys_or_split_tar(self):
        stream = io.BytesIO()
        with tarfile.open(fileobj=stream, mode="w") as archive:
            item = tarfile.TarInfo("../outside.txt")
            item.size = 6
            archive.addfile(item, io.BytesIO(b"public"))
        for payload in (self.secret, stream.getvalue()):
            for split in (1, min(100, len(payload) // 2)):
                data = alone(b"public patch") + alone(payload[:split]) + alone(payload[split:])
                self.assert_wrappers_refused(data + b"PK\x05\x06" + b"\0" * 18)

    def test_zip_prefix_and_gaps_are_refused_even_when_offsets_are_correct(self):
        stream = io.BytesIO()
        with zipfile.ZipFile(stream, "w") as archive:
            archive.writestr("one.txt", b"public")
            archive.writestr("two.txt", b"public")
        data = stream.getvalue()
        offsets = (0, data.index(b"PK\x03\x04", 4), data.index(b"PK\x01\x02"))
        for offset in offsets:
            for gap in (b"\0", alone(self.secret)):
                modified = insert_zip_gap(data, offset, gap)
                with zipfile.ZipFile(io.BytesIO(modified)) as archive:
                    self.assertIsNone(archive.testzip())
                with self.subTest(offset=offset, gap=gap[:4].hex()):
                    self.assert_wrappers_refused(modified)

    def test_zip_directory_and_comment_trailers_are_refused(self):
        data = zipped()
        end = data.rindex(b"PK\x05\x06")
        for tail in (b"\0", alone(self.secret)):
            for modified in (data + tail, data[:end] + tail + data[end:]):
                with self.subTest(tail=tail[:4].hex()):
                    self.assert_wrappers_refused(modified)
        stream = io.BytesIO(data)
        with zipfile.ZipFile(stream, "a") as archive:
            archive.comment = b"public comment"
        self.assert_wrappers_refused(stream.getvalue() + alone(self.secret))

    def test_zip_metadata_views_are_audited(self):
        secret = alone(self.secret)
        for data in (zipped(comment=secret), zipped(extra=struct.pack("<HH", 0xbeef, len(secret)) + secret)):
            self.assert_wrappers_refused(data)
        stream = io.BytesIO(zipped())
        with zipfile.ZipFile(stream, "a") as archive:
            archive.comment = secret
        self.assert_wrappers_refused(stream.getvalue())

    def test_zip_member_compressed_tails_and_directory_data_are_refused(self):
        for method in (zipfile.ZIP_DEFLATED, zipfile.ZIP_BZIP2, zipfile.ZIP_LZMA):
            data = bytearray(zipped(method=method))
            central = data.index(b"PK\x01\x02")
            compressed = struct.unpack_from("<I", data, central + 20)[0]
            tail = alone(self.secret)
            struct.pack_into("<I", data, 18, compressed + len(tail))
            struct.pack_into("<I", data, central + 20, compressed + len(tail))
            modified = insert_zip_gap(bytes(data), central, tail)
            with zipfile.ZipFile(io.BytesIO(modified)) as archive:
                self.assertEqual(archive.read("upstream/data.bin"), b"public")
            with self.subTest(method=method):
                self.assert_wrappers_refused(modified)
        self.assert_wrappers_refused(zipped(alone(self.secret), directory=True))

    def test_tar_end_blocks_and_member_padding_are_checked(self):
        stream = io.BytesIO()
        with tarfile.open(fileobj=stream, mode="w") as archive:
            item = tarfile.TarInfo("public.txt")
            item.size = 1
            archive.addfile(item, io.BytesIO(b"x"))
        data = stream.getvalue()
        for tail in (alone(self.secret), zipped(alone(self.secret)), b"garbage"):
            self.assert_wrappers_refused(data + tail)
            self.assert_wrappers_refused(data[:1024] + b"\0" * 1024 + tail)
        modified = bytearray(data)
        modified[513:513 + len(alone(self.secret))] = alone(self.secret)
        self.assert_wrappers_refused(bytes(modified))

    def test_zero_prefixed_plain_data_keeps_the_raw_key_check(self):
        # Round 18 supersedes the empty-tar interpretation: zero-prefixed
        # bytes are plain data, not a tar with a synthetic container tail.
        # Raw key material at that boundary still receives the key check.
        for blocks in (1, 4):
            data = b"\0" * (512 * blocks) + self.secret
            data += b"\0" * (-len(data) % 512)
            self.assert_wrappers_refused(data)
        self.audit(b"\0" * 2048 + b"public" + b"\0" * 506)
        self.audit(b"\0" * 512 + b"public")

    def test_tar_extension_metadata_and_non_file_payloads_are_checked(self):
        compressed = alone(self.secret)
        value = b"comment=" + compressed + b"\n"
        length = len(value) + 2
        while length != len(str(length)) + 1 + len(value):
            length = len(str(length)) + 1 + len(value)
        pax = str(length).encode() + b" " + value
        for kind, value in ((tarfile.XHDTYPE, pax),
                            (tarfile.GNUTYPE_LONGNAME, b"public.txt\0" + compressed),
                            (tarfile.DIRTYPE, compressed)):
            stream = io.BytesIO()
            with tarfile.open(fileobj=stream, mode="w") as archive:
                entry = tarfile.TarInfo("extension")
                entry.type, entry.size = kind, len(value)
                archive.addfile(entry, io.BytesIO(value))
                archive.addfile(tarfile.TarInfo("public.txt"))
            with self.subTest(kind=kind):
                self.assert_wrappers_refused(stream.getvalue())

    def test_tar_header_ignored_fields_cannot_hide_container_views(self):
        for mode, offset in ((tarfile.USTAR_FORMAT, 11), (tarfile.USTAR_FORMAT, 158),
                             (tarfile.USTAR_FORMAT, 266), (tarfile.USTAR_FORMAT, 501),
                             (tarfile.GNU_FORMAT, 386)):
            stream = io.BytesIO()
            with tarfile.open(fileobj=stream, mode="w", format=mode) as archive:
                archive.addfile(tarfile.TarInfo("public.txt"))
            data = bytearray(stream.getvalue())
            hidden = alone(self.secret) if offset != 501 else b"nonzero"
            data[offset:offset + len(hidden)] = hidden
            data[148:156] = b"        "
            data[148:156] = ("%06o\0 " % sum(data[:512])).encode()
            with self.subTest(format=mode, offset=offset):
                self.assert_wrappers_refused(bytes(data))

    def test_compression_tails_concatenations_and_compressed_tar_tails_are_refused(self):
        stream = io.BytesIO()
        with tarfile.open(fileobj=stream, mode="w") as archive:
            archive.addfile(tarfile.TarInfo("public.txt"))
        for compress in (gzip.compress, bz2.compress, lzma.compress):
            for payload in (b"public", stream.getvalue()):
                for tail in (b"\0", b"garbage", alone(self.secret), compress(self.secret)):
                    with self.subTest(format=compress.__module__, tar=payload[:6] != b"public", tail=tail[:6].hex()):
                        self.assert_wrappers_refused(compress(payload) + tail)

    def test_gzip_optional_fields_are_audited(self):
        secret = alone(self.secret)
        # FEXTRA can hold arbitrary binary bytes; FNAME/FCOMMENT are NUL terminated.
        data = gzip.compress(b"public", mtime=0)
        extra = struct.pack("<HH", 0x4141, len(secret)) + secret
        self.assert_wrappers_refused(data[:3] + b"\x04" + data[4:10]
                                     + len(extra).to_bytes(2, "little") + extra + data[10:])
        for flag in (8, 16):
            # A compressed stream without NUL in a text field.
            field = b"-----BEGIN PRIVATE KEY-----"
            self.assert_wrappers_refused(data[:3] + bytes([flag]) + data[4:10] + field + b"\0" + data[10:])

    def test_valid_containers_descriptors_zip64_and_metadata_keep_working(self):
        for method in (zipfile.ZIP_STORED, zipfile.ZIP_DEFLATED, zipfile.ZIP_BZIP2, zipfile.ZIP_LZMA):
            self.audit(zipped(method=method, comment=b"public comment",
                              extra=struct.pack("<HH", 0xbeef, 6) + b"public"))
        class NonSeekable(io.BytesIO):
            def seekable(self):
                return False
            def seek(self, *args):
                raise io.UnsupportedOperation("streaming writer")
        for force64 in (False, True):
            for stream in (io.BytesIO(), NonSeekable()):
                with zipfile.ZipFile(stream, "w", zipfile.ZIP_DEFLATED) as archive:
                    with archive.open("public.txt", "w", force_zip64=force64) as member:
                        member.write(b"public")
                self.audit(stream.getvalue())
        for kind, data in containers(b"public data"):
            with self.subTest(kind=kind):
                self.assertEqual(self.audit(data).allowlist_hits, [])
        # Autotools source tarballs also carry V7 zero-magic headers with
        # ASCII device-number fields, which TarInfo still interprets.
        stream = io.BytesIO()
        with tarfile.open(fileobj=stream, mode="w", format=tarfile.USTAR_FORMAT) as archive:
            archive.addfile(tarfile.TarInfo("public.txt"))
        data = bytearray(stream.getvalue())
        data[257:265] = b"\0" * 8
        data[148:156] = b"        "
        data[148:156] = ("%06o\0 " % sum(data[:512])).encode()
        self.audit(bytes(data))
        for mode in (tarfile.GNU_FORMAT, tarfile.PAX_FORMAT):
            stream = io.BytesIO()
            with tarfile.open(fileobj=stream, mode="w", format=mode) as archive:
                item = tarfile.TarInfo("upstream/" + "long-name/" * 20 + "public.txt")
                if mode == tarfile.PAX_FORMAT:
                    item.pax_headers = {"mtime": "12.5", "comment": "public comment"}
                archive.addfile(item)
            self.assertEqual(self.audit(stream.getvalue()).allowlist_hits, [])

    def test_repository_pin_never_excuses_signed_container_ignored_bytes(self):
        for data in (alone(self.secret) + b"PK\x05\x06" + b"\0" * 18, zipped() + b"\0",
                     gzip.compress(b"public") + b"\0", bz2.compress(b"public") + b"garbage",
                     lzma.compress(b"public") + b"garbage"):
            with self.subTest(magic=data[:6].hex()), self.assertRaises(release.Refusal):
                self.audit(data, pinned=True)

    def test_zip64_directory_records_and_unsigned_descriptors_are_accounted_for(self):
        data = zipped()
        end = data.rindex(b"PK\x05\x06")
        central_size, central_offset = struct.unpack_from("<II", data, end + 12)
        wide = struct.pack("<4sQHHIIQQQQ", b"PK\x06\x06", 44, 45, 45,
                           0, 0, 1, 1, central_size, central_offset)
        locator = struct.pack("<4sIQI", b"PK\x06\x07", 0, end, 1)
        ending = struct.pack("<4sHHHHIIH", b"PK\x05\x06", 0, 0, 0xffff, 0xffff,
                             0xffffffff, 0xffffffff, 0)
        self.audit(data[:end] + wide + locator + ending)
        self.assert_wrappers_refused(data[:end] + b"gap" + wide + locator + ending)
        class NonSeekable(io.BytesIO):
            def seek(self, *args):
                raise io.UnsupportedOperation("streaming writer")
        stream = NonSeekable()
        with zipfile.ZipFile(stream, "w", zipfile.ZIP_DEFLATED) as archive:
            archive.writestr("public.txt", b"public")
        data = stream.getvalue()
        descriptor = data.index(b"PK\x07\x08")
        data = bytearray(data[:descriptor] + data[descriptor + 4:])
        end = data.rindex(b"PK\x05\x06")
        struct.pack_into("<I", data, end + 16, struct.unpack_from("<I", data, end + 16)[0] - 4)
        self.audit(bytes(data))


if __name__ == "__main__":
    unittest.main()
