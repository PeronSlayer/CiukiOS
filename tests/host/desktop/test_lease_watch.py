"""fx-q3cpu2: the desktop's watches under an exclusive full-screen lease (lease_watch_test.c)."""
import os
from pathlib import Path
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[3]


class LeaseWatchTests(unittest.TestCase):
    def test_lease_wakes(self):
        parent = ROOT / "build/host"
        parent.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix="lease-watch-", dir=parent) as temp:
            binary = Path(temp) / "lease_watch_test"
            subprocess.run(["clang", "-std=c17", "-O1", "-g", "-Wall", "-Wextra", "-Werror",
                            "-fsanitize=address,undefined", "-fno-sanitize-recover=undefined",
                            "-I", str(ROOT / "apps/desktop"), str(ROOT / "tests/host/desktop/lease_watch_test.c"),
                            "-o", str(binary)], check=True)
            result = subprocess.run([str(binary)], text=True, capture_output=True, timeout=120,
                                    env={**os.environ, "ASAN_OPTIONS": "detect_leaks=1"})
            print(result.stdout, end="")
            self.assertEqual(result.returncode, 0, result.stdout[-4000:] + result.stderr[-4000:])
            self.assertIn("PASS fx-q3cpu2 lease watch", result.stdout)

    def test_desktop_loop_applies_the_policy(self):
        # The loop's poll set: the mixer watch and the shortcut-folder watches are
        # asked through lease_watch.h, with the lease condition every other lease
        # gate of the loop uses; the media watch is not gated.
        text = (ROOT / "apps/desktop/desktop.c").read_text()
        self.assertIn('#include "lease_watch.h"', text)
        self.assertEqual(text.count("const int lease_quiet=!gate && d->v3_lease_state==1 && !d->v3_lease_composed;"), 1)
        self.assertEqual(text.count("int watch=gate || !desk_lease_watch_polled(lease_quiet,DESK_WATCH_MIXER) ? -1 : mixer_watch_fd(d);"), 1)
        self.assertEqual(text.count("unsigned links_n=gate || !desk_lease_watch_polled(lease_quiet,DESK_WATCH_LINKS) ? 0 :"), 1)
        self.assertEqual(text.count("watch=gate ? -1 : media_watch_fd(d);"), 1)
        self.assertEqual(text.count("mixer_watch_fd(d)"), 1)
        self.assertEqual(text.count("links_watch_poll_set(d,"), 1)


if __name__ == "__main__":
    unittest.main()
