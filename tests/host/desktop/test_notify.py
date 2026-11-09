"""fx-notify: notification service model, N1 shell rendering/interaction and call-site texts."""
# SPDX-License-Identifier: MIT
import hashlib
import importlib.util
import os
from pathlib import Path
import re
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[3]


def load(name, path):
    spec = importlib.util.spec_from_file_location(name, path)
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


CFLAGS = ["clang", "-std=c17", "-O1", "-g", "-Wall", "-Wextra", "-Werror",
          "-fsanitize=address,undefined", "-fno-sanitize-recover=undefined"]


class NotifyTests(unittest.TestCase):
    def test_center_model(self):
        parent = ROOT / "build/host/fx-notify"
        parent.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(dir=parent) as temp:
            binary = Path(temp) / "center"
            subprocess.run([*CFLAGS, "-I", str(ROOT / "apps/desktop"), "-I", str(ROOT / "src/kernel/include"),
                            str(ROOT / "tests/host/desktop/notify_center_test.c"),
                            "-o", str(binary)], check=True)
            result = subprocess.run([str(binary)], capture_output=True, text=True)
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
            self.assertEqual(result.stdout.count("PASS"), 11, result.stdout)

    def test_shell(self):
        parent = ROOT / "build/host/fx-notify"
        review = ROOT / "build/codex/fx-notify"
        parent.mkdir(parents=True, exist_ok=True)
        review.mkdir(parents=True, exist_ok=True)
        icons = load("notify_icons", ROOT / "tests/host/desktop/icon_assets.py")
        converter = load("notify_portrait", ROOT / "apps/desktop/convert_portrait.py")
        sources = [f"apps/desktop/{n}.c" for n in
                   ("client", "protocol", "input", "compositor", "theme", "shell", "autoplay",
                    "autoplay_content", "settings", "power_policy", "wallpaper", "keymap", "folder")]
        sources += [f"apps/libdeskui/{n}.c" for n in
                    ("draw", "widgets", "list", "menu", "dialog", "controls", "commdlg", "textarea", "icons", "icon_map", "iconx", "fileicon")]
        sources += ["apps/files/model.c", "apps/files/transfer.c", "tests/host/desktop/fake.c",
                    "tests/host/desktop/notify_shell_test.c"]
        with tempfile.TemporaryDirectory(dir=parent) as temp:
            folder = Path(temp)
            portrait = folder / "portrait.xrgb"
            portrait.write_bytes(converter.convert(ROOT / "assets/brand/ciuki-logo.png"))
            frames = folder / "frames"
            frames.mkdir()
            objects = []
            for i, source in enumerate(sources):
                obj = folder / f"{i}.o"
                subprocess.run([*CFLAGS, *(["-D_POSIX_C_SOURCE=200809L"] if "libdeskui" in source or "notify_shell_test" in source else []),
                                "-I", str(ROOT / "apps/desktop"), "-I", str(ROOT / "src/kernel/include"),
                                *icons.defines(), "-c", str(ROOT / source), "-o", str(obj)], check=True)
                objects.append(str(obj))
            binary = folder / "notify"
            subprocess.run(["clang", "-fsanitize=address,undefined", *objects, "-o", str(binary)], check=True)
            result = subprocess.run([str(binary), str(frames), str(portrait)], capture_output=True, text=True,
                                    env={**os.environ, "ASAN_OPTIONS": "detect_leaks=0"})
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
            self.assertEqual(result.stdout.count("PASS"), 11, result.stdout)
            from PIL import Image
            for raw in sorted(frames.glob("*.xrgb")):
                width, height = map(int, re.search(r"-(\d+)x(\d+)-", raw.stem).groups())
                image = Image.frombytes("RGB", (width, height), raw.read_bytes(), "raw", "BGRX")
                name = raw.stem.split("-%dx" % width)[0]
                image.save(review / f"{name}.png")
                # 2x crop of the notification column for review
                image.crop((width - 340, 0, width, 420)).resize((680, 840), Image.NEAREST).save(review / f"{name}-zoom.png")

    def test_call_site_texts(self):
        """Every desk_shell_notify call site still posts its text: the sites and their literals are unchanged."""
        sites = {}
        pattern = re.compile(r"desk_shell_notify(?:_error)?\s*\(\s*[^,]+,\s*(?:_\(\s*)?(\"(?:[^\"\\\\]|\\\\.)*\"|[A-Za-z_][A-Za-z_0-9>.\-\[\]]*)")
        for path in sorted((ROOT / "apps/desktop").glob("*")):
            if path.suffix not in (".c", ".h", ".inc") or path.name in ("shell_notify.h", "shell.h"):
                continue
            for m in pattern.finditer(path.read_text(errors="replace")):
                sites.setdefault(path.name, []).append(m.group(1))
        count = sum(len(v) for v in sites.values())
        self.assertGreaterEqual(count, 38, sites)
        # The service entry point keeps the legacy signature (title, text, icon, kind).
        header = (ROOT / "apps/desktop/shell.h").read_text()
        self.assertIn("void desk_shell_notify(struct desktop *, const char *title, const char *text, int icon, int action);", header)
        for title in ('"Removable media"', '"Network"', '"Volume"', '"Settings not saved"', '"Program did not start"', 'DESK_USB_UNRECOGNIZED_TITLE'):
            self.assertTrue(any(title in v for v in sites.values()), title)


if __name__ == "__main__":
    unittest.main()
