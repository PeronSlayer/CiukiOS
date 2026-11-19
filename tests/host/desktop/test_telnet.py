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
SOURCES = ["tests/host/desktop/telnet_test.c", "apps/serial/telnet_model.c", "apps/serial/telnet_view.c", "apps/serial/screen.c",
           # fx-gap61 (NW-10): the fixed-pitch face of Preferences > Fonts..., rendered by the real FreeType port.
           "apps/serial/telnet_font.c", "apps/libdeskui/text_ttf.c", "sdk/libfont/font.c"]
_ft_spec = importlib.util.spec_from_file_location("telnet_ft", ROOT / "sdk/freetype/build.py")
FT = importlib.util.module_from_spec(_ft_spec); _ft_spec.loader.exec_module(FT)
RENDERS = {
    "telnet-idle.xrgb": "708019b4316611a35160e642adb8e608f1dec2bb6e7548306a402db0c0a34c10",
    "telnet-connect.xrgb": "91feb998543c710b263456650a4b4e501a355d2ef09f82d9145380f030f14579",
    "telnet-connected.xrgb": "fb666689c0d0a4586180806fe0dace7c12153171866649b1f41b64aae7fd024f",
    "telnet-preferences.xrgb": "801707b4c194ea42a752c9840f5d2a75ea67e3936c07b997dad820ab961487c5",
    "telnet-selection.xrgb": "3e0f3e0d537e7ad8219f656715f625e4ddcd1733a40698ffeac1d86cd31f3cb6",
    "telnet-fonts.xrgb": "f02d46682bd61287309b53189fcf3e443627fd4cf641cb1fea4bdc36d2831cab",
    "telnet-font-applied.xrgb": "8bc70185c8209f0a205c367932ef347245c67ecbf9d504686ee35a8bd729ee1b",
}


class TelnetTests(unittest.TestCase):
    def test_telnet(self):
        parent = ROOT / "build/host"; parent.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix="telnet-", dir=parent) as temp:
            folder = Path(temp); binary = folder / "telnet"
            icons = GAMES.load("telnet_icon_assets", ROOT / "tests/host/desktop/icon_assets.py")
            subprocess.run(["nice", "-n", "19", *GAMES.FLAGS, "-fno-sanitize-recover=all", "-pthread", "-include", str(ROOT / "tests/host/desktop/replay_base.h"), "-idirafter", str(ROOT / "sdk/sysroot-overlay/include"), *icons.defines(), *GAMES.INCLUDES, *FT.includes(),
                            *(str(ROOT / s) for s in [*SOURCES, *GAMES.TOOLKIT]), str(FT.host()), "-lm", "-o", str(binary)], check=True)
            scratch = folder / "scratch"; scratch.mkdir(); renders = folder / "renders"; renders.mkdir()
            env = dict(os.environ, TMPDIR=temp, ASAN_OPTIONS="detect_leaks=1", HOME=str(folder), LC_ALL="C")
            result = subprocess.run(["nice", "-n", "19", str(binary), str(scratch), str(renders), str(ROOT / "assets/fonts/liberation")], env=env, capture_output=True, text=True, timeout=300)
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
            self.assertIn("PASS telnet model", result.stdout); self.assertIn("PASS telnet fonts", result.stdout); self.assertIn("PASS telnet window", result.stdout)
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
