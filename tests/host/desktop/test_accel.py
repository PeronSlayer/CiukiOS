"""Small sequential host suite for the production Savage and desktop presenters."""
import hashlib
import json
import os
import runpy
from pathlib import Path
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[3]
POINTER_GOLDENS = ROOT / "tests/host/desktop/pointer-goldens.json"
CURSOR_SET_GOLDENS = ROOT / "tests/host/desktop/cursor-set-goldens.json"

class AccelerationTests(unittest.TestCase):
    def test_cursor_svg_reproduction(self):
        subprocess.run(["python3", str(ROOT / "scripts/cursors/build_ciuki.py"), "--check"], check=True)

    def test_cursor_set_goldens(self):
        sources = [ROOT / "apps/desktop" / name for name in
                   ("protocol.c", "client.c", "input.c", "compositor.c", "theme.c", "shell.c", "autoplay.c",
                    "autoplay_content.c", "settings.c", "power_policy.c", "wallpaper.c", "keymap.c", "folder.c", "../files/model.c", "../files/transfer.c")]
        sources += [*(ROOT / "apps/libdeskui" / n for n in ("draw.c", "widgets.c", "list.c", "menu.c", "dialog.c", "controls.c", "commdlg.c", "textarea.c", "icons.c", "icon_map.c", "iconx.c", "fileicon.c")),
                    ROOT / "tests/host/desktop/fake.c", ROOT / "tests/host/desktop/cursor_set_test.c"]
        parent = ROOT / "build/host"
        parent.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix="cursor-set-", dir=parent) as temp:
            folder = Path(temp)
            binary = folder / "cursor_set"
            subprocess.run(["clang", "-std=c17", "-D_POSIX_C_SOURCE=200809L", "-O1", "-g", "-Wall", "-Wextra", "-Werror",
                            "-fsanitize=address,undefined", "-fno-sanitize-recover=undefined",
                            "-include", str(ROOT / "tests/host/desktop/replay_base.h"),
                            "-include", str(ROOT / "tests/host/desktop/paint_probe.h"),
                            "-I", str(ROOT / "src/kernel/include"), "-I", str(ROOT / "apps/desktop"),
                            *map(str, sources), "-o", str(binary)], check=True)
            # Same sanitizer policy as the existing presenter tests below.
            result = subprocess.run([str(binary), str(folder)], env={**os.environ, "ASAN_OPTIONS": "detect_leaks=0"},
                                    text=True, capture_output=True)
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
            print(result.stdout, end="")
            actual = {p.stem: hashlib.sha256(p.read_bytes()).hexdigest() for p in sorted(folder.glob("*.ppm"))}
            self.assertEqual(len(actual), 17)
            if os.environ.get("CIUKI_CURSOR_FRAMES"):
                from PIL import Image
                dest = Path(os.environ["CIUKI_CURSOR_FRAMES"])
                dest.mkdir(parents=True, exist_ok=True)
                for frame in folder.glob("*.ppm"):
                    Image.open(frame).save(dest / (frame.stem + ".png"))
            if os.environ.get("CIUKI_RECORD_CURSORS"):
                CURSOR_SET_GOLDENS.write_text(json.dumps(actual, indent=2, sort_keys=True) + "\n")
            self.assertEqual(actual, json.loads(CURSOR_SET_GOLDENS.read_text()))

    def test_registers(self):
        out = ROOT / "build/host"
        out.mkdir(parents=True, exist_ok=True)
        flags = ["clang", "-std=c17", "-D_POSIX_C_SOURCE=200809L", "-O1", "-g", "-Wall", "-Wextra", "-Werror", "-fsanitize=address,undefined"]
        subprocess.run([*flags, "-I", str(ROOT / "src/kernel/include"), str(ROOT / "tests/host/savage2d_test.c"),
                        str(ROOT / "src/kernel/lib/fmt.c"),
                        *map(str,runpy.run_path(str(ROOT/"tests/host/test_savage_owner.py"))["sources"]()),
                        "-o", str(out / "savage2d_test")], check=True)
        subprocess.run([str(out / "savage2d_test")], check=True, env={**os.environ, "ASAN_OPTIONS": "detect_leaks=0"})

    def test_visible_frames(self):
        out = ROOT / "build/host"
        out.mkdir(parents=True, exist_ok=True)
        sources = [ROOT / "apps/desktop" / name for name in
                   ("protocol.c", "client.c", "input.c", "compositor.c", "theme.c", "shell.c", "autoplay.c", "autoplay_content.c", "settings.c", "power_policy.c", "wallpaper.c", "keymap.c", "folder.c", "../files/model.c", "../files/transfer.c")]
        sources += [*(ROOT / "apps/libdeskui" / n for n in ("draw.c","widgets.c","list.c","menu.c","dialog.c", "controls.c", "commdlg.c","textarea.c","icons.c","icon_map.c","iconx.c","fileicon.c")), ROOT / "tests/host/desktop/fake.c", ROOT / "tests/host/desktop/accel_test.c"]
        subprocess.run(["clang", "-std=c17", "-D_POSIX_C_SOURCE=200809L", "-O1", "-g", "-Wall", "-Wextra", "-Werror", "-fsanitize=address,undefined",
                        "-include", str(ROOT / "tests/host/desktop/replay_base.h"),
                        "-include", str(ROOT / "tests/host/desktop/paint_probe.h"),
                        "-I", str(ROOT / "src/kernel/include"), "-I", str(ROOT / "apps/desktop"),
                        *map(str, sources), "-o", str(out / "desktop_accel_test")], check=True)
        for queued in (False, True):
            subprocess.run([str(out / "desktop_accel_test")], check=True,
                           env={**os.environ, "ASAN_OPTIONS": "detect_leaks=0",
                                **({"CIUKI_TEST_QUEUED": "1"} if queued else {})})

    def test_selftest_frames(self):
        # fx-selftest2: the desktop's self-test display scripts through the
        # production compositor (engine and software moves, no window, a frame
        # that never comes). Leak detection stays on.
        out = ROOT / "build/host"
        out.mkdir(parents=True, exist_ok=True)
        sources = [ROOT / "apps/desktop" / name for name in
                   ("protocol.c", "client.c", "input.c", "compositor.c", "theme.c", "shell.c", "autoplay.c", "autoplay_content.c", "settings.c", "power_policy.c", "wallpaper.c", "keymap.c", "folder.c", "../files/model.c", "../files/transfer.c", "selftest_frames.c")]
        sources += [*(ROOT / "apps/libdeskui" / n for n in ("draw.c","widgets.c","list.c","menu.c","dialog.c", "controls.c", "commdlg.c","textarea.c","icons.c","icon_map.c","iconx.c","fileicon.c")), ROOT / "tests/host/desktop/fake.c", ROOT / "tests/host/desktop/selftest_frames_test.c"]
        with tempfile.TemporaryDirectory(prefix="selftest-frames-", dir=out) as directory:
            binary = Path(directory) / "selftest_frames_test"
            subprocess.run(["clang", "-std=c17", "-D_POSIX_C_SOURCE=200809L", "-O1", "-g", "-Wall", "-Wextra", "-Werror",
                            "-fsanitize=address,undefined", "-fno-sanitize-recover=undefined",
                            "-include", str(ROOT / "tests/host/desktop/replay_base.h"),
                            "-include", str(ROOT / "tests/host/desktop/paint_probe.h"),
                            "-I", str(ROOT / "src/kernel/include"), "-I", str(ROOT / "apps/desktop"),
                            *map(str, sources), "-o", str(binary)], check=True)
            result = subprocess.run([str(binary)], text=True, capture_output=True)
            print(result.stdout, end="")
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
            self.assertIn("desktop self-test scripts: accel state, engine and software moves, no window, incomplete PASS", result.stdout)
            for line in result.stdout.splitlines():
                if line.startswith("[selftest] "):
                    self.assertLessEqual(len(line), 240)   # sys_debug_write's bound

    def test_animated_pointer(self):
        # fx-t31-ui: the Standard Busy/Working roles are the animated Ciuki
        # .ani cursors, shown frame by frame by the hardware cursor.
        subprocess.run(["python3", str(ROOT / "scripts/cursors/build_ciuki_ani.py"), "--check"], check=True)
        out = ROOT / "build/host"
        out.mkdir(parents=True, exist_ok=True)
        sources = [ROOT / "apps/desktop" / name for name in
                   ("protocol.c", "client.c", "input.c", "compositor.c", "theme.c", "shell.c", "autoplay.c", "autoplay_content.c", "settings.c", "power_policy.c", "wallpaper.c", "keymap.c", "folder.c", "../files/model.c", "../files/transfer.c")]
        sources += [*(ROOT / "apps/libdeskui" / n for n in ("draw.c","widgets.c","list.c","menu.c","dialog.c", "controls.c", "commdlg.c","textarea.c","icons.c","icon_map.c","iconx.c","fileicon.c")), ROOT / "tests/host/desktop/fake.c", ROOT / "tests/host/desktop/animated_pointer_test.c"]
        with tempfile.TemporaryDirectory(prefix="animated-pointer-", dir=out) as directory:
            binary = Path(directory) / "animated_pointer_test"
            subprocess.run(["clang", "-std=c17", "-D_POSIX_C_SOURCE=200809L", "-O1", "-g", "-Wall", "-Wextra", "-Werror", "-fsanitize=address,undefined",
                            "-fno-sanitize-recover=undefined",
                            "-include", str(ROOT / "tests/host/desktop/replay_base.h"),
                            "-include", str(ROOT / "tests/host/desktop/paint_probe.h"),
                            "-I", str(ROOT / "src/kernel/include"), "-I", str(ROOT / "apps/desktop"),
                            *map(str, sources), "-o", str(binary)], check=True)
            result = subprocess.run([str(binary)], env={**os.environ, "ASAN_OPTIONS": "detect_leaks=0"},
                                    text=True, capture_output=True)
            print(result.stdout, end="")
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr[-4000:])
            self.assertIn("PASS fx-t31-ui animated pointer", result.stdout)

    def test_pointer_track(self):
        # fx-t31-ui: the kernel's motion-time hardware pointer (tracker core)
        # and the production desktop agree event for event.
        out = ROOT / "build/host"
        out.mkdir(parents=True, exist_ok=True)
        sources = [ROOT / "apps/desktop" / name for name in
                   ("protocol.c", "client.c", "input.c", "compositor.c", "theme.c", "shell.c", "autoplay.c", "autoplay_content.c", "settings.c", "power_policy.c", "wallpaper.c", "keymap.c", "folder.c", "../files/model.c", "../files/transfer.c")]
        sources += [*(ROOT / "apps/libdeskui" / n for n in ("draw.c","widgets.c","list.c","menu.c","dialog.c", "controls.c", "commdlg.c","textarea.c","icons.c","icon_map.c","iconx.c","fileicon.c")), ROOT / "tests/host/desktop/fake.c", ROOT / "tests/host/desktop/pointer_track_test.c"]
        with tempfile.TemporaryDirectory(prefix="pointer-track-", dir=out) as directory:
            binary = Path(directory) / "pointer_track_test"
            subprocess.run(["clang", "-std=c17", "-D_POSIX_C_SOURCE=200809L", "-O1", "-g", "-Wall", "-Wextra", "-Werror", "-fsanitize=address,undefined",
                            "-fno-sanitize-recover=undefined",
                            "-include", str(ROOT / "tests/host/desktop/replay_base.h"),
                            "-include", str(ROOT / "tests/host/desktop/paint_probe.h"),
                            "-I", str(ROOT / "src/kernel/include"), "-I", str(ROOT / "apps/desktop"),
                            *map(str, sources), "-o", str(binary)], check=True)
            result = subprocess.run([str(binary)], env={**os.environ, "ASAN_OPTIONS": "detect_leaks=0"},
                                    text=True, capture_output=True)
            print(result.stdout, end="")
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr[-4000:])
            self.assertIn("PASS fx-t31-ui pointer track", result.stdout)

    def test_lease_pointer(self):
        # fx-gamecursor: the leased program's pointer (ShowCursor count,
        # SetCursor shapes, DirectInput exclusive, ClipCursor) through the
        # production desktop, cursor-only requests during the lease, and one
        # bounded [desktop] lease-pointer record per lease.
        out = ROOT / "build/host"
        out.mkdir(parents=True, exist_ok=True)
        sources = [ROOT / "apps/desktop" / name for name in
                   ("protocol.c", "client.c", "input.c", "compositor.c", "theme.c", "shell.c", "autoplay.c", "autoplay_content.c", "settings.c", "power_policy.c", "wallpaper.c", "keymap.c", "folder.c", "../files/model.c", "../files/transfer.c")]
        sources += [*(ROOT / "apps/libdeskui" / n for n in ("draw.c","widgets.c","list.c","menu.c","dialog.c", "controls.c", "commdlg.c","textarea.c","icons.c","icon_map.c","iconx.c","fileicon.c","v3.c")), ROOT / "tests/host/desktop/fake.c", ROOT / "tests/host/desktop/lease_pointer_test.c"]
        with tempfile.TemporaryDirectory(prefix="lease-pointer-", dir=out) as directory:
            binary = Path(directory) / "lease_pointer_test"
            subprocess.run(["clang", "-std=c17", "-D_POSIX_C_SOURCE=200809L", "-O1", "-g", "-Wall", "-Wextra", "-Werror", "-fsanitize=address,undefined",
                            "-fno-sanitize-recover=undefined",
                            "-include", str(ROOT / "tests/host/desktop/replay_base.h"),
                            "-include", str(ROOT / "tests/host/desktop/paint_probe.h"),
                            "-I", str(ROOT / "src/kernel/include"), "-I", str(ROOT / "apps/desktop"),
                            *map(str, sources), "-o", str(binary)], check=True)
            result = subprocess.run([str(binary)], env={**os.environ, "ASAN_OPTIONS": "detect_leaks=0"},
                                    text=True, capture_output=True)
            print(result.stdout, end="")
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr[-4000:])
            for name in ("win32 holder", "native holder"):
                self.assertIn("PASS fx-gamecursor " + name, result.stdout)
            # fx-gamecursor2: scaled leases tracked with the map, the kernel's
            # software pointer, colour and animated cursors.
            for name in ("scaled lease", "no hardware cursor", "colour cursors"):
                self.assertIn("PASS fx-gamecursor2 " + name, result.stdout)
            # fx-hlcursor: the leased pointer follows the mouse without the
            # kernel's motion-time mover (T23: it never moved).
            self.assertIn("PASS fx-hlcursor dead tracker", result.stdout)
            self.assertIn("PASS fx-cxrevdisp cursor:", result.stdout)
            # fx-hlmenu4: the routed pointer is never shown at the desktop's stale position.
            self.assertIn("PASS fx-hlmenu4 routed holder", result.stdout)
            # fx-hlmenu4 round 4 (review F4): a kept pointer the kernel failed to apply is sent again.
            self.assertIn("PASS fx-hlmenu4 round 4 stale pointer", result.stdout)
            records = [line for line in result.stderr.splitlines() if line.startswith("[desktop] lease-pointer ")]
            self.assertEqual(len(records), 10, result.stderr[-4000:])   # one per lease
            for line in records:
                self.assertLessEqual(len(line), 240)
            self.assertIn("pid=42 generation=91 cursor=shown shows=", records[0])
            self.assertIn("tracked=1", records[1])                     # the scaled lease
            self.assertIn("cursor=shown", records[2])                  # software pointer
            self.assertIn("cursor=none", records[3])                   # an older kernel
            self.assertRegex(records[4], r" colour=[1-9][0-9]* frames=[1-9]")
            self.assertIn("pid=50 generation=91 cursor=shown shows=1 hides=0 shapes=1", records[5])
            self.assertIn("hides=2", records[6])                       # two refused replacements, then hidden
            self.assertIn("errors=4 refused=4", records[6])
            self.assertRegex(records[7], r"cursor=shown shows=1 hides=0 shapes=2 colour=0 frames=0 moves=(1[2-9]|[2-9][0-9]) ")
            self.assertRegex(records[9], r"cursor=shown .* errors=2 refused=0 last_error=-116$")   # two -ESTALE reports, pointer kept

    def test_pointer_goldens(self):
        # f2-96: hardware and software pointer never both visible; golden
        # frames of each state and switch. CIUKI_RECORD_POINTER=1 rewrites
        # the goldens, CIUKI_POINTER_FRAMES=<dir> keeps PNG copies.
        out = ROOT / "build/host"
        out.mkdir(parents=True, exist_ok=True)
        sources = [ROOT / "apps/desktop" / name for name in
                   ("protocol.c", "client.c", "input.c", "compositor.c", "theme.c", "shell.c", "autoplay.c", "autoplay_content.c", "settings.c", "power_policy.c", "wallpaper.c", "keymap.c", "folder.c", "../files/model.c", "../files/transfer.c")]
        sources += [*(ROOT / "apps/libdeskui" / n for n in ("draw.c","widgets.c","list.c","menu.c","dialog.c", "controls.c", "commdlg.c","textarea.c","icons.c","icon_map.c","iconx.c","fileicon.c")), ROOT / "tests/host/desktop/fake.c", ROOT / "tests/host/desktop/pointer_test.c"]
        with tempfile.TemporaryDirectory(prefix="pointer-", dir=out) as directory:
            folder = Path(directory)
            binary = folder / "pointer_test"
            subprocess.run(["clang", "-std=c17", "-D_POSIX_C_SOURCE=200809L", "-O1", "-g", "-Wall", "-Wextra", "-Werror", "-fsanitize=address,undefined",
                            "-fno-sanitize-recover=undefined",
                            "-include", str(ROOT / "tests/host/desktop/replay_base.h"),
                            "-include", str(ROOT / "tests/host/desktop/paint_probe.h"),
                            "-I", str(ROOT / "src/kernel/include"), "-I", str(ROOT / "apps/desktop"),
                            *map(str, sources), "-o", str(binary)], check=True)
            frames = folder / "frames"
            frames.mkdir()
            result = subprocess.run([str(binary), str(frames)], env={**os.environ, "ASAN_OPTIONS": "detect_leaks=0"},
                                    text=True, capture_output=True)
            print(result.stdout, end="")
            if result.returncode:
                raise AssertionError(result.stdout + result.stderr)
            actual = {}
            for frame in sorted(frames.glob("*.ppm")):
                raw = frame.read_bytes()
                actual[frame.stem] = hashlib.sha256(raw).hexdigest()
                if os.environ.get("CIUKI_POINTER_FRAMES"):
                    from PIL import Image
                    import io
                    dest = Path(os.environ["CIUKI_POINTER_FRAMES"])
                    dest.mkdir(parents=True, exist_ok=True)
                    Image.open(io.BytesIO(raw)).save(dest / (frame.stem + ".png"))
        self.assertEqual(len(actual), 20)
        if os.environ.get("CIUKI_RECORD_POINTER"):
            POINTER_GOLDENS.write_text(json.dumps(actual, indent=2, sort_keys=True) + "\n")
        self.assertEqual(actual, json.loads(POINTER_GOLDENS.read_text()))

if __name__ == "__main__":
    unittest.main()
