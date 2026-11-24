"""fx-rtfm round 2: the Win32 fixtures of the area self-test's XF-1..XF-4 and CD-8 checks
(scripts/win32/rtfm_fixture.py, src/probes/win32_rtfm/exercise.c, docs/design/area-selftest.md section 10).

The fixtures are built with the production Win32 toolchain; every import is a stdcall of the pinned Wine 10.0
.spec width and is defined by the production DLL source (or is a qualified Wine upper DLL export). The sample
files they write at run time are read back here with independent readers: Pillow for BMP, ICO, CUR and PNG, a
small SMF reader written from the MIDI Association specification, and, for AVI, the production
sdk/win32/codecs/avi.c built natively (as tests/host/win32/codecs/test_codecs.py does) driven with the exact
expectations the fixture embeds."""
# SPDX-License-Identifier: LGPL-2.1-or-later
import ctypes as C
import io
import json
from pathlib import Path
import re
import struct
import subprocess
import sys
import unittest
ROOT = Path(__file__).resolve().parents[3]
if str(ROOT) not in sys.path:
    sys.path.insert(0, str(ROOT))
from scripts.win32 import rtfm_fixture as R  # noqa: E402

OUT = ROOT / 'build/host/win32/rtfm'


class RtfmFixtures(unittest.TestCase):
    def test_interactive_fixture_verdicts(self):
        from tests.host.test_area_selftest import build
        source=ROOT / 'tests/host/areatest/runtime_fixture_test.c'
        for mode,missing in ((11,range(6)),(12,range(4)),(13,range(2)),(15,range(5))):
            binary=build(f'areatest_runtime_{mode}',[source],[f'-DRTFM_MODE={mode}', '-Wno-unused-variable'])
            for failure in missing:
                result=subprocess.run([str(binary),str(failure)],capture_output=True,text=True,timeout=30)
                self.assertEqual(result.returncode,0,result.stdout+result.stderr)

    def test_winsock_fixture_verdicts(self):
        from tests.host.test_area_selftest import build
        binary = build('areatest_winsock_fixture_test', [ROOT / 'tests/host/areatest/winsock_fixture_test.c'])
        result = subprocess.run([str(binary)], capture_output=True, text=True, timeout=30)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertIn('PASS areatest Winsock fixture verdicts and cleanup', result.stdout)

    def test_winsock_dynamic_import_widths(self):
        from scripts.win32 import stub_signatures
        code = (ROOT / 'src/probes/win32_rtfm/cxrtstnw.inc').read_text()
        names = re.findall(r'X\(\w+,(\w+),\([^\n]+\),(\d+)\)', code)
        self.assertEqual(len(names), 16)
        for dll in ('wsock32.dll', 'ws2_32.dll'):
            for name, width in names:
                signature = stub_signatures.signature(dll, name)
                self.assertIsNotNone(signature, (dll, name))
                self.assertEqual((signature['calling'], sum(signature['widths'])), ('stdcall', int(width)), (dll, name))

    def test_raster_sample(self):
        """Read the NE directory and FNT column bitmap independently of the generator."""
        data = R.raster_font()
        ne = struct.unpack_from('<I', data, 60)[0]
        self.assertEqual(data[ne:ne + 2], b'NE')
        resources = ne + struct.unpack_from('<H', data, ne + 36)[0]
        shift, kind, count = struct.unpack_from('<HHH', data, resources)
        self.assertEqual((shift, kind, count), (0, 0x8008, 1))
        off, size = struct.unpack_from('<HH', data, resources + 10)
        fnt = data[off:off + size]
        self.assertEqual(struct.unpack_from('<HI', fnt), (0x200, len(fnt)))
        self.assertEqual(struct.unpack_from('<HH', fnt, 86), (3, 8))
        self.assertEqual(fnt[95:97], b'AB')
        face = struct.unpack_from('<I', fnt, 105)[0]
        self.assertEqual(fnt[face:].split(b'\0')[0], b'CiukiAreaRaster')
        for i in range(2):
            width, bits = struct.unpack_from('<HH', fnt, 118 + i * 4)
            self.assertEqual(width, 3)
            for y in range(8):
                for x in range(3):
                    ink = x == 0 or y == 0 if i == 0 else x == y % 3
                    self.assertEqual(bool(fnt[bits + y] & (0x80 >> x)), ink, (i, x, y))

    def test_build_and_imports(self):
        from scripts.win32 import stub_signatures
        sources = ''.join(p.read_text(errors='replace') for p in (ROOT / 'sdk/win32').rglob('*.c'))
        upper = json.loads((ROOT / 'config/wine-upper.json').read_text())
        # Both merged lanes originally assigned mode 7. Building a PE is
        # insufficient: it can silently build the other lane's run() branch.
        self.assertEqual(len(set(R.MODES.values())), len(R.MODES))
        required = {
            'codecs': {'msacm32', 'msvfw32'},
            'winsock': {'kernel32'},
            'fonts': {'gdi32'},
            'cliptext': {'user32'},
            'mdi': {'user32'},
            'tray': {'user32','shell32'},
            'multiclip': {'user32','gdi32','kernel32'},
        }
        seen = set()
        for mode in R.MODES:
            image, table = R.build_one(mode, OUT)
            self.assertTrue(required.get(mode, set()) <= table.keys(), (mode, table))
            if mode == 'cliptext':
                self.assertIn('SendMessageA@16', table['user32'])
                self.assertNotIn('msacm32', table)
            raw = image.read_bytes()
            pe = int.from_bytes(raw[60:64], 'little')
            self.assertEqual(raw[pe:pe + 4], b'PE\0\0')
            self.assertEqual(int.from_bytes(raw[pe + 24 + 68:pe + 24 + 70], 'little'),
                             3 if mode == 'console' else 2, mode)
            for dll, names in table.items():
                for entry in names:
                    name, _, width = entry.partition('@')
                    sig = stub_signatures.signature(dll + '.dll', name)
                    self.assertIsNotNone(sig, entry)
                    self.assertEqual((sig['calling'], sum(sig['widths'])),
                                     ('stdcall', int(width)) if width else ('cdecl', 24), f'{dll}!{entry}')
                    if not width:
                        self.assertEqual(name, 'ICDecompress')
                    if dll == 'comdlg32':   # the pinned Wine 10.0 COMDLG32 PE (config/wine-upper.json)
                        self.assertIn('comdlg32.dll', json.dumps(upper))
                    else:
                        prefix = r'W32API\s+\**' if width else r'int32_t\s+'
                        definition = (r'COLOR_ACCESS\(' + name[3:] + r',' if name in ('SetBkColor', 'SetTextColor')
                                      else prefix + re.escape(name) + r'\s*\(')
                        self.assertTrue(re.search(definition, sources), f'{dll}!{name} not defined')
                    seen.add(name)
        self.assertTrue({'LoadImageA', 'GetIconInfo', 'mciSendStringA', 'AVIStreamRead', 'GetOpenFileNameA', 'GetSaveFileNameA'} <= seen)
        # the icons fixture carries its RT_ICON/RT_GROUP_ICON images and the RT_CURSOR twin of the CUR file
        listing = subprocess.run(['llvm-readobj', '--coff-resources', str(OUT / 'rtfm-icons.exe')], check=True,
                                 capture_output=True, text=True).stdout
        for kind in ('Type: ICON (ID 3)', 'Type: GROUP_ICON (ID 14)', 'Type: CURSOR (ID 1)', 'Type: GROUP_CURSOR (ID 12)'):
            self.assertIn(kind, listing)
        for rid in ('(ID 100)', '(ID 101)', '(ID 102)', '(ID 103)', '(ID 200)'):
            self.assertIn(rid, listing)

    def test_bitmap_samples(self):
        """XF-1: Pillow decodes CORE 24/4 bpp, RLE8, RLE4 and the bfOffBits gap to the pixels the fixture checks."""
        from PIL import Image
        samples = R.bitmaps()
        self.assertEqual([s[0] for s in samples], ['core24.bmp', 'core4.bmp', 'rle8.bmp', 'rle4.bmp', 'offbits.bmp'])
        for name, data, width, height, pixels in samples:
            self.assertEqual(struct.unpack_from('<I', data, 14)[0], 12 if name.startswith('core') else 40, name)
            image = Image.open(io.BytesIO(data))
            image.load()
            self.assertEqual(image.size, (width, height), name)
            rgb = image.convert('RGB')
            for x, y, color in pixels:
                self.assertEqual(rgb.getpixel((x, y)), color, f'{name} ({x},{y})')
            self.assertGreaterEqual(len(pixels), width * height - 2, name)
        compression = {name: struct.unpack_from('<I', data, 30)[0] for name, data, *_ in samples if not name.startswith('core')}
        self.assertEqual(compression, {'rle8.bmp': 1, 'rle4.bmp': 2, 'offbits.bmp': 0})
        gap = samples[4][1]
        self.assertEqual(struct.unpack_from('<I', gap, 10)[0], 14 + 40 + 20)

    def test_icon_samples(self):
        """XF-2: every icon layout decodes (Pillow) to an opaque left half of the expected colour and a transparent
        right half; the cursor's hotspot is in its directory entry."""
        from PIL import Image
        resources, (name, data, hotspot) = R.icons()
        headers = []
        for icon, raw, color in resources:
            kind, count = struct.unpack_from('<HH', raw, 2)
            self.assertEqual((kind, count), (1, 1), icon)
            offset = struct.unpack_from('<I', raw, 6 + 12)[0]
            headers.append(raw[offset:offset + 8] if raw[offset:offset + 4] == b'\x89PNG' else struct.unpack_from('<IIIHHI', raw, offset))
            image = Image.open(io.BytesIO(raw))
            image.size = (32, 32)
            rgba = image.convert('RGBA')
            for y in (2, 16, 30):
                self.assertEqual(rgba.getpixel((4, y))[:3], color, f'{icon} left {y}')
                self.assertEqual(rgba.getpixel((4, y))[3], 255, icon)
                self.assertEqual(rgba.getpixel((28, y))[3], 0, f'{icon} right {y}')
        self.assertEqual(headers[0][0], 40); self.assertEqual(headers[0][4], 32)                       # 32 bpp BI_RGB alpha
        self.assertEqual((headers[1][0], headers[1][4], headers[1][5]), (40, 16, 3))                     # 16 bpp BI_BITFIELDS
        self.assertEqual((headers[2][0], headers[2][5]), (124, 3))                                       # BITMAPV5HEADER
        self.assertEqual(headers[3][:4], b'\x89PNG')                                                     # PNG entry
        self.assertEqual(struct.unpack_from('<HH', data, 2), (2, 1))                                     # CUR, one image
        self.assertEqual(struct.unpack_from('<HH', data, 6 + 4), hotspot)
        image = Image.open(io.BytesIO(data))
        rgba = image.convert('RGBA')
        self.assertEqual(rgba.size, (32, 32))
        self.assertEqual(rgba.getpixel((4, 16)), (255, 255, 255, 255))
        self.assertEqual(rgba.getpixel((28, 16))[3], 0)

    def test_icon_file_sample(self):
        """fx-rtfm round 3, XF-2: the stand-alone .ico decodes (Pillow) at each of its three sizes to an opaque left
        half of its colour, and each case's colour is the entry Wine 10.0 CURSORICON_FindBestIcon picks (closest size,
        the first on a tie; all 32 bpp; cx = cy = 0 without LR_DEFAULTSIZE: the first entry)."""
        from PIL import IcoImagePlugin
        name, data, cases = R.icon_file()
        self.assertEqual(name, 'multi.ico')
        kind, count = struct.unpack_from('<HH', data, 2)
        self.assertEqual((kind, count), (1, 3))
        entries = []
        for k in range(count):
            w, h, _, _, planes, bits, size, offset = struct.unpack_from('<BBBBHHII', data, 6 + 16 * k)
            self.assertLessEqual(offset + size, len(data))
            self.assertEqual(struct.unpack_from('<IiiHH', data, offset)[0:5:4], (40, 32))
            ico = IcoImagePlugin.IcoFile(io.BytesIO(data))
            rgba = ico.getimage((w, h)).convert('RGBA')
            entries.append((w, h, rgba.getpixel((w // 8, h // 2))[:3]))
            self.assertEqual(rgba.getpixel((w // 8, h // 2))[3], 255)
            self.assertEqual(rgba.getpixel((w - 2, h // 2))[3], 0)
        self.assertEqual([e[:2] for e in entries], [(48, 48), (16, 16), (32, 32)])

        def best(cx, cy):
            if not cx and not cy:
                return 0
            diffs = [abs(cx - w) + abs(cy - h) for w, h, _ in entries]
            return diffs.index(min(diffs))

        for cx, cy, color in cases:
            self.assertEqual(entries[best(cx, cy)][2], color, (cx, cy))
        self.assertEqual(len({c for *_, c in cases}), 3)   # every entry is chosen by some case

    def test_midi_sample(self):
        """XF-3: a type 2 file of two independent songs: 250 ms (its own tempo) and 500 ms (tempo reset to
        500000 us per quarter note at the song start), no Note On, so playing it is silent."""
        data, songs = R.smf_type2()
        self.assertEqual(data[:4], b'MThd')
        length, form, tracks, division = struct.unpack_from('>IHHH', data, 4)
        self.assertEqual((length, form, tracks, division), (6, 2, 2, 96))
        at, lengths = 14, []
        for _ in range(tracks):
            self.assertEqual(data[at:at + 4], b'MTrk')
            size = struct.unpack_from('>I', data, at + 4)[0]
            track, at = data[at + 8:at + 8 + size], at + 8 + size
            i, tick, tempo, ms, status = 0, 0, 500000, 0.0, 0
            while i < len(track):
                delta = 0
                while True:
                    delta = (delta << 7) | (track[i] & 127)
                    i += 1
                    if not track[i - 1] & 128:
                        break
                ms += delta * tempo / division / 1000
                tick += delta
                byte = track[i]
                if byte == 0xFF:
                    kind, n = track[i + 1], track[i + 2]
                    if kind == 0x51:
                        tempo = int.from_bytes(track[i + 3:i + 6], 'big')
                    i += 3 + n
                    if kind == 0x2F:
                        break
                    continue
                if byte & 0x80:
                    status, i = byte, i + 1
                self.assertNotEqual(status & 0xF0, 0x90, 'a Note On would be heard')
                i += 1 if status & 0xF0 in (0xC0, 0xD0) else 2
            self.assertEqual(i, len(track))
            lengths.append(round(ms))
        self.assertEqual(at, len(data))
        self.assertEqual(lengths, songs)
        self.assertEqual(songs, [250, 500])

    def test_avi_samples_production_reader(self):
        """XF-4: the four layouts open in the production avi.c with the stream count, lengths and chunk bytes the
        fixture checks on the image."""
        OUT.mkdir(parents=True, exist_ok=True)
        units = ('adpcm.c', 'pcm.c', 'video.c', 'acm.c', 'acmenum.c', 'vcm.c', 'avi.c', 'active_movie.c')
        sources = [str(ROOT / 'sdk/win32/codecs' / u) for u in units] + [str(ROOT / 'tests/host/win32/codecs/host.c')]
        library = OUT / 'avi-native.so'
        subprocess.run(['clang', '-std=c17', '-O1', '-g', '-Wall', '-Wextra', '-Werror', '-DW32_HOST_MODEL',
                        '-I' + str(ROOT / 'sdk/win32/include'), '-I' + str(ROOT / 'sdk/win32/codecs'), '-shared', '-fPIC',
                        *sources, '-o', str(library)], check=True)
        lib = C.CDLL(str(library))
        P = C.c_void_p
        for name, restype, args in (('test_file', None, [P, C.c_uint32]), ('AVIFileOpenA', C.c_int32, [C.POINTER(P), C.c_char_p, C.c_uint32, P]),
                                    ('AVIFileInfoA', C.c_int32, [P, P, C.c_int32]), ('AVIFileGetStream', C.c_int32, [P, C.POINTER(P), C.c_uint32, C.c_int32]),
                                    ('AVIStreamLength', C.c_int32, [P]), ('AVIFileRelease', C.c_uint32, [P]), ('AVIStreamRelease', C.c_uint32, [P]),
                                    ('AVIStreamRead', C.c_int32, [P, C.c_int32, C.c_int32, P, C.c_int32, C.POINTER(C.c_int32), C.POINTER(C.c_int32)])):
            function = getattr(lib, name)
            function.restype, function.argtypes = restype, args
        layouts = R.avi_layouts()
        self.assertEqual([n for n, *_ in layouts], ['recidx.avi', 'opendml.avi', 'streams.avi', 'oddtail.avi'])
        self.assertIn(b'AVIX', layouts[1][1])
        for name, data, lengths, reads in layouts:
            source = C.create_string_buffer(data, len(data))
            lib.test_file(source, len(data))
            file = P()
            self.assertEqual(lib.AVIFileOpenA(C.byref(file), b'layout.avi', 0, None), 0, name)
            try:
                info = C.create_string_buffer(108)
                self.assertEqual(lib.AVIFileInfoA(file, info, 108), 0)
                self.assertEqual(struct.unpack_from('<I', info.raw, 12)[0], len(lengths), name)
                for number, expected in enumerate(lengths):
                    stream = P()
                    self.assertEqual(lib.AVIFileGetStream(file, C.byref(stream), 0, number), 0)
                    try:
                        self.assertEqual(lib.AVIStreamLength(stream), expected, f'{name} stream {number}')
                        for s, position, count, payload in reads:
                            if s != number:
                                continue
                            got, nb, ns = C.create_string_buffer(64), C.c_int32(), C.c_int32()
                            self.assertEqual(lib.AVIStreamRead(stream, position, count, got, 64, C.byref(nb), C.byref(ns)), 0)
                            self.assertEqual(got.raw[:nb.value], payload, f'{name} {number}:{position}')
                    finally:
                        lib.AVIStreamRelease(stream)
            finally:
                lib.AVIFileRelease(file)
        # the fixture's read records hold a byte count and a 16-bit position
        self.assertTrue(all(len(p) < 64 and pos < 65536 for _, _, _, reads in layouts for _, pos, _, p in reads))

    def test_staged_and_checked(self):
        """builtins.py stages the five fixtures in /System/Win32/Fixtures; the manifest runs each as a win32 check
        whose verdict is the exit record, and the source keeps the scratch folder to itself."""
        builtins = (ROOT / 'scripts/win32/builtins.py').read_text()
        self.assertIn('from scripts.win32 import rtfm_fixture', builtins)
        self.assertIn("rtfm_fixture.build(ROOT/'build/host/win32/rtfm')", builtins)
        manifest = (ROOT / 'config/area-selftest.lst').read_text()
        for check, row, mode in (('xf.bitmaps', 'XF-1', 'bitmaps'), ('xf.icons', 'XF-2', 'icons'), ('xf.midi', 'XF-3', 'midi'),
                                 ('xf.avi', 'XF-4', 'avi'), ('cd.filedlg', 'CD-8', 'filedlg')):
            line = next(l for l in manifest.splitlines() if l.startswith(f'check {check} '))
            self.assertIn(f'kind=win32 ', line)
            self.assertIn(f'program=/System/Win32/Fixtures/rtfm-{mode}.exe ', line)
            self.assertIn('expect="[win32] exit pid=%PID% code=00000000 reason=normal "', line)
            self.assertIn('reject="[win32] exit pid=%PID% *reason=crash"', line)
            self.assertIn(row, line.rsplit('rows=', 1)[1].split(','), line)
        # fx-t23verify: rtfm-edit.exe is typed into by the ui check input.backspace (opened through the shell); its
        # imports are checked above with the others
        line = next(l for l in manifest.splitlines() if l.startswith('check input.backspace '))
        self.assertIn('open:shell-open /System/Win32/Fixtures/rtfm-edit.exe;', line)
        self.assertIn('expect="[win32] exit pid=%PID% code=00000000 reason=normal "', line)
        self.assertIn("'edit': 6", (ROOT / 'scripts/win32/rtfm_fixture.py').read_text())
        source = R.SOURCE.read_text()
        self.assertIn('scratch_remove();', source)
        self.assertEqual(source.count('CreateFileA(path, 0x40000000u, 0, 0, 1 /* CREATE_NEW */'), 1)   # never overwrites


if __name__ == '__main__':
    unittest.main()
