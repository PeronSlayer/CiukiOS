"""fx-duke3dperf: the desktop's shortcut folder watches on the trial machine's boot 93 pattern (links_watch_test.c)."""
import os
from pathlib import Path
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[3]


class LinksWatchTests(unittest.TestCase):
    def test_ancestor_signal_probes(self):
        parent = ROOT / "build/host"
        parent.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix="links-watch-", dir=parent) as temp:
            binary = Path(temp) / "links_watch_test"
            subprocess.run(["clang", "-std=c17", "-D_POSIX_C_SOURCE=200809L", "-O1", "-g", "-Wall", "-Wextra", "-Werror",
                            "-fsanitize=address,undefined", "-fno-sanitize-recover=undefined",
                            "-I", str(ROOT / "apps/desktop"), str(ROOT / "tests/host/desktop/links_watch_test.c"),
                            "-o", str(binary)], check=True)
            result = subprocess.run([str(binary)], text=True, capture_output=True, timeout=120,
                                    env={**os.environ, "ASAN_OPTIONS": "detect_leaks=1"})
            print(result.stdout, end="")
            self.assertEqual(result.returncode, 0, result.stdout[-4000:] + result.stderr[-4000:])
            self.assertIn("PASS fx-duke3dperf links watch", result.stdout)


if __name__ == "__main__":
    unittest.main()
