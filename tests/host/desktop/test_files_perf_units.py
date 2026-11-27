"""fx-area-shell / filesperf equivalence tests: the ASCII text fast paths, the extension lookup and
the folder-cache adoption each equal the original general code path."""
# SPDX-License-Identifier: MIT
from pathlib import Path
import os
import subprocess
import sys
import tempfile
import unittest

sys.dont_write_bytecode = True
ROOT = Path(__file__).resolve().parents[3]


class FilesPerfUnitTests(unittest.TestCase):
    def test_equivalence(self):
        parent = ROOT / "build/host"
        parent.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix="text-fastpath-", dir=parent) as temp:
            binary = Path(temp) / "text-fastpath"
            subprocess.run(["clang", "-std=c17", "-O1", "-g", "-fsanitize=address,undefined", "-fno-sanitize-recover=undefined",
                            "-Wall", "-Wextra", "-Werror", "-Wno-unused-function", "-D_POSIX_C_SOURCE=200809L",
                            str(ROOT / "tests/host/desktop/text_fastpath_test.c"), "-o", str(binary)], check=True)
            result = subprocess.run([str(binary)], capture_output=True, text=True, timeout=300)
            print(result.stdout, end="")
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr[-3000:])
            self.assertIn("PASS text fast paths", result.stdout)
            self.assertIn("PASS text measure memo", result.stdout)   # filesperf2


    def test_glyph_cache(self):
        """filesperf3: the libdeskui glyph cache draws byte-identical pixels (toolkit_glyph_cache_test.c)."""
        import importlib.util
        spec = importlib.util.spec_from_file_location("perf_twin", ROOT / "tests/host/desktop/test_files_perf.py")
        twin = importlib.util.module_from_spec(spec); spec.loader.exec_module(twin)
        parent = ROOT / "build/host"
        parent.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix="glyph-cache-", dir=parent) as temp:
            binary = Path(temp) / "glyph-cache"
            include = Path(temp) / "include/ciuki"
            include.mkdir(parents=True)
            for header in ("channel.h", "surface.h"):
                (include / header).write_bytes((ROOT / "sdk/sysroot-overlay/include/ciuki" / header).read_bytes())
            sources = [s for s in twin.SOURCES if not s.startswith(("tests/host/desktop/files_perf", "apps/files/"))]
            subprocess.run(["clang", "-std=c17", "-O1", "-g", "-fsanitize=address,undefined", "-fno-sanitize-recover=undefined",
                            "-Wall", "-Wextra", "-Werror", "-D_POSIX_C_SOURCE=200809L",
                            "-include", str(ROOT / "tests/host/desktop/replay_base.h"), "-I", str(ROOT / "apps/libdeskui"),
                            "-I", str(Path(temp) / "include"), "-I", str(ROOT / "src/kernel/include"), *twin.ICONS.defines(),
                            str(ROOT / "tests/host/desktop/toolkit_glyph_cache_test.c"), *(str(ROOT / s) for s in sources),
                            "-lpthread", "-o", str(binary)], check=True)
            result = subprocess.run([str(binary)], capture_output=True, text=True, timeout=500,
                                    env=dict(os.environ, ASAN_OPTIONS="detect_leaks=0"))
            print(result.stdout, end="")
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr[-3000:])
            self.assertIn("PASS glyph cache", result.stdout)

    def test_label_cache(self):
        """filesperf4: the List/Small Icons label-width cache lays out exactly like measuring every label."""
        import importlib.util
        spec = importlib.util.spec_from_file_location("perf_twin", ROOT / "tests/host/desktop/test_files_perf.py")
        twin = importlib.util.module_from_spec(spec); spec.loader.exec_module(twin)
        parent = ROOT / "build/host"
        parent.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix="label-cache-", dir=parent) as temp:
            binary = Path(temp) / "label-cache"
            include = Path(temp) / "include/ciuki"
            include.mkdir(parents=True)
            for header in ("channel.h", "surface.h"):
                (include / header).write_bytes((ROOT / "sdk/sysroot-overlay/include/ciuki" / header).read_bytes())
            sources = [s for s in twin.SOURCES if not s.startswith(("tests/host/desktop/files_perf", "apps/files/"))]
            subprocess.run(["clang", "-std=c17", "-O1", "-g", "-fsanitize=address,undefined", "-fno-sanitize-recover=undefined",
                            "-Wall", "-Wextra", "-Werror", "-D_POSIX_C_SOURCE=200809L",
                            "-include", str(ROOT / "tests/host/desktop/replay_base.h"), "-I", str(ROOT / "apps/libdeskui"),
                            "-I", str(Path(temp) / "include"), "-I", str(ROOT / "src/kernel/include"), *twin.ICONS.defines(),
                            str(ROOT / "tests/host/desktop/toolkit_label_cache_test.c"), *(str(ROOT / s) for s in sources),
                            "-lpthread", "-o", str(binary)], check=True)
            result = subprocess.run([str(binary)], capture_output=True, text=True, timeout=500,
                                    env=dict(os.environ, ASAN_OPTIONS="detect_leaks=1"))
            print(result.stdout, end="")
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr[-3000:])
            self.assertIn("PASS label cache", result.stdout)

    def test_files_name_pool(self):
        """filesperf4: the per-array string pool of fm_entry names (files_pool_test.c)."""
        parent = ROOT / "build/host"
        with tempfile.TemporaryDirectory(prefix="files-pool-", dir=parent) as temp:
            binary = Path(temp) / "files-pool"
            include = Path(temp) / "include/ciuki"
            include.mkdir(parents=True)
            for header in ("channel.h", "surface.h"):
                (include / header).write_bytes((ROOT / "sdk/sysroot-overlay/include/ciuki" / header).read_bytes())
            subprocess.run(["clang", "-std=c17", "-O1", "-g", "-fsanitize=address,undefined", "-fno-sanitize-recover=undefined",
                            "-Wall", "-Wextra", "-Werror", "-D_POSIX_C_SOURCE=200809L", "-I", str(ROOT / "apps/libdeskui"),
                            "-I", str(ROOT / "apps/files"), "-I", str(Path(temp) / "include"), "-I", str(ROOT / "src/kernel/include"),
                            str(ROOT / "tests/host/desktop/files_pool_test.c"), str(ROOT / "tests/host/desktop/fake_vfs.c"),
                            str(ROOT / "apps/files/model.c"), "-o", str(binary)], check=True)
            result = subprocess.run([str(binary)], capture_output=True, text=True, timeout=300,
                                    env=dict(os.environ, ASAN_OPTIONS="detect_leaks=1"))
            print(result.stdout, end="")
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr[-3000:])
            self.assertIn("PASS files name pool", result.stdout)

    def test_folder_cache_adoption(self):
        parent = ROOT / "build/host"
        with tempfile.TemporaryDirectory(prefix="files-adopt-", dir=parent) as temp:
            binary = Path(temp) / "files-adopt"
            include = Path(temp) / "include/ciuki"
            include.mkdir(parents=True)
            for header in ("channel.h", "surface.h"):
                (include / header).write_bytes((ROOT / "sdk/sysroot-overlay/include/ciuki" / header).read_bytes())
            subprocess.run(["clang", "-std=c17", "-O1", "-g", "-fsanitize=address,undefined", "-fno-sanitize-recover=undefined",
                            "-Wall", "-Wextra", "-Werror", "-D_POSIX_C_SOURCE=200809L", "-I", str(ROOT / "apps/libdeskui"),
                            "-I", str(ROOT / "apps/files"), "-I", str(Path(temp) / "include"), "-I", str(ROOT / "src/kernel/include"),
                            str(ROOT / "tests/host/desktop/files_adopt_test.c"), str(ROOT / "tests/host/desktop/fake_vfs.c"),
                            str(ROOT / "apps/files/model.c"), "-o", str(binary)], check=True)
            result = subprocess.run([str(binary)], capture_output=True, text=True, timeout=300,
                                    env=dict(os.environ, ASAN_OPTIONS="detect_leaks=1"))
            print(result.stdout, end="")
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr[-3000:])
            self.assertIn("PASS folder cache adoption", result.stdout)

    def test_files_type_lookup(self):
        parent = ROOT / "build/host"
        with tempfile.TemporaryDirectory(prefix="files-type-", dir=parent) as temp:
            binary = Path(temp) / "files-type"
            include = Path(temp) / "include/ciuki"
            include.mkdir(parents=True)
            for header in ("channel.h", "surface.h"):
                (include / header).write_bytes((ROOT / "sdk/sysroot-overlay/include/ciuki" / header).read_bytes())
            subprocess.run(["clang", "-std=c17", "-O1", "-g", "-fsanitize=address,undefined", "-fno-sanitize-recover=undefined",
                            "-Wall", "-Wextra", "-Werror", "-D_POSIX_C_SOURCE=200809L", "-I", str(ROOT / "apps/libdeskui"),
                            "-I", str(ROOT / "apps/files"), "-I", str(Path(temp) / "include"), "-I", str(ROOT / "src/kernel/include"),
                            str(ROOT / "tests/host/desktop/files_type_lookup_test.c"), str(ROOT / "tests/host/desktop/fake_vfs.c"),
                            "-o", str(binary)], check=True)
            result = subprocess.run([str(binary)], capture_output=True, text=True, timeout=300,
                                    env=dict(os.environ, ASAN_OPTIONS="detect_leaks=0"))
            print(result.stdout, end="")
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr[-3000:])
            self.assertIn("PASS Files type lookup", result.stdout)


if __name__ == "__main__":
    unittest.main()
