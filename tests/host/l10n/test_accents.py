"""fx-accents: all Italian catalogue forms through the compiled text paths."""
# SPDX-License-Identifier: MIT
import importlib.util
import os
from pathlib import Path
import struct
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[3]
spec = importlib.util.spec_from_file_location("accents_l10n", ROOT / "scripts/l10n.py")
l10n = importlib.util.module_from_spec(spec)
spec.loader.exec_module(l10n)


def catalogue_forms():
    forms = []
    for domain in l10n.load_config(ROOT)["domains"].values():
        po = ROOT / domain["catalog"] / "it.po"
        for entry in l10n.parse_po(po.read_text(encoding="utf-8")):
            if entry.msgid and not entry.obsolete:
                forms.extend(entry.strs)
    forms.append("à è é ì í ò ó ù ú À È É Ì Ò Ù ’ « »")
    return forms


def write_fixture(path, forms):
    with path.open("wb") as out:
        out.write(struct.pack("<I", len(forms)))
        for text in forms:
            data = text.encode("utf-8")
            out.write(struct.pack("<II", len(data), len(text)))
            out.write(data)
            out.write(struct.pack(f"<{len(text)}I", *map(ord, text)))


class AccentsTests(unittest.TestCase):
    def test_every_catalogue_form_uses_the_real_painters(self):
        forms = catalogue_forms()
        parent = ROOT / "build/host"
        parent.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix="accents-", dir=parent) as tmp:
            folder = Path(tmp)
            fixture = folder / "catalogues.bin"
            write_fixture(fixture, forms)
            binary = folder / "render"
            subprocess.run(["clang", "-std=c17", "-D_POSIX_C_SOURCE=200809L", "-O1", "-g",
                            "-Wall", "-Wextra", "-Werror", "-fsanitize=address,undefined",
                            "-fno-sanitize-recover=all", "-ffunction-sections", "-fdata-sections",
                            "-Wl,--gc-sections", "-I", str(ROOT / "src/kernel/include"),
                            "-idirafter", str(ROOT / "sdk/sysroot-overlay/include"),
                            str(ROOT / "tests/host/l10n/accents_render.c"),
                            str(ROOT / "apps/libdeskui/draw.c"), str(ROOT / "apps/desktop/theme.c"),
                            str(ROOT / "apps/desktop/compositor.c"), "-o", str(binary)], check=True)
            result = subprocess.run([str(binary), str(fixture)], capture_output=True, text=True,
                                    env=os.environ.copy(), timeout=180)
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
            self.assertIn(f"PASS accents: {len(forms)} catalogue forms", result.stdout)
            print(result.stdout.strip())


if __name__ == "__main__":
    unittest.main()
