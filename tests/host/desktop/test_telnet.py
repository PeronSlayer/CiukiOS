"""net7 (NW-10): Telnet session and window, ASan/UBSan with leak detection on.
CIUKI_FONT_REVIEW=<dir> keeps PNG review copies (frame_review.py)."""
# SPDX-License-Identifier: MIT
import hashlib
import importlib.util
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest

sys.dont_write_bytecode = True
ROOT = Path(__file__).resolve().parents[3]
_spec = importlib.util.spec_from_file_location("games_harness_telnet", ROOT / "tests/host/desktop/test_games.py")
GAMES = importlib.util.module_from_spec(_spec); _spec.loader.exec_module(GAMES)
SOURCES = ["tests/host/desktop/telnet_test.c", "apps/serial/telnet_model.c", "apps/serial/telnet_view.c", "apps/serial/screen.c"]
RENDERS = {
    "telnet-idle.xrgb": "708019b4316611a35160e642adb8e608f1dec2bb6e7548306a402db0c0a34c10",
    "telnet-connect.xrgb": "91feb998543c710b263456650a4b4e501a355d2ef09f82d9145380f030f14579",
    "telnet-connected.xrgb": "fb666689c0d0a4586180806fe0dace7c12153171866649b1f41b64aae7fd024f",
    "telnet-selection.xrgb": "4097f515cb0e07b260c2e5cca5485403e432db314b52cfd83d121cff9cd60dee",
    "telnet-preferences.xrgb": "85246546e5cce8359ed3a6689752f93d88cc7e4b48625d8883add5b83b352ade",
}


class TelnetTests(unittest.TestCase):
    def test_telnet(self):
        parent = ROOT / "build/host"; parent.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix="telnet-", dir=parent) as temp:
            folder = Path(temp); binary = folder / "telnet"
            icons = GAMES.load("telnet_icon_assets", ROOT / "tests/host/desktop/icon_assets.py")
            subprocess.run(["nice", "-n", "19", *GAMES.FLAGS, "-fno-sanitize-recover=all", "-pthread", "-include", str(ROOT / "tests/host/desktop/replay_base.h"), "-idirafter", str(ROOT / "sdk/sysroot-overlay/include"), *icons.defines(), *GAMES.INCLUDES,
                            *(str(ROOT / s) for s in [*SOURCES, *GAMES.TOOLKIT]), "-lm", "-o", str(binary)], check=True)
            scratch = folder / "scratch"; scratch.mkdir(); renders = folder / "renders"; renders.mkdir()
            env = dict(os.environ, TMPDIR=temp, ASAN_OPTIONS="detect_leaks=1", HOME=str(folder), LC_ALL="C")
            result = subprocess.run(["nice", "-n", "19", str(binary), str(scratch), str(renders)], env=env, capture_output=True, text=True, timeout=300)
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
            self.assertIn("PASS telnet model", result.stdout); self.assertIn("PASS telnet window", result.stdout)
            for p in sorted(renders.glob("*.xrgb")):
                width, height = map(int, p.with_suffix(".size").read_text().split())
                GAMES.capture(p.stem, p.read_bytes(), width, height)
                digest = hashlib.sha256(p.read_bytes()).hexdigest()
                self.assertIn(p.name, RENDERS)
                if RENDERS[p.name] != "PIN-FROM-FIRST-RUN":
                    self.assertEqual(digest, RENDERS[p.name], p.name)
                print(p.name, digest)
            self.assertEqual({p.name for p in renders.glob("*.xrgb")}, set(RENDERS))


if __name__ == "__main__":
    unittest.main()
