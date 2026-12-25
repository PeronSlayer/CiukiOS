"""fx-duke3dperf round 3: desktop.cfg saved only when its text changes (settings_memo_test.c, production settings.c)."""
import os
from pathlib import Path
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[3]


class SettingsMemoTests(unittest.TestCase):
    def test_unchanged_layout_is_not_saved(self):
        parent = ROOT / "build/host"
        parent.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix="settings-memo-", dir=parent) as temp:
            binary = Path(temp) / "settings_memo_test"
            subprocess.run(["clang", "-std=c17", "-O1", "-g", "-Wall", "-Wextra", "-Werror", "-D_POSIX_C_SOURCE=200809L",
                            "-fsanitize=address,undefined", "-fno-sanitize-recover=undefined",
                            "-ffunction-sections", "-fdata-sections", "-Wl,--gc-sections",
                            "-include", str(ROOT / "tests/host/desktop/replay_base.h"),
                            "-I", str(ROOT / "apps/desktop"), "-I", str(ROOT / "src/kernel/include"),
                            str(ROOT / "tests/host/desktop/settings_memo_test.c"), str(ROOT / "apps/desktop/settings.c"),
                            str(ROOT / "apps/desktop/theme.c"), str(ROOT / "apps/libdeskui/draw.c"),
                            "-o", str(binary)], check=True)
            result = subprocess.run([str(binary)], text=True, capture_output=True, timeout=120,
                                    env={**os.environ, "ASAN_OPTIONS": "detect_leaks=1"})
            print(result.stdout, end="")
            self.assertEqual(result.returncode, 0, result.stdout[-4000:] + result.stderr[-4000:])
            self.assertIn("writes_after=0 skipped=6", result.stdout)
            self.assertIn("PASS fx-duke3dperf settings memo", result.stdout)


if __name__ == "__main__":
    unittest.main()
