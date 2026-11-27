# SPDX-License-Identifier: MIT
"""Full RGB Paint editing and memory/failure regression; host only, sequential."""
import os
from pathlib import Path
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[3]


class PaintRGBTests(unittest.TestCase):
    def test_rgb_editing(self):
        parent = ROOT / "build/host"
        parent.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix="paint-rgb-", dir=parent) as temp:
            binary = Path(temp) / "paint-rgb"
            toolkit = ["draw", "widgets", "list", "menu", "dialog", "controls", "commdlg", "textarea", "icons", "icon_map", "iconx", "fileicon"]
            sources = [*(f"apps/libdeskui/{s}.c" for s in toolkit), "apps/desktop/compositor.c", "apps/desktop/theme.c",
                       "apps/paint/io.c", "apps/paint/stb.c", "apps/paint/xform.c", "apps/desktop/protocol.c",
                       "apps/libdeskui/clipboard.c", "apps/libdeskui/clipstore.c", "tests/host/desktop/paint_rgb_test.c"]
            subprocess.run(["clang", "-std=c11", "-O1", "-g", "-Wall", "-Wextra", "-Werror", "-D_POSIX_C_SOURCE=200809L",
                            "-fsanitize=address,undefined", "-fno-sanitize-recover=undefined", "-ffunction-sections", "-fdata-sections",
                            "-Wl,--gc-sections", "-Wl,--wrap=malloc,--wrap=calloc,--wrap=realloc,--wrap=free",
                            "-I", str(ROOT / "src/kernel/include"), *(str(ROOT / s) for s in sources), "-lm", "-pthread", "-o", str(binary)], check=True)
            # Keep leak detection enabled; all fixture/editor/codec buffers are freed.
            result = subprocess.run([str(binary), temp], env={**os.environ, "ASAN_OPTIONS": "detect_leaks=1"}, capture_output=True, text=True)
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
            print(result.stdout, end="")


if __name__ == "__main__":
    unittest.main()
