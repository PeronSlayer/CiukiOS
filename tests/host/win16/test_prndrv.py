"""fx-pointprint c28: the Win16 printer-driver host (sdk/win16/host/prndrv.c) with an authored Windows 3.1 printer
driver (tests/host/win16/apps/testprn.c) built by the pinned Open Watcom 1.9, executed on the production Win16 host
through the libx86emu guest CPU (x86run.c). Skipped when the Watcom installer is absent."""
import os
import re
import shutil
import struct
import subprocess
import unittest
from pathlib import Path
from tests.host.win16 import app_fixtures

ROOT = Path(__file__).resolve().parents[3]
OUT = ROOT / 'build/host/win16/prndrv'
APPS = ROOT / 'tests/host/win16/apps'
LOG_LIMIT = 256 * 1024


def build_driver(tools, name='testprn', exports=None, imports='', output=None):
    """An authored printer driver: a small-model Windows 3.x NE library (wcc -ms -zu -bd, SS != DS as a driver runs on its
    caller's stack), linked with Watcom's LibEntry, the DDI entries at the DDK ordinals and GDI's imports. `output` names the
    file (and so the module) when it is not <NAME>.DRV."""
    OUT.mkdir(parents=True, exist_ok=True)
    environment = dict(app_fixtures.env(), WATCOM=str(tools), INCLUDE=f"{tools / 'h'}:{tools / 'h/win'}",
                       PATH=f"{tools / 'binl'}:{os.environ['PATH']}")
    obj, drv = OUT / f'{name}.obj', OUT / (output or f'{name.upper()}.DRV')
    subprocess.run(['nice', '-n', '19', str(tools / 'binl/wcc'), '-q', '-ms', '-zu', '-bd', '-zc', '-s', '-bt=windows',
                    '-wx', '-we', str(APPS / f'{name}.c'), f'-fo={obj}'], cwd=OUT, env=environment, check=True, timeout=120)
    directives = OUT / f'{name}.lnk'
    directives.write_text(
        'system windows dll initglobal\n'
        f'name {drv}\nfile {obj}\nlibfile {tools / "lib286/win/libentry.obj"}\n'
        'option quiet, oneautodata, heapsize=1K\n'
        f'export {exports or "ColorInfo.2, Control.3, Disable.4, Enable.5, Output.8, RealizeObject.10, ExtTextOut.14, StretchDIBits.28"}'
        ', WEP.400 RESIDENT\n'
        'import OpenJob GDI.240\nimport WriteSpool GDI.241\nimport CloseJob GDI.243\nimport DeleteJob GDI.244\n'
        'import StartSpoolPage GDI.246\nimport EndSpoolPage GDI.247\n' + imports)
    subprocess.run(['nice', '-n', '19', str(tools / 'binl/wlink'), f'@{directives}'], cwd=OUT, env=environment,
                   check=True, timeout=120, capture_output=True)
    return drv


# fx-pointprint c29: TESTBAND.DRV, the banding raster driver that draws through GDI's brute functions (GDI.155, 201-215).
BAND_EXPORTS = ('BitBlt.1, ColorInfo.2, Control.3, Disable.4, Enable.5, Output.8, RealizeObject.10, ExtTextOut.14, '
                'ExtDeviceMode.90, DeviceCapabilities.91, EnumCallback.401, EnumFace.402')
BAND_IMPORTS = ''.join(f'import {name} GDI.{ordinal}\n' for name, ordinal in (
    ('QueryAbort', 155), ('dmBitBlt', 201), ('dmColorInfo', 202), ('dmEnumObj', 207), ('dmOutput', 208), ('dmPixel', 209),
    ('dmRealizeObject', 210), ('dmStrBlt', 211), ('dmScanLR', 212), ('dmExtTextOut', 214), ('dmGetCharWidth', 215),
    # fx-pointprint c30: GDI's TrueType engine.
    ('EngineEnumerateFont', 300), ('EngineDeleteFont', 301), ('EngineRealizeFont', 302), ('EngineGetCharWidth', 303),
    ('EngineSetFontContext', 304), ('EngineGetGlyphBmp', 305),
    # fx-pointprint c31: GetFontData and EngineGetCharWidthStr (the outline data and widths Windows 9x GDI gives drivers).
    ('GetFontData', 311), ('EngineGetCharWidthStr', 316)))


_BINARY = []


def host_binary():
    """The production Win16 host and prndrv.c with the libx86emu guest CPU, ASan+UBSan (built once per run)."""
    if _BINARY:
        return _BINARY[0]
    OUT.mkdir(parents=True, exist_ok=True)
    sources = [ROOT / 'tests/host/win16/prndrv_host_test.c', ROOT / 'tests/host/win16/x86run.c',
               ROOT / 'tests/host/dosvm_guest_cpu.c', ROOT / 'tests/host/win16/ui_host_endpoints.c',
               *sorted((ROOT / 'sdk/win16/host').glob('*.c')), *sorted((ROOT / 'sdk/win16/ui').glob('*.c')),
               *sorted((ROOT / 'sdk/win16/rt').glob('*.c')), ROOT / 'sdk/win16/ne/ne.c']
    sources = [s for s in sources if s.name not in ('platform.c', 'main.c')]
    binary = OUT / 'prndrv_host_test'
    subprocess.run(['nice', '-n', '19', 'clang', '-std=c17', '-O1', '-g', '-DW32_HOST_MODEL', '-Wall', '-Wextra',
                    '-Werror', '-Wno-unused-parameter', '-fsanitize=address,undefined', '-fno-sanitize-recover=all',
                    '-I' + str(ROOT / 'sdk/win32/include'), '-I' + str(ROOT / 'src/kernel/include'),
                    '-I' + str(ROOT / 'sdk/win16/rt'), *map(str, sources), '-lx86emu', '-o', str(binary)],
                   check=True, timeout=900)
    _BINARY.append(binary)
    return binary


# fx-pointprint c31: the owner's Windows 98 SE media (third_party/mswin98se/Win98SE.iso; its CABs extracted by the lead to
# build/win98se/cabs of the main checkout; ignored, read-only, never committed or redistributed). The files a qualification
# run needs are extracted from BASE4.CAB into build/host/win16/prndrv/original (ignored) and deleted afterwards.
ORIGINAL_FILES = ('pscript.drv', 'pscript.ini', 'apple380.spd', 'hp4m_v4.spd', 'fonts.mfm', 'iconlib.dll', 'unidrv.dll',
                  'hppcl5ms.drv', 'hppcl.drv', 'hpdskjet.drv', 'dibeng.dll',
                  # fx-pointprint c32: more Unidrv minidrivers (dot matrix, a bubble-jet) for the builtin DIB engine
                  'epson9.drv', 'epson24.drv', 'proprint.drv', 'canon330.drv')


def media_cabs():
    """The Windows 98 SE CAB directory: CIUKI_W98SE_CABS, this tree's build/win98se/cabs, or the main checkout's."""
    candidates = [os.environ.get('CIUKI_W98SE_CABS'), ROOT / 'build/win98se/cabs']
    try:
        common = subprocess.run(['git', '-C', str(ROOT), 'rev-parse', '--path-format=absolute', '--git-common-dir'],
                                capture_output=True, text=True, timeout=30).stdout.strip()
        if common:
            candidates.append(Path(common).parent / 'build/win98se/cabs')
    except (OSError, subprocess.SubprocessError):
        pass
    for c in candidates:
        if c and (Path(c) / 'BASE4.CAB').is_file():
            return Path(c)
    return None


# fx-pointprint c32: an independent reading of a TrueType file for the FD_QUERY_OUTLINE check (TrueType reference: 'cmap'
# format 4 (3,1), 'head', 'maxp', 'loca', 'glyf' simple and composite glyphs), and the GGO_NATIVE records the engine must
# give: one TTPOLYGONHEADER per contour from its first on-curve point, TT_PRIM_LINE runs of on-curve points, TT_PRIM_QSPLINE
# runs of control points ending on the next on-curve point, back to the start; FIXED 16.16 at `ppem`, rounded half up.
LIBERATION_SANS = ROOT / 'assets/fonts/liberation/LiberationSans-Regular.ttf'
CP1252 = {0x80: 0x20ac, 0x82: 0x201a, 0x83: 0x0192, 0x84: 0x201e, 0x85: 0x2026, 0x86: 0x2020, 0x87: 0x2021, 0x88: 0x02c6,
          0x89: 0x2030, 0x8a: 0x0160, 0x8b: 0x2039, 0x8c: 0x0152, 0x8e: 0x017d, 0x91: 0x2018, 0x92: 0x2019, 0x93: 0x201c,
          0x94: 0x201d, 0x95: 0x2022, 0x96: 0x2013, 0x97: 0x2014, 0x98: 0x02dc, 0x99: 0x2122, 0x9a: 0x0161, 0x9b: 0x203a,
          0x9c: 0x0153, 0x9e: 0x017e, 0x9f: 0x0178}


class TrueTypeOracle:
    def __init__(self, data):
        self.data = data
        count = struct.unpack_from('>H', data, 4)[0]
        self.tables = {data[12 + 16 * k:16 + 16 * k].decode('latin-1'): struct.unpack_from('>II', data, 20 + 16 * k)
                       for k in range(count)}
        head = self.table('head')
        self.upem, self.long_loca = struct.unpack_from('>H', head, 18)[0], struct.unpack_from('>h', head, 50)[0] != 0

    def table(self, tag):
        offset, length = self.tables[tag]
        return self.data[offset:offset + length]

    def glyph_of(self, code):
        cmap = self.table('cmap')
        for k in range(struct.unpack_from('>H', cmap, 2)[0]):
            platform, encoding, offset = struct.unpack_from('>HHI', cmap, 4 + 8 * k)
            if (platform, encoding) == (3, 1) and struct.unpack_from('>H', cmap, offset)[0] == 4:
                segments = struct.unpack_from('>H', cmap, offset + 6)[0] // 2
                ends = struct.unpack_from(f'>{segments}H', cmap, offset + 14)
                starts = struct.unpack_from(f'>{segments}H', cmap, offset + 16 + 2 * segments)
                deltas = struct.unpack_from(f'>{segments}h', cmap, offset + 16 + 4 * segments)
                ranges_at = offset + 16 + 6 * segments
                for i in range(segments):
                    if code <= ends[i]:
                        if code < starts[i]:
                            return 0
                        r = struct.unpack_from('>H', cmap, ranges_at + 2 * i)[0]
                        if not r:
                            return (code + deltas[i]) & 0xffff
                        g = struct.unpack_from('>H', cmap, ranges_at + 2 * i + r + 2 * (code - starts[i]))[0]
                        return (g + deltas[i]) & 0xffff if g else 0
        return 0

    def points(self, g, m=(0x4000, 0, 0, 0x4000, 0, 0)):
        loca = self.table('loca')
        if self.long_loca:
            start, end = struct.unpack_from('>II', loca, 4 * g)
        else:
            start, end = (2 * v for v in struct.unpack_from('>HH', loca, 2 * g))
        if start == end:
            return [], []
        glyf = self.table('glyf')[start:end]
        contours = struct.unpack_from('>h', glyf, 0)[0]
        if contours >= 0:
            ends = list(struct.unpack_from(f'>{contours}H', glyf, 10))
            at = 10 + 2 * contours
            at += 2 + struct.unpack_from('>H', glyf, at)[0]
            total = ends[-1] + 1 if ends else 0
            flags = []
            while len(flags) < total:
                f = glyf[at]
                at += 1
                repeat = 0
                if f & 8:
                    repeat = glyf[at]
                    at += 1
                flags += [f] * (repeat + 1)
            coordinates = []
            for short, same in ((2, 16), (4, 32)):
                v, values = 0, []
                for f in flags:
                    if f & short:
                        v += glyf[at] if f & same else -glyf[at]
                        at += 1
                    elif not f & same:
                        v += struct.unpack_from('>h', glyf, at)[0]
                        at += 2
                    values.append(v)
                coordinates.append(values)
            pts = [(((x * m[0] + y * m[2]) >> 14) + m[4], ((x * m[1] + y * m[3]) >> 14) + m[5], f & 1)
                   for x, y, f in zip(*coordinates, flags)]
            return pts, ends
        pts, ends, at = [], [], 10
        while True:
            f, child = struct.unpack_from('>HH', glyf, at)
            at += 4
            if f & 1:
                dx, dy = struct.unpack_from('>hh', glyf, at)
                at += 4
            else:
                dx, dy = struct.unpack_from('>bb', glyf, at)
                at += 2
            a, b, c, d = 0x4000, 0, 0, 0x4000
            if f & 8:
                a = d = struct.unpack_from('>h', glyf, at)[0]
                at += 2
            elif f & 0x40:
                a, d = struct.unpack_from('>hh', glyf, at)
                at += 4
            elif f & 0x80:
                a, b, c, d = struct.unpack_from('>hhhh', glyf, at)
                at += 8
            k = ((a * m[0] + b * m[2]) >> 14, (a * m[1] + b * m[3]) >> 14, (c * m[0] + d * m[2]) >> 14,
                 (c * m[1] + d * m[3]) >> 14, ((dx * m[0] + dy * m[2]) >> 14) + m[4], ((dx * m[1] + dy * m[3]) >> 14) + m[5])
            child_points, child_ends = self.points(child, k)
            ends += [len(pts) + e for e in child_ends]
            pts += child_points
            if not f & 0x20:
                return pts, ends

    def fixed(self, v, ppem):
        n = abs(v) * ppem
        f = ((n // self.upem) << 16) + (((n % self.upem) << 16) + self.upem // 2) // self.upem
        return (-f) & 0xffffffff if v < 0 else f

    def native(self, ansi, ppem, glyph=None):
        """The canonical line the host prints: OUTLINE <char> <bytes> P x y L/Q n x y ... (c34: GOUTLINE <glyph> ... for a
        glyph index, the glyph form's query)"""
        pts, ends = self.points(self.glyph_of(CP1252.get(ansi, ansi)) if glyph is None else glyph)
        words, size, first = [], 0, 0
        for last in ends:
            contour = pts[first:last + 1]
            first = last + 1
            if len(contour) < 2:
                continue
            on = [p for p in range(len(contour)) if contour[p][2]]
            start = on[0] if on else 0
            if on:
                sx, sy = contour[start][0], contour[start][1]
            else:
                sx, sy = (int((contour[0][0] + contour[1][0]) / 2), int((contour[0][1] + contour[1][1]) / 2))
            implied = not on
            words += ['P', f'{self.fixed(sx, ppem):x}', f'{self.fixed(sy, ppem):x}']
            size += 16
            prims, previous_on = [], True
            for step in range(1, len(contour) + 1):
                x, y, point_on = contour[(start + step) % len(contour)]
                closing = step == len(contour)
                point_on = bool(point_on) and not (closing and implied)
                if point_on and previous_on:
                    if not prims or prims[-1][0] != 'L' or prims[-1][2]:
                        prims.append(['L', [], False])
                    prims[-1][1].append((sx, sy) if closing else (x, y))
                else:
                    if not prims or prims[-1][0] != 'Q' or prims[-1][2]:
                        prims.append(['Q', [], False])
                    if closing and implied:
                        prims[-1][1] += [(x, y), (sx, sy)]
                    elif closing:
                        prims[-1][1].append((sx, sy))
                    else:
                        prims[-1][1].append((x, y))
                    if point_on:
                        prims[-1][2] = True
                if prims[-1][0] == 'L' and not point_on:
                    pass
                previous_on = point_on
            for kind, points, _ in prims:
                words += [kind, str(len(points))]
                for x, y in points:
                    words += [f'{self.fixed(x, ppem):x}', f'{self.fixed(y, ppem):x}']
                size += 4 + 8 * len(points)
        return ' '.join(['OUTLINE' if glyph is None else 'GOUTLINE', str(ansi if glyph is None else glyph), str(size)] + words)


class PrinterDriverHost(unittest.TestCase):
    def test_win16_printer_driver(self):
        tools = app_fixtures.watcom()
        if tools is None:
            self.skipTest('the pinned Open Watcom 1.9 installer is absent')
        drv = build_driver(tools)
        band = build_driver(tools, 'testband', BAND_EXPORTS, BAND_IMPORTS)
        # fx-pointprint c32: the authored stand-in for a user's own DIBENG.DLL (module DIBENG, CreateDIBPDevice at 300)
        user_dibeng = build_driver(tools, 'userdib', 'CreateDIBPDevice.300', output='DIBENG.DLL')
        image = drv.read_bytes()
        self.assertEqual(image[:2], b'MZ')
        self.assertEqual(band.read_bytes()[:2], b'MZ')
        binary = host_binary()
        log = OUT / 'prndrv_host_test.log'
        with open(log, 'wb') as out:
            run = subprocess.run(['nice', '-n', '19', str(binary), str(drv), str(band), str(ROOT / 'assets/fonts/native'),
                                  str(user_dibeng)], stdout=out, stderr=subprocess.STDOUT, timeout=600,
                                 env=dict(os.environ, CIUKI_W16_OUTLINE_TTF=str(LIBERATION_SANS)))
        text = log.read_bytes()[:LOG_LIMIT].decode('latin-1')
        self.assertEqual(run.returncode, 0, text[-4000:])
        for marker in ('PASS GDIINFO', 'PASS QUERYESCSUPPORT', 'PASS a two-page EMF job', 'PASS no device font and no GDI faces',
                       'PASS no device font: GDI realizes', 'PASS cancellation', 'PASS a damaged spool file',
                       'PASS OpenJob SP_OUTOFDISK', 'PASS DeleteDC aborts', 'PASS refusals', 'PASS a faulting driver',
                       'PASS a banding driver', 'PASS RC_BIGFONT', 'PASS BANDINFO', 'PASS the brute self-test',
                       'PASS QueryAbort', 'PASS no GDI faces', 'PASS ExtDeviceMode', 'PASS GETTECHNOLOGY',
                       'PASS printer setup', 'PASS italic simulation', 'PASS TrueType as graphics', 'PASS the TrueType engine',
                       'PASS c31 printer data', 'PASS c31 outline data',
                       # fx-pointprint c32: the builtin DIB engine and the user's own DIBENG.DLL
                       'PASS c32 DIBENG CreateDIBPDevice', 'PASS c32 DIBENG ColorInfo', 'PASS c32 DIBENG cosmetic lines',
                       'PASS c32 DIBENG brushes', 'PASS c32 DIBENG StretchBlt', 'PASS c32 DIBENG DibToDevice',
                       'PASS c32 DIBENG Pixel and ScanLR', 'PASS c32 DIBENG ExtTextOut', 'PASS c32 DIBENG BitmapBits',
                       "PASS c32 the user's own DIBENG.DLL", 'PASS c32 engine font', 'PASS c32 FD_QUERY_OUTLINE',
                       'PASS c33 stock fonts', 'PASS c34 glyph-index engine fonts'):
            self.assertIn(marker, text)
        # c32: every outline the engine gave equals the independent reading of the same file at 100 pixels per em
        oracle = TrueTypeOracle(LIBERATION_SANS.read_bytes())
        lines = [line for line in text.splitlines() if line.startswith('OUTLINE ')]
        self.assertEqual(len(lines), 8)
        for line in lines:
            self.assertEqual(line, oracle.native(int(line.split()[1]), 100))
        self.assertIn('Q', lines[1])                                    # 'o': quadratic splines
        self.assertEqual(lines[6], 'OUTLINE 32 0')                      # the space: no contour
        # c34: the glyph form's count ('maxp' numGlyphs) and break glyph (the space's), its outlines by glyph index and GDI's
        # text conversion (Windows-1252 codes through the font's 'cmap'), against the same file read independently
        form = re.search(r'GLYPHFORM glyphs (\d+) break (\d+)', text)
        self.assertIsNotNone(form)
        self.assertEqual(int(form.group(1)), struct.unpack_from('>H', oracle.table('maxp'), 4)[0])
        self.assertEqual(int(form.group(2)), oracle.glyph_of(0x20))
        glyph_lines = [line for line in text.splitlines() if line.startswith('GOUTLINE ')]
        self.assertEqual(len(glyph_lines), 3)
        for line in glyph_lines:
            self.assertEqual(line, oracle.native(None, 100, glyph=int(line.split()[1])))
        self.assertEqual(glyph_lines[2], f'GOUTLINE {oracle.glyph_of(0x20)} 0')
        converted = re.search(r'TEXTGLYPHS (\d+) (\d+) (\d+) (\d+)', text)
        self.assertIsNotNone(converted)
        self.assertEqual([int(g) for g in converted.groups()], [oracle.glyph_of(c) for c in (0x48, 0xe9, 0x20, 0x20ac)])
        # c33: GDI's private engine FONTINFO fields (Windows 98 SE GDI.EXE segment 5, 0476h-0774h) from the same file: 3Eh the
        # em square ('head' unitsPerEm), 34h/36h the underline (cell top to post.underlinePosition, post.underlineThickness),
        # 38h/3Ah the strikeout (OS/2 yStrikeoutPosition, yStrikeoutSize), each MulDiv(v, ppem, em) rounded half away from 0
        info = re.search(r'ENGINEINFO ascent (-?\d+) ppem (\d+) ul (-?\d+) (\d+) so (-?\d+) (\d+) em (\d+) scale (\d+)', text)
        self.assertIsNotNone(info)
        ascent, ppem, ul_off, ul_size, so_off, so_size, em, scale = map(int, info.groups())
        post, os2 = oracle.table('post'), oracle.table('OS/2')

        def mul_div(a, b, c):
            q = (abs(a) * abs(b) * 2 + abs(c)) // (2 * abs(c))
            return -q if (a < 0) ^ (b < 0) ^ (c < 0) else q
        self.assertEqual((em, scale, ppem), (oracle.upem, 0x100, 100))
        self.assertEqual(ul_off, ascent - mul_div(struct.unpack_from('>h', post, 8)[0], ppem, em))
        self.assertEqual(ul_size, max(1, mul_div(struct.unpack_from('>h', post, 10)[0], ppem, em)))
        self.assertEqual(so_size, max(1, mul_div(struct.unpack_from('>h', os2, 26)[0], ppem, em)))
        self.assertEqual(so_off, ascent - mul_div(struct.unpack_from('>h', os2, 28)[0], ppem, em))
        owner = os.environ.get('CIUKI_W16_PRINTER_DRIVER')
        if owner:
            # An original Windows 9x printer driver the owner supplies (ignored input, never committed): path and device
            # name separated by '|', e.g. CIUKI_W16_PRINTER_DRIVER='/media/HPPCL5E.DRV|HP LaserJet 4'.
            path, _, device = owner.partition('|')
            with open(OUT / 'owner-probe.log', 'wb') as out:
                probe = subprocess.run(['nice', '-n', '19', str(binary), '--probe', path, device or 'Printer'], stdout=out,
                                       stderr=subprocess.STDOUT, timeout=600)
            report = (OUT / 'owner-probe.log').read_bytes()[:LOG_LIMIT].decode('latin-1')
            self.assertEqual(probe.returncode, 0, report[-4000:])


    def test_original_windows98_drivers(self):
        """fx-pointprint c31: original Windows 98 SE printer drivers on the Win16 host (ignored input). Each runs Enable,
        GDIINFO, a two-page enhanced-metafile job (text, pen, brush, rectangle, ellipse, polyline, a 1-bpp DIB) through its
        DDI, ExtDeviceMode and Disable; the spooled bytes are checked. fx-pointprint c32: UNIDRV.DLL's DIB engine is the
        media's DIBENG.DLL in the system directory (the user's own copy: loaded with its 32-bit segments admitted for that
        module only) and then CiukiOS's builtin engine (CIUKI_W16_BUILTIN_DIBENG hides the file): every Unidrv job must
        spool the same bytes with both. Then --dibcompare calls both engines with the same arguments."""
        cabs = media_cabs()
        if cabs is None:
            self.skipTest('the owner\'s Windows 98 SE media (build/win98se/cabs) is absent')
        if shutil.which('cabextract') is None:
            self.skipTest('cabextract is absent')
        binary = host_binary()
        base = OUT / 'original'
        shutil.rmtree(base, ignore_errors=True)
        media, work = base / 'set', base / 'work'
        media.mkdir(parents=True)
        try:
            subprocess.run(['nice', '-n', '19', 'cabextract', '-q', '-d', str(media),
                            *[a for f in ORIGINAL_FILES for a in ('-F', f)], str(cabs / 'BASE4.CAB')],
                           check=True, timeout=600, capture_output=True)
            missing = [f for f in ORIGINAL_FILES if not (media / f).is_file()]
            self.assertEqual(missing, [])
            # c34: PSCRIPT.DRV's GDIINFO has C1_GLYPH_INDEX, so GDI gives it glyph-form engine fonts (Windows 98's GDI.EXE) and
            # its text as glyph indices: it downloads 256-glyph blocks ("MSTT31c000 0", glyph names G00-Gff) and shows the
            # glyph indices of the text as the PostScript string. The expected string: the glyphs of "Hello, Ciuki" in the
            # font file, read independently, in PSCRIPT's string syntax (3-digit octal escapes outside 20h-7Eh).
            glyph_text = bytes(TrueTypeOracle(LIBERATION_SANS.read_bytes()).glyph_of(ord(c)) for c in 'Hello, Ciuki')
            glyph_ps = b''.join(b'\\%03o' % g if g < 32 or g > 126 else b'\\' + bytes([g]) if g in b'()\\' else bytes([g])
                                for g in glyph_text)
            cases = (
                # c33: page 2 selects the stock OEM_FIXED_FONT, now Windows 98's LOGFONT (12x8 "Terminal", OEM_CHARSET; c32 sent
                # a LOGFONT without face or height, which GDI.EXE refuses in the engine, and PSCRIPT used its Courier): GDI's
                # engine realizes it (Windows 98's mapper always picks a TrueType font) and PSCRIPT downloads it as a Type 3 font
                ('pscript.drv', 'Apple LaserWriter Plus', {}, (b'%!PS-Adobe-3.0', b'%%Creator: PSCRIPT.DRV', b'(Hello, Ciuki)S',
                 b'(Woof)S', b'%%IncludeFont: Courier', b'%%DocumentSuppliedFonts: Terminal', b' ellp ', b'%%Pages: 2', b'%%EOF')),
                ('pscript.drv', 'HP LaserJet 4/4M PostScript', {}, (b'\x1b%-12345X@PJL JOB', b'%!PS-Adobe-3.0', b'%%Pages: 2')),
                ('pscript.drv', 'Apple LaserWriter Plus', {'CIUKI_W16_A4': '1'}, (b'%%BeginFeature: *PageSize A4',)),
                ('pscript.drv', 'Apple LaserWriter Plus', {'CIUKI_W16_FACE': 'Liberation Sans'},
                 (b'Pscript_Win_Type3_Hdr', b'%%DocumentSuppliedFonts: Liberation Sans')),
                ('hppcl5ms.drv', 'HP LaserJet 4', {}, (b'\x1b%-12345X@PJL', b'\x1bE', b'\x1b*t600R', b'Hello, Ciuki', b'Woof',
                 b'\x1b*b')),
                ('hppcl5ms.drv', 'HP LaserJet 4', {'CIUKI_W16_A4': '1'}, (b'\x1b&l26a',)),
                ('hppcl.drv', 'HP LaserJet Plus', {}, (b'\x1bE', b'\x1b*t300R', b'Hello, Ciuki')),
                ('hpdskjet.drv', 'HP DeskJet Plus', {}, (b'\x1bE', b'\x1b*t300R', b'\x1b*b')),
                ('epson9.drv', 'Epson FX-80', {}, (b'\x1b@',)),
                ('epson24.drv', 'Epson LQ-850', {}, (b'\x1b@',)),
                ('proprint.drv', 'IBM Proprinter', {}, (b'\x1b6',)),
                ('canon330.drv', 'Canon Bubble-Jet BJ-10e', {}, (b'\x1b[T',)),
                # c33: a 400-pixel TrueType heading: PSCRIPT downloads the face as a Type 1 font whose em scale is the engine
                # FONTINFO's em square (GDI.EXE writes it at 3Eh; PSCRIPT segment 6 copies it, segment 11 prints it): 2048 for
                # Liberation Sans, so the FontMatrix divides by 2048 and PSCRIPT's C runtime no longer stops on a division by 0
                # c34: and the glyph form: the block's glyph range 0-255 and its name "MSTT31c000 0" (was 32 255 /MSTT31c000)
                ('pscript.drv', 'Apple LaserWriter Plus', {'CIUKI_W16_FACE': 'Liberation Sans', 'CIUKI_W16_HEIGHT': '400',
                 'CIUKI_W16_TTF': str(LIBERATION_SANS)},
                 (b'Pscript_Win_Type1_Hdr', b'\n0 255 2048 0 /MSTT31c000 0 Type1Hdr\r\n', b'%%DocumentSuppliedFonts: Liberation Sans',
                  b'(MSTT31c000 0) cvn', b'(' + glyph_ps + b')A')),
                # c34: a 20-pixel heading of the same font: a Type 3 block font of glyph bitmaps (GDI.317 by glyph index)
                ('pscript.drv', 'Apple LaserWriter Plus', {'CIUKI_W16_FACE': 'Liberation Sans', 'CIUKI_W16_HEIGHT': '20',
                 'CIUKI_W16_TTF': str(LIBERATION_SANS)},
                 (b'Pscript_Win_Type3_Hdr', b'/MSTT31c000 0 GreNewFont', b'(' + glyph_ps + b')S')),
                # c34: UNIDRV with a glyph-form font (its GDIINFO has C1_GLYPH_INDEX from the DIB engine): a PCL 5 TrueType
                # soft font read from the font file on a screen DC (font header ESC )s...W naming the face, glyphs ESC (s...W),
                # the same bytes on Windows 98's DIBENG.DLL and on the builtin engine (checked below)
                ('hppcl5ms.drv', 'HP LaserJet 4', {'CIUKI_W16_FACE': 'Liberation Sans', 'CIUKI_W16_HEIGHT': '20',
                 'CIUKI_W16_TTF': str(LIBERATION_SANS)},
                 (b'\x1b%-12345X@PJL', b'\x1b)s', b'Liberation Sans\x00', b'\x1b(s')),
            )
            for n, (driver, device, extra, markers) in enumerate(cases):
                with self.subTest(driver=driver, device=device, **extra):
                    shutil.rmtree(work, ignore_errors=True)
                    work.mkdir()
                    spool = base / f'job{n}.prn'
                    environment = dict(os.environ, CIUKI_W16_WORK=str(work), CIUKI_W16_SPOOL=str(spool), **extra)
                    environment.pop('CIUKI_W16_BUILTIN_DIBENG', None)
                    log = OUT / f'original-{n}.log'
                    with open(log, 'wb') as out:
                        run = subprocess.run(['nice', '-n', '19', str(binary), '--original', str(media), driver, device],
                                             stdout=out, stderr=subprocess.STDOUT, timeout=600, env=environment)
                    text = log.read_bytes()[:LOG_LIMIT].decode('latin-1')
                    self.assertEqual(run.returncode, 0, text[-4000:])
                    self.assertIn('ORIGINAL job 0 ', text)
                    self.assertRegex(text, r'committed 1 removed 0 pages ([23])/\1 spooled \d+ faults 0')
                    self.assertRegex(text, r'ORIGINAL ExtDeviceMode 0 size \d+ answer 1 device "' + re.escape(device) +
                                     r'" spec 0x400 dmSize 148')
                    self.assertNotIn('runtime error', text)
                    self.assertNotIn('PostQuitMessage', text)               # c33: a driver's C runtime stopping on an error
                    data = spool.read_bytes()[:1 << 20]
                    for marker in markers:
                        self.assertIn(marker, data, (driver, device, marker))
                    if extra.get('CIUKI_W16_HEIGHT') == '400':
                        # c33: the text's advance correction is a few device units (c32, with an em scale of 0: -5319.333)
                        correction = re.search(rb'\n(-?\d+\.\d+) 0 \(' + re.escape(glyph_ps) + rb'\)A', data)
                        self.assertIsNotNone(correction)
                        self.assertLess(abs(float(correction.group(1))), 100.0)
                    if driver == 'pscript.drv':
                        self.assertIn('ORIGINAL dpCaps1 0x144', text)               # c34: C1_GLYPH_INDEX (0100h) among them
                        self.assertIn('PRINTERDATA set #DEFAULT_DEVMODE -> 0', text)
                        self.assertIn('ORIGINAL GETTECHNOLOGY 0 "PostScript" postscript 1', text)
                    else:
                        self.assertIn('postscript 0', text)
                        # c34: C1_GLYPH_INDEX in UNIDRV's GDIINFO, passed on from DIBENG.DLL's (and the builtin engine's)
                        caps = re.search(r'ORIGINAL dpCaps1 (0x[0-9a-f]+)', text)
                        self.assertTrue(caps and int(caps.group(1), 16) & 0x100, (driver, caps and caps.group(1)))
                        self.assertIn('MODULE C:\\WINDOWS\\SYSTEM\\DIBENG.DLL -> dibeng.dll', text)
                        # c32: the same job on CiukiOS's builtin DIB engine spools the same bytes
                        shutil.rmtree(work, ignore_errors=True)
                        work.mkdir()
                        builtin_spool = base / f'job{n}-builtin.prn'
                        environment.update(CIUKI_W16_BUILTIN_DIBENG='1', CIUKI_W16_SPOOL=str(builtin_spool))
                        with open(OUT / f'original-{n}-builtin.log', 'wb') as out:
                            run = subprocess.run(['nice', '-n', '19', str(binary), '--original', str(media), driver, device],
                                                 stdout=out, stderr=subprocess.STDOUT, timeout=600, env=environment)
                        builtin_text = (OUT / f'original-{n}-builtin.log').read_bytes()[:LOG_LIMIT].decode('latin-1')
                        self.assertEqual(run.returncode, 0, builtin_text[-4000:])
                        self.assertIn('hidden (builtin engine)', builtin_text)
                        self.assertEqual(re.search(r'ORIGINAL dpCaps1 (0x[0-9a-f]+)', builtin_text).group(1), caps.group(1))   # c34
                        self.assertEqual(builtin_spool.read_bytes(), spool.read_bytes(), (driver, device, 'builtin DIBENG'))
            # c32: Windows 98's DIBENG.DLL and the builtin engine, call by call (0 differences besides the recorded ones)
            with open(OUT / 'dibcompare.log', 'wb') as out:
                run = subprocess.run(['nice', '-n', '19', str(binary), '--dibcompare', str(media), str(ROOT / 'assets/fonts/native')],
                                     stdout=out, stderr=subprocess.STDOUT, timeout=600)
            text = (OUT / 'dibcompare.log').read_bytes()[:LOG_LIMIT].decode('latin-1')
            self.assertEqual(run.returncode, 0, text[-4000:])
            self.assertRegex(text, r'DIBCMP [1-9]\d+ cases, 0 differ, \d+ recorded differences')
            self.assertIn('DIBCMP Enable GDIINFO equal', text)   # c35: the builtin engine's GDIINFO is DIBENG.DLL's
        finally:
            shutil.rmtree(base, ignore_errors=True)


if __name__ == '__main__':
    unittest.main()
