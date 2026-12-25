"""G17 host evidence: production profiles, controls, clipboard and paste loop; fx-pif PIF settings."""
# SPDX-License-Identifier: MIT
import importlib.util
import hashlib
import os
from pathlib import Path
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[3]
# Viewed as PNGs before pinning; each frame is the production 640x452 viewport.
FIT_GOLDENS = {
    "fit-text": "35fa7b040618e5d4d87a87456c0de6094636695eb131c83123a3079f4c9786a5",
    "100-text": "ed1f0fa83123f72032fc2cd74b6d7082eccbb417ac266cf6fec35d910be6a6d1",
    "125-text": "b7ffc7b7e7e795e47558b7d3282da757ba94e4cd7fbac5bdc5939ce7d536e330",
    "fit-graphics": "db0225884eea532939b3a01f84012640d2d9f1fe8905b660adbada21e1edf8f0",
}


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
                            '-DDOSFIT_FONT="' + str(ROOT / "assets/fonts/native/INCONSOL.CFN") + '"',
                            "-I", str(work / "include"), "-I", str(ROOT / "src/kernel/include"),
                            "-I", str(ROOT / "sdk/win32/include"),
                            # fx-bc-w32b: win32_launch.c includes <unistd.h> after the ABI header.
                            "-D_POSIX_C_SOURCE=200809L", "-include", str(ROOT / "tests/host/desktop/replay_base.h"),
                            str(ROOT / "tests/host/desktop/dosbox_properties_test.c"),
                            str(ROOT / "apps/desktop/win32_launch.c"),
                            str(ROOT / "apps/libdeskui/widgets.c"), str(ROOT / "apps/desktop/protocol.c"),
                            "-o", str(binary)], check=True)
            frames = Path(os.environ.get("CIUKI_DOSFIT_FRAMES", work / "frames"))
            frames.mkdir(parents=True, exist_ok=True)
            result = subprocess.run([binary, str(frames)], capture_output=True, text=True, timeout=30)
            print(result.stdout, end="", flush=True)
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
            for frame, digest in FIT_GOLDENS.items():
                self.assertEqual(hashlib.sha256((frames / (frame + ".ppm")).read_bytes()).hexdigest(), digest, frame)
            self.assertIn("PASS G17 DOS program properties and window controls", result.stdout)
            self.assertIn("PASS fx-vme program profile", result.stdout)
            self.assertIn('PASS fx-openwith round 2 "?" parameters prompt', result.stdout)
            self.assertIn("PASS fx-dosfit text", result.stdout)
            self.assertIn("PASS fx-dosfit graphics", result.stdout)
            self.assertIn("PASS fx-dosfit text 80x50:", result.stdout)
            self.assertIn("PASS fx-dosfit text 40x25:", result.stdout)
            for line in ("PASS fx-pif profile", "PASS fx-pif codec", "PASS fx-pif files", "PASS fx-pif sheet",
                         "PASS fx-pif TrueType text"):
                self.assertIn(line, result.stdout)

            for line in ("PASS fx-dosmode settings", "PASS fx-dosmode mapping", "PASS fx-dosmode Advanced Program Settings",
                         "PASS fx-dosmode merged profile"):
                self.assertIn(line, result.stdout)
            # fx-bc-dos2: Protected, PIF sections, private PATH, Configuration options, suggestion.
            for line in ("PASS fx-bc-dos2 profile", "PASS fx-bc-dos2 PIF sections", "PASS fx-bc-dos2 Apps.inf",
                         "PASS fx-bc-dos2 private PATH", "PASS fx-bc-dos2 Configuration options", "PASS fx-bc-dos2 sheet"):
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
        self.assertIn("DEVICEHIGH=C:\\CIUKIEMM.SYS\r\n", config)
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

    def test_fit_i686_arithmetic(self):
        """Compile the production scanline loop for the Pentium III baseline:
        integer instructions and no 64-bit arithmetic runtime helpers."""
        parent = ROOT / "build/host"
        parent.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix="dosfit-i686-", dir=parent) as tmp:
            source = Path(tmp) / "probe.c"
            obj = Path(tmp) / "probe.o"
            source.write_text('#include "apps/dosbox/fit.h"\n'
                              'void probe(uint32_t *dst, const uint32_t *guest, unsigned y) {\n'
                              'const struct db_fit_row *r=&db_fit_rows()[y];\n'
                              'db_fit_scanline(dst,guest+r->source*640,r,0); }\n')
            subprocess.run(["clang", "--target=i686-none-elf", "-march=pentium3", "-mno-sse", "-mno-sse2", "-mno-mmx",
                            "-ffreestanding", "-std=c17", "-O2", "-Wall", "-Wextra", "-Werror", "-I", str(ROOT),
                            "-c", str(source), "-o", str(obj)], check=True)
            symbols = subprocess.run(["nm", "-u", str(obj)], check=True, text=True, capture_output=True).stdout
            self.assertEqual(symbols.strip(), "", symbols)
            asm = subprocess.run(["objdump", "-d", str(obj)], check=True, text=True, capture_output=True).stdout
            self.assertNotRegex(asm, r"\b(?:idiv|div|fdiv|fadd|fmul)\w*\s|\b(?:xmm|ymm|mm)[0-9]+\b")

    def test_vbe_coverage_i686_arithmetic(self):
        """The native VESA reduction also runs on the Pentium III baseline."""
        parent = ROOT / "build/host"
        parent.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix="vbe-coverage-i686-", dir=parent) as tmp:
            source, obj = Path(tmp) / "probe.c", Path(tmp) / "probe.o"
            source.write_text('#include "src/kernel/vm/vbe_coverage.h"\n'
                              'void probe(uint32_t *dst, const uint8_t *a, const uint8_t *b, '
                              'unsigned bpp, uint8_t mask, const uint32_t *lut, unsigned wy) {\n'
                              'vbe_coverage_row(dst,a,b,bpp,mask,lut,wy); }\n')
            subprocess.run(["clang", "--target=i686-none-elf", "-march=pentium3", "-mno-sse", "-mno-sse2", "-mno-mmx",
                            "-ffreestanding", "-std=c17", "-O2", "-Wall", "-Wextra", "-Werror", "-I", str(ROOT),
                            "-c", str(source), "-o", str(obj)], check=True)
            symbols = subprocess.run(["nm", "-u", str(obj)], check=True, text=True, capture_output=True).stdout
            self.assertEqual(symbols.strip(), "", symbols)
            asm = subprocess.run(["objdump", "-d", str(obj)], check=True, text=True, capture_output=True).stdout
            self.assertNotRegex(asm, r"\b(?:idiv|div|fdiv|fadd|fmul)\w*\s|\b(?:xmm|ymm|mm)[0-9]+\b")


if __name__ == "__main__":
    unittest.main()
