#!/usr/bin/env python3
"""Compile the CD runtime subsets, including generators and DOS32 hook387."""
import json
from pathlib import Path
import struct
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "scripts"))
import openwatcom_runtime as runtime
import rebuild_openwatcom_runtime as recipe
import source_archive


class RuntimeRebuildTests(unittest.TestCase):
    def test_omf_dependencies_validate_lengths(self):
        name = b"source/header.h"
        body = b"\x80\xe9\x00\x00\x00\x00" + bytes([len(name)]) + name + b"\x00"
        record = struct.pack("<BH", 0x88, len(body)) + body
        self.assertEqual(list(recipe.omf_dependencies(record)), [name.decode()])
        with self.assertRaisesRegex(ValueError, "truncated"):
            list(recipe.omf_dependencies(record[:-1]))
        with self.assertRaisesRegex(ValueError, "dependency length"):
            list(recipe.omf_dependencies(record + b"\x88\x09\x00\x80\xe9\x00\x00\x00\x00\x05x\x00"))

    def subset(self, version, directory):
        spec, pin = runtime.load(ROOT, version)
        available = ROOT / pin["runtime_archive"]["path"]
        if available.is_file():
            return available
        if not (ROOT / pin["source"]["path"]).is_file():
            self.skipTest(f"pinned {version} sources or CD runtime subset required")
        files = runtime.source_members(ROOT, version)
        archive = directory / (version + ".txz")
        source_archive.write(archive, ((n, d, x) for n, (d, x) in sorted(files.items())), spec["epoch"])
        return archive

    def compiler(self):
        import os
        path = Path(os.environ.get("CIUKI_WATCOM_ROOT", "/opt/watcom"))
        if not all((path / "binl64" / name).is_file() for name in recipe.TOOLS):
            self.skipTest("pinned Open Watcom 2.0 Linux tools required")
        return path

    def test_real_shipped_subsets_rebuild_every_linked_library_without_binary_libraries(self):
        compiler = self.compiler()
        parent = ROOT / "build/codex"
        parent.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix="runtime-rebuild-", dir=parent) as temporary:
            work = Path(temporary)
            for version in ("1.9", "2.0"):
                with self.subTest(version=version):
                    evidence = recipe.build(self.subset(version, work), compiler, work / version, version)
                    self.assertEqual(evidence["binary_runtime_inputs"], [])
                    spec, _ = runtime.load(ROOT, version)
                    self.assertEqual(evidence["libraries"].keys(), spec["libraries"].keys())
                    self.assertGreater(len(evidence["source_inputs"]), 1000)
                    self.assertFalse((work / version / "tools/lib386").exists())
                    self.assertFalse((work / version / "tools/h").exists())
                    if version == "2.0":
                        self.assertIn("bld/d16api/include/dos16.h", evidence["source_inputs"])
                        self.assertIn("bld/d16api/include/dosgen.h", evidence["source_inputs"])
                        self.assertTrue((work / version / "source/build/binbuild/builder").is_file())
                    # Preserve only small evidence, never runtime build artifacts.
                    (parent / f"round11-runtime-{version}-evidence.json").write_text(json.dumps(evidence, indent=2) + "\n")

    def test_missing_dos16_header_breaks_the_actual_runtime_build(self):
        compiler = self.compiler()
        parent = ROOT / "build/codex"
        parent.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix="runtime-missing-", dir=parent) as temporary:
            work = Path(temporary)
            with self.assertRaisesRegex(ValueError, "dos16.h"):
                recipe.build(self.subset("2.0", work), compiler, work / "output", "2.0",
                             omit=("bld/d16api/include/dos16.h",))


if __name__ == "__main__":
    unittest.main()
