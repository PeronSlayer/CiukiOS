#!/usr/bin/env python3
"""Compiler identity, map-derived runtime coverage and deterministic CD subsets."""
import hashlib
import io
import json
from pathlib import Path
import subprocess
import sys
import tarfile
import tempfile
import unittest
from unittest.mock import patch

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "scripts"))
import openwatcom_runtime as runtime
import source_archive
import toolchain_prerequisites as prerequisites


def row(path, data):
    return dict(path=path, size=len(data), sha256=hashlib.sha256(data).hexdigest())


def tar_bytes(files):
    output = io.BytesIO()
    with tarfile.open(fileobj=output, mode="w:gz") as stream:
        for name, data in files.items():
            member = tarfile.TarInfo(name)
            member.size = len(data)
            stream.addfile(member, io.BytesIO(data))
    return output.getvalue()


class RuntimeTests(unittest.TestCase):
    def test_import_from_an_unrelated_directory(self):
        # Isolated children expose neither the checkout nor scripts/ on
        # sys.path; cover both direct-file loading and package imports.
        for package in (False, True):
            code = (f"import sys; sys.path.insert(0, {str(ROOT)!r}); "
                    "from scripts import openwatcom_runtime as runtime" if package else
                    "import importlib.util; "
                    f"s=importlib.util.spec_from_file_location('runtime', {str(ROOT / 'scripts/openwatcom_runtime.py')!r}); "
                    "runtime=importlib.util.module_from_spec(s); s.loader.exec_module(runtime)")
            with self.subTest(package=package):
                subprocess.run([sys.executable, '-I', '-B', '-c', code +
                                '; assert callable(runtime.source_archive.write); '
                                'assert callable(runtime.prerequisites.pins)'], cwd=self.root, check=True)

    def setUp(self):
        self.temp = tempfile.TemporaryDirectory()
        self.addCleanup(self.temp.cleanup)
        self.root = Path(self.temp.name)
        (self.root / "config").mkdir()
        self.files = {"binl64/wcl386": b"compiler", "binw/dos4gw.exe": b"extender",
                      "lib386/dos/clib3r.lib": b"runtime"}
        self.pin = dict(used_files={n: row(n, d) for n, d in self.files.items()}, version_string="Version pinned")
        self.write_pin()

    def write_pin(self):
        (self.root / "config/openwatcom-v2.json").write_text(json.dumps(self.pin))

    def installation(self):
        output = self.root / "compiler"
        for n, d in self.files.items():
            p = output / n
            p.parent.mkdir(parents=True, exist_ok=True)
            p.write_bytes(d)
        return output

    def version(self):
        return patch.object(runtime.subprocess, "run", return_value=subprocess.CompletedProcess([], 0, b"Version pinned\n", b""))

    def source_fixture(self, files=None):
        spec = dict(pin="config/openwatcom-v2.json", source_prefix="upstream", epoch=123,
                    libraries={"lib386/dos/clib3r.lib": ["bld/clib"]}, support_roots=["license.txt"])
        (self.root / runtime.CONFIG).write_text(json.dumps(dict(versions={"2.0": spec})))
        data = tar_bytes(files or {"upstream/bld/clib/startup.c": b"runtime source",
                                   "upstream/license.txt": b"original licence",
                                   "upstream/bld/compiler/not-needed.c": b"compiler source"})
        path = self.root / "upstream.tgz"
        path.write_bytes(data)
        self.pin["source"] = row("upstream.tgz", data)
        self.write_pin()
        return spec

    def test_exact_installation_passes(self):
        with self.version():
            runtime.verify_installation(self.installation(), self.root)

    def test_compiler_extender_and_link_library_mismatches_are_refused(self):
        output = self.installation()
        for name, data in self.files.items():
            with self.subTest(name=name):
                (output / name).write_bytes(b"!" * len(data))
                with self.version(), self.assertRaisesRegex(ValueError, "installation mismatch"):
                    runtime.verify_installation(output, self.root)
                (output / name).write_bytes(data)

    def test_dos_recipe_refuses_a_mismatched_compiler_before_compilation(self):
        import build_dos_image
        output = self.installation()
        (output / "binl64/wcl386").write_bytes(b"changed")
        with patch.object(build_dos_image, "WATCOM", output), \
             patch.object(build_dos_image, "ROOT", self.root), \
             patch.object(build_dos_image, "script_module", return_value=runtime), \
             patch.object(build_dos_image.subprocess, "run") as run:
            with self.assertRaisesRegex(ValueError, "installation mismatch"):
                build_dos_image.watcom_build("probe.c", "PROBE.EXE", self.root)
            run.assert_not_called()

    def test_changed_version_is_refused_even_when_file_hashes_match(self):
        with patch.object(runtime.subprocess, "run", return_value=subprocess.CompletedProcess([], 0, b"Version other", b"")):
            with self.assertRaisesRegex(ValueError, "version string"):
                runtime.verify_installation(self.installation(), self.root)

    def test_linked_installation_file_is_refused(self):
        output = self.installation()
        target = output / "binw/dos4gw.exe"
        target.unlink()
        target.symlink_to(output / "binl64/wcl386")
        with self.assertRaisesRegex(ValueError, "installation mismatch"):
            runtime.verify_installation(output, self.root)

    def test_snapshot_install_and_wrong_hash(self):
        data = tar_bytes({"./" + n: d for n, d in self.files.items()})
        (self.root / "snapshot.tgz").write_bytes(data)
        self.pin["snapshot"] = row("snapshot.tgz", data)
        self.write_pin()
        with self.version():
            output = runtime.install_snapshot(self.root)
        self.assertEqual((output / "binw/dos4gw.exe").read_bytes(), b"extender")
        self.assertTrue((output / "binl64/wcl386").stat().st_mode & 0o111)
        (self.root / "snapshot.tgz").write_bytes(b"!" * len(data))
        with self.assertRaisesRegex(ValueError, "snapshot size/SHA-256"):
            runtime.install_snapshot(self.root)

    def test_maps_derive_source_roots_and_refuse_unknown_or_foreign_libraries(self):
        self.source_fixture()
        def table(lib):
            return "|   Libraries Used   |\n+--------------------+\n\n" + lib + "\n\n"
        for lib in ("/compiler/lib386/dos/clib3r.lib", "W:\\LIB386\\DOS\\CLIB3R.LIB",
                    "W:\\\\LIB386\\DOS\\CLIB3R.LIB"):
            result = runtime.audit_link_map(table(lib), "2.0", Path("/compiler"), root=self.root)
            self.assertEqual(result["libraries"], ["lib386/dos/clib3r.lib"])
            self.assertEqual(result["source_roots"], ["bld/clib"])
        for lib, error in (("/compiler/lib386/dos/math387r.lib", "lacks corresponding sources"),
                           ("/foreign/lib386/dos/clib3r.lib", "foreign runtime")):
            with self.assertRaisesRegex(ValueError, error):
                runtime.audit_link_map(table(lib), "2.0", Path("/compiler"), root=self.root)
        with self.assertRaisesRegex(ValueError, "no library table"):
            runtime.audit_link_map("no map", "2.0", Path("/compiler"), root=self.root)

    def test_rescue_fallback_retains_port_definition_and_audits_its_runtime_map(self):
        import rescue_fsck
        spec = self.source_fixture()
        (self.root / runtime.CONFIG).write_text(json.dumps(dict(versions={"1.9": spec})))
        (self.root / "config/openwatcom.json").write_text("{}")
        script = self.root / "scripts/openwatcom_runtime.py"
        script.parent.mkdir()
        script.write_text("fixture")
        vendor = self.root / "vendor"
        vendor.mkdir()
        tools = self.root / "tools"
        def prepare(path):
            path.mkdir()
            return path
        def compile_or_fallback(command, **kwargs):
            if command[0] != "dosbox":
                self.assertIn("-dCIUKI_RESCUE_PORT", command)
                self.assertIn("-fm=DOSFSCK.map", command)
                return subprocess.CompletedProcess(command, -31)
            config = Path(command[2])
            self.assertIn("-dCIUKI_RESCUE_PORT", config.read_text())
            self.assertIn("-fm#DOSFSCK.map", config.read_text())
            lines = config.read_text().splitlines()
            self.assertTrue(all(len(line) <= 126 for line in lines if line.startswith(("set WCL386=", "wcl386 "))))
            source = config.parent / "source"
            (source / "DOSFSCK.EXE").write_bytes(b"MZchecker")
            (source / "DOSFSCK.MAP").write_text("|   Libraries Used   |\n+--------------------+\n\nW:\\LIB386\\DOS\\CLIB3R.LIB\n\n")
            return subprocess.CompletedProcess(command, 0)
        with patch.object(rescue_fsck, "ROOT", self.root), patch.object(rescue_fsck, "VENDOR", vendor), \
             patch.object(rescue_fsck, "prepare", side_effect=prepare), \
             patch.object(rescue_fsck, "watcom_tools", return_value=tools), \
             patch.object(rescue_fsck.subprocess, "run", side_effect=compile_or_fallback):
            output = rescue_fsck.build(self.root / "build/checker")
        self.assertEqual(output.read_bytes(), b"MZchecker")
        self.assertEqual(json.loads((output.parent / "manifest.json").read_text())["runtime"]["libraries"],
                         ["lib386/dos/clib3r.lib"])

    def test_runtime_subset_preserves_sources_and_licence_and_is_pinned(self):
        spec = self.source_fixture()
        members = runtime.source_members(self.root, "2.0")
        self.assertEqual(set(members), {"bld/clib/startup.c", "license.txt", "RUNTIME.json"})
        metadata = json.loads(members["RUNTIME.json"][0])
        self.assertEqual(metadata["files"]["bld/clib/startup.c"], hashlib.sha256(b"runtime source").hexdigest())
        expected = self.root / "expected.txz"
        source_archive.write(expected, ((n, d, x) for n, (d, x) in sorted(members.items())), spec["epoch"])
        self.pin["runtime_archive"] = row("build/downloads/runtime.txz", expected.read_bytes())
        self.write_pin()
        actual = runtime.ensure_source_archive("2.0", self.root)
        self.assertEqual(actual.read_bytes(), expected.read_bytes())
        # A recipient can reuse exactly the CD source bytes without the full source download.
        (self.root / "upstream.tgz").unlink()
        self.assertEqual(runtime.ensure_source_archive("2.0", self.root), actual)
        spec["libraries"]["lib386/dos/math387r.lib"] = ["bld/mathlib"]
        (self.root / runtime.CONFIG).write_text(json.dumps(dict(versions={"2.0": spec})))
        with self.assertRaisesRegex(ValueError, "metadata mismatch: libraries"):
            runtime.ensure_source_archive("2.0", self.root)
        actual.write_bytes(b"changed")
        with self.assertRaisesRegex(ValueError, "runtime archive mismatch"):
            runtime.ensure_source_archive("2.0", self.root)

    def test_missing_source_root_or_licence_fails(self):
        for files in ({"upstream/license.txt": b"licence"}, {"upstream/bld/clib/a.c": b"source"}):
            self.source_fixture(files)
            with self.assertRaisesRegex(ValueError, "source roots missing"):
                runtime.source_members(self.root, "2.0")

    def test_cd_materializes_pinned_runtime_before_source_tree_references_it(self):
        import build_cd
        spec = self.source_fixture()
        members = runtime.source_members(self.root, "2.0")
        expected = self.root / "expected.txz"
        source_archive.write(expected, ((n, d, x) for n, (d, x) in sorted(members.items())), spec["epoch"])
        self.pin["runtime_archive"] = row("build/downloads/runtime.txz", expected.read_bytes())
        self.write_pin()
        config = dict(archives={"CIUKIOS.TXZ": dict(kind="source-tree", describes="fixture"),
                      "OW20RT.TXZ": dict(kind="pinned", runtime_version="2.0", file="build/downloads/runtime.txz",
                                         pin="config/openwatcom-v2.json", key="runtime_archive.sha256", describes="runtime")})
        def tree_archive(config, target, epoch, required):
            self.assertEqual((self.root / "build/downloads/runtime.txz").read_bytes(), expected.read_bytes())
            target.write_bytes(b"source tree fixture")
            return 1
        with patch.object(build_cd, "ROOT", self.root), \
             patch.object(build_cd, "source_tree_archive", side_effect=tree_archive), \
             patch.object(prerequisites, "readme", return_value="fixture prerequisites"):
            records = build_cd.build_archives(config, list(config["archives"]), self.root / "SOURCES", 456)
        self.assertEqual(records["OW20RT.TXZ"]["sha256"], self.pin["runtime_archive"]["sha256"])
        self.assertEqual((self.root / "SOURCES/OW20RT.TXZ").read_bytes(), expected.read_bytes())

    def test_source_hash_mismatch_fails(self):
        self.source_fixture()
        (self.root / "upstream.tgz").write_bytes(b"changed")
        with self.assertRaisesRegex(ValueError, "source size/SHA-256"):
            runtime.source_members(self.root, "2.0")

    def test_real_compiler_snapshot_and_source_pins(self):
        pin = json.loads((ROOT / "config/openwatcom-v2.json").read_text())
        self.assertEqual(pin["snapshot"]["size"], 148913896)
        self.assertEqual(pin["snapshot"]["sha256"], "551c4c8bd7365858da2b9969e30c42d06421a637f25f85c1f2f58beb14e7588d")
        self.assertEqual(pin["source"]["sha256"], "f876034fae915bcaacce0a4c4d06cd73b4ac91c644127faa416ede9518f56569")
        self.assertTrue({"binl64/wcl386", "binl64/wcc386", "binl64/wlink", "binw/dos4gw.exe", "lib386/dos/clib3r.lib"} <= pin["used_files"].keys())
        self.assertTrue(any(r["path"] == pin["snapshot"]["path"] for r in prerequisites.pins(ROOT)))

    def test_real_runtime_sources_include_the_build_and_dos32_header_closure(self):
        # Regression for a source subset that could link prebuilt runtimes but
        # could not compile its own hook387.c or bootstrap its shipped build.sh.
        _, pin = runtime.load(ROOT, "2.0")
        if not (ROOT / pin["source"]["path"]).is_file():
            self.skipTest("pinned upstream runtime source archive required")
        files = runtime.source_members(ROOT, "2.0")
        for name in ("bld/d16api/include/dos16.h", "bld/d16api/include/dosgen.h",
                     "bld/wmake/posmake",
                     "bld/builder/preboot", "bld/pmake/pmake.c"):
            self.assertTrue(name in files, f"runtime source subset omits {name}")

    def test_cd_components_require_both_runtime_sources_and_licences(self):
        config = json.loads((ROOT / "config/cd-components.json").read_text())
        component = next(c for c in config["components"] if c["id"] == "dos-unified")
        self.assertTrue({"OW19RT.TXZ", "OW20RT.TXZ", "FDKERNEL.ZIP", "FDCOM.ZIP", "FDSHARE.ZIP"}
                        <= set(component["archives"]))
        for name in ("OW19RT.TXZ", "OW20RT.TXZ"):
            archive = config["archives"][name]
            pin = json.loads((ROOT / archive["pin"]).read_text())["runtime_archive"]
            self.assertEqual(archive["file"], pin["path"])
            self.assertGreater(pin["size"], 0)
        self.assertIn("docs/licenses/DOS4GW-REDISTRIBUTION.txt", component["licence_files"])
        notice = (ROOT / "docs/licenses/DOS4GW-REDISTRIBUTION.txt").read_text()
        self.assertIn("indemnify, hold harmless and defend &liccmp", notice)
        self.assertIn("DOS4GW.EXE Copyright", notice)
        self.assertNotIn("not been located", notice)


if __name__ == "__main__":
    unittest.main()
