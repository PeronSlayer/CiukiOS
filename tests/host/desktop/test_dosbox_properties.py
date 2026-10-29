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

            for line in ("PASS fx-dosmode settings", "PASS fx-dosmode mapping", "PASS fx-dosmode Advanced Program Settings",
                         "PASS fx-dosmode merged profile"):
                self.assertIn(line, result.stdout)

    def test_dos_mode_session_matches_the_guest_configuration(self):
        """fx-dosmode: dosmode.h's fixed session values are the guest's CONFIG.SYS (scripts/unified_dos.py)."""
        import importlib.util
        import re
        spec = importlib.util.spec_from_file_location("unified_dos_fxdm", ROOT / "scripts/unified_dos.py")
        unified = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(unified)
        reference = unified.reference_module()
        config = unified.fork_config(reference).decode("ascii")
        header = (ROOT / "apps/dosbox/dosmode.h").read_text()
        def value(name):
            return re.search(r"#define DOSBOX_SESSION_%s (\S+)" % name, header).group(1)
        self.assertIn("FILES=%s\r\n" % value("FILES").rstrip("u"), config)
        self.assertIn("BUFFERS=%s\r\n" % value("BUFFERS").rstrip("u"), config)
        self.assertIn("LASTDRIVE=%s\r\n" % value("LASTDRIVE").strip("'"), config)
        self.assertIn("DOS=UMB,LOW\r\n", config)
        self.assertIn("DEVICE=C:\\CIUKIEMM.SYS\r\n", config)
        self.assertNotIn("FCBS=", config)   # FreeDOS 2043 default NFCBS
        nfcbs = (ROOT / "third_party/freedos/kernel-master/kernel/init-mod.h").read_text()
        self.assertRegex(nfcbs, r"#define NFCBS\s+%s\b" % value("FCBS").rstrip("u"))
        self.assertNotIn("HIMEM", config)   # the VMM provides XMS; no competing memory manager (unified contract)
        self.assertNotIn("EMM386", config)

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
