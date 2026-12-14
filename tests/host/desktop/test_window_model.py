"""fx-15: every row of the Windows 9x window-manager model against the production desktop.

Each row of docs/design/desktop-rendering-architecture.md ("fx-15") is a
deterministic scenario, then randomized sequences mix every row; on every
presenter (software upload, 2D engine, engine with the T23 offscreen caches,
command batches at 32 and 16 bpp) each frame must equal a full redraw."""
import os
import re
from pathlib import Path
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[3]

def build_fixture(folder):
    sources = [*(ROOT / "apps/desktop" / n for n in ("protocol.c", "client.c", "input.c", "compositor.c", "theme.c", "shell.c", "access.c", "access_desktop.c", "autoplay.c", "autoplay_content.c", "autoplay_registry.c", "settings.c", "power_policy.c", "wallpaper.c", "keymap.c", "folder.c", "../files/model.c", "../files/transfer.c", "../files/app.c", "recovery_view.c"))]   # G29 Files dialogs, G14 recovery window
    sources += [*(ROOT / "apps/libdeskui" / n for n in ("draw.c", "widgets.c", "list.c", "menu.c", "dialog.c", "controls.c", "commdlg.c", "textarea.c", "icons.c", "icon_map.c", "iconx.c", "fileicon.c")),
                ROOT / "tests/host/desktop/fake.c", ROOT / "tests/host/desktop/disk_ui_vfs.c",   # disk_ui_vfs.c renames the second fake_reset
                *sorted((ROOT / "sdk/libreg").glob("*.c")),   # reg_* for autoplay_registry.c
                ROOT / "apps/files/backup.c", ROOT / "apps/accessories/mixer_view.c",
                ROOT / "src/kernel/drivers/video/swdib.c", ROOT / "src/kernel/drivers/video/batch.c",
                ROOT / "tests/host/desktop/window_model_test.c"]
    binary = folder / "window_model_test"
    (folder / "include").mkdir()
    (folder / "include/ciuki").symlink_to(ROOT / "sdk/sysroot-overlay/include/ciuki", target_is_directory=True)
    subprocess.run(["clang", "-std=c17", "-D_POSIX_C_SOURCE=200809L", "-O1", "-g", "-Wall", "-Wextra", "-Werror",
                    "-fsanitize=address,undefined", "-fno-sanitize-recover=undefined",
                    "-ffunction-sections", "-fdata-sections", "-Wl,--gc-sections", "-pthread",
                    "-I", str(folder / "include"), "-idirafter", str(ROOT / "sdk/sysroot-overlay/include"),
                    "-include", str(ROOT / "tests/host/desktop/replay_base.h"),
                    "-include", str(ROOT / "tests/host/desktop/paint_probe.h"),
                    "-include", str(ROOT / "sdk/sysroot-overlay/include/ciuki/devices.h"),
                    "-Wno-macro-redefined", "-I", str(folder / "include"), "-I", str(ROOT / "src/kernel/include"), "-I", str(ROOT / "apps/desktop"),
                    *map(str, sources), "-o", str(binary)], check=True)
    return binary


class WindowModelTests(unittest.TestCase):
    def test_orbz_shell_stack_on_every_presenter(self):
        source=(ROOT/'tests/host/desktop/window_model_test.c').read_text()
        rows=source.split('static void (*const rows[])(unsigned)=',1)[1].split('};',1)[0]
        index=re.findall(r'\brow_\w+',rows).index('row_orbz')
        parent=ROOT/'build/host';parent.mkdir(parents=True,exist_ok=True)
        with tempfile.TemporaryDirectory(prefix='orbz-model-',dir=parent) as temp:
            binary=build_fixture(Path(temp))
            result=subprocess.run([str(binary),'0'],capture_output=True,text=True,
                                  env={**os.environ,'WM_ROW':str(index),'WM_ROWS_ONLY':'1'})
            self.assertEqual(result.returncode,0,result.stdout+result.stderr)
            self.assertIn('PASS fx-15 window model',result.stdout)
            print(result.stdout,end='')

    def test_monitor_poweroff_retry_after_a_busy_driver(self):
        """fx-followups8 (m64true review R4): -EBUSY is retried after a 1, 2, 4, 8 s back-off."""
        source=(ROOT/'tests/host/desktop/window_model_test.c').read_text()
        rows=source.split('static void (*const rows[])(unsigned)=',1)[1].split('};',1)[0]
        index=re.findall(r'\brow_\w+',rows).index('row_saver')
        parent=ROOT/'build/host';parent.mkdir(parents=True,exist_ok=True)
        with tempfile.TemporaryDirectory(prefix='saver-model-',dir=parent) as temp:
            binary=build_fixture(Path(temp))
            result=subprocess.run([str(binary),'0'],capture_output=True,text=True,
                                  env={**os.environ,'WM_ROW':str(index),'WM_ROWS_ONLY':'1'})
            self.assertEqual(result.returncode,0,result.stdout+result.stderr[-4000:])
            self.assertIn('PASS fx-followups8 monitor power-off retry',result.stdout)

    def test_g8_file_operation_dialogs_redraw(self):
        from .test_file_operations import run_ui_replay
        run_ui_replay(self)

    def test_every_row_equals_a_full_redraw(self):
        parent = ROOT / "build/host"
        parent.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix="window-model-", dir=parent) as temp:
            binary = build_fixture(Path(temp))
            runs = os.environ.get("CIUKI_WINDOW_MODEL_RUNS", "6")
            result = subprocess.run([str(binary), runs], text=True, capture_output=True)
            print(result.stdout, end="")
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr[-4000:])
            self.assertIn("PASS fx-15 window model", result.stdout)
            for mode in ("software", "engine", "engine+cache", "batch32", "batch16"):
                self.assertIn(f"fx-15 {mode}: every row of the window-manager model identical to a full redraw", result.stdout)

if __name__ == "__main__":
    unittest.main()
