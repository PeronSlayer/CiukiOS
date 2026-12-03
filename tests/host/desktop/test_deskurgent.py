"""fx-deskurgent: the volume notification icon (real Tango store frames) and the
desktop graphics audit (damage, copies, full repaints, partial frames) on the
production compositor at 1024x768. Pixel counts are deterministic: the audit
numbers are pinned in deskurgent-audit-goldens.json and the toast frames in
deskurgent-goldens.json. ASan/UBSan, no QEMU."""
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
CFLAGS = ["clang", "-std=c17", "-O1", "-g", "-Wall", "-Wextra", "-Werror",
          "-fsanitize=address,undefined", "-fno-sanitize-recover=undefined"]
SOURCES = ["apps/desktop/" + n + ".c" for n in
           ("client", "protocol", "input", "compositor", "theme", "shell", "autoplay", "autoplay_content", "settings",
            "power_policy", "settings_io", "wallpaper", "keymap", "folder")]
SOURCES += ["apps/libdeskui/" + n + ".c" for n in
            ("draw", "widgets", "list", "menu", "dialog", "controls", "commdlg", "textarea", "icons", "icon_map", "iconx", "fileicon")]
SOURCES += ["apps/files/model.c", "apps/files/transfer.c", "tests/host/desktop/fake.c"]


def assets():
    spec = importlib.util.spec_from_file_location("deskurgent_assets", ROOT / "tests/host/desktop/icon_assets.py")
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


def build(folder, test, root=ROOT):
    icons = assets()
    defines = icons.defines()
    objects = []
    for i, source in enumerate([*SOURCES, test]):
        obj = folder / f"{i}.o"
        extra = ["-D_POSIX_C_SOURCE=200809L"] if "libdeskui" in source or source == test else []
        subprocess.run([*CFLAGS, *extra, "-I", str(root / "apps/desktop"), "-I", str(root / "src/kernel/include"),
                        "-I", str(ROOT / "tests/host/desktop"), *defines,
                        "-c", str(source if Path(source).is_absolute() else root / source if "tests/" not in source else ROOT / source),
                        "-o", str(obj)], check=True)
        objects.append(str(obj))
    binary = folder / "run"
    subprocess.run(["clang", "-fsanitize=address,undefined", *objects, "-o", str(binary)], check=True)
    return binary, icons


def run(binary, icons, folder, env=None):
    result = subprocess.run([str(binary), str(icons.portrait()), str(icons.store()), str(folder)],
                            capture_output=True, text=True,
                            env={**os.environ, "ASAN_OPTIONS": "detect_leaks=0", **(env or {})})
    assert result.returncode == 0, result.stdout + result.stderr
    return result.stdout


def audit_table(output):
    rows = {}
    for line in output.splitlines():
        if line.startswith("AUDIT "):
            fields = dict(item.split("=") for item in line[6:].split())
            name = fields.pop("name")
            rows[name] = {k: int(v) for k, v in fields.items()}
    return rows


class DeskUrgentTests(unittest.TestCase):
    def test_volume_notification_icon(self):
        parent = ROOT / "build/host/fx-deskurgent"
        parent.mkdir(parents=True, exist_ok=True)
        review = ROOT / "build/codex/fx-deskurgent"
        review.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(dir=parent) as temp:
            folder = Path(temp)
            binary, icons = build(folder, "tests/host/desktop/deskurgent_test.c")
            frames = folder / "frames"
            frames.mkdir()
            output = run(binary, icons, frames)
            self.assertEqual(output.count("PASS"), 10, output)
            from PIL import Image
            digests = {}
            for raw in sorted(frames.glob("*.xrgb")):
                data = raw.read_bytes()
                digests[raw.stem] = hashlib.sha256(data).hexdigest()
                image = Image.frombytes("RGB", (1024, 768), data, "raw", "BGRX")
                name = raw.stem.split("-1024x")[0]
                image.save(review / f"{name}.png")
                image.crop((1024 - 340, 0, 1024, 140)).resize((680, 280), Image.NEAREST).save(review / f"{name}-zoom.png")
            golden = json.loads((ROOT / "tests/host/desktop/deskurgent-goldens.json").read_text())
            self.assertEqual(digests, golden)

    def test_graphics_audit(self):
        parent = ROOT / "build/host/fx-deskurgent"
        parent.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(dir=parent) as temp:
            folder = Path(temp)
            binary, icons = build(folder, "tests/host/desktop/deskperf_test.c")
            output = run(binary, icons, folder)
            self.assertIn("PASS deskperf", output)
            table = audit_table(output)
            (ROOT / "build/codex").mkdir(parents=True, exist_ok=True)
            (ROOT / "build/codex/fx-deskurgent-audit.json").write_text(json.dumps(table, indent=2, sort_keys=True) + "\n")
            # No interaction leaves a partial frame; full repaints only where the whole screen changes.
            for name, row in table.items():
                self.assertEqual(row["partial"], 0, name)
                if name not in ("theme_switch", "screen_saver_exit"):
                    self.assertEqual(row["full"], 0, name)
            # An outline damages its own 3 px ring, never the window it surrounds.
            self.assertEqual(table["window_move_outline_drag"]["outside_px"], 0)
            # A window that keeps repainting inside itself still moves by copying its pixels.
            moving = table["window_move_picture_updating"]
            self.assertGreater(moving["copy_bytes"], 0)
            self.assertLess(moving["scene_px"], 2 * table["window_move_full_drag"]["scene_px"])
            # The idle toast costs nothing after its animation: far fewer composed frames than turns.
            self.assertLess(table["osd_and_volume_notice"]["frames"], 20)
            pins = ROOT / "tests/host/desktop/deskurgent-audit-goldens.json"
            # fx-u13integ2: explicitly record reviewed fx-u13anim accounting;
            # every damage/copy/full/partial assertion above still applies.
            if os.environ.get("CIUKI_RECORD_DESKURGENT_AUDIT"):
                pins.write_text(json.dumps(table, indent=2, sort_keys=True) + "\n")
            golden = json.loads(pins.read_text())
            self.assertEqual(table, golden)


if __name__ == "__main__":
    unittest.main()
