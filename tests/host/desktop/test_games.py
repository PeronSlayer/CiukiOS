"""Games accessories (G27): Minesweeper, Solitaire, FreeCell, Hearts engines and windows."""
# SPDX-License-Identifier: MIT
import hashlib
import importlib.util
import os
from pathlib import Path
import re
import subprocess
import sys
import tempfile
import unittest
import importlib.util as _review_util  # optional PNG review copies (frame_review.py, any import mode)
_review_spec = _review_util.spec_from_file_location("frame_review", __file__.rsplit("/", 1)[0] + "/frame_review.py")
_review = _review_util.module_from_spec(_review_spec); _review_spec.loader.exec_module(_review)
capture = _review.capture

sys.dont_write_bytecode = True
ROOT = Path(__file__).resolve().parents[3]
FLAGS = ["clang", "-std=c17", "-O1", "-g", "-Wall", "-Wextra", "-Werror", "-D_POSIX_C_SOURCE=200809L",
         "-fsanitize=address,undefined", "-fno-sanitize-recover=undefined",
         "-ffunction-sections", "-fdata-sections", "-Wl,--gc-sections"]
TOOLKIT = ["apps/libdeskui/draw.c", "apps/libdeskui/widgets.c", "apps/libdeskui/list.c", "apps/libdeskui/menu.c",
           "apps/libdeskui/dialog.c", "apps/libdeskui/controls.c", "apps/libdeskui/commdlg.c", "apps/libdeskui/textarea.c", "apps/libdeskui/recent.c", "apps/libdeskui/keymap.c",
           "apps/desktop/compositor.c", "apps/desktop/theme.c", "apps/libdeskui/icons.c", "apps/libdeskui/icon_map.c", "apps/libdeskui/iconx.c", "apps/libdeskui/fileicon.c"]
INCLUDES = ["-I", str(ROOT / "apps/accessories"), "-I", str(ROOT / "apps/libdeskui"), "-I", str(ROOT / "apps/desktop"),
            "-I", str(ROOT / "src/kernel/include")]
ACC = "apps/accessories/"
GAMES = "apps/games/"
TESTS = {
    "mines": [GAMES + "mines_model.c", GAMES + "mines_view.c", GAMES + "cards.c"],
    "freecell": [GAMES + "freecell_model.c", GAMES + "freecell_view.c", GAMES + "cards.c"],
    "serial": ["apps/serial/screen.c", "apps/serial/xmodem.c", "apps/serial/transfer.c", "apps/serial/serial_model.c", "apps/serial/serial_profile.c", "apps/serial/serial_view.c",
               # fx-bc-net7 (AX-8): TAPI line calls, the registry RPC adapter, the simulated modem and hives
               "apps/serial/serial_tapi.c", "apps/serial/serial_registry.c", "sdk/win32/tapi32/core_modem.c", "sdk/win32/tapi32/core_store.c",
               "sdk/win32/tapi32/core_text.c", "sdk/win32/tapi32/core_translate.c", "tests/host/win32/tapi/memreg.c", "tests/host/win32/tapi/modem_fixture.c",
               # fx-gap61 axr2 (AX-8): File > Print / Page Setup and Capture to Printer through the production spool; SHA-256 of received files
               "apps/libprint/print.c", "tests/host/desktop/print_spawn_stub.c", "apps/libprint/render.c", "apps/libprint/dialog.c", "src/kernel/lib/sha256.c"],
    "hearts": [GAMES + "hearts_model.c", GAMES + "hearts_view.c", GAMES + "cards.c"],
    "solitaire": [GAMES + "solitaire_model.c", GAMES + "solitaire_view.c", GAMES + "cards.c"],
}
INCLUDES += ["-I", str(ROOT / "apps/games"), "-I", str(ROOT / "apps/serial")]
RENDERS = {
    "mines-initial.xrgb": "PIN-FROM-FIRST-RUN",
    "mines-playing.xrgb": "PIN-FROM-FIRST-RUN",
    "mines-expert.xrgb": "PIN-FROM-FIRST-RUN",
    "mines-lost.xrgb": "PIN-FROM-FIRST-RUN",
    "freecell-game1.xrgb": "PIN-FROM-FIRST-RUN",
    "freecell-selected.xrgb": "PIN-FROM-FIRST-RUN",
    "freecell-drag.xrgb": "PIN-FROM-FIRST-RUN",
    "freecell-long.xrgb": "PIN-FROM-FIRST-RUN",
    "serial-disconnected.xrgb": "PIN-FROM-FIRST-RUN",
    "serial-connected.xrgb": "PIN-FROM-FIRST-RUN",
    "serial-scrollback.xrgb": "PIN-FROM-FIRST-RUN",
    "serial-selection.xrgb": "beb07f2743677087040e3a9b4bc12b34d383215b69b2f05b6d2c943723cab6ee",
    "serial-properties.xrgb": "PIN-FROM-FIRST-RUN",
    "serial-transfer.xrgb": "PIN-FROM-FIRST-RUN",
    "serial-modem-dialling.xrgb": "7f23122d08156fb18e54e75106dd69a19e9c68b354ecf74cd38d61d33a9807e2",  # fx-bc-net7: TAPI Initializing, reviewed; fx-area-accessories: the Edit menu joined the bar, re-reviewed
    "serial-modem-phone.xrgb": "99e6e7006a2254145a18e000c23c7adc5ac977a22116f4dac2a3247fb6136eb0",  # fx-bc-net7: canonical numbers, reviewed; fx-area-accessories: the Edit menu joined the bar, re-reviewed
    # fx-gap61 axr2 (AX-8), reviewed: the menus and the capture frames are pinned. The libprint dialog frames (page-setup, print,
    # print-selection, print-queued) belong to libprint's own design and the folder dialog shows a temporary path: not pinned.
    "serial-file-menu.xrgb": "311cc6f25a07c7a1de9898836a608c5a7376ce72f25927aed0d9767d7c83ce5b",
    "serial-transfer-menu.xrgb": "356beb137cd2b1a86ab6752c5e7467ad8554cd16ee1075c285631c436f2206f6",
    "serial-help-menu.xrgb": "ca94ddf57ae28d3e5a4e9249115a6a4a04465ceef97e5ca8819c435fed28bf41",
    "serial-capture-printer.xrgb": "f459bac9f1a53d137261fa525a7f576dacac17cd79a4424ca36f1ebfb30f39ce",
    "serial-capture-no-printer.xrgb": "4b76a57e85fbb50f6f7c75919ead95cb3d715c326f76d50fca5d3c0f6aca5de3",
    "serial-page-setup.xrgb": "PIN-FROM-FIRST-RUN", "serial-print.xrgb": "PIN-FROM-FIRST-RUN", "serial-print-selection.xrgb": "PIN-FROM-FIRST-RUN",
    "serial-print-queued.xrgb": "PIN-FROM-FIRST-RUN", "serial-zc-receive.xrgb": "PIN-FROM-FIRST-RUN",
    "hearts-pass.xrgb": "PIN-FROM-FIRST-RUN",
    "hearts-marked.xrgb": "PIN-FROM-FIRST-RUN",
    "hearts-playing.xrgb": "PIN-FROM-FIRST-RUN",
    "hearts-round-end.xrgb": "PIN-FROM-FIRST-RUN",
    "solitaire-deal.xrgb": "PIN-FROM-FIRST-RUN",
    "solitaire-draw3.xrgb": "PIN-FROM-FIRST-RUN",
    "solitaire-long.xrgb": "PIN-FROM-FIRST-RUN",
}


def load(name, path):
    spec = importlib.util.spec_from_file_location(name, path)
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


class GamesTests(unittest.TestCase):
    def run_native(self, name):
        parent = ROOT / "build/host"
        parent.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix=f"games-{name}-", dir=parent) as temp:
            folder = Path(temp)
            renders = folder / "renders"; renders.mkdir()
            env = dict(os.environ, TMPDIR=temp, ASAN_OPTIONS="detect_leaks=1", HOME=str(folder))
            binary = folder / name
            sources = [*TESTS[name], *TOOLKIT, f"tests/host/desktop/{name}_test.c", "apps/accessories/acc.c"]
            icons = load("games_icon_assets", ROOT / "tests/host/desktop/icon_assets.py")
            build = subprocess.run([*FLAGS, *icons.defines(), *INCLUDES, *(str(ROOT / s) for s in sources), "-lm", "-pthread", "-o", str(binary)],
                                   env=env, capture_output=True, text=True)
            self.assertEqual(build.returncode, 0, build.stderr)
            scratch = folder / "scratch"; scratch.mkdir()
            args = [str(scratch), str(renders)] if name == "serial" else [str(renders)]   # serial writes capture and transfer files too
            result = subprocess.run([str(binary), *args], env=env, capture_output=True, text=True)
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
            self.assertIn("PASS", result.stdout)
            for p in renders.glob("*.xrgb"):
                width, height = map(int, p.with_suffix(".size").read_text().split())
                capture(p.stem, p.read_bytes(), width, height)
            return {p.name: hashlib.sha256(p.read_bytes()).hexdigest() for p in sorted(renders.glob("*.xrgb"))}

    def check_renders(self, actual):
        if os.environ.get("CIUKI_RECORD_GAME_GOLDENS") == "1":
            path = Path(__file__)
            text = path.read_text()
            for name, digest in actual.items():
                if name in RENDERS and RENDERS[name] != "PIN-FROM-FIRST-RUN":
                    text = re.sub(r'("' + re.escape(name) + r'": ")[a-f0-9]{64}(?=")',
                                  lambda m: m[1] + digest, text)
                    RENDERS[name] = digest
            path.write_text(text)
        for name, digest in actual.items():
            self.assertIn(name, RENDERS)
            if RENDERS[name] != "PIN-FROM-FIRST-RUN":
                self.assertEqual(digest, RENDERS[name], name)

    def test_mines(self): self.check_renders(self.run_native("mines"))
    def test_freecell(self): self.check_renders(self.run_native("freecell"))
    def test_serial(self): self.check_renders(self.run_native("serial"))
    def test_hearts(self): self.check_renders(self.run_native("hearts"))
    def test_solitaire(self): self.check_renders(self.run_native("solitaire"))


if __name__ == "__main__":
    unittest.main()
