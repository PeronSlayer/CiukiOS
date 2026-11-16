"""fx-w98audit: Windows 98 everyday shell behaviour on the production desktop (host)."""
# SPDX-License-Identifier: MIT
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


class W98AuditShellTests(unittest.TestCase):
    def test_shell_behaviour_and_frames(self):
        desktop = load("w98audit_desktop", ROOT / "tests/host/desktop/test_desktop.py")
        assets = load("w98audit_assets", ROOT / "tests/host/desktop/icon_assets.py")
        parent = ROOT / "build/host"
        parent.mkdir(parents=True, exist_ok=True)
        review = os.environ.get("CIUKI_FONT_REVIEW")
        with tempfile.TemporaryDirectory(prefix="w98audit-", dir=parent) as temp:
            folder = Path(temp)
            binary = folder / "w98audit"
            sources = [ROOT / "apps/desktop" / f"{n}.c" for n in
                       ("client", "protocol", "input", "compositor", "theme", "image")]
            sources += desktop.SHELL_SOURCES
            sources += [ROOT / "apps/libdeskui" / n for n in ("icons.c", "icon_map.c", "iconx.c", "fileicon.c")]
            sources += [ROOT / "tests/host/desktop" / n for n in ("fake.c", "w98audit_shell_test.c")]
            subprocess.run(["clang", "-std=c17", "-O1", "-g", "-Wall", "-Wextra", "-Werror",
                            "-fsanitize=address,undefined", "-fno-sanitize-recover=undefined",
                            "-ffunction-sections", "-fdata-sections", "-Wl,--gc-sections",
                            "-I", str(ROOT / "apps/desktop"), "-I", str(ROOT / "src/kernel/include"),
                            *map(str, sources), "-o", str(binary)], check=True)
            result = subprocess.run([str(binary), str(assets.portrait()), str(folder)],
                                    capture_output=True, text=True,
                                    env={**os.environ, "ASAN_OPTIONS": "detect_leaks=0"}, timeout=300)
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
            print(result.stdout, end="")
            self.assertIn("PASS fx-w98audit shell", result.stdout)
            frames = sorted(folder.glob("*.xrgb"))
            self.assertEqual(len(frames), 6)
            if review:
                from PIL import Image
                out = Path(review)
                out.mkdir(parents=True, exist_ok=True)
                for raw in frames:
                    Image.frombytes("RGB", (800, 600), raw.read_bytes(), "raw", "BGRX").save(out / (raw.stem + ".png"))


if __name__ == "__main__":
    unittest.main()
