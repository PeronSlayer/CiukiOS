"""Production Briefcase model, fault paths and toolkit frames; host evidence only."""
# SPDX-License-Identifier: MIT
import hashlib
import importlib.util
import os
from pathlib import Path
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[3]
FRAMES = {
    "briefcase-current": "ca0506fa896624847bc940bc4885e060d236d2436cee52e968d4019b513bbe8d",
    "briefcase-conflict": "823a386667da3d2d87623e87ed116d8f42174c06fc294f055c5a146db6d42568",
}


def load(name, relative):
    spec = importlib.util.spec_from_file_location(name, ROOT / relative)
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


class BriefcaseTests(unittest.TestCase):
    def test_model_and_window(self):
        parent = ROOT / "build/host"
        parent.mkdir(parents=True, exist_ok=True)
        harness = load("briefcase_accessories", "tests/host/desktop/test_accessories.py")
        review = load("briefcase_review", "tests/host/desktop/frame_review.py")
        icons = load("briefcase_icons", "tests/host/desktop/icon_assets.py")
        sources = ["apps/accessories/briefcase.c", "apps/accessories/briefcase_view.c",
                   "apps/accessories/acc.c", "apps/files/model.c", "apps/files/vfs.c",
                   "apps/files/smb_client.c", "src/kernel/lib/sha256.c", "tests/host/desktop/briefcase_test.c", *harness.TOOLKIT]
        with tempfile.TemporaryDirectory(prefix="briefcase-", dir=parent) as temp:
            folder = Path(temp)
            (folder / "disk").mkdir()
            (folder / "frames").mkdir()
            binary = folder / "briefcase"
            subprocess.run([*harness.FLAGS, *icons.defines(), *harness.INCLUDES,
                            "-Wno-macro-redefined", "-include", str(ROOT / "tests/host/desktop/replay_base.h"),
                            *(str(ROOT / s) for s in sources), "-lm", "-pthread", "-o", str(binary)], check=True)
            result = subprocess.run([str(binary), str(folder / "disk"), str(folder / "frames")],
                                    env={**os.environ, "ASAN_OPTIONS": "detect_leaks=1"},
                                    capture_output=True, text=True, timeout=90)
            print(result.stdout.strip())
            frames = {}
            for frame in sorted((folder / "frames").glob("*.xrgb")):
                pixels = frame.read_bytes()
                frames[frame.stem] = hashlib.sha256(pixels).hexdigest()
                review.capture(frame.stem, pixels, 700, 440)
            self.assertTrue(frames, result.stdout + result.stderr)
            self.assertEqual(frames, FRAMES)
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
            self.assertIn("briefcase: PASS", result.stdout)


if __name__ == "__main__":
    unittest.main()
