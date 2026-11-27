"""fx-emoji: pinned Unicode corpus, production painting and edit controls."""
# SPDX-License-Identifier: MIT
import hashlib
import importlib.util
import json
import os
from pathlib import Path
import subprocess
import struct
import sys
import unittest

ROOT = Path(__file__).resolve().parents[3]


def module(name, path):
    spec = importlib.util.spec_from_file_location(name, path)
    result = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(result)
    return result


class EmojiTests(unittest.TestCase):
    def test_loader_validation(self):
        self.run_emoji(fixture=True)

    def test_production_text_and_unicode_data(self):
        self.run_emoji()

    def run_emoji(self, benchmark=False, model=False, fixture=False):
        recipe = module("emoji_recipe", ROOT / "scripts/build_emoji.py")
        if not model and not fixture:
            recipe.build(check=True)
        helper = module("emoji_toolkit", ROOT / "tests/host/desktop/test_ciuknote.py")
        out = ROOT / "build/codex/fx-emoji"
        out.mkdir(parents=True, exist_ok=True)
        binary = out / "emoji-test"
        env = dict(os.environ, TMPDIR=str(out))
        atlas_dir = recipe.OUT
        if fixture:
            # A binary-format oracle, deliberately independent of the image
            # converter. Synthetic pixels test decoding, never ship as emoji.
            atlas_dir = out / "loader-fixture"
            atlas_dir.mkdir(exist_ok=True)
            cells = len(json.loads((recipe.SOURCE / "svg-source.json").read_text())["files"])
            for size in (16, 20, 24):
                remaining = size * size
                cell = bytearray()
                while remaining:
                    run = min(255, remaining)
                    cell += bytes((run, 0x11, 0x22, 0x33, 0xff))
                    remaining -= run
                base = 16 + (cells + 1) * 4
                offsets = [base + k * len(cell) for k in range(cells + 1)]
                data = struct.pack("<4sIII", b"ECA1", size, cells, offsets[-1]) + struct.pack("<%dI" % (cells+1), *offsets) + cell * cells
                (atlas_dir / f"emoji-{size}.eca").write_bytes(data)
        # LeakSanitizer stays enabled; cached atlas allocations are process
        # lifetime reachable roots. No override of ASAN_OPTIONS here.
        flags = helper.FLAGS
        if benchmark:
            flags = [f for f in flags if not f.startswith("-fsanitize=") and f != "-fno-sanitize-recover=undefined" and f != "-O1"] + ["-O2"]
        command = ["clang", *flags, *helper.INCLUDES, *helper.ICONS.defines(),
                   '-DCIUKI_EMOJI_DIR="' + str(atlas_dir) + '"', "-Wl,--wrap=fopen",
                   *(str(ROOT / s) for s in [*helper.TOOLKIT, "tests/host/desktop/emoji_test.c"]), "-o", str(binary)]
        subprocess.run(command, check=True, env=env)
        if fixture:
            for mode in range(1, 6):
                result = subprocess.run([str(binary), str(recipe.SOURCE / "emoji-test.txt"), str(out), str(mode)], env=env, text=True, capture_output=True)
                self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
                print(result.stdout, end="")
            return
        result = subprocess.run([str(binary), str(recipe.SOURCE / "emoji-test.txt"), "--model" if model else str(out)], env=env, text=True, capture_output=True)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        print(result.stdout, end="")
        if model:
            return
        for mode in range(1, 5):
            result = subprocess.run([str(binary), str(recipe.SOURCE / "emoji-test.txt"), str(out), str(mode)], env=env, text=True, capture_output=True)
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
            print(result.stdout, end="")
        from PIL import Image
        actual = {}
        for path in sorted(out.glob("emoji-*.xrgb")):
            data = path.read_bytes()
            actual[path.stem] = hashlib.sha256(data).hexdigest()
            Image.frombytes("RGB", (640, 200), data, "raw", "BGRX").save(path.with_suffix(".png"))
            path.unlink()
        (out / "goldens.json").write_text(json.dumps(actual, indent=2, sort_keys=True) + "\n")
        pins = ROOT / "tests/host/desktop/emoji-goldens.json"
        self.assertEqual(actual, json.loads(pins.read_text()) if pins.exists() else {}, "Review PNGs before pinning")


if __name__ == "__main__":
    if "--benchmark" in sys.argv or "--model" in sys.argv or "--loader-fixture" in sys.argv:
        EmojiTests().run_emoji(benchmark="--benchmark" in sys.argv, model="--model" in sys.argv, fixture="--loader-fixture" in sys.argv)
    else:
        unittest.main()
