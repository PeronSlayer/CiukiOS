"""Release audit: stale bytes in the member data padding of one pinned upstream tar archive.

The 1.0.0-beta.1 dry run refused the official X.Org libXfont 1.4.1 archive
(https://www.x.org/archive/individual/lib/libXfont-1.4.1.tar.bz2, MD5 and SHA1 as in
https://lists.freedesktop.org/archives/xorg/2009-October/047496.html): its 2009 tar writer left
fragments of the archive's own files in the padding after 44 of its 126 members. POSIX ustar
(IEEE Std 1003.1, pax "ustar Interchange Format") pads each member's data to a 512-byte block;
the release audit refuses nonzero padding because it could carry hidden bytes. A
`tar_member_padding` row in config/release-public-test-keys.json admits exactly one archive (its
SHA-256 at its repository path) with exactly that number of padded members; headers and the end
blocks keep every check.
"""
import bz2
import hashlib
import io
import json
from pathlib import Path
import sys
import tarfile
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]
sys.path[:0] = [str(ROOT), str(ROOT / "scripts")]
import release_stable as release

NAME = "third_party/demo-1.0/demo-1.0.tar.bz2"
LIBXFONT = "third_party/libXfont-1.4.1/libXfont-1.4.1.tar.bz2"


def sha(data):
    return hashlib.sha256(data).hexdigest()


def tar_bytes(dirty=(), tail=b""):
    """A ustar archive of three members; the members named in `dirty` get text in their padding."""
    members = {"demo-1.0/a.c": b"int a;\n" * 3, "demo-1.0/b.c": b"int b;\n" * 5, "demo-1.0/c.h": b"#define C\n"}
    buffer = io.BytesIO()
    with tarfile.open(fileobj=buffer, mode="w", format=tarfile.USTAR_FORMAT) as archive:
        for name, data in members.items():
            info = tarfile.TarInfo(name)
            info.mode, info.size, info.mtime = 0o644, len(data), 1255000000
            archive.addfile(info, io.BytesIO(data))
    raw = bytearray(buffer.getvalue())
    with tarfile.open(fileobj=io.BytesIO(bytes(raw))) as archive:
        for info in archive.getmembers():
            if info.name in dirty:
                start = info.offset_data + info.size
                raw[start:start + 8] = b"stale tx"
    if tail:
        # nonzero bytes inside the end blocks (after the last member)
        end = len(raw) - 1024
        raw[end + 600:end + 600 + len(tail)] = tail
    return bytes(raw)


class TarPaddingTests(unittest.TestCase):
    def setUp(self):
        temporary = tempfile.TemporaryDirectory()
        self.addCleanup(temporary.cleanup)
        self.root = Path(temporary.name)
        self.scratch = self.root / "scratch"
        self.scratch.mkdir()

    def archive(self, raw):
        path = self.root / "payload.tar.bz2"
        data = bz2.compress(raw)
        path.write_bytes(data)
        return path, sha(data)

    def auditor(self, rows):
        return release.PayloadAudit(self.root, [], set(), public_test_keys={
            "schema_version": 1, "keys": [], "compressed_fixtures": [], "tar_member_padding": list(rows)})

    def row(self, digest, count=2, path=NAME):
        return {"archive_sha256": digest, "repository_path": path, "padded_members": count,
                "provenance": "synthetic upstream archive for the release audit test"}

    def test_nonzero_padding_is_refused_without_a_row(self):
        path, _ = self.archive(tar_bytes(dirty={"demo-1.0/a.c", "demo-1.0/c.h"}))
        with self.assertRaisesRegex(release.Refusal, "nonzero ignored tar archive bytes"):
            self.auditor([]).file(path, NAME, self.scratch, scan=False)

    def test_a_row_admits_its_archive_and_reports_the_hit(self):
        path, digest = self.archive(tar_bytes(dirty={"demo-1.0/a.c", "demo-1.0/c.h"}))
        audit = self.auditor([self.row(digest)])
        audit.file(path, NAME, self.scratch, scan=False)
        hits = [hit for hit in audit.allowlist_hits if hit.get("tar_member_padding")]
        self.assertEqual(len(hits), 1)
        self.assertEqual((hits[0]["archive_sha256"], hits[0]["padded_members"]), (digest, 2))
        self.assertTrue(hits[0]["path"].startswith(NAME + ":"))

    def test_the_count_must_match_exactly(self):
        path, digest = self.archive(tar_bytes(dirty={"demo-1.0/a.c", "demo-1.0/c.h"}))
        for count in (1, 3):
            with self.subTest(count=count), self.assertRaisesRegex(release.Refusal, "does not match the archive"):
                self.auditor([self.row(digest, count)]).file(path, NAME, self.scratch, scan=False)

    def test_another_archive_or_path_stays_refused(self):
        path, digest = self.archive(tar_bytes(dirty={"demo-1.0/a.c", "demo-1.0/c.h"}))
        other, _ = self.archive(tar_bytes(dirty={"demo-1.0/a.c", "demo-1.0/b.c"}))
        with self.assertRaisesRegex(release.Refusal, "nonzero ignored tar archive bytes"):
            self.auditor([self.row(digest)]).file(other, NAME, self.scratch, scan=False)
        path, digest = self.archive(tar_bytes(dirty={"demo-1.0/a.c", "demo-1.0/c.h"}))
        with self.assertRaisesRegex(release.Refusal, "nonzero ignored tar archive bytes"):
            self.auditor([self.row(digest, path="third_party/other/demo-1.0.tar.bz2")]).file(
                path, NAME, self.scratch, scan=False)

    def source_archive(self, member, data):
        """sources/ciukios.txz holding the upstream archive as one source member."""
        buffer = io.BytesIO()
        with tarfile.open(fileobj=buffer, mode="w:xz", format=tarfile.USTAR_FORMAT) as archive:
            info = tarfile.TarInfo(member)
            info.mode, info.size, info.mtime = 0o644, len(data), 1255000000
            archive.addfile(info, io.BytesIO(data))
        path = self.root / "ciukios.txz"
        path.write_bytes(buffer.getvalue())
        return path

    def test_the_nested_source_path_must_be_the_repository_path(self):
        # Review rv-rcfix1 Low 1/2: the release audit's nested path (an archive member of
        # sources/ciukios.txz), and longer paths with the same ending, which do not match.
        path, digest = self.archive(tar_bytes(dirty={"demo-1.0/a.c", "demo-1.0/c.h"}))
        data = path.read_bytes()
        outer = self.source_archive("ciukios/" + NAME, data)
        audit = self.auditor([self.row(digest)])
        audit.file(outer, "sources/ciukios.txz", self.scratch, scan=False)
        hits = [h for h in audit.allowlist_hits if h.get("tar_member_padding")]
        self.assertEqual([h["padded_members"] for h in hits], [2])
        self.assertIn(":ciukios/" + NAME + ":", hits[0]["path"])
        for member in ("ciukios/vendor/" + NAME, "other/" + NAME):
            outer = self.source_archive(member, data)
            with self.subTest(member=member), self.assertRaisesRegex(release.Refusal, "nonzero ignored tar archive bytes"):
                self.auditor([self.row(digest)]).file(outer, "sources/ciukios.txz", self.scratch, scan=False)

    def test_the_end_blocks_keep_their_check(self):
        path, digest = self.archive(tar_bytes(dirty={"demo-1.0/a.c", "demo-1.0/c.h"}, tail=b"hidden"))
        with self.assertRaisesRegex(release.Refusal, "nonzero ignored tar archive bytes"):
            self.auditor([self.row(digest)]).file(path, NAME, self.scratch, scan=False)

    def test_invalid_rows_are_refused(self):
        good = self.row("0" * 64)
        bad = [dict(good, padded_members=0), dict(good, padded_members=True), dict(good, extra=1),
               {k: v for k, v in good.items() if k != "provenance"}, dict(good, provenance=" "),
               dict(good, archive_sha256="xyz"), dict(good, repository_path="../escape.tar.bz2")]
        for row in bad:
            # safe_name refuses an escaping path with its own message
            with self.subTest(row=row), self.assertRaisesRegex(release.Refusal, "invalid tar member-padding|unsafe path"):
                self.auditor([row])
        with self.assertRaisesRegex(release.Refusal, "duplicate tar member-padding row"):
            self.auditor([good, dict(good)])

    def test_the_repository_row_admits_the_libxfont_archive(self):
        rows = json.loads((ROOT / release.PUBLIC_TEST_KEYS).read_text())["tar_member_padding"]
        self.assertEqual([r["repository_path"] for r in rows], [LIBXFONT])
        source = ROOT / LIBXFONT
        self.assertEqual(sha(source.read_bytes()), rows[0]["archive_sha256"])
        upstream = json.loads((source.parent / "UPSTREAM.json").read_text())
        self.assertEqual(upstream["archive_sha256"], rows[0]["archive_sha256"])
        audit = release.PayloadAudit(self.root, [], set(), public_test_keys=json.loads(
            (ROOT / release.PUBLIC_TEST_KEYS).read_text()))
        audit.file(source, LIBXFONT, self.scratch, scan=False)
        self.assertEqual([h["padded_members"] for h in audit.allowlist_hits if h.get("tar_member_padding")], [44])
        with self.assertRaisesRegex(release.Refusal, "nonzero ignored tar archive bytes"):
            release.PayloadAudit(self.root, [], set(), public_test_keys={
                "schema_version": 1, "keys": [], "compressed_fixtures": []}).file(
                source, LIBXFONT, self.scratch, scan=False)


if __name__ == "__main__":
    unittest.main()
