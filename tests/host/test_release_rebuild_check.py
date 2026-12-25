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
import toolchain_prerequisites as prerequisites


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

    def recipient_tree(self):
        tree = self.root / "recipient"
        (tree / "config").mkdir(parents=True)
        (tree / "build/downloads").mkdir(parents=True)
        (tree / "build/rebuild-index.json").write_text("[]\n")
        pins, archives = {}, {}
        for role in ("installer", "source"):
            name = "build/downloads/" + role
            path = tree / name
            path.write_bytes(role.encode())
            pins[role] = dict(path=name, size=path.stat().st_size, sha256=rebuild.sha256(path),
                              url="https://example.org/" + role)
            archives[role] = dict(kind="pinned", file=name, pin="config/openwatcom.json", key=role + ".sha256")
        (tree / "config/openwatcom.json").write_text(json.dumps(pins))
        (tree / prerequisites.CONFIG).write_text(json.dumps({"schema_version": 1, "prerequisites": [
            dict(title=role, pin="config/openwatcom.json", key=role) for role in pins]}))
        (tree / "config/cd-components.json").write_text(json.dumps(dict(archives=archives)))
        return tree

    def test_complete_source_rebuilds_and_passes(self):
        result = self.fixture()
        self.assertTrue(result["passed"])
        self.assertEqual(result["checked"], 1)

    def prerequisite_directory(self, tree):
        directory = self.root / "prerequisites"
        for row in prerequisites.pins(tree):
            path = directory / row["path"]
            path.parent.mkdir(parents=True, exist_ok=True)
            shutil.move(tree / row["path"], path)
        (tree / "config/cd-components.json").write_text('{"archives": {}}')
        return directory

    def test_complete_declared_prerequisites_are_staged_and_build_passes(self):
        tree = self.recipient_tree()
        directory = self.prerequisite_directory(tree)
        rows = prerequisites.stage(tree, directory)
        self.assertEqual(rows, prerequisites.pins(tree))
        self.assertEqual(rebuild.fresh_build_findings(tree), [])
        self.assertEqual(rebuild.dos_prerequisite_findings(tree), [])
        for row in rows:
            self.assertEqual((tree / row["path"]).read_bytes(), (directory / row["path"]).read_bytes())
        with patch.object(rebuild.subprocess, "run", return_value=subprocess.CompletedProcess([], 0)) as run:
            self.assertIsNone(rebuild.run_build(tree, 123, self.root / "build.log"))
        self.assertTrue(all(str(directory) not in call.args[0] for call in run.call_args_list))

    def test_synthetic_recipient_build_consumes_only_staged_prerequisite_bytes(self):
        tree = self.recipient_tree()
        directory = self.prerequisite_directory(tree)
        files = {path.relative_to(tree).as_posix(): path.read_bytes()
                 for path in (tree / "config").iterdir()}
        files["build.py"] = (b"from pathlib import Path\nPath('output').mkdir()\n"
                             b"Path('output/app.bin').write_bytes(Path('build/downloads/installer').read_bytes())\n")
        (self.expected / "app.bin").write_bytes(b"installer")
        def recipient_runner(restored, epoch, log):
            prerequisites.stage(restored, directory)
            return self.fixture_runner(restored, epoch, log)
        result = rebuild.synthetic_check(self.archive(files), self.expected, self.root / "extracted", 123,
                                         runner=recipient_runner)
        self.assertTrue(result["passed"])
        self.assertEqual(result["checked"], 1)

    def test_wrong_hash_and_size_are_refused_before_any_file_is_staged(self):
        for data in (b"SOURCE", b"wrong length"):
            with self.subTest(data=data):
                tree = self.recipient_tree()
                directory = self.prerequisite_directory(tree)
                (directory / "build/downloads/source").write_bytes(data)
                with self.assertRaisesRegex(ValueError, "size/SHA-256 mismatch: build/downloads/source"):
                    prerequisites.stage(tree, directory)
                self.assertFalse((tree / "build/downloads/installer").exists())
                shutil.rmtree(tree)
                shutil.rmtree(directory)

    def test_undeclared_files_links_directories_and_missing_prerequisites_are_refused(self):
        for kind in ("file", "link", "directory", "missing", "fifo"):
            with self.subTest(kind=kind):
                tree = self.recipient_tree()
                directory = self.prerequisite_directory(tree)
                extra = directory / "extra"
                if kind == "file":
                    extra.write_bytes(b"not declared")
                elif kind == "link":
                    path = directory / "build/downloads/source"
                    path.unlink()
                    path.symlink_to(directory / "build/downloads/installer")
                elif kind == "directory":
                    extra.mkdir()
                elif kind == "fifo":
                    os.mkfifo(extra)
                else:
                    (directory / "build/downloads/source").unlink()
                with self.assertRaises(ValueError):
                    prerequisites.stage(tree, directory)
                self.assertFalse((tree / "build/downloads/installer").exists())
                shutil.rmtree(tree)
                shutil.rmtree(directory)

    def test_changed_during_copy_is_refused(self):
        tree = self.recipient_tree()
        directory = self.prerequisite_directory(tree)
        def changed(src, dst):
            dst.write(b"changed after verification")
        with patch.object(prerequisites.shutil, "copyfileobj", side_effect=changed):
            with self.assertRaisesRegex(ValueError, "changed while copying"):
                prerequisites.stage(tree, directory)
        self.assertFalse((tree / "build/downloads/installer").exists())

    def test_real_prerequisite_list_reuses_pins_and_cd_readme_lists_every_hash(self):
        rows = prerequisites.pins(ROOT)
        ow = json.loads((ROOT / "config/openwatcom.json").read_text())
        ow2 = json.loads((ROOT / "config/openwatcom-v2.json").read_text())
        self.assertEqual({row["path"] for row in rows},
                         {ow[role]["path"] for role in ("installer", "source")} | {ow2["snapshot"]["path"]} |
                         {row["path"] for row in json.loads((ROOT / "config/game-prerequisites.json").read_text())["archives"].values()})
        import build_cd
        directory = self.root / "SOURCES"
        # Exercise the production README writer without building any archive or image.
        self.assertEqual(build_cd.build_archives({"archives": {}}, [], directory, 123), {})
        readme = (directory / "README.TXT").read_text()
        for row in rows:
            for value in (row["path"], row["url"], row["sha256"], str(row["size"])):
                self.assertIn(value, readme)
        self.assertIn("--prerequisites /path/to/prerequisites", readme)
        self.assertEqual((directory / "README.TXT").stat().st_mtime, 123)
        docs = (ROOT / "docs/release-process.md").read_text()
        for row in rows:
            for value in (row["path"], row["url"], row["sha256"], str(row["size"])):
                self.assertIn(value, docs)
        config = json.loads((ROOT / "config/cd-components.json").read_text())
        for path in ("docs/build-and-run.md", "docs/credits.md"):
            self.assertIn(path, config["source_tree"]["include"])

    def test_canonical_games_are_restored_from_sources_and_pinned_prerequisites(self):
        """Exercise the same package_files calls as the canonical image recipe.

        Only selected SOURCES members and staged original archives are visible
        in this fresh recipient. No developer game directory is used by it.
        """
        import build_games_disk as games
        import source_closure
        parent = ROOT / "build/codex"
        parent.mkdir(parents=True, exist_ok=True)
        temporary = tempfile.TemporaryDirectory(prefix="game-recipient-", dir=parent)
        self.addCleanup(temporary.cleanup)
        work = Path(temporary.name)
        config = json.loads((ROOT / "config/cd-components.json").read_text())
        files = source_closure.git_tree(ROOT)
        # Include the new inventory before the lead stages the reviewed diff.
        files["config/game-prerequisites.json"] = "working-tree"
        selected = source_closure.select(files, None, config)
        records = {row["path"]: row for row in prerequisites.pins(ROOT)
                   if row["path"].startswith(games.GAMES + "/")}
        expected = set()
        for package in games.PACKAGES:
            record = games.upstream(package)
            path = f"{games.GAMES}/{package}/{record['archive']}"
            expected.add(path)
            self.assertIn(path, records)
            self.assertEqual((records[path]["size"], records[path]["sha256"]),
                             (record["size"], record["sha256"]))
            self.assertNotIn(path, selected)
            for name in ["UPSTREAM.json"] + [row["name"] for row in record["license_files"]]:
                self.assertIn(f"{games.GAMES}/{package}/{name}", selected)
        self.assertEqual(set(records), expected)
        recipient = work / "game-recipient"
        recipient.mkdir()
        for name in selected:
            if name.startswith((games.GAMES + "/", "config/")):
                target = recipient / name
                target.parent.mkdir(parents=True, exist_ok=True)
                target.write_bytes((ROOT / name).read_bytes())
        # A game-only fixture inventory exercises the production import staging;
        # compiler pins have independent complete-set/refusal fixtures above.
        inventory = json.loads((recipient / prerequisites.CONFIG).read_text())
        inventory["prerequisites"] = [p for p in inventory["prerequisites"]
                                      if p["pin"] == "config/game-prerequisites.json"]
        (recipient / prerequisites.CONFIG).write_text(json.dumps(inventory))
        downloads = work / "game-downloads"
        for name in records:
            target = downloads / name
            target.parent.mkdir(parents=True, exist_ok=True)
            shutil.copyfile(ROOT / name, target)
        prerequisites.stage(recipient, downloads)
        for package in games.PACKAGES:
            record, files, documents = games.package_files(package, root=recipient)
            self.assertTrue(files)
            self.assertTrue(documents)
            for path, _, _ in files:
                self.assertNotIn("DMFAQ66", path.upper())
        (recipient / next(iter(expected))).write_bytes(b"corrupt")
        with self.assertRaisesRegex(ValueError, "conflicting prerequisite destination"):
            prerequisites.stage(recipient, downloads)

    def test_dos4gw_redistribution_evidence_is_copied_to_cd_licenses(self):
        import build_cd
        config = json.loads((ROOT / "config/cd-components.json").read_text())
        directory = self.root / "LICENSES"
        count = build_cd.licence_tree(config, {"dos"}, {}, directory, {}, {}, 123,
                                     dict(version="fixture", git_revision="a" * 40, git_dirty=False))
        self.assertEqual(count, 2)
        self.assertEqual((directory / "L0001.TXT").read_bytes(),
                         (ROOT / "docs/licenses/DOS4GW-REDISTRIBUTION.txt").read_bytes())
        self.assertIn("DOS4GW-REDISTRIBUTION.txt", (directory / "INDEX.TXT").read_text())
        self.assertIn("non-exclusive, royalty-free right", (directory / "L0001.TXT").read_text())
        self.assertNotIn("not been located", (directory / "L0001.TXT").read_text())

    def test_linked_source_or_destination_parent_is_refused(self):
        tree = self.recipient_tree()
        directory = self.prerequisite_directory(tree)
        alias = self.root / "alias"
        alias.symlink_to(directory, target_is_directory=True)
        with self.assertRaisesRegex(ValueError, "real directory"):
            prerequisites.stage(tree, alias)
        shutil.rmtree(tree / "build/downloads")
        (tree / "build/downloads").symlink_to(directory / "build/downloads", target_is_directory=True)
        with self.assertRaisesRegex(ValueError, "linked prerequisite destination"):
            prerequisites.stage(tree, directory)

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
        for forbidden in ("/", "/home", "/tmp", "/opt/watcom", str(ROOT / "build")):
            sources = [cmd[i + 1] for i, word in enumerate(cmd) if word == "--ro-bind"]
            self.assertNotIn(forbidden, sources)
        self.assertEqual(cmd[-len(rebuild.COMMAND):], rebuild.COMMAND)

    def test_no_fallback_when_isolation_fails(self):
        tree = self.recipient_tree()
        with patch.object(rebuild.subprocess, "run", return_value=subprocess.CompletedProcess([], 1)) as run:
            result = rebuild.run_build(tree, 123, self.root / "build.log")
        self.assertEqual(result["cause"], "missing input")
        self.assertEqual(run.call_count, 1)
        self.assertEqual(run.call_args.args[0][0], "bwrap")

    def test_build_failure_identifies_a_missing_path_from_diagnostics(self):
        tree = self.recipient_tree()
        def failed(args, *, stdout, stderr):
            stdout.write(b"FileNotFoundError: [Errno 2] No such file or directory: 'assets/missing.bin'\n")
            return subprocess.CompletedProcess(args, 1)
        with patch.object(rebuild.subprocess, "run", side_effect=failed):
            result = rebuild.run_build(tree, 123, self.root / "build.log")
        self.assertEqual(result["file"], "assets/missing.bin")
        self.assertEqual(result["cause"], "missing input")

    def test_dos_recipe_and_qualification_validation_precede_image_build(self):
        tree = self.recipient_tree()
        with patch.object(rebuild.subprocess, "run", return_value=subprocess.CompletedProcess([], 0)) as run:
            result = rebuild.run_build(tree, 123, self.root / "build.log")
        self.assertIsNone(result)
        commands = [call.args[0][call.args[0].index("--") + 1:] for call in run.call_args_list]
        self.assertEqual(commands[-3:], rebuild.BUILD_COMMANDS)
        self.assertEqual(commands[-4], ["python3", "scripts/openwatcom_runtime.py", "--install"])
        self.assertNotIn("--fork-artifacts", str(commands))
        self.assertIn("developer tree exposed", commands[0][-1])

    def test_missing_toolchain_names_both_inputs_and_missing_step(self):
        tree = self.recipient_tree()
        # Current CD catalogue does not restore either Open Watcom archive.
        (tree / "config/cd-components.json").write_text('{"archives": {}}')
        for role in ("installer", "source"):
            (tree / "build/downloads" / role).unlink()
        (tree / "build/downloads").rmdir()
        with patch.object(rebuild.subprocess, "run") as run:
            result = rebuild.run_build(tree, 123, self.root / "build.log")
        run.assert_not_called()
        self.assertEqual(result["step"], "DOS qualification prerequisites")
        self.assertEqual(result["command"], rebuild.DOS_COMMAND)
        self.assertEqual([row["file"] for row in result["missing_inputs"]],
                         ["build/downloads/installer", "build/downloads/source"])

    def test_failed_or_missing_dos_qualification_blocks_image_build(self):
        for failing in (rebuild.DOS_COMMAND, rebuild.VERIFY_DOS):
            with self.subTest(failing=failing):
                tree = self.recipient_tree()
                def runner(args, *, stdout, stderr):
                    actual = args[args.index("--") + 1:]
                    if actual == failing:
                        stdout.write(b"No such file or directory: 'build/unified-dos/fork-qualified.json'\n")
                        return subprocess.CompletedProcess(args, 1)
                    return subprocess.CompletedProcess(args, 0)
                with patch.object(rebuild.subprocess, "run", side_effect=runner) as run:
                    result = rebuild.run_build(tree, 123, self.root / "build.log")
                self.assertEqual(result["command"], failing)
                self.assertEqual(result["file"], "build/unified-dos/fork-qualified.json")
                self.assertFalse(any(call.args[0][-len(rebuild.COMMAND):] == rebuild.COMMAND
                                     for call in run.call_args_list))
                shutil.rmtree(tree)

    def test_preexisting_qualification_tools_and_links_are_refused_before_writes(self):
        for name in ("build/unified-dos/fork-qualified.json", "build/tools/compiler", ".git/config", "linked"):
            with self.subTest(name=name):
                tree = self.recipient_tree()
                path = tree / name
                path.parent.mkdir(parents=True, exist_ok=True)
                if name == "linked":
                    path.symlink_to(self.expected / "app.bin")
                else:
                    path.write_bytes(b"developer cache")
                original_time = (self.expected / "app.bin").stat().st_mtime_ns
                with patch.object(rebuild.subprocess, "run") as run:
                    result = rebuild.run_build(tree, 123, self.root / "build.log")
                run.assert_not_called()
                self.assertEqual(result["step"], "fresh build directory")
                self.assertTrue(any(row["file"] == name or name.startswith(row["file"] + "/")
                                    for row in result["missing_inputs"]))
                self.assertEqual((self.expected / "app.bin").stat().st_mtime_ns, original_time)
                shutil.rmtree(tree)

    def test_changed_restored_pin_is_refused(self):
        tree = self.recipient_tree()
        (tree / "build/downloads/installer").write_bytes(b"foreign tool")
        with patch.object(rebuild.subprocess, "run") as run:
            result = rebuild.run_build(tree, 123, self.root / "build.log")
        run.assert_not_called()
        self.assertEqual(result["file"], "build/downloads/installer")

    def test_missing_qualification_configuration_names_the_step(self):
        tree = self.recipient_tree()
        (tree / "config/openwatcom.json").unlink()
        (tree / "config/cd-components.json").write_text('{"archives": {}}')
        shutil.rmtree(tree / "build/downloads")
        with patch.object(rebuild.subprocess, "run") as run:
            result = rebuild.run_build(tree, 123, self.root / "build.log")
        run.assert_not_called()
        self.assertEqual(result["step"], "DOS qualification prerequisites")
        self.assertTrue(result["file"].endswith("config/openwatcom.json"))

    def good_evidence(self):
        return {"schema_version": 1, "passed": True, "isolation": rebuild.ISOLATION,
                "prerequisites": prerequisites.pins(ROOT),
                "build_commands": rebuild.BUILD_COMMANDS,
                "command": rebuild.COMMAND, "inputs": {"image_sha256": "a" * 64, "iso_sha256": "b" * 64},
                "differences": [], "comparisons": [{"scope": scope, "checked": 1, "differences": []}
                                                    for scope in ("disk", "setup", "iso")]}

    def test_evidence_binds_both_hashes_and_requires_all_comparisons(self):
        path = self.root / "report.json"
        good = self.good_evidence()
        path.write_text(json.dumps(good))
        self.assertTrue(rebuild.evidence(path, "a" * 64, "b" * 64)["passed"])
        self.assertFalse(rebuild.evidence(path, "c" * 64, "b" * 64)["passed"])
        for key, value in (("isolation", "none"), ("command", ["true"]), ("build_commands", [rebuild.COMMAND]),
                           ("prerequisites", []),
                           ("passed", False), ("comparisons", []),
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
        self.assertEqual(rebuild.fresh_build_findings(tree), [])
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
