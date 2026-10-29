"""G17 host evidence: production profiles, controls, clipboard and paste loop; fx-pif PIF settings."""
# SPDX-License-Identifier: MIT
import importlib.util
from pathlib import Path
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[3]


class DOSPropertiesTests(unittest.TestCase):
    def test_properties_and_window_controls(self):
        parent = ROOT / "build/host"
        parent.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix="g17-", dir=parent) as tmp:
            work = Path(tmp)
            inc = work / "include/ciuki"
            inc.mkdir(parents=True)
            for name in ("dosvm.h", "channel.h", "surface.h", "font.h"):
                (inc / name).write_bytes((ROOT / "sdk/sysroot-overlay/include/ciuki" / name).read_bytes())
            (inc / "desktop.h").write_bytes((ROOT / "apps/desktop/protocol.h").read_bytes())
            binary = work / "properties"
            subprocess.run(["clang", "-std=c17", "-O1", "-g", "-Wall", "-Wextra", "-Werror",
                            "-fsanitize=address,undefined", "-fno-sanitize-recover=undefined",
                            "-ffunction-sections", "-fdata-sections", "-Wl,--gc-sections",
                            '-DDOSBOX_SETTINGS_DIR="' + str(work / "prefs") + '"',
                            '-DDOSBOX_PIF_ROOT="' + str(work / "root") + '"',
                            "-I", str(work / "include"), "-I", str(ROOT / "src/kernel/include"),
                            str(ROOT / "tests/host/desktop/dosbox_properties_test.c"),
                            str(ROOT / "apps/libdeskui/widgets.c"), str(ROOT / "apps/desktop/protocol.c"),
                            "-o", str(binary)], check=True)
            result = subprocess.run([binary], capture_output=True, text=True, timeout=30)
            print(result.stdout, end="", flush=True)
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
            self.assertIn("PASS G17 DOS program properties and window controls", result.stdout)
            for line in ("PASS fx-pif profile", "PASS fx-pif codec", "PASS fx-pif files", "PASS fx-pif sheet",
                         "PASS fx-pif TrueType text"):
                self.assertIn(line, result.stdout)

    def test_truetype_text_screen(self):
        """fx-pif Font page: the production glyph builder and composer with the
        production libfont, the pinned FreeType and the shipped Liberation Mono."""
        spec = importlib.util.spec_from_file_location("fx_pif_freetype", ROOT / "sdk/freetype/build.py")
        ft = importlib.util.module_from_spec(spec); spec.loader.exec_module(ft)
        library = ft.host()
        parent = ROOT / "build/host"
        parent.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix="fx-pif-font-", dir=parent) as tmp:
            binary = Path(tmp) / "textfont"
            subprocess.run(["clang", "-std=c17", "-O1", "-g", "-Wall", "-Wextra", "-Werror", "-D_POSIX_C_SOURCE=200809L",
                            "-fsanitize=address,undefined", "-fno-sanitize-recover=undefined",
                            "-I", str(ROOT / "src/kernel/include"), "-idirafter", str(ROOT / "sdk/sysroot-overlay/include"),
                            *ft.includes(), str(ROOT / "tests/host/desktop/dosbox_textfont_test.c"),
                            str(ROOT / "sdk/libfont/font.c"), str(library), "-pthread", "-lm", "-o", str(binary)], check=True)
            result = subprocess.run([binary, str(ROOT / "assets/fonts/liberation/LiberationMono-Regular.ttf")],
                                    capture_output=True, text=True, timeout=60)
            print(result.stdout, end="", flush=True)
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
            self.assertIn("PASS fx-pif TrueType glyphs", result.stdout)


if __name__ == "__main__":
    unittest.main()
