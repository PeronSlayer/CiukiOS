"""F2-88c Amendment 2: production Control Panel job and wait integration."""
# SPDX-License-Identifier: MIT
import importlib.util
import os
from pathlib import Path
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[3]

import runpy
CONTROL_INCLUDES = runpy.run_path(str(ROOT / "tests/host/control_host.py"))["INCLUDES"]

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
        sources = ["tests/host/desktop/control_jobs_test.c", "apps/control/app.c", "apps/libprint/netware_config.c", "apps/libprint/pointprint_nds_name.c", "apps/desktop/power_policy.c", "apps/systools/devctl.c", "apps/systools/profiles.c", "apps/control/driver_pack_ui.c", "apps/control/display.c", "apps/control/fonts.c",
                   "sdk/libfont/font.c", "apps/libdeskui/text_ttf.c", "apps/desktop/protocol.c",
                   # fx-uaccounts: main.c's User Accounts glue is compiled on the host too.
                   "apps/control/accounts_client.c", "apps/control/components.c", "apps/logon/logon_proto.c", "src/kernel/lib/sha256.c",
                   "apps/control/printing.c", "apps/control/provider.c", "apps/libprint/print.c", "tests/host/desktop/print_spawn_stub.c", "apps/libprint/render.c", "apps/libprint/dialog.c",
                   *(f"apps/desktop/{n}.c" for n in ("settings", "settings_io", "sounds", "wallpaper", "image", "compositor", "theme")),
                   *(f"apps/libdeskui/{n}.c" for n in ("draw", "widgets", "list", "menu", "dialog", "controls", "commdlg", "textarea", "icons", "icon_map", "iconx", "fileicon"))]
        sources += ['apps/control/certificates.c', 'third_party/bearssl/src/x509/x509_decoder.c', 'third_party/bearssl/src/codec/pemdec.c', 'third_party/bearssl/src/codec/dec32be.c', 'third_party/bearssl/src/codec/enc32be.c', 'third_party/bearssl/src/hash/sha2small.c']
        with tempfile.TemporaryDirectory(prefix="control-jobs-", dir=parent) as tmp:
            work = Path(tmp)
            include = work / "include/ciuki"
            include.mkdir(parents=True)
            for header in (ROOT / "sdk/sysroot-overlay/include/ciuki").iterdir():
                if header.name != "runtime.h":
                    (include / header.name).symlink_to(header, target_is_directory=header.is_dir())
            # The target runtime requires newlib's reent.h and i386 TLS.
            # Only its syscall declaration is needed to compile native glue;
            # these native paths are discarded by this host harness.
            (include / "runtime.h").write_text(
                "#include <stdint.h>\n"
                "uint32_t ciuki_syscall(uint32_t,uint32_t,uint32_t,uint32_t,uint32_t,uint32_t,uint32_t);\n")
            binary = work / "control-jobs"
            subprocess.run(["clang", "-std=c17", "-D_POSIX_C_SOURCE=200809L", "-O1", "-g", "-Wall", "-Wextra", "-Werror",
                            "-ffunction-sections", "-fdata-sections", "-fsanitize=address,undefined", "-fno-sanitize-recover=undefined",
                            "-include", str(ROOT / "tests/host/desktop/replay_base.h"),
                            f'-DDOSBOX_SETTINGS_DIR="{work / "settings"}"',
                            *icons.defines(), "-I", str(work / "include"), "-I", str(ROOT / "src/kernel/include"),
                            *CONTROL_INCLUDES,
                            "-idirafter", str(ROOT / "sdk/sysroot-overlay/include"),
                            "-I"+str(ROOT / "third_party/bearssl/inc"), "-I"+str(ROOT / "third_party/bearssl/src"),
                            *ft.includes(), *(str(ROOT / s) for s in sources), str(library),
                            "-Wl,--gc-sections", "-pthread", "-lm", "-o", str(binary)], check=True)
            # Keep leak detection and all caller sanitizer settings unchanged.
            try:
                # cwd: the harness browses assets/cursors relative to the checkout.
                result = subprocess.run([binary, ROOT / "assets/fonts/liberation"], capture_output=True, text=True,
                                        timeout=30, env={**os.environ, "TMPDIR":tmp}, cwd=ROOT)
            except subprocess.TimeoutExpired as error:
                self.fail(f"Control Panel timed out: {error.stdout!r} {error.stderr!r}")
            print(result.stdout, end="", flush=True)
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
            self.assertIn("PASS Control Panel event-driven jobs", result.stdout)

if __name__ == "__main__":
    unittest.main()
