"""Transient UI production paints, interaction checks and pinned review PNGs."""
# SPDX-License-Identifier: MIT
import hashlib
import importlib.util
import os
from pathlib import Path
import subprocess
import tempfile
import unittest

# F2-81: intentional two-bar shell/theme changes; docs/design/desktop-shell.md.

ROOT = Path(__file__).resolve().parents[3]
# 2026-10-15 (main after f2-63 + f2-64): re-recorded on the combined tree (FreeType text), reviewed against the 9a05ab9f renders.
# F2-67: fixed-size captions omit the maximize button; paired task-tip PNGs await lead review.
# F2-72: only balloon, notification and tooltip include the changed DMZ-White overlay.
# F2-74: balloon/notification include the explicit close affordance; media replay is pinned separately.
# F2-82: orb changes in frames containing desktop chrome; dialogs stay pinned.
# F2-83: shaded bars and notification surfaces; dialog-only hashes stay pinned.
# F2-99: balloon, notification and tooltip contain the new arrow/shadow; other pins unchanged.
# fx-semver: tooltip-task includes About's human version and build metadata.
# fx-notify: balloon and notification show the N1 panels (stacked, sliding from the right).
# fx-suitereds (2026-11-22): loading re-pinned for fx-iconaudit (bddcc5085, first changing commit by bisection):
# the box's DOS program icon is tango-dos-prompt (docs/validation/fx-iconaudit.md row 105), a 16x16 box only.
# tooltip-task re-pinned: the tooltip and taskbar button are unchanged; the About window behind them is the
# fx-aboutui/fx-area-shell window already reviewed and pinned in test_about.py (several commits change it).
GOLDENS = {
    "balloon": "ecb212844a512c7236e805f0a3a938f0664e23b36a00b56a21c0d8a619e10b29",
    "error": "0951a35861812db3c6f5b0c089d8e027c25eee76d58700fcf736559dff201a63",
    "info": "8b0df4d411815cb7d6977008217db13c8c0a8f5afb5ec4b9284ed6e085c6b275",
    "loading": "960a9c27ddd10b2e4916cb499dab5ceeb51615d8b642bfb73ec247b739bcf7f4",
    "notification": "b578f13a16817215068dea6fcc94500082dc452cc9bfeb38a808c08bb335eecb",
    "question": "e8bcfd648be551461d23f1ee6ef89cf14b918f34cfe3e483379ed043af54d591",
    "tooltip": "19725a92ce4c1f738aaa19131d20bc08165066179f3b4f29edf00d62badbdd8f",
    "tooltip-media": "aa58199ceb5b38389c5c84c61adfbbfd6ef9e1013ca51ea8c4b23389c1432aa8",
    "tooltip-network": "44ed6434951a28dc431f9c43abd329022180c0a4e05abc903caca2ceb81d053e",
    "tooltip-task": "6a74168f188bbaeb3406626a9a0cb6aee6ca42071d6e8cb0455f8bc60bae8da4",
    "tooltip-volume": "9af1361c70a469688e50f417c8aac10841bde24d47ee2bcbc355926df72929c6",
    "warning": "cf73f36b8ba2a8bce6eca147126ef9cc87e11a3bbc59341469c533ffba7f35af"
}


def load(name, path):
    spec = importlib.util.spec_from_file_location(name, path)
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module

class TransientTests(unittest.TestCase):
    def test_transients(self):
        parent = ROOT / "build/host/f2-74/transients"
        out = parent / "after"
        out.mkdir(parents=True, exist_ok=True)
        icons = load("transient_icons", ROOT / "tests/host/desktop/icon_assets.py")
        converter = load("transient_portrait", ROOT / "apps/desktop/convert_portrait.py")
        sources = [f"apps/desktop/{n}.c" for n in
                   ("client", "protocol", "input", "compositor", "theme", "shell", "autoplay",
                    "autoplay_content", "settings", "power_policy", "wallpaper", "keymap", "folder")]
        sources += [f"apps/libdeskui/{n}.c" for n in
                    ("draw", "widgets", "list", "menu", "dialog", "controls", "commdlg", "textarea", "icons", "icon_map", "iconx", "fileicon")]
        sources += ["apps/files/model.c", "apps/files/transfer.c", "tests/host/desktop/fake.c",
                    "tests/host/desktop/transient_test.c"]
        with tempfile.TemporaryDirectory(dir=parent) as temp:
            folder = Path(temp)
            portrait = folder / "portrait.xrgb"
            portrait.write_bytes(converter.convert(ROOT / "assets/brand/ciuki-logo.png"))
            binary = folder / "transients"
            objects = []
            for i, source in enumerate(sources):
                obj = folder / f"{i}.o"
                subprocess.run(["clang", "-std=c17", "-O1", "-g", "-Wall", "-Wextra", "-Werror",
                                *(["-D_POSIX_C_SOURCE=200809L"] if "libdeskui" in source or "transient_test" in source else []),
                                "-fsanitize=address,undefined", "-fno-sanitize-recover=undefined",
                                "-I", str(ROOT / "apps/desktop"), "-I", str(ROOT / "src/kernel/include"),
                                *icons.defines(), "-c", str(ROOT / source), "-o", str(obj)], check=True)
                objects.append(str(obj))
            subprocess.run(["clang", "-fsanitize=address,undefined", *objects, "-o", str(binary)], check=True)
            result = subprocess.run([str(binary), str(out), str(portrait)], capture_output=True, text=True,
                                    env={**os.environ, "ASAN_OPTIONS": "detect_leaks=0"})
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        from PIL import Image
        digests = {}
        for raw in sorted(out.glob("*.xrgb")):
            data = raw.read_bytes()
            digests[raw.stem] = hashlib.sha256(data).hexdigest()
            Image.frombytes("RGB", (640,480), data, "raw", "BGRX").save(raw.with_suffix(".png"))
            raw.unlink()
        print("TRANSIENT_GOLDENS", digests)
        self.assertEqual(digests, GOLDENS)

if __name__ == "__main__":
    unittest.main()
