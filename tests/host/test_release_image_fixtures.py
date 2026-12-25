"""fx-rcpkg: generated fixture exceptions belong to one declared FAT path."""
import bz2
import gzip
import hashlib
import io
import json
import lzma
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
import unittest
from unittest.mock import patch
import zipfile

sys.path[:0] = [str(Path(__file__).resolve().parents[2]),
                str(Path(__file__).resolve().parents[2] / "scripts")]
import release_stable as release
from scripts.win32 import fixtures
from scripts import native_layout_image

ROOT = Path(__file__).resolve().parents[2]
IMAGE_PATH = "/CiukiOS/System/Win32/Fixtures/bad-dos-magic.exe"
MANIFEST = "/CiukiOS/System/Win32/Fixtures/fixtures.json"
FAT_TOOLS = all(shutil.which(t) for t in ("mkfs.fat", "mmd", "mcopy", "mdir"))


class ReleaseImageFixtureTests(unittest.TestCase):
    def setUp(self):
        temporary = tempfile.TemporaryDirectory()
        self.addCleanup(temporary.cleanup)
        self.root = Path(temporary.name)
        spec = next(s for s in fixtures.manifests() if s["id"] == "bad-dos-magic")
        self.data = bytes(fixtures.synthetic(spec))
        config = json.loads((ROOT / release.PUBLIC_TEST_KEYS).read_text())
        self.row = next(r for r in config["compressed_fixtures"] if r.get("image_path") == IMAGE_PATH)

    def payloads(self, data=None):
        data = self.data if data is None else data
        return {IMAGE_PATH: data, MANIFEST: json.dumps({
            "schema": 1, "files": {"bad-dos-magic.exe": hashlib.sha256(data).hexdigest()}
        }).encode()}

    def auditor(self, row=None, private_roots=None):
        return release.PayloadAudit(self.root, private_roots or [], set(), public_test_keys={
            "schema_version": 1, "keys": [], "compressed_fixtures": [self.row if row is None else row]})

    def audit(self, payloads=None, row=None, scan=True, auditor=None, *,
              allow_image_fixtures=True, depth=0):
        payloads = self.payloads() if payloads is None else payloads
        audit = self.auditor(row) if auditor is None else auditor

        def command(*args, **kwargs):
            if args[0] == "mdir":
                # The fixture precedes the manifest, as in the actual image.
                return "\n".join("::" + name for name in payloads)
            self.assertEqual(args[0], "mcopy")
            Path(args[-1]).write_bytes(payloads[args[-2][2:]])
            return ""

        image = self.root / "image"
        with patch.object(release, "fat_volume", side_effect=lambda p: "fixture.fat" if p == image else None), \
                patch.object(release, "command", side_effect=command):
            audit.fat(self.root / "image", self.root, scan=scan, where="candidate.img:",
                      allow_image_fixtures=allow_image_fixtures, depth=depth)
        return audit

    def test_exact_generated_bytes_path_and_manifest_are_accepted(self):
        self.assertEqual(native_layout_image.place("/System/Win32/Fixtures/bad-dos-magic.exe"), IMAGE_PATH)
        self.assertEqual(len(self.data), self.row["size"])
        self.assertEqual(hashlib.sha256(self.data).hexdigest(), self.row["member_sha256"])
        self.assertTrue(release.lzma_alone_header(self.data[:512]))
        audit = self.audit()
        self.assertEqual(audit.allowlist_hits, [dict(self.row, path="candidate.img:" + IMAGE_PATH[1:])])
        self.assertEqual(audit.findings, [])
        self.assertIn(self.row["member_sha256"], audit.installed)
        self.assertIn(hashlib.sha256(self.payloads()[MANIFEST]).hexdigest(), audit.installed)

    def test_changed_hash_size_and_bytes_are_refused(self):
        for field, value in (("member_sha256", "a" * 64), ("size", len(self.data) + 1)):
            with self.subTest(field=field), self.assertRaisesRegex(release.Refusal, "unreadable compressed"):
                self.audit(row=dict(self.row, **{field: value}))
        # Even a declaration matching changed bytes cannot change the approved pin.
        for data in (self.data[:-1], self.data[:-1] + b"x"):
            with self.subTest(size=len(data)), self.assertRaisesRegex(release.Refusal, "unreadable compressed"):
                self.audit(self.payloads(data))

    def test_other_paths_and_an_additional_copy_are_refused(self):
        for other in ("/Elsewhere/bad-dos-magic.exe", "/ciukios/System/Win32/Fixtures/bad-dos-magic.exe",
                      "/CiukiOS/System/Win32/Fixtures/other.exe", "/System/Win32/Fixtures/bad-dos-magic.exe"):
            for copy in (False, True):
                payloads = self.payloads()
                payloads[other] = self.data
                if not copy:
                    del payloads[IMAGE_PATH]
                with self.subTest(path=other, copy=copy), \
                    self.assertRaisesRegex(release.Refusal, "unreadable compressed|duplicate FAT"):
                    self.audit(payloads)

    def test_manifest_must_declare_the_exact_digest_and_basename(self):
        for files in ({}, {"bad-dos-magic.exe": "a" * 64},
                      {IMAGE_PATH: self.row["member_sha256"]},
                      {"BAD-DOS-MAGIC.EXE": self.row["member_sha256"]}):
            payloads = self.payloads()
            payloads[MANIFEST] = json.dumps({"schema": 1, "files": files}).encode()
            with self.subTest(files=files), self.assertRaisesRegex(release.Refusal, "unreadable compressed"):
                self.audit(payloads)
        payloads = self.payloads()
        del payloads[MANIFEST]
        with self.assertRaisesRegex(release.Refusal, "unreadable compressed"):
            self.audit(payloads)

    def test_invalid_or_oversized_manifest_is_refused(self):
        for data in (b"{", b"\xff", b"[]", b'{"schema":2,"files":{}}',
                     b'{"schema":1,"files":[]}', b" " * (1024 * 1024 + 1)):
            payloads = self.payloads()
            payloads[MANIFEST] = data
            with self.subTest(prefix=data[:30]), self.assertRaisesRegex(release.Refusal, "fixture manifest"):
                self.audit(payloads)

    def test_declaration_does_not_leak_between_volumes(self):
        audit = self.audit()
        with self.assertRaisesRegex(release.Refusal, "unreadable compressed"):
            self.audit({IMAGE_PATH: self.data}, auditor=audit)

    def test_explicit_eligibility_does_not_apply_at_nested_depth(self):
        with self.assertRaisesRegex(release.Refusal, "unreadable compressed"):
            self.audit(allow_image_fixtures=True, depth=1)

    def test_eligibility_does_not_leak_between_calls(self):
        audit = self.audit()
        with self.assertRaisesRegex(release.Refusal, "unreadable compressed"):
            self.audit(auditor=audit, allow_image_fixtures=False)

    def test_source_and_standalone_files_have_no_image_identity(self):
        with self.assertRaisesRegex(release.Refusal, "unreadable compressed"):
            self.audit(scan=False)
        for scan in (False, True):
            path = self.root / "payload"
            path.write_bytes(self.data)
            with self.subTest(standalone=scan), self.assertRaisesRegex(release.Refusal, "unreadable compressed"):
                self.auditor().file(path, IMAGE_PATH[1:], self.root, scan=scan)

    def test_nested_archive_cannot_borrow_the_image_declaration(self):
        data = io.BytesIO()
        with zipfile.ZipFile(data, "w") as archive:
            for name, payload in self.payloads().items():
                archive.writestr(name[1:], payload)
        payloads = self.payloads()
        payloads["/nested.zip"] = data.getvalue()
        with self.assertRaisesRegex(release.Refusal, "unreadable compressed"):
            self.audit(payloads)

    def test_other_undecodable_lzma_files_still_refuse(self):
        payloads = self.payloads()
        payloads["/unreviewed.bin"] = self.data[:-1] + b"x"
        with self.assertRaisesRegex(release.Refusal, "unreadable compressed"):
            self.audit(payloads)

    def test_fixed_signatures_never_get_an_image_exception(self):
        for data in (gzip.compress(b"public")[:-5], bz2.compress(b"public")[:-5],
                     lzma.compress(b"public")[:-5], b"PK\x03\x04broken"):
            row = dict(self.row, member_sha256=hashlib.sha256(data).hexdigest(), size=len(data))
            with self.subTest(magic=data[:6]), self.assertRaisesRegex(release.Refusal, "archive"):
                self.audit(self.payloads(data), row=row)

    def test_successful_lzma_still_recurses(self):
        # A reviewed image pin cannot turn successfully decoded data opaque.
        data = lzma.compress(b"PK\x03\x04broken", format=lzma.FORMAT_ALONE)
        row = dict(self.row, member_sha256=hashlib.sha256(data).hexdigest(), size=len(data))
        with self.assertRaisesRegex(release.Refusal, "archive"):
            self.audit(self.payloads(data), row=row)

    def test_resource_limits_and_private_payload_checks_remain_unconditional(self):
        for constant, budget in (("MAX_LZMA_INPUT", 14), ("MAX_LZMA_SECONDS", 0),
                                 ("MAX_LZMA_MEMORY", 1024)):
            with self.subTest(budget=constant), patch.object(release, constant, budget), \
                    self.assertRaisesRegex(release.Refusal, "archive.*limit"):
                self.audit()
        private = self.root / "private"
        private.mkdir()
        (private / "payload").write_bytes(self.data)
        with self.assertRaisesRegex(release.Refusal, "private payload content"):
            self.audit(auditor=self.auditor(private_roots=["private"]))

    def test_image_exception_never_suppresses_installed_key_findings(self):
        data = self.data + b"\n-----BEGIN PRIVATE KEY-----\n"
        row = dict(self.row, member_sha256=hashlib.sha256(data).hexdigest(), size=len(data))
        audit = self.audit(self.payloads(data), row=row)
        self.assertEqual(len(audit.allowlist_hits), 1)
        self.assertTrue(any("private key in installed file" in finding for finding in audit.findings))

    def test_image_row_schema_rejects_mixed_and_unsafe_identities(self):
        for field, value in (("image_path", IMAGE_PATH[1:]), ("image_path", "/Other/file.exe"),
                             ("image_path", "/CiukiOS/System/Win32/Fixtures/../file.exe"),
                             ("image_path", MANIFEST), ("image_path", None),
                             ("repository_path", "tests/input.bin"), ("member", "file.exe"),
                             ("archive_sha256", "a" * 64), ("provenance", ""),
                             ("member_sha256", "bad"), ("size", True)):
            with self.subTest(field=field, value=value), self.assertRaises(release.Refusal):
                self.auditor(dict(self.row, **{field: value}))

    def test_games_auditor_receives_the_reviewed_image_rows(self):
        payload = {"path": IMAGE_PATH, "size": self.row["size"], "sha256": self.row["member_sha256"]}
        info = {"root": self.root, "commit": "a" * 40, "policy": {},
                "games_image": self.root / "games.img",
                "disk": {"payloads": [payload]}, "games_disk": {"payloads": [payload]}}
        with patch.object(release, "git_json", return_value={}), \
                patch.object(release.build_games_edition, "validate_catalogue", return_value=[]), \
                patch.object(release.PayloadAudit, "fat", side_effect=release.Refusal("FAT boundary")) as fat:
            with self.assertRaisesRegex(release.Refusal, "FAT boundary"):
                release.audit_games(info, self.root, set(), set(), image_fixtures=[self.row])
        fat.assert_called_once_with(info["games_image"], self.root, info["games_disk"]["payloads"],
                                    allow_image_fixtures=True)
        audit = info["games_audit"]
        self.assertEqual(audit.compressed_fixtures, [self.row])
        self.assertEqual(audit.public_test_keys, [])
        self.assertEqual(self.audit(auditor=audit).allowlist_hits,
                         [dict(self.row, path="candidate.img:" + IMAGE_PATH[1:])])

    def test_base_auditor_explicitly_grants_top_level_eligibility(self):
        info = {"root": self.root, "commit": "a" * 40, "policy": {}, "cd": {},
                "config": {"source_tree": {"include": []}},
                "image": self.root / "base.img", "disk": {"payloads": []}}
        config = {"schema_version": 1, "keys": [], "compressed_fixtures": [self.row]}
        with patch.object(release, "shareware_hashes", return_value=set()), \
                patch.object(release, "load_inventory", return_value={}), \
                patch.object(release, "source_files", return_value={"ciukios/" + release.PUBLIC_TEST_KEYS: ()}), \
                patch.object(release, "git_json", return_value=config), \
                patch.object(release.PayloadAudit, "fat", side_effect=release.Refusal("FAT boundary")) as fat:
            with self.assertRaisesRegex(release.Refusal, "FAT boundary"):
                release.audit_inputs(info, self.root)
        fat.assert_called_once_with(info["image"], self.root, info["disk"]["payloads"],
                                    allow_image_fixtures=True)

    def make_fat(self, name, payloads, size_mb=8):
        image = self.root / name
        with image.open("wb") as stream:
            stream.truncate(size_mb * 1024 * 1024)
        self.run_tool("mkfs.fat", "--invariant", "-F", "16", "-s", "1", image)
        directories = {parent.as_posix() for name in payloads for parent in Path(name).parents
                       if parent.as_posix() != "/"}
        for directory in sorted(directories, key=lambda p: (len(Path(p).parts), p)):
            self.run_tool("mmd", "-i", image, "::" + directory)
        source = self.root / "payload"
        for name, data in payloads.items():
            source.write_bytes(data)
            self.run_tool("mcopy", "-i", image, source, "::" + name)
        return image

    def run_tool(self, *args):
        subprocess.run([str(a) for a in args], check=True, stdout=subprocess.PIPE, stderr=subprocess.PIPE)

    @unittest.skipUnless(FAT_TOOLS, "mtools and mkfs.fat required")
    def test_real_fat_accepts_fixture_and_refuses_a_second_copy(self):
        image = self.make_fat("fixture.fat", self.payloads())
        # An ordinary FAT audit gets no exception, even at depth zero with
        # an exact fixture and declaration. Only a trusted caller opts in.
        with self.assertRaisesRegex(release.Refusal, "unreadable compressed"):
            self.auditor().fat(image, self.root)
        audit = self.auditor()
        audit.fat(image, self.root, allow_image_fixtures=True)
        self.assertEqual(len(audit.allowlist_hits), 1)
        source = self.root / "payload"
        source.write_bytes(self.data)
        self.run_tool("mcopy", "-i", image, source, "::/copy.exe")
        with self.assertRaisesRegex(release.Refusal, "unreadable compressed"):
            self.auditor().fat(image, self.root, allow_image_fixtures=True)

    def check_nested_fat_refused(self, *, own_manifest, wrapped=False):
        payloads = self.payloads()
        if not own_manifest:
            del payloads[MANIFEST]
        nested = self.make_fat("nested.fat", payloads)
        nested_data = nested.read_bytes()
        name = "/nested.fat"
        if wrapped:
            archive_data = io.BytesIO()
            with zipfile.ZipFile(archive_data, "w", compression=zipfile.ZIP_DEFLATED) as archive:
                archive.writestr("nested.fat", nested_data)
            nested_data = archive_data.getvalue()
            name = "/nested.zip"
        outer_payloads = self.payloads()
        outer_payloads[name] = nested_data
        outer = self.make_fat("outer.fat", outer_payloads, size_mb=24)
        audit = self.auditor()
        with self.assertRaisesRegex(release.Refusal, "unreadable compressed archive: .*nested.*bad-dos-magic.exe"):
            audit.fat(outer, self.root, allow_image_fixtures=True)
        # mtools may list the nested volume before the top-level fixture.
        # Any hit before refusal must belong to the top-level fixture only.
        self.assertIn(audit.allowlist_hits, ([], [dict(self.row, path=IMAGE_PATH[1:])]))

    @unittest.skipUnless(FAT_TOOLS, "mtools and mkfs.fat required")
    def test_embedded_fat_cannot_borrow_outer_declaration(self):
        self.check_nested_fat_refused(own_manifest=False)

    @unittest.skipUnless(FAT_TOOLS, "mtools and mkfs.fat required")
    def test_embedded_fat_cannot_grant_eligibility_with_its_own_manifest(self):
        self.check_nested_fat_refused(own_manifest=True)

    @unittest.skipUnless(FAT_TOOLS, "mtools and mkfs.fat required")
    def test_archive_wrapped_fat_cannot_grant_eligibility_with_its_own_manifest(self):
        self.check_nested_fat_refused(own_manifest=True, wrapped=True)


if __name__ == "__main__":
    unittest.main()
