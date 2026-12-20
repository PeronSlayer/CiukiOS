"""fx-deskopen: windows open, show and close in order (deskopen_test.c through the production
desktop and the fake display: every frame checked), and the area self-test evaluator's window
figures (tests/host/areatest/model_test.c). The T23 timing model of the held animations is
deskaccel_test.c (test_deskaccel.py). Host only, no QEMU. Run with nice -n 19.
SPDX-License-Identifier: MIT
"""
import os
from pathlib import Path
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[3]
DESKTOP = ["client", "protocol", "input", "compositor", "theme", "shell", "autoplay", "autoplay_content", "settings",
           "power_policy", "settings_io", "wallpaper", "keymap", "folder"]
DESKUI = ["draw", "widgets", "list", "menu", "dialog", "controls", "commdlg", "textarea", "icons", "icon_map", "iconx", "fileicon"]
FLAGS = ["clang", "-std=c17", "-D_POSIX_C_SOURCE=200809L", "-include", str(ROOT / "tests/host/desktop/replay_base.h"), "-O1", "-g",
         "-Wall", "-Wextra", "-Werror", "-fsanitize=address,undefined", "-fno-sanitize-recover=undefined",
         "-ffunction-sections", "-fdata-sections", "-Wl,--gc-sections",
         "-I", str(ROOT / "apps/desktop"), "-I", str(ROOT / "src/kernel/include")]


class DeskOpenTests(unittest.TestCase):
    def test_order(self):
        parent = ROOT / "build/host"
        parent.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix="deskopen-", dir=parent) as folder:
            binary = Path(folder) / "deskopen"
            sources = ([ROOT / "apps/desktop" / f"{n}.c" for n in DESKTOP] + [ROOT / "apps/files/model.c", ROOT / "apps/files/transfer.c"] +
                       [ROOT / "apps/libdeskui" / f"{n}.c" for n in DESKUI] +
                       [ROOT / "tests/host/desktop/fake.c", ROOT / "tests/host/desktop/deskopen_test.c"])
            env = dict(os.environ, TMPDIR=folder, ASAN_OPTIONS="detect_leaks=0")
            subprocess.run([*FLAGS, *map(str, sources), "-o", str(binary)], check=True, env=env)
            result = subprocess.run([str(binary)], capture_output=True, text=True, env=env, timeout=600)
            print(result.stdout, end="")
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr[-4000:])
            for marker in ("launched window", "launch zoom", "About", "placeholder", "drag across a closing window"):
                self.assertIn("PASS fx-deskopen " + marker, result.stdout)
            self.assertIn("PASS fx-animfluid reveal", result.stdout)
            self.assertIn("PASS fx-uiperf round 4 unpublished first paint:", result.stdout)
            # fx-animoff: window changes without animation, raises, drags and a
            # lost screen within the refresh budget; the stress has no stale pixel.
            for marker in ("1280x1024 open:", "1024x768 close:", "1280x1024 raise B over A (animations off)",
                           "1024x768 drag of the focused window", "1280x1024 screen lost at rest (display repaint, animations off)",
                           "stress seed 8 1280x1024 animations off",
                           # round 2: what a close or minimise uncovers (ship review findings 1-3)
                           "1280x1024 close over ten windows:", "1024x768 minimise over ten windows:",
                           "1024x768 close over two windows side by side:", "1280x1024 drag beside a minimise over ten small windows",
                           "1024x768 minimise over two windows side by side at 400 ns a pixel"):
                self.assertIn("PASS fx-animoff " + marker, result.stdout)
            # fx-ptdesk: one stalled frame of a lease-end repair no longer
            # throttles the rest of it (acc-indexed-ddraw-640 lost-2), and
            # each repair writes its record.
            self.assertEqual(result.stdout.count("PASS fx-ptdesk "), 12, result.stdout[-4000:])
            self.assertNotIn("FAIL fx-ptdesk ", result.stdout)
            self.assertIn("[desktop] repair done=1 ", result.stderr)
            # fx-restoreframe: a lease-end repair ends within its bound whatever
            # its cost samples (the paced shortcut scan beside the first repair of
            # acc-indexed-ddraw-640), the frame latency does not span the lease,
            # and the restore-frame record attributes the time after it. Review
            # r1: at real frame cadence, no frame over the budget on a slow machine
            # (400-800 ns a pixel) or beside a heavy competitor (13 repair cases).
            self.assertEqual(result.stdout.count("PASS fx-restoreframe "), 14, result.stdout[-4000:])
            self.assertNotIn("FAIL fx-restoreframe ", result.stdout)
            self.assertIn("[desktop] restore-frame done=1 ", result.stderr)

    def test_area_selftest_window_figures(self):
        parent = ROOT / "build/host"
        parent.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix="deskopen-at-", dir=parent) as folder:
            binary = Path(folder) / "model"
            subprocess.run(["clang", "-std=c17", "-D_POSIX_C_SOURCE=200809L", "-O1", "-g", "-Wall", "-Wextra", "-Werror",
                            "-fsanitize=address,undefined", "-I", str(ROOT / "apps/areatest"),
                            str(ROOT / "tests/host/areatest/model_test.c"), str(ROOT / "apps/areatest/model.c"), "-o", str(binary)], check=True)
            result = subprocess.run([str(binary)], capture_output=True, text=True)
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
            self.assertIn("PASS areatest model", result.stdout)


if __name__ == "__main__":
    unittest.main()
