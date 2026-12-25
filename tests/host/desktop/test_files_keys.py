"""fx-explorerkeys: Files operated from the keyboard as Windows 98 Explorer (files_keys_test.c).

The harness compiles the production Files controller, model, worker and toolkit natively with
ASan/UBSan; every key goes through du_input as the window receives it. Scratch lives under
build/host; the run is bounded in time and its output is kept in memory only up to its size cap.
"""
# SPDX-License-Identifier: MIT
import importlib.util
import os
from pathlib import Path
import shutil
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[3]
SPEC = importlib.util.spec_from_file_location("explorerkeys_deskui", ROOT / "tests/host/desktop/test_deskui.py")
DESKUI = importlib.util.module_from_spec(SPEC)
SPEC.loader.exec_module(DESKUI)
SOURCES = ["tests/host/desktop/files_keys_test.c", "tests/host/desktop/fake_vfs.c", "apps/files/model.c",
           "apps/files/transfer.c", "apps/desktop/settings.c", *DESKUI.TOOLKIT]
GROUPS = ("views", "selection", "type-ahead", "commands", "tree", "menus", "menu sweep", "namespace", "loading")
OUTPUT_CAP = 1 << 20


class FilesKeysTests(unittest.TestCase):
    def test_files_keyboard_like_windows98_explorer(self):
        parent = ROOT / "build/host"
        parent.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix="files-keys-", dir=parent) as temp:
            folder = Path(temp)
            include = folder / "include/ciuki"
            include.mkdir(parents=True)
            for header in ("channel.h", "surface.h"):
                shutil.copy2(ROOT / "sdk/sysroot-overlay/include/ciuki" / header, include / header)
            binary = folder / "files-keys"
            env = dict(os.environ, TMPDIR=temp, ASAN_OPTIONS="detect_leaks=0")
            subprocess.run(["clang", "-std=c17", "-O1", "-g", "-Wall", "-Wextra", "-Werror", "-D_POSIX_C_SOURCE=200809L",
                            "-DFAKE_NODES=2400", "-DFAKE_DATA=32768", "-fsanitize=address,undefined",
                            "-fno-sanitize-recover=undefined", "-I", str(ROOT / "apps/libdeskui"), "-I", str(ROOT / "apps/files"),
                            "-I", str(folder / "include"), "-I", str(ROOT / "src/kernel/include"), *DESKUI.ICONS.defines(),
                            *(str(ROOT / s) for s in SOURCES), "-pthread", "-o", str(binary)],
                           check=True, env=env, timeout=900)
            log = folder / "run.log"
            with open(log, "wb") as out:
                result = subprocess.run([str(binary)], env=env, stdout=out, stderr=subprocess.STDOUT, timeout=900)
            size = log.stat().st_size
            with open(log, "rb") as f:
                text = f.read(OUTPUT_CAP).decode("utf-8", "replace")
            if size > OUTPUT_CAP:
                text += f"\n[{size - OUTPUT_CAP} bytes not shown]"
            self.assertEqual(result.returncode, 0, text[-20000:])
            for group in GROUPS:
                self.assertIn("PASS fx-explorerkeys " + group, text)
            print("\n".join(line for line in text.splitlines() if line.startswith("PASS ")))


if __name__ == "__main__":
    unittest.main()
