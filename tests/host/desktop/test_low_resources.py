"""ER-6 threshold, delivery and Cleanup behaviour on five production presenters."""
import os
from pathlib import Path
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[3]

class LowResourceTests(unittest.TestCase):
    def test_thresholds_and_session_delivery(self):
        self.run_replay("address,undefined")

    def test_thresholds_and_session_delivery_ubsan(self):
        self.run_replay("undefined")

    def run_replay(self, sanitizers):
        sources = [ROOT / "apps/desktop" / name for name in
                   ("protocol.c", "client.c", "input.c", "compositor.c", "theme.c", "shell.c", "access.c", "access_desktop.c", "autoplay.c",
                    "autoplay_content.c", "settings.c", "power_policy.c", "wallpaper.c", "keymap.c", "folder.c", "../files/model.c", "../files/transfer.c")]
        sources += [*(ROOT / "apps/libdeskui" / n for n in ("draw.c", "widgets.c", "list.c", "menu.c", "dialog.c", "controls.c", "commdlg.c", "textarea.c", "icons.c", "icon_map.c", "iconx.c", "fileicon.c")),
                    ROOT / "tests/host/desktop/fake.c", ROOT / "src/kernel/drivers/video/swdib.c", ROOT / "src/kernel/drivers/video/batch.c",
                    ROOT / "tests/host/desktop/low_resources_test.c"]
        parent = ROOT / "build/host"
        parent.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix="low-resources-", dir=parent) as temp:
            binary = Path(temp) / "low_resources_test"
            subprocess.run(["clang", "-std=c17", "-D_POSIX_C_SOURCE=200809L", "-O1", "-g", "-Wall", "-Wextra", "-Werror",
                            f"-fsanitize={sanitizers}", "-fno-sanitize-recover=undefined",
                            "-include", str(ROOT / "tests/host/desktop/replay_base.h"),
                            "-include", str(ROOT / "tests/host/desktop/paint_probe.h"),
                            "-I", str(ROOT / "src/kernel/include"), "-I", str(ROOT / "apps/desktop"),
                            *map(str, sources), "-o", str(binary)], check=True)
            result = subprocess.run([str(binary)], text=True, capture_output=True,
                                    env={**os.environ, 'CIUKI_DESK_DIAG': '1'})
            print(result.stdout, end="")
            # Assert the production diagnostic order before checking sanitizer
            # exit status, so an exit failure cannot masquerade as coverage.
            trace = result.stderr.split('BEGIN notice closure\n', 1)[-1].split('END notice closure\n', 1)[0]
            records = [line for line in trace.splitlines() if line.startswith('[desktop] ') and ' icon=' in line]
            # fx-notify: an identical consecutive notification coalesces into
            # the live one (one record pair) instead of replacing it.
            kinds = ['message', 'notify', 'message-closed', 'notify-closed',
                     'notify', 'notify-closed', 'notify', 'notify-closed',
                     'message', 'message-closed', 'message', 'message-closed']
            text = ('Drive C: is running low on disk space.|To free space by deleting old or unnecessary files, '
                    'click Disk Cleanup.')
            self.assertEqual(records, [f'[desktop] {kind} icon=warning title="Low disk space" text="{text}"' for kind in kinds])
            print('PASS serial notice closure: Esc, expiry and coalescing')
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr[-4000:])
            self.assertIn("PASS ER-6", result.stdout)
            # fx-instfocus: the operator's Enter reaches the installer's box (a Win32 window, title "Wine"
            # in the fixture) and the desktop records the recipient once.
            self.assertRegex(result.stderr, r"\[desktop\] keys pid=\d+ window=\d+ internal=0 key=enter app=Wine\n")

if __name__ == "__main__":
    unittest.main()
