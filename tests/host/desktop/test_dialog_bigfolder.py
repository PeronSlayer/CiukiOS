"""fx-bigfolders: the toolkit's Open/Save As and Browse For Folder over folders of any size
(dialog_bigfolder_test.c). Built twice: with ASan/UBSan for the checks, and at -O2 without
sanitizers for the T23-model timings it prints. Run with nice -n 19.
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
_spec = importlib.util.spec_from_file_location("dialog_icon_assets", ROOT / "tests/host/desktop/icon_assets.py")
ICONS = importlib.util.module_from_spec(_spec); _spec.loader.exec_module(ICONS)
TOOLKIT = ["apps/libdeskui/draw.c", "apps/libdeskui/widgets.c", "apps/libdeskui/list.c",
           "apps/libdeskui/menu.c", "apps/libdeskui/dialog.c", "apps/libdeskui/controls.c", "apps/libdeskui/commdlg.c",
           "apps/libdeskui/textarea.c", "apps/desktop/compositor.c", "apps/desktop/theme.c",
           "apps/libdeskui/icons.c", "apps/libdeskui/icon_map.c", "apps/libdeskui/iconx.c", "apps/libdeskui/fileicon.c"]


def build_and_run(sanitize):
    parent = ROOT / "build/host"
    parent.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(prefix="dialog-bigfolder-", dir=parent) as temp:
        folder = Path(temp)
        include = folder / "include/ciuki"
        include.mkdir(parents=True)
        for header in ("channel.h", "surface.h"):
            shutil.copy2(ROOT / "sdk/sysroot-overlay/include/ciuki" / header, include / header)
        binary = folder / "dialog-bigfolder"
        flags = ["-O1", "-g", "-fsanitize=address,undefined", "-fno-sanitize-recover=undefined"] if sanitize else ["-O2"]
        env = dict(os.environ, TMPDIR=temp, HOME=temp, ASAN_OPTIONS="detect_leaks=0")
        subprocess.run(["clang", "-std=c17", *flags, "-Wall", "-Wextra", "-Werror", "-D_POSIX_C_SOURCE=200809L",
                        "-I", str(ROOT / "apps/libdeskui"), "-I", str(ROOT / "apps/files"), "-I", str(folder / "include"),
                        "-I", str(ROOT / "src/kernel/include"), *ICONS.defines(),
                        str(ROOT / "tests/host/desktop/dialog_bigfolder_test.c"), *(str(ROOT / s) for s in TOOLKIT),
                        "-o", str(binary)], check=True, env=env)
        return subprocess.run([str(binary)], env=env, capture_output=True, text=True, timeout=900)


class DialogBigFolderTests(unittest.TestCase):
    def check(self, result):
        print(result.stdout, end="")
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr[-4000:])
        for line in ("PASS fx-bigfolders Open dialog:", "PASS fx-bigfolders superseded fill:",
                     "PASS fx-bigfolders streaming lister:", "PASS fx-bigfolders clicks during the fill:", "PASS fx-bigfolders fixed-buffer lister:",
                     "PASS fx-bigfolders Browse For Folder:"):
            self.assertIn(line, result.stdout)

    def test_sanitized_checks(self):
        self.check(build_and_run(True))

    def test_t23_model_timing(self):
        self.check(build_and_run(False))


if __name__ == "__main__":
    unittest.main()
