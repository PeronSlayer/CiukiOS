"""Production libfont/toolkit and GDI fallback, symbol and generated raster fonts.

Only files, registry and allocation transport are host adapters. Run sequentially
with nice -n 19. Generated fonts contain authored pixels, never Microsoft data.
"""
# SPDX-License-Identifier: MIT
import importlib.util
import os
from pathlib import Path
import shutil
import struct
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[3]
sys.path.insert(0, str(ROOT))
from sdk.freetype import build as freetype
from scripts.win32 import gdi32

# LSan's stop-the-world scan needs ptrace, unavailable in restricted hosts.
# Keep a separate opt-in address/leak run without changing sanitizer settings.
SANITIZERS = 'address,undefined' if '--asan' in sys.argv else 'undefined'
if '--asan' in sys.argv:
    sys.argv.remove('--asan')


def fnt(height, width, family, version=0x300):
    header, entry = (148, 6) if version == 0x300 else (118, 4)
    data = bytearray(header + 3 * entry)
    struct.pack_into('<H', data, 0, version)
    for off, value in ((68, 8), (70, 96), (72, 96), (74, height - 2),
                       (76, 1), (83, 400), (86, width), (88, height),
                       (91, width), (93, width)):
        struct.pack_into('<H', data, off, value)
    if version == 0x300:
        struct.pack_into('<I', data, 118, 0x11)  # DFF_FIXED | DFF_1COLOR
    data[90] = 0x30
    data[95:99] = bytes((65, 66, 0, 0))
    struct.pack_into('<I', data, 105, len(data))
    data.extend(family.encode() + b'\0')
    struct.pack_into('<I', data, 113, len(data))
    for i in range(2):
        struct.pack_into('<H' + ('I' if version == 0x300 else 'H'), data,
                         header + i * entry, width, len(data))
        # Columns: A has a left stem and a top bar; B has a diagonal.
        for col in range((width + 7) // 8):
            for row in range(height):
                bits = 0
                for x in range(col * 8, min(width, col * 8 + 8)):
                    ink = (x == 0 or row == 0) if i == 0 else x == row % width
                    if ink:
                        bits |= 0x80 >> (x & 7)
                data.append(bits)
    struct.pack_into('<I', data, 2, len(data))
    return bytes(data)


def fon(strikes):
    data = bytearray(64 + 64)
    data[:2] = b'MZ'
    struct.pack_into('<I', data, 60, 64)
    data[64:66] = b'NE'
    struct.pack_into('<HH', data, 64 + 36, 64, 64 + 2 + 8 + 12 * len(strikes) + 2)
    data.extend(struct.pack('<HHHI', 0, 0x8008, len(strikes), 0))
    records = len(data)
    data.extend(bytes(12 * len(strikes) + 2))
    for i, font in enumerate(strikes):
        struct.pack_into('<6H', data, records + 12 * i, len(data), len(font), 0, 0x8001 + i, 0, 0)
        data.extend(font)
    return bytes(data)


def remove_codepoint(path, cp):
    """Remove one test character from each format-4 Unicode subtable.

    This modifies a temporary test copy only. No redistributed face is changed.
    """
    data = bytearray(path.read_bytes())
    for i in range(struct.unpack_from('>H', data, 4)[0]):
        tag, _, off, _ = struct.unpack_from('>4sIII', data, 12 + 16 * i)
        if tag != b'cmap':
            continue
        seen = set()
        for j in range(struct.unpack_from('>H', data, off + 2)[0]):
            platform, enc, sub = struct.unpack_from('>HHI', data, off + 4 + 8 * j)
            at = off + sub
            if at in seen or not (platform == 0 or platform == 3 and enc in (1, 10)):
                continue
            seen.add(at)
            assert struct.unpack_from('>H', data, at)[0] == 4
            count = struct.unpack_from('>H', data, at + 6)[0] // 2
            for k in range(count):
                end = struct.unpack_from('>H', data, at + 14 + 2 * k)[0]
                start = struct.unpack_from('>H', data, at + 16 + 2 * count + 2 * k)[0]
                if start <= cp <= end:
                    delta = at + 16 + 4 * count + 2 * k
                    roff = at + 16 + 6 * count + 2 * k
                    offset = struct.unpack_from('>H', data, roff)[0]
                    if offset:
                        struct.pack_into('>H', data, roff + offset + 2 * (cp - start), 0)
                    else:
                        struct.pack_into('>H', data, delta, (-cp) & 0xffff)
    path.write_bytes(data)


class FallbackTests(unittest.TestCase):
    def test_production_native_gdi_symbols_rasters_order_and_cleanup(self):
        out = ROOT / 'build/host/font-fallback'
        out.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(dir=out) as temp:
            folder = Path(temp)
            for name in ('system', 'installed', 'external'):
                (folder / name).mkdir()
            for source in (ROOT / 'assets/fonts/liberation').glob('*.ttf'):
                shutil.copyfile(source, folder / 'system' / source.name)
            for source in (ROOT / 'assets/fonts/fallback').glob('*.ttf'):
                shutil.copyfile(source, folder / 'system' / source.name)
            remove_codepoint(folder / 'system/LiberationSans-Regular.ttf', 0x3b1)
            (folder / 'external/one.fnt').write_bytes(fnt(8, 3, 'MS Sans Serif'))
            (folder / 'external/two.fon').write_bytes(fon([fnt(8, 3, 'RasterTest', 0x200), fnt(12, 9, 'RasterTest')]))
            (folder / 'installed/found.fon').write_bytes(fon([fnt(8, 3, 'Fixedsys')]))
            bad = bytearray(fnt(8, 3, 'Broken'))
            struct.pack_into('<I', bad, 150, 0xffffffff)
            (folder / 'external/bad.fnt').write_bytes(bad)
            invalid = bytearray(fon([fnt(8, 3, 'Broken'), bytes(bad)]))
            (folder / 'external/bad.fon').write_bytes(invalid)
            flags = ['-std=c17', '-D_GNU_SOURCE', '-DW32_HOST_MODEL', '-O1', '-g',
                     '-Wall', '-Wextra', '-Werror', '-fsanitize=' + SANITIZERS, '-fno-sanitize-recover=all',
                     '-I' + str(ROOT / 'sdk/win32/include'), '-I' + str(ROOT / 'src/kernel/include'),
                     '-idirafter', str(ROOT / 'sdk/sysroot-overlay/include'), *freetype.includes()]
            renamed = ('CreateFileA', 'ReadFile', 'WriteFile', 'GetFileSize', 'SetFilePointer',
                       'CloseHandle', 'CopyFileA', 'DeleteFileA', 'LoadLibraryA', 'GetProcAddress', 'SetLastError')
            support = folder / 'support.o'
            subprocess.run(['clang', *flags, *['-D' + n + '=unused_' + n for n in renamed], '-c',
                            str(ROOT / 'tests/host/win32/gdi32/support.c'), '-o', str(support)], check=True)
            sources = [ROOT / 'sdk/win32/gdi32' / n for n in gdi32.SOURCES if n not in ('compiler.c', 'compiler.S')]
            sources += [ROOT / 'sdk/win32/gdi32/native_font.c', ROOT / 'sdk/win32/services/bytes.c',
                        ROOT / 'sdk/libfont/font.c', ROOT / 'tests/host/win32/no_environment.c', ROOT / 'apps/libdeskui/text_ttf.c', Path(__file__).with_name('fallback.c')]
            binary = folder / 'test-fallback'
            subprocess.run(['clang', *flags, *map(str, sources), str(support), str(freetype.host()),
                            '-pthread', '-o', str(binary)], check=True)
            result = subprocess.run([str(binary), str(folder)], capture_output=True, text=True, timeout=180)
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
            self.assertIn('PASS fallback native GDI symbols raster order cleanup', result.stdout)
            print(result.stdout, end='')


if __name__ == '__main__':
    unittest.main()
