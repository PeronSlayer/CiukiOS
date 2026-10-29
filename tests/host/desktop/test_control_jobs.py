"""F2-88c Amendment 2: production Control Panel job and wait integration."""
# SPDX-License-Identifier: MIT
import importlib.util
import os
from pathlib import Path
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[3]

def module(name, path):
    spec = importlib.util.spec_from_file_location(name, path)
    value = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(value)
    return value

class ControlJobsTests(unittest.TestCase):
    def test_event_driven_jobs_and_idle_pages(self):
        parent = ROOT / "build/host"
        parent.mkdir(parents=True, exist_ok=True)
        icons = module("control_jobs_icons", ROOT / "tests/host/desktop/icon_assets.py")
        ft = module("control_jobs_ft", ROOT / "sdk/freetype/build.py")
        library = ft.host()
        sources = ["tests/host/desktop/control_jobs_test.c", "apps/control/app.c", "apps/desktop/power_policy.c", "apps/systools/devctl.c", "apps/systools/profiles.c", "apps/control/driver_pack_ui.c", "apps/control/display.c", "apps/control/fonts.c",
                   "sdk/libfont/font.c", "apps/libdeskui/text_ttf.c", "apps/desktop/protocol.c",
                   # fx-uaccounts: main.c's User Accounts glue is compiled on the host too.
                   "apps/control/accounts_client.c", "apps/logon/logon_proto.c", "src/kernel/lib/sha256.c",
                   *(f"apps/desktop/{n}.c" for n in ("settings", "settings_io", "sounds", "wallpaper", "image", "compositor", "theme")),
                   *(f"apps/libdeskui/{n}.c" for n in ("draw", "widgets", "list", "menu", "dialog", "controls", "commdlg", "textarea", "icons", "icon_map", "iconx", "fileicon"))]
        with tempfile.TemporaryDirectory(prefix="control-jobs-", dir=parent) as tmp:
            work = Path(tmp)
            (work / "include").mkdir()
            (work / "include/ciuki").mkdir()
            # runtime.h pulls in the target libc's reent.h; the host harness supplies a stand-in
            # (the other host harnesses do the same) and links every other SDK header unchanged.
            for header in (ROOT / "sdk/sysroot-overlay/include/ciuki").iterdir():
                if header.name != "runtime.h":
                    (work / "include/ciuki" / header.name).symlink_to(header)
            (work / "include/ciuki/runtime.h").write_text("/* supplied by host harness */\n#include <stdint.h>\n"
                                                           "uint32_t ciuki_syscall(uint32_t, uint32_t, uint32_t, uint32_t, uint32_t, uint32_t, uint32_t);\n")
            binary = work / "control-jobs"
            subprocess.run(["clang", "-std=c17", "-D_POSIX_C_SOURCE=200809L", "-O1", "-g", "-Wall", "-Wextra", "-Werror",
                            "-ffunction-sections", "-fdata-sections", "-fsanitize=address,undefined", "-fno-sanitize-recover=undefined",
                            f'-DDOSBOX_SETTINGS_DIR="{work / "settings"}"',
                            *icons.defines(), "-I", str(work / "include"), "-I", str(ROOT / "src/kernel/include"),
                            "-I", str(ROOT / "sdk/win32/include"),
                            "-idirafter", str(ROOT / "sdk/sysroot-overlay/include"),
                            *ft.includes(), *(str(ROOT / s) for s in sources), str(library),
                            "-Wl,--gc-sections", "-pthread", "-lm", "-o", str(binary)], check=True)
            # Keep leak detection and all caller sanitizer settings unchanged.
            try:
                result = subprocess.run([binary, ROOT / "assets/fonts/liberation"], capture_output=True, text=True,
                                        timeout=30, env={**os.environ, "TMPDIR":tmp})
            except subprocess.TimeoutExpired as error:
                self.fail(f"Control Panel timed out: {error.stdout!r} {error.stderr!r}")
            print(result.stdout, end="", flush=True)
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
            self.assertIn("PASS Control Panel event-driven jobs", result.stdout)

if __name__ == "__main__":
    unittest.main()
