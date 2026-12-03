"""fx-cardbus round 2: the PC Card taskbar control (production shell + apps/desktop/pccard.c) and the
two-tab PC Card (PCMCIA) Properties (production Control Panel), on the call-107 fixture
(tests/host/desktop/pccard_fixture.h), English and Italian (compiled catalogs). No QEMU.

Frames are pinned in pccard-goldens.json; review PNGs go to build/host/fx-cardbus/.
CIUKI_RECORD_PCCARD_GOLDENS=1 re-records the pins of the test that runs. Run with nice -n 19."""
# SPDX-License-Identifier: MIT
import hashlib
import importlib.util
import json
import os
from pathlib import Path
import re
import runpy
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[3]
GOLDENS = ROOT / "tests/host/desktop/pccard-goldens.json"
REVIEW = ROOT / "build/host/fx-cardbus"
CONTROL_INCLUDES = runpy.run_path(str(ROOT / "tests/host/control_host.py"))["INCLUDES"]


def load(name, path):
    spec = importlib.util.spec_from_file_location(name, path)
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


def locale(temp, env):
    subprocess.run([sys.executable, str(ROOT / "scripts/l10n.py"), "compile", "--out", str(Path(temp) / "locale")],
                   check=True, env=env, capture_output=True)


class PcCardTests(unittest.TestCase):
    def pins(self, prefix, digests):
        """Compare (or record) the frames whose name starts with prefix; other pins are left alone."""
        pinned = json.loads(GOLDENS.read_text()) if GOLDENS.exists() else {}
        if os.environ.get("CIUKI_RECORD_PCCARD_GOLDENS") == "1":
            pinned = {k: v for k, v in pinned.items() if not k.startswith(prefix)}
            pinned.update(digests)
            GOLDENS.write_text(json.dumps(pinned, indent=2, sort_keys=True) + "\n")
            return
        self.assertEqual(digests, {k: v for k, v in pinned.items() if k.startswith(prefix)})

    def test_tray(self):
        parent = ROOT / "build/host"
        REVIEW.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix="pccard-tray-", dir=parent) as temp:
            env = {**os.environ, "TMPDIR": temp, "ASAN_OPTIONS": "detect_leaks=0", "CIUKI_LOCALE_DIR": str(Path(temp) / "locale")}
            locale(temp, env)
            sources = [ROOT / "apps/desktop" / n for n in
                       ("protocol.c", "client.c", "input.c", "compositor.c", "theme.c", "shell.c", "autoplay.c", "autoplay_content.c",
                        "settings.c", "power_policy.c", "wallpaper.c", "keymap.c", "folder.c", "pccard.c", "access.c",
                        "../files/model.c", "../files/transfer.c")]
            sources += [ROOT / "apps/libdeskui" / n for n in ("draw.c", "widgets.c", "list.c", "menu.c", "dialog.c", "controls.c", "commdlg.c",
                                                              "textarea.c", "icons.c", "icon_map.c", "iconx.c", "fileicon.c")]
            sources += [ROOT / "tests/host/desktop/fake.c", ROOT / "tests/host/desktop/pccard_tray_test.c"]
            assets = load("pccard_assets", ROOT / "tests/host/desktop/icon_assets.py")
            binary = Path(temp) / "pccard-tray"
            frames = Path(temp) / "frames"; frames.mkdir()
            subprocess.run(["clang", "-std=c17", "-D_POSIX_C_SOURCE=200809L", "-include", str(ROOT / "tests/host/desktop/replay_base.h"),
                            "-O1", "-g", "-Wall", "-Wextra", "-Werror", *assets.defines(), "-fsanitize=address,undefined",
                            "-fno-sanitize-recover=undefined", "-pthread",
                            "-I", str(ROOT / "src/kernel/include"), "-I", str(ROOT / "apps/desktop"),
                            *map(str, sources), "-o", str(binary)], check=True, env=env)
            r = subprocess.run([str(binary), str(frames), str(assets.portrait())], env=env, capture_output=True, text=True, timeout=600)
            self.assertEqual(r.returncode, 0, r.stdout[-3000:] + r.stderr[-6000:])
            self.assertIn("PASS pccard tray:", r.stdout)
            self.assertIn("PASS pccard tray italian", r.stdout)
            from PIL import Image
            digests = {}
            for raw in sorted(frames.glob("*.xrgb")):
                width, height = map(int, re.search(r"-(\d+)x(\d+)-", raw.stem).groups())
                data = raw.read_bytes()
                digests[raw.stem] = hashlib.sha256(data).hexdigest()
                Image.frombytes("RGB", (width, height), data, "raw", "BGRX").save(REVIEW / (raw.stem + ".png"))
            self.assertEqual(len(digests), 24)   # 8 events: Ciuki Blue and Platinum in English, Ciuki Blue in Italian
            self.pins("pccard-", digests)
            print(r.stdout.strip())

    def test_control(self):
        parent = ROOT / "build/host"
        REVIEW.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix="pccard-control-", dir=parent) as temp:
            folder = Path(temp)
            env = dict(os.environ, TMPDIR=temp, ASAN_OPTIONS="detect_leaks=0", CIUKI_LOCALE_DIR=str(folder / "locale"))
            locale(temp, env)
            icons = load("pccard_icons", ROOT / "tests/host/desktop/icon_assets.py")
            sources = ["tests/host/desktop/pccard_control_test.c", "apps/control/app.c", "apps/libprint/netware_config.c", "apps/libprint/pointprint_nds_name.c", "src/kernel/lib/sha256.c", "apps/desktop/power_policy.c",
                       "apps/systools/devctl.c", "apps/systools/profiles.c", "apps/control/driver_pack_ui.c", "apps/control/display.c",
                       "apps/control/fonts.c", "sdk/libfont/font.c", "apps/libdeskui/text_ttf.c", "apps/desktop/protocol.c",
                       *(f"apps/desktop/{n}.c" for n in ("settings", "sounds", "wallpaper", "image", "compositor", "theme")),
                       *(f"apps/libdeskui/{n}.c" for n in ("draw", "widgets", "list", "menu", "dialog", "controls", "commdlg", "textarea",
                                                           "icons", "icon_map", "iconx", "fileicon"))]
            ft = load("pccard_freetype", ROOT / "sdk/freetype/build.py"); library = ft.host()
            binary = folder / "control"
            subprocess.run(["clang", "-std=c17", "-O1", "-g", "-Wall", "-Wextra", "-Werror", "-D_POSIX_C_SOURCE=200809L",
                            "-fsanitize=address,undefined", "-fno-sanitize-recover=undefined", *icons.defines(),
                            "-I", str(ROOT / "src/kernel/include"), "-I", str(ROOT / "apps/control"),
                            "-idirafter", str(ROOT / "sdk/sysroot-overlay/include"), *CONTROL_INCLUDES, *ft.includes(), "-pthread",
                            *(str(ROOT / s) for s in sources), str(library), "-lm", "-o", str(binary)], check=True, env=env)
            frames = folder / "frames"; frames.mkdir()
            r = subprocess.run([binary, icons.portrait(), frames, ROOT / "assets/fonts/liberation"], env=env, capture_output=True, text=True, timeout=600)
            self.assertEqual(r.returncode, 0, r.stdout[-3000:] + r.stderr[-6000:])
            self.assertIn("PASS pccard control:", r.stdout)
            self.assertIn("PASS pccard control italian", r.stdout)
            from PIL import Image
            digests = {}
            for raw in sorted(frames.glob("*.xrgb")):
                width, height = map(int, raw.with_suffix(".size").read_text().split())
                data = raw.read_bytes()
                digests[raw.stem] = hashlib.sha256(data).hexdigest()
                Image.frombytes("RGB", (width, height), data, "raw", "BGRX").save(REVIEW / (raw.stem + ".png"))
            self.assertEqual(len(digests), 8)   # Socket Status, Global Settings (automatic, manual, Standard user), English and Italian
            self.pins("control-pccard-", digests)
            print(r.stdout.strip())


if __name__ == "__main__":
    unittest.main()
