"""fx-startbar production Start tab (was the f2-82 orb): incremental parity, layout check, pixel goldens and
review PNGs in English and Italian. CIUKI_RECORD_ORB_GOLDENS=1 records the digests after review."""
# SPDX-License-Identifier: MIT
import hashlib
import importlib.util
import json
import os
from pathlib import Path
import re
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[3]
GOLDENS = ROOT / "tests/host/desktop/start-orb-goldens.json"
# fx-resize (2026-12-09): 24 frames re-recorded (CIUKI_RECORD_ORB_GOLDENS=1) for the sizing border without a grip.
# Old/new region review over the 564 frames: every difference is an 11x11 box at a window's bottom right frame corner.


def load(name, path):
    spec = importlib.util.spec_from_file_location(name, path)
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


class StartOrbTests(unittest.TestCase):
    def test_generated_shared_geometry(self):
        converter = load("orb_geometry", ROOT / "apps/desktop/convert_portrait.py")
        converter.check_geometry()
        geometry = json.loads(converter.geometry_files()["start-orb.json"])
        self.assertEqual(geometry["button_box"], [0, 0, 84, 24])   # fx-startbar: the tab at the corner
        self.assertEqual(geometry["bar_height"], 24)
        self.assertEqual(geometry["taskbar_height"], 32)
        self.assertEqual(geometry["radius"], 12)
        self.assertEqual(geometry["shadow"], 3)
        self.assertEqual(geometry["medallion"], {"centre": [14, 12], "radius": 10})
        self.assertEqual(geometry["portrait"], {"size": 18, "offset": [5, 3], "pressed_shift": 0})
        self.assertEqual(geometry["text_x"], 30)

    def test_no_shared_bar_height(self):
        """fx-startbar: every placement names the bar it keeps clear of (DESK_TOPBAR, DESK_TASKBAR_H)."""
        import re as regex
        for folder in ("apps/desktop", "tests/host/desktop"):
            for path in sorted((ROOT / folder).glob("*")):
                if path.suffix in (".c", ".h", ".inc"):
                    self.assertIsNone(regex.search(r"\bDESK_BAR\b(?!S)", path.read_text(errors="replace").replace(
                        "there is no shared DESK_BAR", "")), path)

    def test_render_hits_layering_damage_and_goldens(self):
        desktop = load("orb_desktop", ROOT / "tests/host/desktop/test_desktop.py")
        assets = load("orb_assets", ROOT / "tests/host/desktop/icon_assets.py")
        parent = ROOT / "build/host"
        parent.mkdir(parents=True, exist_ok=True)
        dest = ROOT / "build/codex/fx-startbar-frames"
        dest.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix="orb-", dir=parent) as temp:
            folder = Path(temp)
            binary = folder / "orb"
            sources = [ROOT / "apps/desktop" / f"{n}.c" for n in
                       ("client", "protocol", "input", "compositor", "theme", "image")]
            sources += desktop.SHELL_SOURCES
            sources += [ROOT / "apps/libdeskui" / n for n in ("icons.c", "icon_map.c", "iconx.c", "fileicon.c")]
            sources += [ROOT / "tests/host/desktop" / n for n in ("fake.c", "start_orb_test.c")]
            subprocess.run(["clang", "-std=c17", "-O1", "-g", "-Wall", "-Wextra", "-Werror",
                            "-fsanitize=address,undefined", "-fno-sanitize-recover=undefined",
                            "-ffunction-sections", "-fdata-sections", "-Wl,--gc-sections",
                            "-I", str(ROOT / "apps/desktop"), "-I", str(ROOT / "src/kernel/include"),
                            *map(str, sources), "-o", str(binary)], check=True)
            l10n = load("orb_l10n", ROOT / "scripts/l10n.py")
            l10n.compile_all(ROOT, folder / "locale")
            base = {k: v for k, v in os.environ.items() if k not in ("LC_ALL", "LC_MESSAGES", "LANG", "CIUKI_LOCALE_DIR")}
            languages = {"en": {"LC_ALL": "C"}, "it": {"LC_MESSAGES": "it_IT.UTF-8", "CIUKI_LOCALE_DIR": str(folder / "locale")}}
            for language, extra in languages.items():
                result = subprocess.run([str(binary), str(assets.portrait()), str(folder),
                                         str(ROOT / "assets/wallpapers/ciuki/Ciuk2.png"), language], capture_output=True, text=True,
                                        env={**base, **extra, "ASAN_OPTIONS": "detect_leaks=0"})
                self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
                print(result.stdout, end="")
            from PIL import Image
            digests = {}
            for raw in sorted(folder.glob("*.xrgb")):
                width, height = map(int, re.search(r"-(\d+)x(\d+)-", raw.stem).groups())
                pixels = raw.read_bytes()
                digests[raw.stem] = hashlib.sha256(pixels).hexdigest()
                image = Image.frombytes("RGB", (width, height), pixels, "raw", "BGRX")
                image.save(dest / (raw.stem + ".png"))
                image.crop((0, 0, 200, 48)).resize((800, 192), Image.Resampling.NEAREST).save(
                    dest / (raw.stem + "-tab-4x.png"))
                image.crop((width - 240, 0, width, 48)).resize((960, 192), Image.Resampling.NEAREST).save(
                    dest / (raw.stem + "-tray-4x.png"))
            self.assertEqual(len(digests), 2 * (4 * 19 + 3 * 6))   # round 2: clock and language hover
            if os.environ.get("CIUKI_RECORD_ORB_GOLDENS") == "1":
                GOLDENS.write_text(json.dumps(digests, indent=2, sort_keys=True)+"\n")
            self.assertEqual(digests, json.loads(GOLDENS.read_text()))


if __name__ == "__main__":
    unittest.main()
