"""fx-tgtray3: real toolkit/desktop in separate processes, ASan/UBSan."""
# SPDX-License-Identifier: MIT
import os
from pathlib import Path
import subprocess
import tempfile
import unittest
from .test_owned_dialogs import DESKTOP, load

ROOT = Path(__file__).resolve().parents[3]
TOOLKIT = [f"apps/libdeskui/{n}.c" for n in (
    "draw", "widgets", "list", "menu", "dialog", "controls", "commdlg", "textarea",
    "icons", "icon_map", "iconx", "fileicon", "client", "clipboard", "clipfile", "clipstore")]


def build_popup(binary, extra_sources=(), extra_flags=()):
    icons = load("popup_icons", ROOT / "tests/host/desktop/icon_assets.py")
    sources = [*DESKTOP, *TOOLKIT, "tests/host/desktop/popup_process.c", *extra_sources]
    subprocess.run(["nice", "-n", "19", "clang", "-std=c17", "-O1", "-g", "-Wall", "-Wextra", "-Werror",
                    "-D_POSIX_C_SOURCE=200809L", "-fsanitize=address,undefined", "-fno-sanitize-recover=all",
                    "-ffunction-sections", "-fdata-sections", "-Wl,--gc-sections",
                    "-include", str(ROOT / "tests/host/desktop/replay_base.h"),
                    "-I", str(ROOT / "apps/desktop"), "-I", str(ROOT / "apps/libdeskui"),
                    "-I", str(ROOT / "tests/host/desktop"), "-I", str(ROOT / "src/kernel/include"),
                    "-idirafter", str(ROOT / "sdk/sysroot-overlay/include"), *icons.defines(),
                    *(str(ROOT / s) for s in sources), *extra_flags, "-pthread", "-lm", "-o", str(binary)], check=True)


class TrayPopupTests(unittest.TestCase):
    def test_separate_process_popup(self):
        parent = ROOT / "build/host"
        parent.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix="tray-popup-", dir=parent) as temp:
            binary = Path(temp) / "tray-popup"
            build_popup(binary, ["tests/host/desktop/tray_popup_test.c"], ["-Wl,--wrap=poll"])
            subprocess.run(["nice", "-n", "19", str(binary), temp], check=True,
                           env=dict(os.environ, ASAN_OPTIONS="detect_leaks=1"), timeout=90)


if __name__ == "__main__":
    unittest.main()
