"""fx-relaudit: cabinet and ar readers, pinned LZMA-alone payloads, the
Setup CD boot image, native layout 1 and checkout bytes in the release audit.

Primary sources: [MS-CAB] (Microsoft, 2011-03-04) 2.1-2.5 and 3.1;
[MS-MCI] (Microsoft, 2016-10-17) 2; FreeBSD ar(5); El Torito Bootable
CD-ROM Format Specification 1.0 (Phoenix/IBM, 1995-01-25) 2.1-2.2.
"""
import hashlib
import io
import json
import lzma
from pathlib import Path
import shutil
import struct
import subprocess
import sys
import tempfile
import unittest
from unittest.mock import patch
import zipfile
import zlib

sys.path[:0] = [str(Path(__file__).resolve().parents[2]),
                str(Path(__file__).resolve().parents[2] / "scripts")]
import release_stable as release
from scripts.win32 import cabinet as cab_writer
from scripts.win32 import fixtures

ROOT = Path(__file__).resolve().parents[2]
KEY = b"-----BEGIN PRIVATE KEY-----\nTESTONLY\n-----END PRIVATE KEY-----\n"
CAB_IMAGE_PATH = "/CiukiOS/System/Win32/Fixtures/fixture.cab"
MANIFEST = "/CiukiOS/System/Win32/Fixtures/fixtures.json"


def sha(data):
    return hashlib.sha256(data).hexdigest()


def build_cab(entries, method=1, *, history=True, checksums=True, reserve=b"", flags=0,
              version=(3, 1), size_delta=0, tail=b""):
    """One-folder cabinet ([MS-CAB] 2.1-2.4). entries: (name, data[, attribs])."""
    payload = b"".join(e[1] for e in entries)
    table, offset = bytearray(), 0
    for name, data, *rest in entries:
        raw = name if isinstance(name, bytes) else name.encode()
        table += struct.pack("<IIHHHH", len(data), offset, 0, 0x2821, 0, rest[0] if rest else 0x20) + raw + b"\0"
        offset += len(data)
    blocks, window = [], b""
    for at in range(0, len(payload), 32768):
        block = payload[at:at + 32768]
        if method == 0:
            packed = block
        elif method == 1:
            # [MS-MCI] 2: each block is a complete deflate stream that may
            # refer to the previous 32 KB of output.
            encoder = (zlib.compressobj(9, zlib.DEFLATED, -15, zdict=window) if history and window
                       else zlib.compressobj(9, zlib.DEFLATED, -15))
            packed = b"CK" + encoder.compress(block) + encoder.flush()
        else:
            packed = bytes(len(block) // 2 + 3)
        window = (window + block)[-32768:]
        sizes = struct.pack("<HH", len(packed), len(block))
        blocks.append(struct.pack("<I", cab_writer.checksum(sizes, cab_writer.checksum(packed)) if checksums else 0)
                      + sizes + packed)
    flags |= 0x0004 if reserve else 0
    reserve_field = struct.pack("<HBB", len(reserve), 0, 0) + reserve if reserve else b""
    files_offset = 36 + len(reserve_field) + 8
    data_offset = files_offset + len(table)
    total = data_offset + sum(map(len, blocks)) + len(tail) + size_delta
    header = struct.pack("<4sIIIIIBBHHHHH", b"MSCF", 0, total, 0, files_offset, 0, version[0], version[1],
                         1, len(entries), flags, 0x1234, 0)
    return header + reserve_field + struct.pack("<IHH", data_offset, len(blocks), method) + bytes(table) \
        + b"".join(blocks) + tail


def ar_member(field: bytes, data: bytes, *, size=None, pad=b"\n", mode=b"644"):
    header = (field.ljust(16) + b"0".ljust(12) + b"0".ljust(6) + b"0".ljust(6) + mode.ljust(8)
              + str(len(data) if size is None else size).encode().ljust(10) + b"`\n")
    return header + data + (pad if len(data) % 2 else b"")


class Base(unittest.TestCase):
    def setUp(self):
        temporary = tempfile.TemporaryDirectory()
        self.addCleanup(temporary.cleanup)
        self.root = Path(temporary.name)

    def auditor(self, free=(), rows=()):
        return release.PayloadAudit(self.root, [], set(free), public_test_keys={
            "schema_version": 1, "keys": [], "compressed_fixtures": list(rows)})

    def check(self, data, name="pkg.bin", *, scan=True, audit=None, free=()):
        audit = audit or self.auditor(free)
        path = self.root / "payload"
        path.write_bytes(data)
        audit.file(path, name, self.root, scan=scan)
        return audit


class CabinetTests(Base):
    def test_clean_mszip_cabinet_members_are_audited(self):
        files = {"readme.txt": b"public text\n", "dir/big.bin": bytes(range(256)) * 300}
        audit = self.check(cab_writer.mszip(files), "pkg.cab")
        self.assertEqual(audit.findings, [])
        self.assertEqual(audit.allowlist_hits, [])
        for data in files.values():
            self.assertIn(sha(data), audit.installed)

    def test_stored_history_and_reserve_cabinets_decode_exactly(self):
        text = b"".join(b"line %06d of a repeated public payload\n" % i for i in range(4000))
        for method, reserve in ((0, b""), (1, b""), (1, b"RSV1")):
            with self.subTest(method=method, reserve=reserve):
                data = build_cab([("a.txt", text), ("b.txt", b"second\n")], method, reserve=reserve)
                audit = self.check(data, "pkg.cab")
                self.assertIn(sha(text), audit.installed)
                self.assertIn(sha(b"second\n"), audit.installed)
                self.assertEqual(audit.findings, [])

    def test_planted_test_key_in_cabinet_is_found_or_refused(self):
        for builder in (lambda f: cab_writer.mszip(dict(f)), lambda f: build_cab(list(f), 0)):
            data = builder([("docs/a.txt", b"public\n"), ("docs/key.txt", KEY)])
            audit = self.check(data, "pkg.cab")
            self.assertIn("private key in installed file: pkg.cab:docs/key.txt", audit.findings)
            # Stored members are refused on the raw cabinet bytes already.
            with self.assertRaisesRegex(release.Refusal, "private key in source archive: pkg.cab"):
                self.check(data, "pkg.cab", scan=False)
        data = cab_writer.mszip({"id_rsa": b"not a key\n"})
        self.assertIn("private key file name: pkg.cab:id_rsa", self.check(data, "pkg.cab").findings)
        # The same cabinet nested in a ZIP keeps every guard.
        nested = io.BytesIO()
        with zipfile.ZipFile(nested, "w") as archive:
            archive.writestr("inner.cab", cab_writer.mszip({"key.txt": KEY}))
        self.assertIn("private key in installed file: outer.zip:inner.cab:key.txt",
                      self.check(nested.getvalue(), "outer.zip").findings)

    def test_key_in_cabinet_reserve_area_is_found(self):
        data = build_cab([("a.txt", b"public\n")], 1, reserve=KEY)
        self.assertTrue(any("private key" in f for f in self.check(data, "pkg.cab").findings))

    def test_unsafe_or_duplicate_member_names_are_refused(self):
        for names in ((b"../escape.txt",), (b"/abs.txt",), (b"a\\..\\..\\b.txt",), (b"a\x01b",),
                      (b"same.txt", b"SAME.TXT"), (b"x" * 257,)):
            entries = [(n, b"data %d\n" % i) for i, n in enumerate(names)]
            with self.subTest(names=names), self.assertRaisesRegex(release.Refusal, "cabinet|unsafe|duplicate"):
                self.check(build_cab(entries), "pkg.cab")
        with self.assertRaisesRegex(release.Refusal, "private keyring path|private GnuPG"):
            self.check(cab_writer.mszip({"private-keys-v1.d/x.key": b"data\n"}), "pkg.cab")
        # _A_NAME_IS_UTF ([MS-CAB] 2.4) selects strict UTF-8; others are ASCII.
        self.check(build_cab([("caf\u00e9.txt".encode(), b"x\n", 0xA0)]), "pkg.cab")
        for raw, attribs in (("caf\u00e9.txt".encode(), 0x20), (b"\xff.txt", 0xA0), (b"a.txt", 0x120)):
            with self.subTest(raw=raw, attribs=attribs), self.assertRaisesRegex(release.Refusal, "cabinet"):
                self.check(build_cab([(raw, b"x\n", attribs)]), "pkg.cab")

    def test_malformed_cabinets_are_refused(self):
        good = [("a.txt", b"public text\n" * 4000)]
        cases = {
            "lzx": build_cab(good, 0x1503),
            "quantum": build_cab(good, 0x0702),
            "unknown method": build_cab(good, 0x0004),
            "version": build_cab(good, version=(2, 1)),
            "cabinet set": build_cab(good, flags=0x0001),
            "bigger header": build_cab(good, size_delta=1),
            "trailing bytes": build_cab(good, tail=b"\0"),
            "truncated": build_cab(good)[:-1],
            "reserved field": (lambda d: d[:4] + b"\1" + d[5:])(build_cab(good)),
        }
        data = bytearray(build_cab(good, checksums=True))
        data[-1] ^= 0xFF
        cases["checksum"] = bytes(data)
        data = bytearray(build_cab(good, checksums=False))
        data[-1] ^= 0xFF
        cases["bad deflate"] = bytes(data)
        data = bytearray(build_cab(good, checksums=False))
        offset = struct.unpack_from("<I", data, 36)[0]
        data[offset + 8:offset + 10] = b"XX"
        cases["signature"] = bytes(data)
        # Folder bytes owned by no file (gap at the folder end).
        data = bytearray(build_cab(good, method=0))
        struct.pack_into("<I", data, 44, len(good[0][1]) - 1)
        cases["unowned bytes"] = bytes(data)
        for label, data in cases.items():
            for scan in (True, False):
                with self.subTest(case=label, scan=scan), \
                        self.assertRaisesRegex(release.Refusal, "unreadable cabinet archive: pkg.cab"):
                    self.check(data, "pkg.cab", scan=scan)

    def test_cabinet_with_a_zip_view_is_ambiguous(self):
        tail = io.BytesIO()
        with zipfile.ZipFile(tail, "w") as archive:
            archive.writestr("hidden.txt", KEY)
        data = build_cab([("a.txt", b"public\n")], tail=tail.getvalue())
        with self.assertRaisesRegex(release.Refusal, "ambiguous archive"):
            self.check(data, "pkg.cab")

    def test_unsupported_signatures_stay_refused(self):
        for data in (b"!<thin>\n" + bytes(600), b"7z\xbc\xaf\x27\x1c" + bytes(600)):
            with self.subTest(magic=data[:8]), self.assertRaisesRegex(release.Refusal, "unsupported archive"):
                self.check(data)


class CabinetImageRowTests(Base):
    """An undecodable cabinet passes only with its exact build-declared
    top-level image row (fx-rcpkg model), never at depth or by signature."""

    def setUp(self):
        super().setUp()
        self.data = build_cab([("a.txt", b"public text\n" * 50)], 0x1503)
        self.row = {"image_path": CAB_IMAGE_PATH, "member_sha256": sha(self.data), "size": len(self.data),
                    "provenance": "test-only undecodable LZX cabinet"}

    def payloads(self, data=None, declared=None):
        data = self.data if data is None else data
        return {CAB_IMAGE_PATH: data, MANIFEST: json.dumps({
            "schema": 1, "files": {"fixture.cab": declared or sha(data)}}).encode()}

    def audit(self, payloads=None, row=None, *, allow=True, depth=0, scan=True):
        payloads = self.payloads() if payloads is None else payloads
        audit = self.auditor(rows=[self.row if row is None else row])

        def command(*args, **kwargs):
            if args[0] == "mdir":
                return "\n".join("::" + name for name in payloads)
            Path(args[-1]).write_bytes(payloads[args[-2][2:]])
            return ""

        image = self.root / "image"
        with patch.object(release, "fat_volume", side_effect=lambda p: "test.fat" if p == image else None), \
                patch.object(release, "command", side_effect=command):
            audit.fat(image, self.root, scan=scan, where="img:", allow_image_fixtures=allow, depth=depth)
        return audit

    def test_exact_row_and_declaration_pass_as_opaque(self):
        audit = self.audit()
        self.assertEqual(audit.allowlist_hits, [dict(self.row, path="img:" + CAB_IMAGE_PATH[1:])])
        self.assertIn(self.row["member_sha256"], audit.installed)

    def test_without_its_exact_row_it_is_refused(self):
        refusals = [
            dict(row=dict(self.row, member_sha256="a" * 64)),
            dict(row=dict(self.row, size=self.row["size"] + 1)),
            dict(row=dict(self.row, image_path="/CiukiOS/System/Win32/Fixtures/other.cab")),
            dict(payloads=self.payloads(declared="b" * 64)),
            dict(payloads={CAB_IMAGE_PATH: self.data}),
            dict(payloads={"/Elsewhere/fixture.cab": self.data, MANIFEST: self.payloads()[MANIFEST]}),
            dict(allow=False), dict(depth=1), dict(scan=False),
        ]
        for case in refusals:
            with self.subTest(case=sorted(case)), \
                    self.assertRaisesRegex(release.Refusal, "unreadable cabinet archive|differs"):
                self.audit(**case)

    def test_changed_bytes_with_a_matching_row_are_still_bound(self):
        data = self.data[:-1] + b"\1"
        with self.assertRaisesRegex(release.Refusal, "unreadable cabinet archive"):
            self.audit(self.payloads(data))

    def test_nested_copy_cannot_borrow_the_row(self):
        nested = io.BytesIO()
        with zipfile.ZipFile(nested, "w") as archive:
            archive.writestr(CAB_IMAGE_PATH[1:], self.data)
        payloads = self.payloads()
        payloads["/nested.zip"] = nested.getvalue()
        with self.assertRaisesRegex(release.Refusal, "unreadable cabinet archive: .*nested.zip:"):
            self.audit(payloads)

    def test_a_decodable_cabinet_row_never_hides_members(self):
        data = cab_writer.mszip({"key.txt": KEY})
        row = dict(self.row, member_sha256=sha(data), size=len(data))
        audit = self.audit(self.payloads(data), row=row)
        self.assertEqual(audit.allowlist_hits, [])
        self.assertTrue(any("private key in installed file" in f for f in audit.findings))


class ArTests(Base):
    def gnu(self, members, *, symtab=b"\0\0\0\0", names=None):
        data = release.AR_MAGIC
        if symtab is not None:
            data += ar_member(b"/", symtab)
        if names is not None:
            data += ar_member(b"//", names)
        for field, body in members:
            data += ar_member(field, body)
        return data

    def test_gnu_and_bsd_members_are_audited(self):
        long = b"a_member_name_longer_than_sixteen.o"
        gnu = self.gnu([(b"short.o/", b"odd"), (b"/0", b"long body\n")], names=long + b"/\n")
        audit = self.check(gnu, "libx.a")
        self.assertEqual(audit.findings, [])
        self.assertIn(sha(b"odd"), audit.installed)
        self.assertIn(sha(b"long body\n"), audit.installed)
        name = b"bsd_long_name.o\0"
        bsd = release.AR_MAGIC + ar_member(b"#1/16", name + b"bsd body", size=16 + 8)
        self.assertIn(sha(b"bsd body"), self.check(bsd, "libb.a").installed)

    @unittest.skipUnless(shutil.which("ar"), "binutils ar required")
    def test_archive_from_the_host_ar_tool(self):
        work = self.root / "ar"
        work.mkdir()
        for name, body in (("first_member_with_a_long_name.txt", b"one\n"), ("b.txt", b"two")):
            (work / name).write_bytes(body)
        subprocess.run(["ar", "rcD", "lib.a", "first_member_with_a_long_name.txt", "b.txt"], cwd=work,
                       check=True, stdout=subprocess.PIPE, stderr=subprocess.PIPE)
        audit = self.check((work / "lib.a").read_bytes(), "lib.a")
        self.assertIn(sha(b"one\n"), audit.installed)
        self.assertIn(sha(b"two"), audit.installed)

    def test_planted_key_in_member_or_table_is_found_or_refused(self):
        data = self.gnu([(b"key.o/", KEY)])
        self.assertIn("private key in installed file: libx.a:key.o", self.check(data, "libx.a").findings)
        with self.assertRaisesRegex(release.Refusal, "private key in source archive"):
            self.check(data, "libx.a", scan=False)
        data = self.gnu([(b"a.o/", b"ab")], symtab=KEY)
        self.assertTrue(any("private key" in f for f in self.check(data, "libx.a").findings))
        data = self.gnu([(b"a.o/", b"ab")], names=b"/home/builder/x.o/\n")
        self.assertTrue(any("build-host home path" in f for f in self.check(data, "libx.a").findings))

    def test_malformed_archives_are_refused(self):
        cases = {
            "padding": release.AR_MAGIC + ar_member(b"a.o/", b"odd", pad=b"\0"),
            "truncated": self.gnu([(b"a.o/", b"abcd")])[:-1],
            "header terminator": (release.AR_MAGIC + ar_member(b"a.o/", b"ab"))[:-3] + b"x\nab",
            "size field": release.AR_MAGIC + ar_member(b"a.o/", b"ab", size="2x"),
            "mode field": release.AR_MAGIC + ar_member(b"a.o/", b"ab", mode=b"689"),
            "duplicate": self.gnu([(b"a.o/", b"ab"), (b"a.o/", b"cd")]),
            "misplaced symtab": release.AR_MAGIC + ar_member(b"a.o/", b"ab") + ar_member(b"/", b"\0\0\0\0"),
            "late name table": release.AR_MAGIC + ar_member(b"a.o/", b"ab") + ar_member(b"//", b"x/\n"),
            "name outside table": self.gnu([(b"/40", b"ab")], names=b"x.o/\n"),
            "unterminated name": self.gnu([(b"/0", b"ab")], names=b"x.o\n\n"),
            "slash name": self.gnu([(b"a/b.o", b"ab")]),
            "unsafe long name": self.gnu([(b"/0", b"ab")], names=b"../x.o/\n"),
            "bsd name length": release.AR_MAGIC + ar_member(b"#1/99", b"ab"),
            "empty": release.AR_MAGIC,
            "symbol table only": release.AR_MAGIC + ar_member(b"/", b"\0\0\0\0"),
        }
        for label, data in cases.items():
            with self.subTest(case=label), self.assertRaises(release.Refusal):
                self.check(data, "libx.a")

    def test_ar_with_a_zip_view_is_ambiguous(self):
        tail = io.BytesIO()
        with zipfile.ZipFile(tail, "w") as archive:
            archive.writestr("hidden.txt", KEY)
        data = self.gnu([(b"z.o/", tail.getvalue() + (b"\n" if len(tail.getvalue()) % 2 else b""))])
        with self.assertRaisesRegex(release.Refusal, "ambiguous archive"):
            self.check(data, "libx.a")


class PinnedLzmaTests(Base):
    """Lead decision 3 (fx-relaudit round 2): no class rule. A pinned public
    payload that merely fits the LZMA-alone header passes only through its
    own `volume_path` row (path in its FAT volume, SHA-256, size, provenance),
    as a direct FAT volume member whose digest is pinned at the commit.
    Round 3: the row also names that volume (`volume`); see
    test_release_relaudit_round3.PinnedVolumeTests for real nested volumes."""

    VOLUME = "System/dos/UNIFIED.IMG"

    def setUp(self):
        super().setUp()
        spec = next(s for s in fixtures.manifests() if s["id"] == "bad-dos-magic")
        self.data = bytes(fixtures.synthetic(spec))
        self.assertTrue(release.lzma_alone_header(self.data[:512]))
        self.row = {"volume_path": "GAME/DEMO.BIN", "volume": self.VOLUME, "member_sha256": sha(self.data),
                    "size": len(self.data), "provenance": "test pin: tests/dos-titles/example.json"}

    def pinned(self, data, name="GAME/DEMO.BIN", *, rows=None, free=None, volume_member=True, scan=True,
               volume=VOLUME):
        audit = self.auditor({sha(self.data)} if free is None else free, [self.row] if rows is None else rows)
        path = self.root / "payload"
        path.write_bytes(data)
        audit.file(path, name, self.root, scan=scan, volume_member=volume_member, volume=volume)
        return audit

    def test_exact_row_passes_as_opaque_and_listed(self):
        audit = self.pinned(self.data)
        self.assertEqual(len(audit.allowlist_hits), 1)
        hit = audit.allowlist_hits[0]
        self.assertEqual((hit["member_sha256"], hit["size"], hit["path"]), (sha(self.data), len(self.data), "GAME/DEMO.BIN"))
        self.assertTrue(hit["pinned_payload"])
        self.assertEqual(hit["volume_path"], "GAME/DEMO.BIN")

    def test_without_its_exact_row_it_is_refused(self):
        other = dict(self.row, volume_path="GAME/OTHER.BIN")
        cases = {
            "pinned digest but no row (the round-1 class rule)": dict(rows=[]),
            "row for another path": dict(rows=[other]),
            "copied to another path": dict(name="GAME/COPY.BIN"),
            "case differs": dict(name="game/demo.bin"),
            "row size differs": dict(rows=[dict(self.row, size=len(self.data) + 1)]),
            "digest not pinned at the commit": dict(free=set()),
            "not a FAT volume member": dict(volume_member=False),
            "source scan": dict(scan=False),
            "another volume": dict(volume="System/dos/OTHER.IMG"),
            "volume unknown (nested)": dict(volume=None),
        }
        for label, kwargs in cases.items():
            with self.subTest(label), self.assertRaisesRegex(release.Refusal, "unreadable compressed"):
                self.pinned(self.data, **kwargs)
        with self.assertRaisesRegex(release.Refusal, "unreadable compressed"):
            self.pinned(self.data[:-1] + b"x", free={sha(self.data[:-1] + b"x")})

    def test_decoded_pinned_children_keep_every_guard(self):
        data = lzma.compress(b"PK\x03\x04broken", format=lzma.FORMAT_ALONE)
        row = dict(self.row, member_sha256=sha(data), size=len(data))
        with self.assertRaisesRegex(release.Refusal, "archive"):
            self.pinned(data, rows=[row], free={sha(data)})

    def test_invalid_rows_are_refused(self):
        for row in (dict(self.row, volume_path="/GAME/DEMO.BIN"), dict(self.row, volume_path="GAME/../DEMO.BIN"),
                    dict(self.row, volume_path="GAME//DEMO.BIN"), dict(self.row, image_path="/CiukiOS/x.bin"),
                    dict(self.row, member="x"), dict(self.row, repository_path="tests/x.bin"),
                    dict(self.row, volume_path=7),
                    {k: v for k, v in self.row.items() if k != "volume"}, dict(self.row, volume="/System/dos/U.IMG"),
                    dict(self.row, volume="System/../U.IMG"), dict(self.row, volume=None)):
            with self.subTest(row=row), self.assertRaisesRegex(release.Refusal, "invalid|unsafe path"):
                self.auditor(rows=[row])

    @unittest.skipUnless(shutil.which("mformat") and shutil.which("mcopy") and shutil.which("mmd"), "mtools required")
    def test_fat_volume_member_matches_only_its_row(self):
        image = self.root / "volume.img"
        subprocess.run(["mformat", "-C", "-f", "1440", "-i", str(image), "::"], check=True, capture_output=True)
        subprocess.run(["mmd", "-i", str(image), "::/GAME"], check=True, capture_output=True)
        source = self.root / "demo.bin"
        source.write_bytes(self.data)
        subprocess.run(["mcopy", "-i", str(image), str(source), "::/GAME/DEMO.BIN"], check=True, capture_output=True)
        audit = self.auditor({sha(self.data)}, [self.row])
        audit.fat(image, self.root, where="disk.img:", volume=self.VOLUME)
        self.assertEqual([h["path"] for h in audit.allowlist_hits], ["disk.img:GAME/DEMO.BIN"])
        for rows in ([], [dict(self.row, volume_path="DEMO.BIN")]):
            with self.subTest(rows=rows), self.assertRaisesRegex(release.Refusal, "unreadable compressed"):
                self.auditor({sha(self.data)}, rows).fat(image, self.root, volume=self.VOLUME)


class CdTests(Base):
    @staticmethod
    def catalog(**changes):
        validation = bytearray(32)
        validation[0], validation[1] = 1, changes.get("platform", 0)
        validation[4:28] = b"TEST CATALOG".ljust(24, b"\0")
        validation[30:32] = changes.get("key", b"\x55\xaa")
        struct.pack_into("<H", validation, 28, (-sum(struct.unpack("<16H", validation))) & 0xFFFF)
        if changes.get("bad_sum"):
            validation[28] ^= 1
        initial = bytearray(32)
        initial[0], initial[1], initial[4] = 0x88, changes.get("media", 4), 0x0C
        struct.pack_into("<HI", initial, 6, 4, 20)
        initial[12] = changes.get("unused", 0)
        tail = changes.get("tail", b"")
        return bytes(validation + initial) + tail + bytes(2048 - 64 - len(tail))

    def test_el_torito_catalog(self):
        self.assertTrue(release.el_torito_catalog(self.catalog()))
        for change in (dict(key=b"\x55\xab"), dict(bad_sum=True), dict(media=5), dict(unused=1),
                       dict(platform=3), dict(tail=b"\x91")):
            with self.subTest(change=change):
                self.assertFalse(release.el_torito_catalog(self.catalog(**change)))
        self.assertFalse(release.el_torito_catalog(self.catalog() + bytes(2048)))

    def test_component_catalogue(self):
        text = "CIUKICMP1\nC\tbase\nF\tbase\tF0000001.BIN\t3\t" + "a" * 64 + "\t/System/a.txt\n"
        path = self.root / "SETUP.LST"
        path.write_text(text)
        self.assertEqual(release.component_catalogue(path), {"componen/f0000001.bin": "/System/a.txt"})
        for bad in ("CIUKICMP2\n", text + text.splitlines()[-1] + "\n", text.replace("F0000001", "X0000001"),
                    text.replace("\t/System/a.txt", "")):
            path.write_text(bad)
            with self.subTest(bad=bad[-30:]), self.assertRaises(release.Refusal):
                release.component_catalogue(path)


class NativeLayoutTests(Base):
    def setUp(self):
        super().setUp()
        self.marker = b"NATIVE LAYOUT 1\n"
        self.rows = [{"path": "/System/a.txt", "size": 1, "sha256": "a" * 64},
                     {"path": "/Boot/b.txt", "size": 1, "sha256": "b" * 64}]

    def layout(self, **changes):
        record = {"active_layout": 1, "placement": {"/System/a.txt": "/CiukiOS/System/a.txt"},
                  "marker": "/System/Update/NATIVE.LAY", "marker_sha256": sha(self.marker)}
        record.update(changes)
        return {"payloads": self.rows, "native_layout": record}

    def physical(self, disk, marker=None):
        def command(*args, **kwargs):
            self.assertEqual(args[:4], ("mcopy", "-i", "test.fat", "::/System/Update/NATIVE.LAY"))
            Path(args[4]).write_bytes(self.marker if marker is None else marker)
            return ""
        with patch.object(release, "fat_volume", return_value="test.fat"), \
                patch.object(release, "command", side_effect=command):
            return release.physical_payloads(disk, self.root / "image", self.root, self.root)

    def test_layout_zero_keeps_manifest_rows(self):
        disk = {"payloads": self.rows}
        self.assertIs(release.physical_payloads(disk, self.root / "image", self.root), self.rows)
        self.assertEqual(release.physical_path(disk, "/System/a.txt"), "/System/a.txt")
        with self.assertRaisesRegex(release.Refusal, "placement without"):
            release.physical_payloads({"payloads": self.rows, "native_layout": {"placement": {"/a": "/b"}}},
                                      self.root / "image", self.root)

    def test_layout_one_maps_moved_rows_and_binds_the_marker(self):
        disk = self.layout()
        rows = self.physical(disk)
        self.assertEqual([r["path"] for r in rows],
                         ["/CiukiOS/System/a.txt", "/Boot/b.txt", "/System/Update/NATIVE.LAY"])
        self.assertEqual(rows[-1], {"path": "/System/Update/NATIVE.LAY", "sha256": sha(self.marker),
                                    "size": len(self.marker)})
        self.assertEqual(release.physical_path(disk, "/system/A.TXT"), "/CiukiOS/System/a.txt")
        with self.assertRaisesRegex(release.Refusal, "marker differs"):
            self.physical(disk, marker=b"changed\n")

    def test_invalid_layout_records_are_refused(self):
        for changes in (dict(active_layout=2), dict(placement={"/System/missing.txt": "/x"}),
                        dict(placement={"/System/a.txt": "/x", "/SYSTEM/A.TXT": "/y"}),
                        dict(placement={"/System/a.txt": "/../x"}), dict(marker_sha256="bad"),
                        dict(marker=None)):
            with self.subTest(changes=changes), self.assertRaises(release.Refusal):
                self.physical(self.layout(**changes))


class IsoAuditTests(Base):
    """The El Torito boot image is audited first as a trusted top-level FAT in
    its physical layout; identical Setup component copies are not re-read."""

    def run_audit(self, *, component=b"payload", catalog=None, boot_sha=None, expect="eligibility reached"):
        boot, setup = b"BOOT IMAGE", b""
        catalog = CdTests.catalog() if catalog is None else catalog
        files = {"CIUKBOOT.IMG": boot, "BOOT.CAT": catalog, "COMPONEN/F0000001.BIN": component,
                 "COMPONEN/F0000002.BIN": b"other component"}
        setup = ("CIUKICMP1\nF\tbase\tF0000001.BIN\t7\t%s\t/System/a.txt\n"
                 "F\tbase\tF0000002.BIN\t15\t%s\t/System/b.txt\n" % ("0" * 64, "0" * 64)).encode()
        files["COMPONEN/SETUP.LST"] = setup
        iso_tree = [{"path": "/" + n, "size": len(d), "sha256": sha(d)} for n, d in files.items()]
        boot_files = [{"path": "/System/a.txt", "physical_path": "/CiukiOS/System/a.txt",
                       "size": 7, "sha256": sha(b"payload")},
                      {"path": "/System/b.txt", "size": 1, "sha256": "c" * 64}]
        info = {"root": self.root, "commit": "a" * 40, "policy": {}, "image": self.root / "base.img",
                "iso": self.root / "setup.iso", "config": {"source_tree": {"include": []}},
                "disk": {"payloads": [{"path": "/System/a.txt", "size": 7, "sha256": sha(b"payload")}]},
                "cd": {"iso_tree": iso_tree, "iso_command": ["xorriso", "-c", "BOOT.CAT"],
                       "iso": {"catalog_file_sha256": sha(catalog)},
                       "boot_image": {"iso_path": "/CIUKBOOT.IMG", "sha256": boot_sha or sha(boot),
                                      "bytes": len(boot), "files": boot_files}}}

        def command(*args, **kwargs):
            self.assertEqual(args[0], "xorriso")
            tree = Path(args[-1])
            for name, data in files.items():
                (tree / name).parent.mkdir(parents=True, exist_ok=True)
                (tree / name).write_bytes(data)
            return ""

        calls = []

        def fat(audit, image, scratch, expected=None, **kwargs):
            calls.append(("fat", image.name, [r["path"] for r in expected or []], kwargs))
            if image.name == "CIUKBOOT.IMG":
                return {"ciukios/system/a.txt": {"path": "/CiukiOS/System/a.txt", "size": 7,
                                                 "sha256": sha(b"payload")}}
            return {}

        def file(audit, path, name, scratch, *args, **kwargs):
            calls.append(("file", name, kwargs.get("interpret", True)))

        stop = SystemExit("eligibility reached")
        with patch.object(release, "shareware_hashes", return_value=set()), \
                patch.object(release, "load_inventory", return_value={}), \
                patch.object(release, "source_files", return_value={}), \
                patch.object(release, "command", side_effect=command), \
                patch.object(release.PayloadAudit, "fat", autospec=True, side_effect=fat), \
                patch.object(release.PayloadAudit, "file", autospec=True, side_effect=file), \
                patch.object(release.build_cd, "eligibility", side_effect=stop):
            with self.assertRaisesRegex(release.Refusal, expect):
                release.audit_inputs(info, self.root)
        return info, calls

    def test_boot_image_first_catalog_parsed_and_identical_copy_skipped(self):
        info, calls = self.run_audit()
        self.assertEqual(calls[0][:2], ("fat", "base.img"))
        self.assertEqual(calls[1], ("file", "ciukboot.img", False))
        self.assertEqual(calls[2], ("fat", "CIUKBOOT.IMG", ["/CiukiOS/System/a.txt", "/System/b.txt"],
                                    {"where": "ciukboot.img:", "allow_image_fixtures": True}))
        audited = {c[1]: c[2] for c in calls if c[0] == "file"}
        self.assertIs(audited["boot.cat"], False)
        self.assertNotIn("componen/f0000001.bin", audited)
        self.assertIs(audited["componen/f0000002.bin"], True)
        self.assertIs(audited["componen/setup.lst"], True)
        self.assertEqual(info["iso_component_copies"], 1)

    def test_a_differing_component_is_audited(self):
        info, calls = self.run_audit(component=b"payloaX")
        self.assertIn(("file", "componen/f0000001.bin", True), calls)
        self.assertEqual(info["iso_component_copies"], 0)

    def test_invalid_catalog_or_boot_record_is_refused(self):
        self.run_audit(catalog=CdTests.catalog(bad_sum=True), expect="invalid El Torito boot catalog")
        self.run_audit(boot_sha="d" * 64, expect="CD boot image differs from its record")


@unittest.skipUnless(shutil.which("git"), "git required")
class CheckoutObjectTests(Base):
    def git(self, *args, data=None):
        return subprocess.run(["git", "-c", "user.name=t", "-c", "user.email=t@example.invalid",
                               "-c", "commit.gpgsign=false", "-c", "core.hooksPath=/dev/null", *args], cwd=self.root, input=data,
                              check=True, stdout=subprocess.PIPE, stderr=subprocess.PIPE).stdout

    def commit(self, attributes):
        self.git("init", "-q")
        (self.root / ".gitattributes").write_text(attributes)
        (self.root / "dos").mkdir()
        (self.root / "dos" / "a.txt").write_bytes(b"one\ntwo\n")
        (self.root / "plain.txt").write_bytes(b"one\ntwo\n")
        self.git("add", ".gitattributes", "dos/a.txt", "plain.txt")
        self.git("commit", "-q", "-m", "test")
        commit = self.git("rev-parse", "HEAD").decode().strip()
        files = {}
        for line in self.git("ls-tree", "-r", commit).decode().splitlines():
            meta, name = line.split("\t")
            mode, _, oid = meta.split()
            files["ciukios/" + name] = (mode, oid)
        return commit, files

    @staticmethod
    def blob(data):
        return hashlib.sha1(b"blob %d\0" % len(data) + data).hexdigest()

    def test_checkout_conversion_follows_the_commit_attributes(self):
        commit, files = self.commit("dos/* text eol=crlf\n")
        result = release.checkout_objects(self.root, commit, files)
        self.assertEqual(result["ciukios/dos/a.txt"][1], self.blob(b"one\r\ntwo\r\n"))
        self.assertEqual(result["ciukios/plain.txt"], files["ciukios/plain.txt"])
        self.assertEqual(result["ciukios/.gitattributes"], files["ciukios/.gitattributes"])
        # Local configuration cannot change the expected bytes.
        self.git("config", "core.autocrlf", "true")
        self.assertEqual(release.checkout_objects(self.root, commit, files), result)

    def test_filter_drivers_are_refused(self):
        commit, files = self.commit("dos/* filter=custom\n")
        with self.assertRaisesRegex(release.Refusal, "filter driver"):
            release.checkout_objects(self.root, commit, files)


if __name__ == "__main__":
    unittest.main()
