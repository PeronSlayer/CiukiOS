"""Fixed-session OEM sources and Unicode boundaries. No guest/image build.
SPDX-License-Identifier: GPL-2.0-only
"""
import ctypes
import importlib.util
from pathlib import Path
import re
import subprocess
import sys
import tempfile
from types import SimpleNamespace
import unittest

ROOT = Path(__file__).resolve().parents[3]
sys.path.insert(0, str(ROOT / "scripts"))
import build_cp437
import build_fonts
import unified_dos
import unified_fork


class CodePage850(unittest.TestCase):
    def test_user_and_kernel_oem_apis_agree(self):
        out = ROOT / "build/host/dos"
        out.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(dir=out, prefix="user-oem-") as directory:
            binary = Path(directory) / "oem"
            subprocess.run(["clang", "-std=c17", "-O1", "-g", "-Wall", "-Wextra", "-Werror",
                            "-DW32_HOST_MODEL", "-ffunction-sections", "-fdata-sections", "-Wl,--gc-sections",
                            "-fsanitize=address,undefined", "-fno-sanitize-recover=all",
                            "-Isrc/kernel/include", "-Isdk/win32/include",
                            "tests/host/win32/user32/oem_test.c", "sdk/win32/user32/text.c",
                            "sdk/win32/services/bytes.c",
                            "sdk/win32/kernel32/text.c", "-o", str(binary)], cwd=ROOT, check=True)
            subprocess.run([str(binary)], cwd=ROOT, check=True)

    def test_oem_unicode_roundtrip_against_python_codecs(self):
        out = ROOT / "build/host/dos"
        out.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(dir=out, prefix="cp850-") as directory:
            library = Path(directory) / "path.so"
            subprocess.run(["clang", "-std=c17", "-O1", "-Wall", "-Wextra", "-Werror", "-DFS_HOST", "-D_POSIX_C_SOURCE=200809L",
                            "-shared", "-fPIC", "-Isrc/kernel/include", "-Isrc/kernel/fs",
                            "src/kernel/fs/path.c", "-o", str(library)], cwd=ROOT, check=True)
            path = ctypes.CDLL(str(library))
            path.path_from_oem.argtypes = [ctypes.c_uint8, ctypes.c_uint]
            path.path_from_oem.restype = ctypes.c_uint16
            path.path_oem.argtypes = [ctypes.c_uint16, ctypes.c_uint]
            path.path_oem.restype = ctypes.c_int
            for page in (437, 850):
                for byte in range(256):
                    code = ord(bytes([byte]).decode(f"cp{page}"))
                    self.assertEqual(path.path_from_oem(byte, page), code, (page, byte))
                    self.assertEqual(path.path_oem(code, page), byte, (page, code))
            self.assertLess(path.path_oem(0x20ac, 850), 0)  # 858 is a different page
            self.assertLess(path.path_oem(0x4e2d, 850), 0)

    def test_pinned_cpi_and_console_extension(self):
        self.assertEqual((ROOT / "src/kernel/vm/cp850_font.inc").read_text(), build_cp437.generate(850))
        fonts = build_cp437.fonts(850)
        for height in (8, 14, 16):
            self.assertEqual(len(fonts[height]), 256 * height)
            self.assertNotEqual(fonts[height][0xb7*height:0xb8*height],
                                build_cp437.fonts(437)[height][0xb7*height:0xb8*height])
        blob = (ROOT / "assets/fonts/native/INCONLAT.CFN").read_bytes()
        self.assertEqual(blob, build_fonts.console_latin1())
        for ch in "àèéìòùÀÈÉÌÒÙ":
            glyph = blob[64+96+(ord(ch)-160)*32:64+96+(ord(ch)-159)*32]
            self.assertTrue(any(glyph), ch)

    def test_freecom_italian_messages_are_pinned_cp850(self):
        spec = importlib.util.spec_from_file_location("cp850_binding", ROOT / "tests/host/dos/unified_binding.py")
        h56 = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(h56)
        source = unified_dos.sources("shell")["strings/italian.lng"]
        self.assertRegex(source, rb"#\s*Codepage:\s*850")
        binary = unified_dos.italian_shell(SimpleNamespace(RELEASE=h56.release_folder()))
        for text in ("Copia uno o più file in un'altra posizione.", "Cancella uno o più file."):
            raw = text.encode("cp850")
            self.assertIn(raw, source)
            self.assertIn(raw, binary)
            self.assertNotIn(text.encode("utf-8"), binary)
        # fx-batchpause: the shipped Italian shell is the CiukiDOS fork's
        # build of the same strings/italian.lng (patch 0003 changes no
        # string file): the same CP850 bytes, when a qualified build exists.
        try:
            files, identity = unified_dos.fork_guest_files()
        except (OSError, ValueError, KeyError):
            files = None            # no current H57 qualification in this checkout
        if files:
            shipped = files[unified_dos.ITALIAN_SHELL_PATH]
            self.assertEqual(identity["nls"]["italian_shell"]["sha256"], unified_dos.sha(shipped))
            for text in ("Copia uno o più file in un'altra posizione.", "Cancella uno o più file."):
                self.assertIn(text.encode("cp850"), shipped)
                self.assertNotIn(text.encode("utf-8"), shipped)
            self.assertIn(b"Comando o nome", shipped)
            self.assertNotIn(b"Bad command or", shipped)

    def test_fork_nls_tables_equal_pinned_country_source(self):
        country = unified_dos.sources()["kernel/country.asm"].decode("latin-1")
        self.assertIsNotNone(re.search(r'it_850 cnf\s+39,850', country))
        tables = (ROOT / "src/kernel/vm/cp850_nls.inc").read_text()
        guest = unified_fork.fork_sources()["kernel/ciukinit.c"].decode()
        for label, name, count in (("ucase_850", "upper850", 128), ("en_collate_850", "collate850", 256)):
            body = country.split(label + " db ", 1)[1].splitlines()[1:]
            values = []
            for line in body:
                line = line.split(";", 1)[0].strip()
                if line.startswith("db "):
                    values.extend(int(v.strip()) for v in line[3:].split(","))
                if len(values) >= count:
                    break
            self.assertEqual(len(values), count)
            # The pinned upstream typo maps ÿ to ASCII c. U+0178 is absent
            # from CP850: retaining ÿ preserves filename identity.
            if name == "upper850":
                self.assertEqual(values[0x98 - 0x80], 99)
                values[0x98 - 0x80] = 0x98
            for text in (tables, guest):
                match = re.search(name + r"\[\d+\] = \{(.*?)\};", text, re.S)
                self.assertIsNotNone(match)
                self.assertEqual(list(map(int, re.findall(r"\d+", match[1]))), values)

    def test_upcase_preserves_unrepresentable_capital_and_is_idempotent(self):
        for source, label in ((ROOT / "src/kernel/vm/cp850_nls.inc", "nls_upper850"),
                              (ROOT / "third_party/freedos/unified/ciuki/fork/kernel/ciukinit.c", "ciuki_upper850")):
            body = re.search(label + r"\[128\] = \{(.*?)\};", source.read_text(), re.S)[1]
            upper = list(map(int, re.findall(r"\d+", body)))
            def up(byte):
                return upper[byte - 128] if byte >= 128 else byte - 32 if 97 <= byte <= 122 else byte
            self.assertEqual(up(0x98), 0x98, str(source))
            for byte in range(256):
                self.assertEqual(up(up(byte)), up(byte), (str(source), byte))


if __name__ == "__main__":
    unittest.main()
