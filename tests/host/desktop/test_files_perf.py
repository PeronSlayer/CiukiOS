"""fx-area-shell / filesperf: T23 timing twin of Files folder changes and
animations (files_perf_test.c). Built at -O2 without sanitizers, as the
guest is, so the measured CPU converts to the T23; run with nice -n 19.
"GAP target" lines are the lead's goals not yet met (reported, not failing);
"FAIL guard" is a regression past the achieved figure.
"""
# SPDX-License-Identifier: MIT
import importlib.util
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys
import tempfile
import unittest

sys.dont_write_bytecode = True
ROOT = Path(__file__).resolve().parents[3]
_spec = importlib.util.spec_from_file_location("perf_icon_assets", ROOT / "tests/host/desktop/icon_assets.py")
ICONS = importlib.util.module_from_spec(_spec); _spec.loader.exec_module(ICONS)
TOOLKIT = ["apps/libdeskui/draw.c", "apps/libdeskui/widgets.c", "apps/libdeskui/list.c",
           "apps/libdeskui/menu.c", "apps/libdeskui/dialog.c", "apps/libdeskui/controls.c", "apps/libdeskui/commdlg.c",
           "apps/libdeskui/textarea.c", "apps/desktop/compositor.c", "apps/desktop/theme.c",
           "apps/libdeskui/icons.c", "apps/libdeskui/icon_map.c", "apps/libdeskui/iconx.c", "apps/libdeskui/fileicon.c"]
SOURCES = ["tests/host/desktop/files_perf_test.c", "apps/files/model.c", "apps/files/transfer.c", "apps/files/vfs.c",
           "apps/files/smb_client.c", *TOOLKIT, "apps/desktop/protocol.c", "tests/host/desktop/resize_transport.c",
           "apps/libdeskui/clipboard.c", "apps/libdeskui/clipstore.c", "tests/host/desktop/resize_client.c"]


def build_and_run(sanitize, *args):
    parent = ROOT / "build/host"
    parent.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(prefix="files-perf-", dir=parent) as temp:
        folder = Path(temp)
        include = folder / "include/ciuki"
        include.mkdir(parents=True)
        for header in ("channel.h", "surface.h"):
            shutil.copy2(ROOT / "sdk/sysroot-overlay/include/ciuki" / header, include / header)
        binary = folder / "files-perf"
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
        result = subprocess.run([str(binary), temp, *args], env=env, capture_output=True, text=True, timeout=500)
        return result


class FilesPerfTests(unittest.TestCase):
    def test_t23_twin(self):
        result = build_and_run(False, "--strict")
        print(result.stdout, end="")
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr[-4000:])
        self.assertIn("CALIBRATION", result.stdout)
        self.assertNotIn("FAIL guard", result.stdout)
        self.assertEqual(result.stdout.count("PASS guard "), 17, result.stdout)   # every operation of the table is guarded
        self.assertIn("PASS filesperf3 virtual list", result.stdout)
        self.assertIn("PASS filesperf4 label cache in Files", result.stdout)
        self.assertIn("PASS filesperf5 label widths kept with the rows", result.stdout)
        self.assertNotIn("FAIL guard5", result.stdout)
        self.assertIn("PASS guard5 cached List revisit", result.stdout)
        # filesperf2: the T23 timing record of every folder change (first 64 per window), cached and cold
        records = re.findall(r"\[files\] folder pid=\d+ rows=(\d+) cached=([01]) loading_shown=([01]) click_to_rows_us=(\d+)", result.stderr)
        print("FOLDER RECORDS", len(records), "cached", sum(r[1] == "1" for r in records))
        self.assertGreater(sum(r[1] == "1" for r in records), 0, result.stderr[-2000:])
        self.assertGreater(sum(r[1] == "0" for r in records), 0, result.stderr[-2000:])
        self.assertTrue(any(r[0] == "1103" for r in records), result.stderr[-2000:])


if __name__ == "__main__":
    unittest.main()
