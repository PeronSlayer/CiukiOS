"""fx-bigfolders: folders of any size in Files, T23 timing twin (files_bigfolder_test.c).
Built at -O2 without sanitizers, as the guest is, so the measured CPU converts to the T23
(the filesperf factor); run with nice -n 19. "GAP target" lines are goals not yet met
(reported, not failing); every functional check asserts.
"""
# SPDX-License-Identifier: MIT
import importlib.util
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
import unittest

sys.dont_write_bytecode = True
ROOT = Path(__file__).resolve().parents[3]
_spec = importlib.util.spec_from_file_location("perf_icon_assets", ROOT / "tests/host/desktop/icon_assets.py")
ICONS = importlib.util.module_from_spec(_spec); _spec.loader.exec_module(ICONS)
_perf = importlib.util.spec_from_file_location("files_perf_sources", ROOT / "tests/host/desktop/test_files_perf.py")
PERF = importlib.util.module_from_spec(_perf); _perf.loader.exec_module(PERF)
SOURCES = ["tests/host/desktop/files_bigfolder_test.c", *PERF.SOURCES[1:]]


def build_and_run(*args, sanitize=False):
    parent = ROOT / "build/host"
    parent.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(prefix="files-bigfolder-", dir=parent) as temp:
        folder = Path(temp)
        include = folder / "include/ciuki"
        include.mkdir(parents=True)
        for header in ("channel.h", "surface.h"):
            shutil.copy2(ROOT / "sdk/sysroot-overlay/include/ciuki" / header, include / header)
        binary = folder / "files-bigfolder"
        flags = ["-O1", "-g", "-fsanitize=address,undefined", "-fno-sanitize-recover=undefined"] if sanitize else ["-O2"]
        env = dict(os.environ, TMPDIR=temp, ASAN_OPTIONS="detect_leaks=0")
        # vfs.c asks for _DEFAULT_SOURCE (realpath, fx-isofollow 418b7d720); the forced replay header includes the
        # host headers before it. _XOPEN_SOURCE=700 declares realpath (realpath(3)) and, unlike _DEFAULT_SOURCE on glibc
        # 2.44, leaves _POSIX_C_SOURCE at the 200809L that model.c and transfer.c define themselves.
        subprocess.run(["clang", "-std=c17", *flags, "-Wall", "-Wextra", "-Werror", "-D_XOPEN_SOURCE=700", "-D_POSIX_C_SOURCE=200809L",
                        "-include", str(ROOT / "tests/host/desktop/replay_base.h"),
                        "-I", str(ROOT / "apps/libdeskui"), "-I", str(ROOT / "apps/files"), "-I", str(folder / "include"),
                        "-I", str(ROOT / "src/kernel/include"), *ICONS.defines(), *(str(ROOT / s) for s in SOURCES),
                        "-lpthread", "-o", str(binary)], check=True, env=env)
        return subprocess.run([str(binary), temp, *args], env=env, capture_output=True, text=True, timeout=1500)


class FilesBigFolderTests(unittest.TestCase):
    def test_t23_twin_10000_and_50000_entries(self):
        result = build_and_run("--strict")
        print(result.stdout, end="")
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr[-4000:])
        for check in ("PASS fx-bigfolders keyed sort:", "PASS fx-bigfolders Camera 10,000:", "PASS fx-bigfolders Big 50,000:",
                      "PASS fx-bigfolders a cancelled filling scan", "PASS fx-bigfolders 10,000 items: clipboard",
                      "PASS fx-bigfolders 10,000 items: copied, moved and deleted",
                      "PASS fx-rtfm round 3 private Undo with spill files:",
                      "PASS fx-bigfolders Big 50,000: the Type column fitted to its data in turns",
                      "PASS fx-bigfolders Big 50,000: the positions index hits as every icon does"):
            self.assertIn(check, result.stdout)
        self.assertNotIn("FAIL guard", result.stdout)

    @unittest.skipUnless(os.environ.get("FILES_BIGFOLDER_ASAN"), "set FILES_BIGFOLDER_ASAN=1 for the sanitizer run")
    def test_sanitizers(self):
        result = build_and_run(sanitize=True)
        self.assertEqual(result.returncode, 0, result.stdout[-4000:] + result.stderr[-6000:])


if __name__ == "__main__":
    unittest.main()
