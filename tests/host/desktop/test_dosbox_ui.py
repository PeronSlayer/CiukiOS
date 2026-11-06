"""Real-toolkit DOS property frames; no guest or model drawing primitives."""
# SPDX-License-Identifier: MIT
import importlib.util
import hashlib
import runpy
from pathlib import Path
import subprocess
import unittest

ROOT = Path(__file__).resolve().parents[3]
FRAMES = {  # Reviewed through the real toolkit before pinning.
    "program-hidden": "3610a624a1fe599eaff0d2fd03f518cbc1e59e7ed2d81c086bf2ad51bcb24ea8",
    "program-visible": "274ef53bbf5e6ef543ef5445159a133a2096253c0ffed5805d9c78c2661ddde2",
    "misc": "4e7fc5d10aaa8f1b39cbc227a443cacef56af7967be58923859fd43ab9d37224",
    "memory": "3b4f68c0b5165764af7435e09ee5c2e06dc656627cfdf4da5cdef41ac1e0adb1",
    "screen": "264465c3568ec8ae8052d7607a6f65724ec7f034eb460e143fbf2f824350e644",
    "ports": "5726d35c37c239695b113e6c8869cf06f25b5d5b38fbffc2232ff125aa628eac",
    "advanced": "0e642dbeafeb5ffca62654fb985584febf289f627c75c37bdd9b22f25852ab1e",
}


class DosboxUiTests(unittest.TestCase):
    def test_properties_frames(self):
        out = ROOT / "build/host/fx-bc-dos-ui"
        out.mkdir(parents=True, exist_ok=True)
        spec = importlib.util.spec_from_file_location("fx_bc_icons", ROOT / "tests/host/desktop/icon_assets.py")
        icons = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(icons)
        binary = out / "dosbox-ui"
        sources = ["tests/host/desktop/dosbox_ui_test.c", "apps/libdeskui/draw.c",
                   "apps/libdeskui/widgets.c", "apps/desktop/compositor.c", "apps/desktop/theme.c",
                   *icons.SOURCES]
        subprocess.run(["clang", "-std=c17", "-O1", "-g", "-Wall", "-Wextra", "-Werror",
                        "-D_POSIX_C_SOURCE=200809L", "-fsanitize=address,undefined", "-fno-sanitize-recover=all",
                        "-ffunction-sections", "-fdata-sections", "-Wl,--gc-sections", "-pthread",
                        "-I", str(ROOT / "src/kernel/include"), "-idirafter", str(ROOT / "sdk/sysroot-overlay/include"),
                        *icons.defines(), *(str(ROOT / s) for s in sources), "-o", str(binary)], check=True)
        result = subprocess.run([binary, out])
        for name, digest in FRAMES.items():
            self.assertEqual(hashlib.sha256((out / (name + ".ppm")).read_bytes()).hexdigest(), digest, name)
        self.assertEqual(result.returncode, 0, "DOS real-toolkit harness must exit cleanly, including LeakSanitizer")

    def test_i686(self):
        out = ROOT / "build/host/fx-bc-dos-ui"
        out.mkdir(parents=True, exist_ok=True)
        for unit in ("dosbox", "clipboard"):
            subprocess.run([ROOT / "build/tools/ciuki-sdk/bin/ciuki-cc", "-O2", "-Wall", "-Wextra", "-Werror",
                            "-I", ROOT / "sdk/sysroot-overlay/include", "-I", ROOT / "src/kernel/include",
                            "-I", ROOT / "sdk/win32/include", "-c", ROOT / "apps/dosbox" / (unit + ".c"),
                            "-o", out / (unit + ".o")], check=True)
        for unit in ("desktop", "client", "protocol", "compositor", "shell", "win32_launch", "win32_native"):
            subprocess.run([ROOT / "build/tools/ciuki-sdk/bin/ciuki-cc", "-O2", "-Wall", "-Wextra", "-Werror",
                            "-I", ROOT / "sdk/sysroot-overlay/include", "-I", ROOT / "src/kernel/include",
                            "-I", ROOT / "sdk/win32/include", "-c", ROOT / "apps/desktop" / (unit + ".c"),
                            "-o", out / ("desktop_"+unit+".o")], check=True)
        print("PASS fx-bc DOS client and desktop i686: production SDK flags, current ABI and clipboard")

    def test_kernel_i686(self):
        out = ROOT / "build/host/fx-bc-dos-ui"
        out.mkdir(parents=True, exist_ok=True)
        flags = runpy.run_path(str(ROOT / "scripts/build_kernel.py"))["CFLAGS"]
        for unit in ("vm/dosvm", "vm/dosvm_bios", "vm/dosvm_client", "vm/dosvm_lpt", "vm/dosvm_print",
                     "vm/dosvm_game_ports", "vm/dosvm_uart", "vm/dpmi_dispatch", "vm/dpmi_switch", "vm/dosvm_sb16",
                     "audio/midi", "audio/vm_source", "vm/dosvm_xms", "vm/dosvm_vga", "vm/dosvm_vga_vbe", "fs/sysvc_jobs", "fs/security_policy"):
            subprocess.run(["clang", *flags, "-I", ROOT / "src/kernel/include", "-c",
                            ROOT / "src/kernel" / (unit + ".c"),
                            "-o", out / (unit.replace("/", "_") + ".o")], check=True)
        print("PASS fx-bc DOS kernel i686: 17 integration units, canonical integer/frame flags")


if __name__ == "__main__":
    unittest.main()
