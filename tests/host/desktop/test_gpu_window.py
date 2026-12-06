"""fx-glwindow: GPU-owned window regions in the production desktop (protocol, published boxes, RAM presents)."""
import os
from pathlib import Path
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[3]

class GpuWindowTests(unittest.TestCase):
    def test_regions_publish_and_present(self):
        sources = [ROOT / "apps/desktop" / name for name in
                   ("protocol.c", "client.c", "input.c", "compositor.c", "theme.c", "shell.c", "autoplay.c",
                    "autoplay_content.c", "settings.c", "power_policy.c", "wallpaper.c", "keymap.c", "folder.c", "../files/model.c", "../files/transfer.c")]
        sources += [*(ROOT / "apps/libdeskui" / n for n in ("draw.c", "widgets.c", "list.c", "menu.c", "dialog.c", "controls.c", "commdlg.c", "textarea.c", "icons.c", "icon_map.c", "iconx.c", "fileicon.c")),
                    ROOT / "tests/host/desktop/fake.c", ROOT / "src/kernel/drivers/video/swdib.c", ROOT / "src/kernel/drivers/video/batch.c",
                    ROOT / "tests/host/desktop/gpu_window_test.c"]
        parent = ROOT / "build/host"
        parent.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix="gpu-window-", dir=parent) as temp:
            binary = Path(temp) / "gpu_window_test"
            subprocess.run(["clang", "-std=c17", "-D_POSIX_C_SOURCE=200809L", "-O1", "-g", "-Wall", "-Wextra", "-Werror",
                            "-fsanitize=address,undefined", "-fno-sanitize-recover=undefined",
                            "-include", str(ROOT / "tests/host/desktop/replay_base.h"),
                            "-include", str(ROOT / "tests/host/desktop/paint_probe.h"),
                            "-I", str(ROOT / "src/kernel/include"), "-I", str(ROOT / "apps/desktop"),
                            *map(str, sources), "-o", str(binary)], check=True)
            result = subprocess.run([str(binary)], text=True, capture_output=True)
            print(result.stdout, end="")
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
            self.assertIn("PASS fx-glwindow desktop GPU window regions", result.stdout)
            self.assertIn("PASS fx-animhw2 round 10: a new display generation's first frame is one whole present call", result.stdout)
            # the record of a generation whose first frame went out in parts (compositor.c redraw_frame)
            self.assertNotIn("generation-frame", result.stderr)

if __name__ == "__main__":
    unittest.main()
