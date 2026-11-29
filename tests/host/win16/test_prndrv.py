"""fx-pointprint c28: the Win16 printer-driver host (sdk/win16/host/prndrv.c) with an authored Windows 3.1 printer
driver (tests/host/win16/apps/testprn.c) built by the pinned Open Watcom 1.9, executed on the production Win16 host
through the libx86emu guest CPU (x86run.c). Skipped when the Watcom installer is absent."""
import os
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
    ('EngineSetFontContext', 304), ('EngineGetGlyphBmp', 305)))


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
                       'PASS printer setup', 'PASS italic simulation', 'PASS TrueType as graphics', 'PASS the TrueType engine'):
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


if __name__ == '__main__':
    unittest.main()
