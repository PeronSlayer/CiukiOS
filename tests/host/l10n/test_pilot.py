"""fx-l10n pilot: the production desktop draws its Start menu, Settings menu and
taskbar in Italian from the compiled catalog, and English stays pixel-identical
whether the catalogs are absent or the language is English.
CIUKI_L10N_SHOTS=<dir> keeps the PNG review copies (build/codex/fx-l10n/infra)."""
# SPDX-License-Identifier: MIT
import hashlib
import importlib.util
import os
from pathlib import Path
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[3]


def load(name, path):
    spec = importlib.util.spec_from_file_location(name, path)
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


SOURCES = [ROOT / "apps/desktop" / n for n in ("client.c", "protocol.c", "input.c", "compositor.c", "theme.c", "image.c",
                                               "shell.c", "autoplay.c", "autoplay_content.c", "settings.c", "power_policy.c",
                                               "settings_io.c", "wallpaper.c", "keymap.c", "folder.c", "../files/model.c",
                                               "../files/transfer.c")]
SOURCES += [ROOT / "apps/libdeskui" / n for n in ("draw.c", "widgets.c", "list.c", "menu.c", "dialog.c", "controls.c", "commdlg.c",
                                                  "textarea.c", "icons.c", "icon_map.c", "iconx.c", "fileicon.c")]
SOURCES += [ROOT / "tests/host/desktop" / n for n in ("fake.c", "compositor_capture.c")]


class PilotTests(unittest.TestCase):
    def test_start_menu_and_taskbar_in_italian(self):
        parent = ROOT / "build/host"
        parent.mkdir(parents=True, exist_ok=True)
        l10n = load("pilot_l10n", ROOT / "scripts/l10n.py")
        with tempfile.TemporaryDirectory(prefix="l10n-pilot-", dir=parent) as temp:
            folder = Path(temp)
            l10n.compile_all(ROOT, folder / "locale")
            base = {k: v for k, v in os.environ.items() if k not in ("LC_ALL", "LC_MESSAGES", "LANG", "CIUKI_SETTINGS",
                                                                     "CIUKI_PROFILE_SETTINGS", "CIUKI_LOCALE_DIR")}
            base.update(TMPDIR=temp, ASAN_OPTIONS="detect_leaks=0")
            icons = load("pilot_icons", ROOT / "tests/host/desktop/icon_assets.py")
            binary = folder / "capture"
            subprocess.run(["nice", "-n", "19", "clang", "-std=c17", "-D_POSIX_C_SOURCE=200809L", "-include",
                            str(ROOT / "tests/host/desktop/replay_base.h"), "-O1", "-Wall", "-Wextra", "-Werror",
                            "-DCAPTURE_ICONS", *icons.defines(), "-fsanitize=address,undefined",
                            "-I", str(ROOT / "apps/desktop"), "-I", str(ROOT / "src/kernel/include"),
                            *map(str, SOURCES), "-o", str(binary)], check=True, env=base)
            portrait = folder / "portrait.xrgb"
            portrait.write_bytes(load("pilot_portrait", ROOT / "apps/desktop/convert_portrait.py").convert(ROOT / "assets/brand/ciuki-logo.png"))
            shots = os.environ.get("CIUKI_L10N_SHOTS")
            languages = {
                "en": {"LC_ALL": "C"},
                "en-no-catalog": {"LC_MESSAGES": "it_IT", "CIUKI_LOCALE_DIR": str(folder / "missing")},
                "en-explicit": {"LC_MESSAGES": "en_US", "CIUKI_LOCALE_DIR": str(folder / "locale")},
                "it": {"LC_MESSAGES": "it_IT.UTF-8", "CIUKI_LOCALE_DIR": str(folder / "locale")},
                # A real session: the kernel's LC_ALL=C plus the profile's ui_language=it (owner trial
                # 2026-11-13: LC_ALL=C used to force English over the settings).
                "it-session": {"LC_ALL": "C", "CIUKI_PROFILE_SETTINGS": str(folder / "profile.cfg"),
                               "CIUKI_LOCALE_DIR": str(folder / "locale")},
            }
            (folder / "profile.cfg").write_text("ui_language=it\n")
            for mode in ("start", "settings"):
                frames = {}
                for language, extra in languages.items():
                    target = folder / f"{mode}-{language}.xrgb"
                    subprocess.run([str(binary), str(portrait), str(target), mode, "1024x768"], check=True,
                                   env={**base, **extra}, capture_output=True)
                    frames[language] = target.read_bytes()
                    self.assertEqual(len(frames[language]), 1024 * 768 * 4)
                    if shots and language in ("en", "it"):
                        from PIL import Image
                        Path(shots).mkdir(parents=True, exist_ok=True)
                        Image.frombytes("RGB", (1024, 768), frames[language], "raw", "BGRX").save(Path(shots) / f"{mode}-{language}.png")
                digest = {k: hashlib.sha256(v).hexdigest() for k, v in frames.items()}
                self.assertEqual(digest["en"], digest["en-no-catalog"], mode)
                self.assertEqual(digest["en"], digest["en-explicit"], mode)
                self.assertNotEqual(digest["en"], digest["it"], mode)
                self.assertEqual(digest["it"], digest["it-session"], mode)


if __name__ == "__main__":
    unittest.main()
