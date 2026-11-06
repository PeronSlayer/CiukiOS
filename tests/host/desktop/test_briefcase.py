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
    "briefcase-current": "e3b3dff0a6dd8d9d241c4410d0420ee4bb02f8b866dd5b405440941f51b5d109",
    "briefcase-conflict": "8200ee0c79cb6d9c1777d9f691685bb0781b5e94be9ff508ef4b7e2c98910c12",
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
