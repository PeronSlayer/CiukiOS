"""fx-pointprint c28: the Win16 printer-driver host (sdk/win16/host/prndrv.c) with an authored Windows 3.1 printer
driver (tests/host/win16/apps/testprn.c) built by the pinned Open Watcom 1.9, executed on the production Win16 host
through the libx86emu guest CPU (x86run.c). Skipped when the Watcom installer is absent."""
import os
import re
import shutil
import subprocess
import unittest
from pathlib import Path
from tests.host.win16 import app_fixtures

ROOT = Path(__file__).resolve().parents[3]
OUT = ROOT / 'build/host/win16/prndrv'
APPS = ROOT / 'tests/host/win16/apps'
LOG_LIMIT = 256 * 1024


def build_driver(tools, name='testprn', exports=None, imports=''):
    """An authored printer driver: a small-model Windows 3.x NE library (wcc -ms -zu -bd, SS != DS as a driver runs on its
    caller's stack), linked with Watcom's LibEntry, the DDI entries at the DDK ordinals and GDI's imports."""
    OUT.mkdir(parents=True, exist_ok=True)
    environment = dict(app_fixtures.env(), WATCOM=str(tools), INCLUDE=f"{tools / 'h'}:{tools / 'h/win'}",
                       PATH=f"{tools / 'binl'}:{os.environ['PATH']}")
    obj, drv = OUT / f'{name}.obj', OUT / f'{name.upper()}.DRV'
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
                  'hppcl5ms.drv', 'hppcl.drv', 'hpdskjet.drv', 'dibeng.dll')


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


class PrinterDriverHost(unittest.TestCase):
    def test_win16_printer_driver(self):
        tools = app_fixtures.watcom()
        if tools is None:
            self.skipTest('the pinned Open Watcom 1.9 installer is absent')
        drv = build_driver(tools)
        band = build_driver(tools, 'testband', BAND_EXPORTS, BAND_IMPORTS)
        image = drv.read_bytes()
        self.assertEqual(image[:2], b'MZ')
        self.assertEqual(band.read_bytes()[:2], b'MZ')
        binary = host_binary()
        log = OUT / 'prndrv_host_test.log'
        with open(log, 'wb') as out:
            run = subprocess.run(['nice', '-n', '19', str(binary), str(drv), str(band), str(ROOT / 'assets/fonts/native')],
                                 stdout=out, stderr=subprocess.STDOUT, timeout=600)
        text = log.read_bytes()[:LOG_LIMIT].decode('latin-1')
        self.assertEqual(run.returncode, 0, text[-4000:])
        for marker in ('PASS GDIINFO', 'PASS QUERYESCSUPPORT', 'PASS a two-page EMF job', 'PASS no device font and no GDI faces',
                       'PASS no device font: GDI realizes', 'PASS cancellation', 'PASS a damaged spool file',
                       'PASS OpenJob SP_OUTOFDISK', 'PASS DeleteDC aborts', 'PASS refusals', 'PASS a faulting driver',
                       'PASS a banding driver', 'PASS RC_BIGFONT', 'PASS BANDINFO', 'PASS the brute self-test',
                       'PASS QueryAbort', 'PASS no GDI faces', 'PASS ExtDeviceMode', 'PASS GETTECHNOLOGY',
                       'PASS printer setup', 'PASS italic simulation', 'PASS TrueType as graphics', 'PASS the TrueType engine',
                       'PASS c31 printer data', 'PASS c31 outline data'):
            self.assertIn(marker, text)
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
        DDI, ExtDeviceMode and Disable; the spooled bytes are checked. UNIDRV.DLL loads Windows 98's DIBENG.DLL (32-bit
        segments): the run opts the host into USE32 (CIUKI_W16_USE32) for that, as only this qualification does."""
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
            cases = (
                ('pscript.drv', 'Apple LaserWriter Plus', {}, (b'%!PS-Adobe-3.0', b'%%Creator: PSCRIPT.DRV', b'(Hello, Ciuki)S',
                 b'(Woof)S', b'%%IncludeFont: Courier', b' ellp ', b'%%Pages: 2', b'%%EOF')),
                ('pscript.drv', 'HP LaserJet 4/4M PostScript', {}, (b'\x1b%-12345X@PJL JOB', b'%!PS-Adobe-3.0', b'%%Pages: 2')),
                ('pscript.drv', 'Apple LaserWriter Plus', {'CIUKI_W16_A4': '1'}, (b'%%BeginFeature: *PageSize A4',)),
                ('pscript.drv', 'Apple LaserWriter Plus', {'CIUKI_W16_FACE': 'Liberation Sans'},
                 (b'Pscript_Win_Type3_Hdr', b'%%DocumentSuppliedFonts: Liberation Sans')),
                ('hppcl5ms.drv', 'HP LaserJet 4', {}, (b'\x1b%-12345X@PJL', b'\x1bE', b'\x1b*t600R', b'Hello, Ciuki', b'Woof',
                 b'\x1b*b')),
                ('hppcl5ms.drv', 'HP LaserJet 4', {'CIUKI_W16_A4': '1'}, (b'\x1b&l26a',)),
                ('hppcl.drv', 'HP LaserJet Plus', {}, (b'\x1bE', b'\x1b*t300R', b'Hello, Ciuki')),
                ('hpdskjet.drv', 'HP DeskJet Plus', {}, (b'\x1bE', b'\x1b*t300R', b'\x1b*b')),
            )
            for n, (driver, device, extra, markers) in enumerate(cases):
                with self.subTest(driver=driver, device=device, **extra):
                    shutil.rmtree(work, ignore_errors=True)
                    work.mkdir()
                    spool = base / f'job{n}.prn'
                    environment = dict(os.environ, CIUKI_W16_USE32='1', CIUKI_W16_WORK=str(work), CIUKI_W16_SPOOL=str(spool),
                                       **extra)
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
                    data = spool.read_bytes()[:1 << 20]
                    for marker in markers:
                        self.assertIn(marker, data, (driver, device, marker))
                    if driver == 'pscript.drv':
                        self.assertIn('PRINTERDATA set #DEFAULT_DEVMODE -> 0', text)
                        self.assertIn('ORIGINAL GETTECHNOLOGY 0 "PostScript" postscript 1', text)
                    else:
                        self.assertIn('postscript 0', text)
        finally:
            shutil.rmtree(base, ignore_errors=True)


if __name__ == '__main__':
    unittest.main()
