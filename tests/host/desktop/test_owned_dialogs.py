"""fx-owned-dialogs: native dialogs are separate top-level windows owned by
their opener (Windows 98 DialogBox / MessageBox model, docs/design/owned-windows.md).
fx-owned-dialogs-2: dialogs of dialogs stack as windows owned by their parent;
menus, combo lists, tooltips and What's This? text are owned pop-up windows.

owned_dialogs_test.c runs the production desktop (protocol, window manager,
compositor, shell) and the production libdeskui window glue of the real
Control Panel in one host process, joined by an in-process channel with
shared surface mappings. CIUKI_OWNED_FRAMES=<dir> keeps the composed
screens (an applet dialog dragged outside its owner) as PNG.
"""
# SPDX-License-Identifier: MIT
import concurrent.futures
import importlib.util
import os
from pathlib import Path
import subprocess
import struct
import sys
import tempfile
import unittest
import zlib

sys.dont_write_bytecode = True
ROOT = Path(__file__).resolve().parents[3]

import runpy
CONTROL_INCLUDES = runpy.run_path(str(ROOT / "tests/host/control_host.py"))["INCLUDES"]


def load(name, path):
    spec = importlib.util.spec_from_file_location(name, path)
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


DESKTOP = [f"apps/desktop/{n}.c" for n in ("protocol", "client", "input", "compositor", "theme", "shell", "autoplay",
                                           "autoplay_content", "settings", "power_policy", "settings_io", "wallpaper",
                                           "keymap", "folder", "image", "sounds", "access")] + ["apps/files/model.c", "apps/files/transfer.c"]
CONTROL = ["apps/control/app.c", "apps/libprint/netware_config.c", "apps/libprint/pointprint_nds_name.c", "apps/control/driver_pack_ui.c", "apps/control/display.c", "apps/control/fonts.c",
           "apps/systools/devctl.c", "apps/systools/profiles.c", "src/kernel/lib/sha256.c", "sdk/libfont/font.c",
           "apps/libdeskui/text_ttf.c"]
TOOLKIT = [f"apps/libdeskui/{n}.c" for n in ("draw", "widgets", "list", "menu", "dialog", "controls", "commdlg", "textarea",
                                             "icons", "icon_map", "iconx", "fileicon", "client", "clipboard", "clipfile", "clipstore")]


def write_png(path, width, height, xrgb):
    """An 8-bit RGB PNG review copy of a composed screen; never evidence."""
    rgb = bytearray(len(xrgb) // 4 * 3)
    rgb[0::3], rgb[1::3], rgb[2::3] = xrgb[2::4], xrgb[1::4], xrgb[0::4]
    raw = b"".join(b"\0" + bytes(rgb[y * width * 3:(y + 1) * width * 3]) for y in range(height))

    def chunk(kind, body):
        return struct.pack(">I", len(body)) + kind + body + struct.pack(">I", zlib.crc32(kind + body) & 0xffffffff)
    Path(path).write_bytes(b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", width, height, 8, 2, 0, 0, 0)) +
                           chunk(b"IDAT", zlib.compress(raw, 6)) + chunk(b"IEND", b""))


class OwnedDialogTests(unittest.TestCase):
    def test_owned_dialog_windows_end_to_end(self):
        self.run_fixture()

    def test_modifier_state_across_owned_windows(self):
        self.run_fixture(modkeys=True)

    def run_fixture(self, modkeys=False):
        parent = ROOT / "build/host"
        parent.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix="owned-dialogs-", dir=parent) as temp:
            folder = Path(temp)
            env = dict(os.environ, TMPDIR=temp, ASAN_OPTIONS="detect_leaks=0")
            if modkeys: env["CIUKI_MODKEYS_ONLY"] = "1"
            icons = load("owned_icon_assets", ROOT / "tests/host/desktop/icon_assets.py")
            ft = load("owned_freetype", ROOT / "sdk/freetype/build.py")
            common = ["clang", "-std=c17", "-O1", "-g", "-Wall", "-Wextra", "-Werror", "-D_POSIX_C_SOURCE=200809L",
                      "-fsanitize=address,undefined", "-fno-sanitize-recover=undefined",
                      "-include", str(ROOT / "tests/host/desktop/replay_base.h"),
                      "-I", str(ROOT / "apps/desktop"), "-I", str(ROOT / "apps/control"), "-I", str(ROOT / "apps/libdeskui"),
                      "-I", str(ROOT / "src/kernel/include"), "-idirafter", str(ROOT / "sdk/sysroot-overlay/include"),
                      *icons.defines(), *CONTROL_INCLUDES, *ft.includes()]
            units = [*DESKTOP, *CONTROL, *TOOLKIT, "tests/host/desktop/owned_dialogs_test.c"]

            def compile_unit(index_source):
                index, source = index_source
                target = folder / f"{index}-{Path(source).stem}.o"
                subprocess.run([*common, "-c", str(ROOT / source), "-o", str(target)], check=True, env=env)
                return str(target)
            with concurrent.futures.ThreadPoolExecutor(max_workers=2) as pool:
                objects = list(pool.map(compile_unit, enumerate(units)))
            binary = folder / "owned-dialogs"
            subprocess.run(["clang", "-fsanitize=address,undefined", "-Wl,--wrap=fcntl", *objects, str(ft.host()), "-pthread", "-lm", "-o", str(binary)],
                           check=True, env=env)
            portrait = load("owned_portrait", ROOT / "apps/desktop/convert_portrait.py")
            (folder / "portrait.xrgb").write_bytes(portrait.convert(ROOT / "assets/brand/ciuki-logo.png"))
            frames = folder / "frames"
            frames.mkdir()
            result = subprocess.run([str(binary), str(folder / "portrait.xrgb"), str(frames)], capture_output=True, text=True,
                                    env=env, timeout=300)
            print(result.stdout, end="")
            if os.environ.get("CIUKI_OWNED_STDERR"): print(result.stderr, end="")
            self.assertEqual(result.returncode, 0, result.stdout[-4000:] + result.stderr[-4000:])
            if modkeys:
                self.assertIn("PASS fx-modkeys owned windows", result.stdout)
                return
            for line in ("PASS message box", "PASS property sheet", "PASS minimise/restore", "PASS caption buttons",
                         "PASS modeless Find", "PASS help pop-up", "PASS Win32 owned windows",
                         "PASS nested chain and owner close", "PASS three levels", "PASS fx-nestdlg five owned levels", "PASS fx-nestdlg round 2 glue", "PASS menu outside the owner",
                         "PASS combo list outside the dialog", "PASS tooltips and What's This?", "PASS fx-followups1 tooltip pop-ups fade in", "PASS in-window stack", "PASS protocol forms",
                         "PASS tool window: own controls, owned combo list, saved place, caption double-click, Close request",
                         "PASS fx-owned-dialogs end to end"):
                self.assertIn(line, result.stdout)
            names = sorted(p.stem for p in frames.glob("*.xrgb"))
            self.assertEqual(names, ["advanced-centred", "advanced-dragged-outside", "combo-dropped-up", "combo-outside-dialog",
                                     "control-display", "five-levels", "menu-at-screen-edge", "menu-outside-owner", "progress-prompt", "three-levels", "tool-window-list",
                                     "tool-window-moved", "tooltip", "tooltip-above-pointer", "tooltip-fade-in-1", "tooltip-fade-in-5",
                                     "tooltip-fade-in-9", "tooltip-fade-out-1", "tooltip-fade-out-3", "tooltip-fade-out-5", "whats-this"])
            target = os.environ.get("CIUKI_OWNED_FRAMES")
            if target:
                Path(target).mkdir(parents=True, exist_ok=True)
                for name in names:
                    write_png(Path(target) / f"{name}.png", 1024, 768, (frames / f"{name}.xrgb").read_bytes())


if __name__ == "__main__":
    unittest.main()
