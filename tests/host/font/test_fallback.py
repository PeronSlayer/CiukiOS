"""Production libfont/toolkit and GDI fallback, symbol and generated raster fonts.

Only files, registry and allocation transport are host adapters. Run sequentially
with nice -n 19. Generated fonts contain authored pixels, never Microsoft data.
"""
# SPDX-License-Identifier: MIT
import importlib.util
import hashlib
import json
import os
from pathlib import Path
import shutil
import struct
import subprocess
import sys
import tempfile
import unittest
import zlib

ROOT = Path(__file__).resolve().parents[3]
sys.path.insert(0, str(ROOT))
from sdk.freetype import build as freetype
from scripts.win32 import gdi32, rtfm_fixture

# LSan's stop-the-world scan needs ptrace, unavailable in restricted hosts.
# Keep a separate opt-in address/leak run without changing sanitizer settings.
SANITIZERS = 'address,undefined' if '--asan' in sys.argv else 'undefined'
if '--asan' in sys.argv:
    sys.argv.remove('--asan')
PREPARE = '--prepare-symbol-goldens' in sys.argv
if PREPARE:
    sys.argv.remove('--prepare-symbol-goldens')
SYMBOLS = ROOT / 'assets/fonts/fallback'
GOLDENS = Path(__file__).with_name('symbols-goldens.json')


def expected_symbols():
    rows = [line.split('\t') for line in Path(__file__).with_name('wingdings-expected.tsv').read_text().splitlines()
            if line and not line.startswith('#')]
    assert [int(row[0], 16) for row in rows] == list(range(256))
    return [(int(cp, 16), int(advance)) for _, cp, advance in rows]


def expected_webdings():
    """fx-bc-acc1 FT-6: N4384 section 6 detailed tables (independent of the annex list behind webdings-map.tsv)."""
    rows = dict(line.split('\t') for line in Path(__file__).with_name('webdings-expected.tsv').read_text().splitlines() if line)
    result = {int(byte, 16): int(cp, 16) for byte, cp in rows.items()}
    assert sorted(result) == [c for c in range(0x21, 0x100) if c != 0x7f]
    result[0x20] = 0x20
    return result


def symbol_cmap(data):
    cmap = table(data, b'cmap')
    assert struct.unpack_from('>HH', cmap) == (0, 1)
    platform, encoding, offset = struct.unpack_from('>HHI', cmap, 4)
    assert (platform, encoding) == (3, 0)
    sub = cmap[offset:]
    assert struct.unpack_from('>H', sub)[0] == 4
    n = struct.unpack_from('>H', sub, 6)[0] // 2
    actual = {}
    for i in range(n):
        end = struct.unpack_from('>H', sub, 14 + 2 * i)[0]
        start = struct.unpack_from('>H', sub, 16 + 2 * n + 2 * i)[0]
        delta = struct.unpack_from('>h', sub, 16 + 4 * n + 2 * i)[0]
        roff_at = 16 + 6 * n + 2 * i
        roff = struct.unpack_from('>H', sub, roff_at)[0]
        for cp in range(start, min(end, 0xfffe) + 1):
            glyph = struct.unpack_from('>H', sub, roff_at + roff + 2 * (cp - start))[0] if roff else cp
            if not roff or glyph:
                glyph = (glyph + delta) & 0xffff
            if glyph:
                actual[cp] = glyph
    return actual


def table(data, name):
    for i in range(struct.unpack_from('>H', data, 4)[0]):
        tag, _, offset, size = struct.unpack_from('>4sIII', data, 12 + i * 16)
        if tag == name:
            return data[offset:offset + size]
    raise AssertionError('missing sfnt table: ' + repr(name))


def png_frame(path, pixels, width, height):
    """Optional host-review PNG, with no Pillow/FontTools test dependency."""
    def chunk(tag, data):
        return struct.pack('>I', len(data)) + tag + data + struct.pack('>I', zlib.crc32(tag + data))
    rgb = bytearray()
    for y in range(height):
        rgb.append(0)
        for x in range(width):
            at = (y * width + x) * 4
            rgb.extend(pixels[at:at + 3][::-1])
    path.write_bytes(b'\x89PNG\r\n\x1a\n' + chunk(b'IHDR', struct.pack('>2I5B', width, height, 8, 2, 0, 0, 0))
                     + chunk(b'IDAT', zlib.compress(rgb)) + chunk(b'IEND', b''))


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
    def test_legacy_symbol_decoration_and_script_metrics(self):
        # Independent constants from the previous Wine TTF (cf5784b5...),
        # not from the builder's metrics input or FontTools defaults.
        os2 = table((SYMBOLS / 'wingding.ttf').read_bytes(), b'OS/2')
        self.assertEqual(struct.unpack_from('>8h', os2, 10),
                         (1331, 1433, 0, 286, 1331, 1433, 0, 983))
        self.assertEqual(struct.unpack_from('>2h', os2, 26), (102, 530))

    def test_symbol_installable_embedding_permissions(self):
        os2 = table((SYMBOLS / 'wingding.ttf').read_bytes(), b'OS/2')
        self.assertEqual(struct.unpack_from('>H', os2, 8)[0], 0)

    def test_declared_semantics_symbol_cmap_and_provenance(self):
        expected = expected_symbols()
        declared = {int(byte, 16): int(cp, 16)
                    for byte, cp, _ in (line.split('\t') for line in (SYMBOLS / 'wingdings-map.tsv').read_text().splitlines()
                                       if line and not line.startswith('#'))}
        self.assertEqual(declared, {c: cp for c, (cp, _) in enumerate(expected) if cp})
        self.assertEqual(len(declared), 222)
        record = json.loads((SYMBOLS / 'UPSTREAM.json').read_text())
        for name, digest in record['files'].items():
            self.assertEqual(hashlib.sha256((SYMBOLS / name).read_bytes()).hexdigest(), digest, name)
        self.assertIn('SIL OPEN FONT LICENSE', (SYMBOLS / 'NOTO-SYMBOLS-OFL.txt').read_text())
        self.assertIn('Copyright 2022 The Noto Project Authors', (SYMBOLS / 'NOTO-SYMBOLS-OFL.txt').read_text())
        data = (SYMBOLS / 'wingding.ttf').read_bytes()
        cmap = table(data, b'cmap')
        self.assertEqual(struct.unpack_from('>HH', cmap), (0, 1))
        platform, encoding, offset = struct.unpack_from('>HHI', cmap, 4)
        self.assertEqual((platform, encoding), (3, 0))
        sub = cmap[offset:]
        self.assertEqual(struct.unpack_from('>H', sub)[0], 4)
        n = struct.unpack_from('>H', sub, 6)[0] // 2
        actual = {}
        for i in range(n):
            end = struct.unpack_from('>H', sub, 14 + 2 * i)[0]
            start = struct.unpack_from('>H', sub, 16 + 2 * n + 2 * i)[0]
            delta = struct.unpack_from('>h', sub, 16 + 4 * n + 2 * i)[0]
            roff_at = 16 + 6 * n + 2 * i
            roff = struct.unpack_from('>H', sub, roff_at)[0]
            for cp in range(start, min(end, 0xfffe) + 1):
                glyph = struct.unpack_from('>H', sub, roff_at + roff + 2 * (cp - start))[0] if roff else cp
                if not roff or glyph:
                    glyph = (glyph + delta) & 0xffff
                if glyph:
                    actual[cp] = glyph
        self.assertEqual(set(actual), {0xf000 + c for c in declared})
        self.assertEqual(len(set(actual.values())), 222)
        self.assertEqual(struct.unpack_from('>H', table(data, b'maxp'), 4)[0], 223)
        self.assertEqual(struct.unpack_from('>H', table(data, b'head'), 18)[0], 2048)
        self.assertEqual(struct.unpack_from('>hhhH', table(data, b'hhea'), 4), (1837, -357, 0, 2186))
        hmtx = table(data, b'hmtx')
        for c, (_, advance) in enumerate(expected):
            if advance:
                self.assertEqual(struct.unpack_from('>H', hmtx, actual[0xf000 + c] * 4)[0], advance)
        os2 = table(data, b'OS/2')
        self.assertEqual(os2[32], 5)  # decorative PANOSE
        self.assertEqual(struct.unpack_from('>I', os2, 78)[0], 0x80000000)
        name = table(data, b'name')
        for i in range(struct.unpack_from('>H', name, 2)[0]):
            self.assertEqual(struct.unpack_from('>HH', name, 6 + i * 12), (3, 0))

    def test_webdings_semantics_symbol_cmap_and_provenance(self):
        """fx-bc-acc1 FT-6: the OFL Webdings replacement: N4384 identities, symbol cmap, names, licences."""
        expected = expected_webdings()
        declared = {int(byte, 16): int(cp, 16)
                    for byte, cp, _ in (line.split('\t') for line in (SYMBOLS / 'webdings-map.tsv').read_text().splitlines()
                                       if line and not line.startswith('#'))}
        self.assertEqual(declared, expected)
        self.assertEqual(len(declared), 223)
        record = json.loads((SYMBOLS / 'UPSTREAM.json').read_text())
        for name in ('webdings.ttf', 'webdings-map.tsv', 'build_webdings.py', 'NotoSansMath.source', 'NOTO-MATH-OFL.txt'):
            self.assertEqual(hashlib.sha256((SYMBOLS / name).read_bytes()).hexdigest(), record['files'][name], name)
        self.assertIn('SIL OPEN FONT LICENSE', (SYMBOLS / 'NOTO-MATH-OFL.txt').read_text())
        data = (SYMBOLS / 'webdings.ttf').read_bytes()
        actual = symbol_cmap(data)
        self.assertEqual(set(actual), {0xf000 + c for c in declared})
        self.assertEqual(len(set(actual.values())), 223)
        self.assertEqual(struct.unpack_from('>H', table(data, b'maxp'), 4)[0], 224)
        self.assertEqual(struct.unpack_from('>H', table(data, b'head'), 18)[0], 2048)
        os2 = table(data, b'OS/2')
        self.assertEqual(os2[32], 5)
        self.assertEqual(struct.unpack_from('>I', os2, 78)[0], 0x80000000)   # symbol code page
        self.assertEqual(struct.unpack_from('>H', os2, 8)[0], 0)              # installable embedding
        name = table(data, b'name')
        count, strings = struct.unpack_from('>HH', name, 2)
        family = None
        for i in range(count):
            platform, encoding, _, name_id, length, offset = struct.unpack_from('>6H', name, 6 + i * 12)
            self.assertEqual((platform, encoding), (3, 0))
            if name_id == 1:
                family = name[strings + offset:strings + offset + length].decode('utf-16-be')
        self.assertEqual(family, 'Webdings')
        # Every identity appears in an OFL input: no outline is ever substituted (build_webdings.py raises).

    def test_production_native_gdi_symbols_rasters_order_and_cleanup(self):
        out = ROOT / 'build/host/font-fallback'
        out.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(dir=out) as temp:
            folder = Path(temp)
            expected = expected_symbols()
            webdings = expected_webdings()
            (folder / 'symbols_expected.h').write_text(
                'static const unsigned wingdings_unicode[256] = {'
                + ','.join(str(cp) for cp, _ in expected) + '};\n'
                + 'static const int wingdings_advance[256] = {'
                + ','.join(str(advance) for _, advance in expected) + '};\n'
                + 'static const unsigned webdings_unicode[256] = {'
                + ','.join(str(webdings.get(c, 0)) for c in range(256)) + '};\n')
            for name in ('system', 'installed', 'external'):
                (folder / name).mkdir()
            (folder / 'rtfm_fonts_samples.h').write_text(rtfm_fixture.header('fonts'))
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
            flags = ['-std=c17', '-D_GNU_SOURCE', '-DW32_HOST_MODEL', '-DRTFM_SAMPLES="rtfm_fonts_samples.h"', '-O1', '-g',
                     '-Wall', '-Wextra', '-Werror', '-fsanitize=' + SANITIZERS, '-fno-sanitize-recover=all',
                     '-I' + str(ROOT / 'sdk/win32/include'), '-I' + str(ROOT / 'src/kernel/include'),
                     '-I' + str(folder),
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
            samples = {}
            for line in result.stdout.splitlines():
                if line.startswith('SYMBOL_BITMAP '):
                    _, code, size, *metrics = line.split()
                    name = f'symbol-{code}-{size}'
                    samples[name] = {'metrics': list(map(int, metrics)),
                                     'sha256': hashlib.sha256((folder / (name + '.bin')).read_bytes()).hexdigest()}
            self.assertEqual(len(samples), 42)
            frame = (folder / 'semantic-document.bin').read_bytes()
            self.assertEqual(len(frame), 384 * 224 * 4)
            samples['semantic-document'] = {'sha256': hashlib.sha256(frame).hexdigest()}
            if PREPARE:
                GOLDENS.write_text(json.dumps(samples, indent=2, sort_keys=True) + '\n')
            self.assertEqual(samples, json.loads(GOLDENS.read_text()))
            if os.environ.get('CIUKI_SYMBOL_REVIEW'):
                png_frame(Path(os.environ['CIUKI_SYMBOL_REVIEW']), frame, 384, 224)
            print('\n'.join(line for line in result.stdout.splitlines() if not line.startswith('SYMBOL_BITMAP ')))


if __name__ == '__main__':
    unittest.main()
