"""fx-pointprint c28: the spooler's rendering of EMF jobs for printers bound to an installed Win16 driver
(apps/libprint/w16render.c and the worker hook in apps/libprint/print.c) over a real sealed driver store generation.
The generation's driver is the authored TESTPRN.DRV (tests/host/win16/test_prndrv.py builds it with the pinned Open
Watcom 1.9); skipped when the installer is absent."""
import os
import subprocess
import tempfile
import unittest
from pathlib import Path
from tests.host.win16 import app_fixtures
from tests.host.win16.test_prndrv import build_driver

ROOT = Path(__file__).resolve().parents[2]


class BoundRender(unittest.TestCase):
    def test_bound_printer_render(self):
        tools = app_fixtures.watcom()
        if tools is None:
            self.skipTest('the pinned Open Watcom 1.9 installer is absent')
        driver = build_driver(tools)
        out = ROOT / 'build/host/print-w16render'
        out.mkdir(parents=True, exist_ok=True)
        sources = ['tests/host/print_w16render_test.c', 'apps/libprint/print.c', 'apps/libprint/render.c',
                   'apps/libprint/w16render.c', 'apps/libprint/pointprint_store.c', 'apps/libprint/pointprint_package.c',
                   'apps/libprint/pointprint.c', 'apps/libprint/pointprint_binary.c', 'apps/libprint/pointprint_package_stage.c',
                   'apps/libprint/pointprint_stage.c', 'sdk/pe/pe.c', 'sdk/win16/ne/ne.c',
                   'src/kernel/lib/sha256.c']
        binary = out / 'print_w16render'
        subprocess.run(['nice', '-n', '19', 'clang', '-std=c11', '-D_POSIX_C_SOURCE=200809L', '-D_DEFAULT_SOURCE', '-O1', '-g',
                        '-Wall', '-Wextra', '-Werror', '-fsanitize=address,undefined', '-fno-sanitize-recover=undefined',
                        '-I', str(ROOT / 'src/kernel/include'), *(str(ROOT / s) for s in sources), '-o', str(binary)],
                       check=True, timeout=600)
        log = out / 'print_w16render.log'
        with open(log, 'wb') as handle:
            run = subprocess.run(['nice', '-n', '19', str(binary), str(driver)], stdout=handle, stderr=subprocess.STDOUT,
                                 timeout=600)
        text = log.read_bytes()[:256 * 1024].decode('latin-1')
        self.assertEqual(run.returncode, 0, text[-4000:])
        for marker in ('PASS a bound printer', 'PASS a failed render', 'PASS a damaged driver generation',
                       'PASS a binding without its generation', 'PASS RAW data still passes', 'PASS PostScript drivers render',
                       'PASS the PostScript answer is cached', "PASS the printer's default DEVMODE", "PASS the printer's Setup",
                       "PASS c32 the drivers' PrinterDriverData persist per printer"):
            self.assertIn(marker, text)


if __name__ == '__main__':
    unittest.main()
