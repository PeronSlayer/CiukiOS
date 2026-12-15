"""Recipient rebuild fixtures: real archive extraction/builds, no image build."""
import io
import json
import os
from pathlib import Path
import shutil
import struct
import subprocess
import sys
import tarfile
import tempfile
import unittest
from unittest.mock import patch

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "scripts"))
import release_rebuild_check as rebuild
import build_source_identity as identity
import release_stable as release


class RebuildTests(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.addCleanup(self.tmp.cleanup)
        self.root = Path(self.tmp.name)
        self.expected = self.root / "expected"
        self.expected.mkdir()
        (self.expected / "app.bin").write_bytes(b"complete input\n")

    def archive(self, files):
        archive = self.root / "source.txz"
        with tarfile.open(archive, "w:xz") as stream:
            for name, data in files.items():
                member = tarfile.TarInfo("ciukios/" + name)
                member.size = len(data)
                stream.addfile(member, io.BytesIO(data))
        return archive

    @staticmethod
    def fixture_runner(tree, epoch, log):
        # Host-only tiny build, never selected by the production CLI. Real
        # isolation construction is checked separately without user namespaces.
        result = subprocess.run([sys.executable, "build.py"], cwd=tree, capture_output=True)
        log.write_bytes(result.stdout + result.stderr)
        if result.returncode:
            return {"file": "build", "cause": "missing input", "detail": result.stderr.decode()}

    def fixture(self, *, omit=False, timestamp=False):
        files = {"build.py": b"from pathlib import Path\nPath('output').mkdir()\n"
                 b"Path('output/app.bin').write_bytes(Path('input.txt').read_bytes())\n"}
        if not omit:
            files["input.txt"] = b"complete input\n"
        if timestamp:
            files["input.txt"] = b"built 2026-12-15T12:00:00Z\n"
            (self.expected / "app.bin").write_bytes(b"built 2026-12-14T12:00:00Z\n")
        return rebuild.synthetic_check(self.archive(files), self.expected, self.root / "extracted", 123,
                                       runner=self.fixture_runner)

    def test_complete_source_rebuilds_and_passes(self):
        result = self.fixture()
        self.assertTrue(result["passed"])
        self.assertEqual(result["checked"], 1)

    def test_omitted_input_fails_with_path(self):
        result = self.fixture(omit=True)
        self.assertFalse(result["passed"])
        self.assertEqual(result["differences"][0]["cause"], "missing input")
        self.assertIn("input.txt", result["differences"][0]["detail"])

    def test_timestamp_only_difference_is_reported_and_blocks(self):
        result = self.fixture(timestamp=True)
        self.assertFalse(result["passed"])
        self.assertEqual(result["differences"][0]["cause"], "timestamp")
        self.assertIn("expected_sha256", result["differences"][0])

    def test_path_only_and_other_classes(self):
        self.assertEqual(rebuild.classify(b"source /home/a/code/foo.c\0", b"source /build/foo.c\0"), "path embedded")
        self.assertEqual(rebuild.classify(b"old", b"new"), "other")
        # A date alone cannot excuse additional changed data.
        self.assertEqual(rebuild.classify(b"2026-12-14 old", b"2026-12-15 new"), "other")

    def test_pe_timestamp_field(self):
        first = bytearray(256)
        first[:2] = b"MZ"
        struct.pack_into("<I", first, 60, 128)
        first[128:132] = b"PE\0\0"
        second = bytearray(first)
        struct.pack_into("<I", second, 136, 123)
        self.assertEqual(rebuild.classify(first, second), "timestamp")

    def test_missing_and_extra_outputs(self):
        actual = self.root / "actual"
        actual.mkdir()
        (actual / "extra").write_text("extra")
        result = rebuild.compare(self.expected, actual, "disk")
        self.assertEqual([d["file"] for d in result["differences"]], ["disk:/app.bin", "disk:/extra"])
        self.assertEqual(result["differences"][0]["cause"], "missing input")

    def test_unsafe_duplicate_and_linked_sources_are_refused(self):
        for kind in ("escape", "duplicate", "symlink"):
            with self.subTest(kind=kind):
                archive = self.root / (kind + ".txz")
                with tarfile.open(archive, "w:xz") as stream:
                    member = tarfile.TarInfo("../escape" if kind == "escape" else "ciukios/input")
                    if kind == "symlink":
                        member.type = tarfile.SYMTYPE
                        member.linkname = "/etc/passwd"
                    stream.addfile(member)
                    if kind == "duplicate":
                        stream.addfile(member)
                with self.assertRaises(ValueError):
                    rebuild.extract_source(archive, self.root / kind)

    def test_isolation_has_no_tree_cache_or_reference_mount(self):
        tree = self.root / "sources"
        cmd = rebuild.sandbox_command(tree, rebuild.COMMAND, 123)
        self.assertIn("--unshare-all", cmd)
        self.assertIn("--clearenv", cmd)
        self.assertIn("--new-session", cmd)
        self.assertNotIn(str(ROOT), cmd)
        self.assertEqual(cmd[cmd.index("--bind") + 1:cmd.index("--bind") + 3], [str(tree), "/build"])
        for forbidden in ("/", "/home", "/tmp", str(ROOT / "build")):
            sources = [cmd[i + 1] for i, word in enumerate(cmd) if word == "--ro-bind"]
            self.assertNotIn(forbidden, sources)
        self.assertEqual(cmd[-len(rebuild.COMMAND):], rebuild.COMMAND)

    def test_no_fallback_when_isolation_fails(self):
        tree = self.root / "source"
        tree.mkdir()
        with patch.object(rebuild.subprocess, "run", return_value=subprocess.CompletedProcess([], 1)) as run:
            result = rebuild.run_build(tree, 123, self.root / "build.log")
        self.assertEqual(result["cause"], "missing input")
        self.assertEqual(run.call_count, 1)
        self.assertEqual(run.call_args.args[0][0], "bwrap")

    def test_build_failure_identifies_a_missing_path_from_diagnostics(self):
        tree = self.root / "source"
        tree.mkdir()
        def failed(args, *, stdout, stderr):
            stdout.write(b"FileNotFoundError: [Errno 2] No such file or directory: 'assets/missing.bin'\n")
            return subprocess.CompletedProcess(args, 1)
        with patch.object(rebuild.subprocess, "run", side_effect=failed):
            result = rebuild.run_build(tree, 123, self.root / "build.log")
        self.assertEqual(result["file"], "assets/missing.bin")
        self.assertEqual(result["cause"], "missing input")

    def good_evidence(self):
        return {"schema_version": 1, "passed": True, "isolation": rebuild.ISOLATION,
                "command": rebuild.COMMAND, "inputs": {"image_sha256": "a" * 64, "iso_sha256": "b" * 64},
                "differences": [], "comparisons": [{"scope": scope, "checked": 1, "differences": []}
                                                    for scope in ("disk", "setup", "iso")]}

    def test_evidence_binds_both_hashes_and_requires_all_comparisons(self):
        path = self.root / "report.json"
        good = self.good_evidence()
        path.write_text(json.dumps(good))
        self.assertTrue(rebuild.evidence(path, "a" * 64, "b" * 64)["passed"])
        self.assertFalse(rebuild.evidence(path, "c" * 64, "b" * 64)["passed"])
        for key, value in (("isolation", "none"), ("command", ["true"]), ("passed", False), ("comparisons", []),
                           ("differences", [{"file": "changed"}])):
            with self.subTest(key=key):
                path.write_text(json.dumps(dict(good, **{key: value})))
                self.assertFalse(rebuild.evidence(path, "a" * 64, "b" * 64)["passed"])

    def test_missing_evidence_fails(self):
        self.assertFalse(rebuild.evidence(self.root / "absent", "a" * 64, "b" * 64)["passed"])

    def test_static_findings_are_advisory_in_release_evidence(self):
        with patch.object(release.source_closure, "repository_check", return_value={"findings": ["unresolved"]}):
            report = release.verify_source_closure(self.root, "a" * 40, {}, set())
        self.assertTrue(report["advisory"])
        self.assertEqual(report["findings"], ["unresolved"])

    def test_pins_are_restored_only_from_cd_and_verified(self):
        sources = self.root / "SOURCES"
        sources.mkdir()
        upstream = sources / "PIN.TGZ"
        upstream.write_bytes(b"literal pinned source archive")
        digest = rebuild.sha256(upstream)
        config = {"archives": {"CIUKIOS.TXZ": {"kind": "source-tree"}, "PIN.TGZ": {
            "kind": "pinned", "pin": "config/pin.json", "key": "sha256", "file": "build/downloads/pin.tar.gz"}}}
        archive = self.archive({"config/cd-components.json": json.dumps(config).encode(),
                                "config/pin.json": json.dumps({"sha256": digest}).encode()})
        shutil.copyfile(archive, sources / "CIUKIOS.TXZ")
        rows = {name: {"sha256": rebuild.sha256(sources / name)} for name in ("CIUKIOS.TXZ", "PIN.TGZ")}
        tree = rebuild.prepare_sources(sources, self.root / "restored", rows)
        self.assertEqual((tree / "build/downloads/pin.tar.gz").read_bytes(), upstream.read_bytes())
        indexed = json.loads((tree / "build/rebuild-index.json").read_text())
        self.assertEqual(indexed, ["config/cd-components.json", "config/pin.json"])
        upstream.write_bytes(b"changed")
        with self.assertRaisesRegex(ValueError, "source hash mismatch"):
            rebuild.prepare_sources(sources, self.root / "bad-pin", rows)

    def test_primary_source_archive_cannot_seed_a_build_cache(self):
        archive = self.archive({"build/tools/hidden-cache": b"cache"})
        sources = self.root / "SOURCES"
        sources.mkdir()
        shutil.copyfile(archive, sources / "CIUKIOS.TXZ")
        with self.assertRaisesRegex(ValueError, "non-source/cache"):
            rebuild.prepare_sources(sources, self.root / "cache", {})

    def test_build_scripts_use_recipient_source_identity_consistently(self):
        import build_cd
        import build_image
        import build_kernel
        with patch.dict(os.environ, {"CIUKI_REBUILD_REVISION": "a" * 40, "CIUKI_REBUILD_NUMBER": "123"}):
            self.assertEqual(build_cd.git_head(), "a" * 40)
            self.assertEqual(build_image.git_identity(), ("a" * 40, False))
            self.assertEqual(build_kernel.build_id(), ("a" * 12, "a" * 8, 0))
            self.assertEqual(build_kernel.build_number(), 123)

    @unittest.skipUnless(shutil.which("clang"), "clang required for prefix-map fixture")
    def test_kernel_prefix_mapping_removes_checkout_path_from_objects(self):
        import build_kernel
        objects = []
        for name in ("first-checkout", "second-checkout"):
            tree = self.root / name
            tree.mkdir()
            source = tree / "sample.c"
            source.write_text('const char source_name[] = __FILE__;\n')
            output = tree / "sample.o"
            subprocess.run(["clang", *build_kernel.CFLAGS, f"-ffile-prefix-map={tree}=.",
                            "-c", str(source), "-o", str(output)], cwd=tree, check=True, capture_output=True)
            objects.append(output.read_bytes())
        self.assertEqual(objects[0], objects[1])

    def test_source_time_uses_explicit_epoch_or_commit_never_wall_clock(self):
        with patch.dict(os.environ, {"SOURCE_DATE_EPOCH": "123"}, clear=True):
            self.assertEqual(identity.source_epoch(self.root), 123)
        with patch.dict(os.environ, {}, clear=True), \
             patch.object(identity.subprocess, "check_output", return_value="456\n"):
            self.assertEqual(identity.source_epoch(self.root), 456)
        for epoch in ("-1", "abc", "1.5", str(2**63)):
            with patch.dict(os.environ, {"SOURCE_DATE_EPOCH": epoch}, clear=True), self.assertRaises(ValueError):
                identity.source_epoch(self.root)

    def test_archive_rebuild_identity_is_explicit_and_validated(self):
        with patch.dict(os.environ, {}, clear=True):
            self.assertIsNone(identity.rebuild_identity())
        with patch.dict(os.environ, {"CIUKI_REBUILD_REVISION": "a" * 40, "CIUKI_REBUILD_NUMBER": "123"}, clear=True):
            self.assertEqual(identity.rebuild_identity(), ("a" * 40, 123))
        with patch.dict(os.environ, {"CIUKI_REBUILD_REVISION": "bad"}, clear=True), self.assertRaises(ValueError):
            identity.rebuild_identity()


if __name__ == "__main__":
    unittest.main()
