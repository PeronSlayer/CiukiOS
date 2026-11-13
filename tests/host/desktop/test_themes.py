"""fx-themes: theme round trip and the review frames of every supplied scheme and theme.

The round trip applies each scheme (Appearance page) and each supplied desktop theme (Themes page), returns to
Ciuki Blue and requires the saved settings text and three production frames (windows, menus and dialogs, desktop
icons over the wallpaper) to equal a fresh Ciuki Blue, with a moved desktop icon and taskbar customisations kept.
The frames of every scheme are pinned by digest after visual review (docs/validation/fx-themes.md).

CIUKI_RECORD_THEME_GOLDENS=1 records the digests; CIUKI_THEME_FRAMES=<dir> keeps the frames as PNG files."""
# SPDX-License-Identifier: MIT
import hashlib
import importlib.util
import json
import os
from pathlib import Path
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[3]
GOLDENS = ROOT / "tests/host/desktop/themes-goldens.json"


def load(name, path):
    spec = importlib.util.spec_from_file_location(name, path)
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


class ThemeTests(unittest.TestCase):
    def test_round_trip_and_frames(self):
        parent = ROOT / "build/host"
        parent.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix="themes-", dir=parent) as temp:
            folder = Path(temp)
            env = dict(os.environ, TMPDIR=temp, ASAN_OPTIONS="detect_leaks=0")
            flags = ["clang", "-std=c17", "-O1", "-g", "-Wall", "-Wextra", "-Werror", "-fsanitize=address,undefined",
                     "-I", str(ROOT / "apps/desktop"), "-I", str(ROOT / "apps/libdeskui"), "-I", str(ROOT / "src/kernel/include")]
            plain = [ROOT / "tests/host/desktop/fake.c", *(ROOT / "apps/desktop" / f"{n}.c" for n in
                     ("client", "protocol", "input", "compositor", "theme", "shell", "autoplay", "autoplay_content",
                      "settings", "power_policy", "wallpaper", "keymap", "image", "folder"))]
            plain += [ROOT / "apps/files" / n for n in ("model.c", "transfer.c")]
            posix = [ROOT / "tests/host/desktop/theme_frames.c", *(ROOT / "apps/libdeskui" / f"{n}.c" for n in
                     ("draw", "widgets", "list", "menu", "dialog", "controls", "commdlg", "textarea",
                      "icons", "icon_map", "iconx", "fileicon"))]
            icons = load("theme_icon_assets", ROOT / "tests/host/desktop/icon_assets.py").defines()
            jobs = []
            for k, source in enumerate([*plain, *posix]):
                target = folder / f"{k}-{source.stem}.o"
                jobs.append((target, subprocess.Popen(
                    [*flags, *(["-D_POSIX_C_SOURCE=200809L", *icons] if source in posix else []), "-c", str(source),
                     "-o", str(target)], env=env)))
            for target, job in jobs:
                self.assertEqual(job.wait(), 0, target.name)
            binary = folder / "theme_frames"
            subprocess.run(["clang", "-fsanitize=address,undefined", *(str(t) for t, _ in jobs), "-o", str(binary)],
                           check=True, env=env)
            portrait = folder / "portrait.xrgb"
            portrait.write_bytes(load("theme_portrait", ROOT / "apps/desktop/convert_portrait.py").convert(
                ROOT / "assets/brand/ciuki-logo.png"))
            wallpaper = ROOT / "assets/wallpapers/ciuki/Ciuk2.png"
            frames = folder / "frames"
            frames.mkdir()

            result = subprocess.run([str(binary), str(portrait), str(wallpaper), str(frames), "roundtrip"],
                                    env=env, capture_output=True, text=True)
            failed = [line for line in result.stdout.splitlines() if line.startswith("FAIL")]
            self.assertEqual(result.returncode, 0, "\n".join(failed[:20]) + result.stderr[-2000:])
            passed = [line for line in result.stdout.splitlines() if line.startswith("PASS ")]
            # 33 schemes and 33 supplied themes back to Ciuki Blue, 8 further cases and the summary line.
            self.assertEqual(len(passed), 33 + 33 + 8 + 1, result.stdout[-2000:])
            self.assertIn("PASS theme round trip: 0 failure(s)", result.stdout)

            result = subprocess.run([str(binary), str(portrait), str(wallpaper), str(frames), "frames"],
                                    env=env, capture_output=True, text=True)
            self.assertEqual(result.returncode, 0, result.stdout[-1000:] + result.stderr[-2000:])
            names = sorted(p.name for p in frames.glob("*.ppm"))
            self.assertEqual(len(names), 38 * 3)
            digests = {n: hashlib.sha256((frames / n).read_bytes()).hexdigest() for n in names}
            # The owner's defect: Ciuki Blue chosen again after another scheme is the fresh Ciuki Blue, pixel for pixel.
            for what in ("desktop", "dialogs", "icons"):
                self.assertEqual(digests[f"ciuki-blue-after-windows-standard-{what}.ppm"],
                                 digests[f"skin-ciuki-blue-{what}.ppm"], what)
            target = os.environ.get("CIUKI_THEME_FRAMES")
            if target:
                from PIL import Image
                Path(target).mkdir(parents=True, exist_ok=True)
                for n in names:
                    Image.open(frames / n).save(Path(target) / (Path(n).stem + ".png"))
            if os.environ.get("CIUKI_RECORD_THEME_GOLDENS") == "1":
                GOLDENS.write_text(json.dumps(digests, indent=2, sort_keys=True) + "\n")
            self.assertEqual(digests, json.loads(GOLDENS.read_text()))
            print("PASS fx-themes round trip (74 cases) and", len(names), "frames")


if __name__ == "__main__":
    unittest.main()
