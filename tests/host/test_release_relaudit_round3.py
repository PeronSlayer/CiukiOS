"""fx-relaudit round 3: a public tracked archive whose bytes equal a
private-root file, pinned payload rows bound to their FAT volume, and one
output budget per cabinet.

Primary sources: XCDROM 2.2 upstream archive
(https://www.ibiblio.org/pub/micro/pc-stuff/freedos/files/dos/cdrom/xcdrom/xcdrom22.zip);
FreeDOS 1.3 distribution verify.txt and packages/pkg-info/shsucdx.lsm;
[MS-CAB] (Microsoft, 2011-03-04) 2.1-2.4; Microsoft FAT specification 1.03.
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
import tarfile
import tempfile
import unittest
from unittest.mock import patch
import zipfile

ROOT = Path(__file__).resolve().parents[2]
sys.path[:0] = [str(ROOT), str(ROOT / "scripts")]
import release_stable as release
from scripts.win32 import cabinet as cab_writer
from scripts.win32 import fixtures

PUBLIC = "third_party/xcdrom-2.2/xcdrom22.zip"
PRIVATE = "third_party/drivers/xcdrom.zip"
MEMBER = "ciukios/" + PUBLIC
TOP = "sources/unidos.txz"
DECODED = TOP + ":" + TOP + ".unpacked:"
KEY = b"-----BEGIN PRIVATE KEY-----\nTESTONLY\n-----END PRIVATE KEY-----\n"
HAVE_MTOOLS = all(shutil.which(t) for t in ("mformat", "mcopy", "mmd"))


def sha(data):
    return hashlib.sha256(data).hexdigest()


def zip_bytes(members):
    buffer = io.BytesIO()
    with zipfile.ZipFile(buffer, "w", zipfile.ZIP_DEFLATED) as archive:
        for name, data in members.items():
            info = zipfile.ZipInfo(name, (2005, 1, 1, 0, 0, 0))
            info.compress_type = zipfile.ZIP_DEFLATED
            archive.writestr(info, data)
    return buffer.getvalue()


def txz(path, members):
    """A source archive laid out like scripts/source_archive.write (PAX tar
    in xz), with a small preset: host tests keep compressor memory low."""
    with lzma.open(path, "wb", format=lzma.FORMAT_XZ, preset=1) as compressed:
        with tarfile.open(fileobj=compressed, mode="w|", format=tarfile.PAX_FORMAT) as archive:
            for name, data in sorted(members.items()):
                info = tarfile.TarInfo(name)
                info.mode, info.size, info.mtime = 0o644, len(data), 1792540800
                archive.addfile(info, io.BytesIO(data))
    return path


# A synthetic driver archive: never the real private bytes in a fixture.
DATA = zip_bytes({"XCDROM.SYS": b"synthetic CD-ROM driver image\r\n" * 8, "README.TXT": b"synthetic notice\r\n" * 4})
ROW = {"repository_path": PUBLIC, "sha256": sha(DATA), "size": len(DATA), "private_path": PRIVATE,
       "provenance": "XCDROM 2.2 upstream archive https://www.ibiblio.org/pub/micro/pc-stuff/freedos/files/"
                     "dos/cdrom/xcdrom/xcdrom22.zip (synthetic test bytes)"}


class Base(unittest.TestCase):
    def setUp(self):
        temporary = tempfile.TemporaryDirectory()
        self.addCleanup(temporary.cleanup)
        self.root = Path(temporary.name)
        self.scratch = self.root / "scratch"
        self.scratch.mkdir()

    def private(self, relative=PRIVATE, data=DATA):
        path = self.root / relative
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_bytes(data)
        return path

    def auditor(self, rows=(ROW,), root=None, private_roots=()):
        return release.PayloadAudit(root or self.root, list(private_roots), set(), public_test_keys={
            "schema_version": 1, "keys": [], "compressed_fixtures": []}, private_duplicates=list(rows))


class PrivateDuplicateTests(Base):
    """Round 3 item 1: the public XCDROM archive has the bytes of the owner's
    private driver-pack copy. Only its own row admits it, and only as its own
    source member in a \\SOURCES archive."""

    def setUp(self):
        super().setUp()
        self.private()

    def source(self, members, name=TOP, *, audit=None, scan=False, where=""):
        audit = audit or self.auditor()
        path = txz(self.scratch / "archive.txz", members)
        audit.file(path, name, self.scratch, scan=scan, where=where)
        return audit

    def test_the_row_admits_exactly_that_file(self):
        audit = self.source({MEMBER: DATA, "ciukios/third_party/xcdrom-2.2/COPYING": b"GPL text\n" * 10})
        self.assertEqual(audit.allowlist_hits, [dict(ROW, private_duplicate=True, path=DECODED + MEMBER)])
        self.assertEqual(audit.decoded_sources, {DECODED: sha((self.scratch / "archive.txz").read_bytes())})

    def test_without_its_row_the_private_bytes_are_refused(self):
        with self.assertRaisesRegex(release.Refusal, f"private payload content: {MEMBER}"):
            self.source({MEMBER: DATA}, audit=self.auditor(rows=()))

    def test_renamed_copy_or_another_path_stays_refused(self):
        for name in ("ciukios/third_party/xcdrom-2.2/xcdrom.zip",        # renamed copy
                     "ciukios/third_party/xcdrom-2.2/XCDROM22.ZIP",      # case differs
                     "ciukios/third_party/other/xcdrom22.zip",           # another directory
                     "ciukios/third_party/xcdrom-2.2/copy/xcdrom22.zip",
                     PUBLIC):                                            # not the source-tree spelling
            with self.subTest(name=name), self.assertRaisesRegex(release.Refusal, "private payload content"):
                self.source({name: DATA})

    def test_installed_top_level_or_nested_copies_stay_refused(self):
        payload = self.scratch / "payload"
        payload.write_bytes(DATA)
        for name, scan in (("CiukiOS/System/Rescue/xcdrom22.zip", True), ("sources/xcdrom22.zip", False)):
            with self.subTest(name=name), self.assertRaisesRegex(release.Refusal, "private payload content"):
                self.auditor().file(payload, name, self.scratch, scan=scan)
        # Inside another archive of the source bundle (one level deeper).
        bundle = zip_bytes({MEMBER: DATA})
        with self.assertRaisesRegex(release.Refusal, "private payload content"):
            self.source({"ciukios/bundle.zip": bundle})
        # An uncompressed top-level tar has no decoded stream; a source
        # archive below another label is not a top-level \SOURCES archive.
        tar = self.scratch / "plain.tar"
        with tarfile.open(tar, "w", format=tarfile.PAX_FORMAT) as archive:
            info = tarfile.TarInfo(MEMBER)
            info.size = len(DATA)
            archive.addfile(info, io.BytesIO(DATA))
        with self.assertRaisesRegex(release.Refusal, "private payload content"):
            self.auditor().file(tar, "sources/unidos.tar", self.scratch, scan=False)
        with self.assertRaisesRegex(release.Refusal, "private payload content"):
            self.source({MEMBER: DATA}, where="ciukboot.img:")
        with self.assertRaisesRegex(release.Refusal, "private payload content"):
            self.source({MEMBER: DATA}, name="componen/unidos.txz")

    def test_a_different_or_an_extra_private_file_stays_refused(self):
        # The row names another private file than the one with these bytes.
        self.private("third_party/drivers/other.zip", DATA[::-1])
        other = dict(ROW, private_path="third_party/drivers/other.zip")
        with self.assertRaisesRegex(release.Refusal, "private payload content"):
            self.source({MEMBER: DATA}, audit=self.auditor(rows=[other]))
        # A second private copy of the same bytes is not covered by the row.
        self.private("third_party/drivers/copy-of-xcdrom.zip")
        with self.assertRaisesRegex(release.Refusal, "private payload content"):
            self.source({MEMBER: DATA})

    def test_a_stale_row_does_not_match_changed_bytes(self):
        changed = DATA + b"\0" * 7
        self.private(data=changed)
        with self.assertRaisesRegex(release.Refusal, "private payload content"):
            self.source({MEMBER: changed})

    def test_admitted_archive_members_keep_every_guard(self):
        data = zip_bytes({"XCDROM.SYS": b"synthetic driver\r\n" * 8, "KEY.TXT": KEY})
        self.private(data=data)
        row = dict(ROW, sha256=sha(data), size=len(data))
        with self.assertRaisesRegex(release.Refusal, "private key in source archive"):
            self.source({MEMBER: data}, audit=self.auditor(rows=[row]))

    def test_shsucdx_archive_members_are_checked_too(self):
        # Item 1, "same check for the SHSUCDX archive and its members": a
        # member equal to a private file is refused; rows cover whole public
        # files only, never archive members.
        com = b"synthetic SHSUCDX redirector\r\n" * 4
        self.private("third_party/drivers/shsucdx.com", com)
        archive = zip_bytes({"BIN/SHSUCDX.COM": com, "DOC/SHSUCDX/SHSUCDX.TXT": b"notice\n" * 10})
        name = "ciukios/third_party/freedos/1.3/rescue/shsucdx.zip"
        with self.assertRaisesRegex(release.Refusal, "private payload content: BIN/SHSUCDX.COM"):
            self.source({name: archive})
        member_row = dict(ROW, repository_path="third_party/freedos/1.3/rescue/shsucdx.zip/BIN/SHSUCDX.COM",
                          sha256=sha(com), size=len(com), private_path="third_party/drivers/shsucdx.com")
        with self.assertRaisesRegex(release.Refusal, "private payload content: BIN/SHSUCDX.COM"):
            self.source({name: archive}, audit=self.auditor(rows=[ROW, member_row]))

    def test_invalid_rows_are_refused(self):
        bad = [{k: v for k, v in ROW.items() if k != "private_path"}, dict(ROW, extra=1),
               dict(ROW, repository_path="/" + PUBLIC), dict(ROW, repository_path="third_party/../x.zip"),
               dict(ROW, repository_path="third_party/drivers/xcdrom.zip"),       # public path inside a private root
               dict(ROW, repository_path="third_party/Doom/x.zip"),
               dict(ROW, private_path="third_party/xcdrom-2.2/copy.zip"),         # private path outside the roots
               dict(ROW, private_path="/" + PRIVATE), dict(ROW, private_path="third_party/drivers/../x.zip"),
               dict(ROW, private_path="third_party/drivers"), dict(ROW, sha256="x"), dict(ROW, size=0),
               dict(ROW, size="1"), dict(ROW, provenance=" "), dict(ROW, provenance="the owner's copy"),
               "row"]
        for row in bad:
            with self.subTest(row=row), self.assertRaisesRegex(release.Refusal, "invalid private-duplicate"):
                self.auditor(rows=[row])
        with self.assertRaisesRegex(release.Refusal, "duplicate private-duplicate"):
            self.auditor(rows=[ROW, dict(ROW, private_path="third_party/drivers/copy.zip")])
        # A policy private root extends the roots the row is checked against.
        self.auditor(rows=[dict(ROW, private_path="build/private/x.zip")], private_roots=["build/private"])


class InventoryTests(Base):
    def inventory(self, rows):
        return {"schema_version": 1, "vendored": {}, "external": {}, "downloads": {}, "private_roots": [],
                "allowed_host_text": [], "private_duplicates": rows}

    def load(self, rows):
        with patch.object(release, "git_json", return_value=self.inventory(rows)):
            return release.load_inventory({"root": self.root, "commit": "a" * 40})

    def test_rows_load_and_invalid_rows_are_refused(self):
        self.assertEqual(self.load([ROW])["private_duplicates"], [ROW])
        self.assertEqual(self.load([])["private_duplicates"], [])
        for rows in ([dict(ROW, private_path="third_party/xcdrom-2.2/x.zip")], [ROW, ROW], {"x": 1}):
            with self.subTest(rows=rows), self.assertRaises(release.Refusal):
                self.load(rows)

    def test_rows_are_bound_to_the_public_and_the_private_bytes(self):
        info = {"root": self.root, "commit": "a" * 40, "private_roots": []}
        inventory = self.inventory([ROW])
        self.private()
        with patch.object(release, "git_bytes", return_value=DATA):
            self.assertEqual(release.private_duplicate_rows(info, inventory), [ROW])
        with patch.object(release, "git_bytes", return_value=DATA + b"x"), \
                self.assertRaisesRegex(release.Refusal, "differs from its public source"):
            release.private_duplicate_rows(info, inventory)
        for data in (None, DATA[:-1] + b"X"):
            with self.subTest(private=data):
                (self.root / PRIVATE).unlink(missing_ok=True)
                if data is not None:
                    self.private(data=data)
                with patch.object(release, "git_bytes", return_value=DATA), \
                        self.assertRaisesRegex(release.Refusal, "absent or different private file"):
                    release.private_duplicate_rows(info, inventory)

    def test_the_real_row_matches_the_tracked_public_and_private_files(self):
        inventory = json.loads((ROOT / release.RELEASE_SOURCES).read_text())
        self.assertEqual([r["repository_path"] for r in inventory["private_duplicates"]], [PUBLIC])
        row = inventory["private_duplicates"][0]
        self.assertEqual(row["private_path"], PRIVATE)
        for relative in (PUBLIC, PRIVATE):
            data = (ROOT / relative).read_bytes()
            self.assertEqual((sha(data), len(data)), (row["sha256"], row["size"]), relative)
        self.assertIn("https://www.ibiblio.org/pub/micro/pc-stuff/freedos/files/dos/cdrom/xcdrom/xcdrom22.zip",
                      row["provenance"])
        pins = json.loads((ROOT / "third_party/freedos/1.3/RESCUE.json").read_text())
        self.assertIn(row["sha256"], {p["sha256"] for p in pins if p["archive"] == PUBLIC})
        with patch.object(release, "git_json", return_value=inventory):
            release.load_inventory({"root": ROOT, "commit": "a" * 40})


class RealArchiveProbeTests(Base):
    """The rebuild's UNIDOS.TXZ carries the public CD driver archives at
    ciukios/<path>. Audit those real bytes against this checkout's private
    roots, as the release dry run does."""

    RESCUE = ("third_party/xcdrom-2.2/xcdrom22.zip", "third_party/xcdrom-2.2/COPYING",
              "third_party/xcdrom-2.2/README.md", "third_party/freedos/1.3/rescue/shsucdx.zip")

    def probe(self, rows):
        inventory = json.loads((ROOT / release.RELEASE_SOURCES).read_text())
        audit = release.PayloadAudit(ROOT, [], set(), public_test_keys={
            "schema_version": 1, "keys": [], "compressed_fixtures": []}, private_duplicates=rows)
        path = txz(self.scratch / "unidos.txz", {"ciukios/" + p: (ROOT / p).read_bytes() for p in self.RESCUE})
        audit.file(path, TOP, self.scratch, scan=False)
        return audit, inventory

    def test_the_real_row_admits_only_the_xcdrom_archive(self):
        rows = json.loads((ROOT / release.RELEASE_SOURCES).read_text())["private_duplicates"]
        audit, _ = self.probe(rows)
        self.assertEqual([(h["path"], h["private_path"]) for h in audit.allowlist_hits],
                         [(DECODED + MEMBER, PRIVATE)])

    def test_without_the_row_the_rebuilt_bundle_is_refused(self):
        with self.assertRaisesRegex(release.Refusal, f"private payload content: {MEMBER}"):
            self.probe([])

    def test_no_other_rescue_file_or_member_duplicates_a_private_file(self):
        private = {}
        for relative in release.PRIVATE_ROOTS + release.build_dos_image.LOCAL_PAYLOAD_DIRS:
            folder = ROOT / relative
            for path in folder.rglob("*") if folder.is_dir() else ():
                if path.is_file() and not path.is_symlink() and path.stat().st_size >= 64:
                    private.setdefault(sha(path.read_bytes()), set()).add(path.relative_to(ROOT).as_posix())
        hits = {}
        for relative in self.RESCUE:
            data = (ROOT / relative).read_bytes()
            hits[relative] = private.get(sha(data), set())
            if zipfile.is_zipfile(io.BytesIO(data)):
                with zipfile.ZipFile(io.BytesIO(data)) as archive:
                    for entry in archive.infolist():
                        if not entry.is_dir():
                            hits[relative + ":" + entry.filename] = private.get(sha(archive.read(entry)), set())
        self.assertEqual({k: v for k, v in hits.items() if v}, {PUBLIC: {PRIVATE}})


@unittest.skipUnless(HAVE_MTOOLS, "mtools required")
class PinnedVolumeTests(Base):
    """Round 3 item 4: a pinned `volume_path` row matches only inside its
    named FAT volume, a direct member of a top-level medium or a volume a
    trusted caller extracted from that path; never a nested copy."""

    VOLUME = "System/dos/UNIFIED.IMG"

    def setUp(self):
        super().setUp()
        spec = next(s for s in fixtures.manifests() if s["id"] == "bad-dos-magic")
        self.data = bytes(fixtures.synthetic(spec))
        self.assertTrue(release.lzma_alone_header(self.data[:512]))
        self.row = {"volume_path": "GAME/DEMO.BIN", "volume": self.VOLUME, "member_sha256": sha(self.data),
                    "size": len(self.data), "provenance": "test pin: tests/dos-titles/example.json"}
        self.inner = self.volume("inner.img", 1440, {"GAME/DEMO.BIN": self.data})

    def run_tool(self, *args):
        subprocess.run([str(a) for a in args], check=True, capture_output=True, timeout=60)

    def volume(self, name, kib, files):
        image = self.scratch / name
        self.run_tool("mformat", "-C", "-f", kib, "-i", image, "::")
        folders = sorted({str(Path(p).parent) for p in files if str(Path(p).parent) != "."})
        for folder in folders:
            parts = Path(folder).parts
            for depth in range(1, len(parts) + 1):
                target = "::/" + "/".join(parts[:depth])
                subprocess.run(["mmd", "-i", str(image), target], capture_output=True, timeout=60)
        for path, source in files.items():
            local = self.scratch / ("src-" + sha(path.encode())[:12])
            local.write_bytes(source if isinstance(source, bytes) else source.read_bytes())
            self.run_tool("mcopy", "-i", image, local, "::/" + path)
        return image

    def auditor(self, rows=None):
        return release.PayloadAudit(self.root, [], {sha(self.data)}, public_test_keys={
            "schema_version": 1, "keys": [], "compressed_fixtures": [self.row] if rows is None else rows})

    def test_direct_volume_of_a_top_level_medium(self):
        outer = self.volume("outer.img", 2880, {self.VOLUME: self.inner})
        audit = self.auditor()
        audit.fat(outer, self.scratch)
        self.assertEqual([h["path"] for h in audit.allowlist_hits], [self.VOLUME + ":GAME/DEMO.BIN"])
        # The CD boot volume spelling: the medium label precedes the volume.
        audit = self.auditor()
        audit.fat(outer, self.scratch, where="ciukboot.img:")
        self.assertEqual([h["path"] for h in audit.allowlist_hits], ["ciukboot.img:" + self.VOLUME + ":GAME/DEMO.BIN"])

    def test_another_volume_path_is_refused(self):
        outer = self.volume("outer.img", 2880, {"System/dos/OTHER.IMG": self.inner})
        with self.assertRaisesRegex(release.Refusal, "unreadable compressed"):
            self.auditor().fat(outer, self.scratch)

    def test_a_volume_nested_in_a_container_is_refused(self):
        bundle = zip_bytes({self.VOLUME: self.inner.read_bytes()})
        outer = self.volume("outer.img", 2880, {"System/pack.zip": bundle})
        with self.assertRaisesRegex(release.Refusal, "unreadable compressed"):
            self.auditor().fat(outer, self.scratch)

    def test_extracted_volume_needs_its_explicit_medium_path(self):
        audit = self.auditor()
        audit.fat(self.inner, self.scratch, volume="system/dos/UNIFIED.IMG")   # physical_path spelling
        self.assertEqual([h["path"] for h in audit.allowlist_hits], ["GAME/DEMO.BIN"])
        for volume in (None, "System/dos/OTHER.IMG"):
            with self.subTest(volume=volume), self.assertRaisesRegex(release.Refusal, "unreadable compressed"):
                self.auditor().fat(self.inner, self.scratch, volume=volume)

    def test_the_six_real_rows_name_the_unified_dos_volume(self):
        rows = [r for r in json.loads((ROOT / release.PUBLIC_TEST_KEYS).read_text())["compressed_fixtures"]
                if "volume_path" in r]
        self.assertEqual(len(rows), 6)
        self.assertEqual({r["volume"] for r in rows}, {self.VOLUME})
        release.PayloadAudit(self.root, [], set(), public_test_keys={
            "schema_version": 1, "keys": [], "compressed_fixtures": rows})


def two_folder_cab(first: bytes, second: bytes) -> bytes:
    """A stored cabinet with two folders, one file each ([MS-CAB] 2.1-2.4)."""
    names = (b"a.bin\0", b"b.bin\0")
    files_offset = 36 + 2 * 8
    table = b"".join(struct.pack("<IIHHHH", len(d), 0, i, 0x2821, 0, 0x20) + n
                     for i, (d, n) in enumerate(zip((first, second), names)))
    data_offset = files_offset + len(table)
    blocks = []
    for payload in (first, second):
        sizes = struct.pack("<HH", len(payload), len(payload))
        blocks.append(struct.pack("<I", cab_writer.checksum(sizes, cab_writer.checksum(payload))) + sizes + payload)
    folders = struct.pack("<IHH", data_offset, 1, 0) + struct.pack("<IHH", data_offset + len(blocks[0]), 1, 0)
    total = data_offset + sum(map(len, blocks))
    header = struct.pack("<4sIIIIIBBHHHHH", b"MSCF", 0, total, 0, files_offset, 0, 3, 1, 2, 2, 0, 0x1234, 0)
    return header + folders + table + b"".join(blocks)


class CabinetBudgetTests(Base):
    """Round 3 item 4: the decoded output of all folders together is capped,
    since every folder is decoded into scratch before any member is read."""

    def audit(self, data):
        path = self.scratch / "two.cab"
        path.write_bytes(data)
        audit = release.PayloadAudit(self.root, [], set(), public_test_keys={
            "schema_version": 1, "keys": [], "compressed_fixtures": []})
        audit.file(path, "pkg.cab", self.scratch)
        return audit

    def test_two_folders_are_read(self):
        first, second = b"first folder\n" * 8, b"second folder\n" * 8
        audit = self.audit(two_folder_cab(first, second))
        self.assertTrue({sha(first), sha(second)} <= audit.installed)

    def test_the_budget_covers_the_whole_cabinet(self):
        first, second = b"A" * 100, b"B" * 100
        data = two_folder_cab(first, second)
        with patch.object(release, "MAX_CAB_OUTPUT", 150):
            with self.assertRaisesRegex(release.Refusal, "cabinet output limit exceeded"):
                self.audit(data)
        with patch.object(release, "MAX_CAB_OUTPUT", 200):
            self.audit(data)


if __name__ == "__main__":
    unittest.main()
