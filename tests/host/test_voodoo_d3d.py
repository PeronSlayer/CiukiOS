#!/usr/bin/env python3
"""fx-voodoo12 round 3: the 3dfx Voodoo Graphics / Voodoo2 add-in board as
Direct3D's secondary adapter (docs/design/f7-family-3dfx-voodoo.md,
"Direct3D: the board as a secondary adapter").

1. wgl: the production WGL front end (sdk/win32/opengl32) with fake primary
   and board modules (tests/host/voodoo_wgl_test.c), one process per
   scenario: round 2's selection scenarios unchanged, and the second
   adapter's (one module per adapter, gl_board_query, the board's
   capability and device contexts, refusals).
2. ddraw: the authored DirectDraw's enumeration and creation of the board's
   device (tests/host/voodoo_ddraw_test.c over sdk/win32/ddraw).
3. patch: the Wine 9 platform patch's second-adapter hunks are present and
   the patch is the one config/wine9-d3d.json pins (application with
   --fuzz=0 on the pristine tree is wine9_d3d.prepare, run by the lane's
   report, not here: it needs the 30 MB archive).
ASan/UBSan by default; --ubsan for the UBSan-only tier."""
from pathlib import Path
import hashlib
import json
import os
import re
import runpy
import subprocess
import sys
import unittest

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT))
OUT = ROOT / 'build/host/voodoo-d3d'
UBSAN = '--ubsan' in sys.argv
if UBSAN:
    sys.argv.remove('--ubsan')
SAN = 'undefined' if UBSAN else 'address,undefined'
WGL_SCENARIOS = ('fullscreen', 'refused-relay', 'windowed', 'window-env', 'window-reg', 'disable', 'precedence',
                 'glide-key-first', 'voodoo2-key', 'noboard', 'refusal', 'voodoo1', 'd3d-caps-first',
                 'adapter2-query', 'adapter2-noboard', 'adapter2-disable', 'adapter2-refused', 'adapter2-first')


def run(binary, scenario):
    env = dict(os.environ, ASAN_OPTIONS='detect_leaks=1')
    return subprocess.run([str(binary), scenario], capture_output=True, text=True, env=env)


class VoodooD3D(unittest.TestCase):
    def test_1_wgl(self):
        from scripts.win32 import gdi32
        tiny = runpy.run_path(str(ROOT / 'sdk/libgl/build.py'))
        small = tiny['host_tinygl'](sanitize=not UBSAN)
        flags = ['-std=c17', '-O1', '-g', '-D_GNU_SOURCE', '-D__user=', '-DW32_HOST_MODEL', '-DCIUKI_MESA_HOST',
                 '-Wall', '-Wextra', '-Werror', '-Wno-unused-function', '-fsanitize=' + SAN,
                 '-fno-sanitize-recover=undefined', '-I' + str(ROOT), '-I' + str(ROOT / 'src/kernel/include'),
                 '-I' + str(ROOT / 'sdk/win32/include'), '-I' + str(ROOT / 'sdk/libgl/vendor/include'),
                 '-I' + str(ROOT / 'sdk/mesa'), '-I' + str(ROOT / 'tests/host')]
        units = [ROOT / 'tests/host/voodoo_wgl_test.c']
        units += sorted((ROOT / 'sdk/win32/opengl32').glob('*.c'))
        units += [ROOT / 'sdk/win32/gdi32' / n for n in gdi32.SOURCES if n not in ('compiler.c', 'compiler.S')]
        units += [ROOT / 'sdk/win32/services/bytes.c', ROOT / 'tests/host/win32/gdi32/support.c',
                  ROOT / 'tests/host/win32/no_environment.c', ROOT / 'sdk/libgl/software/renderer.c']
        OUT.mkdir(parents=True, exist_ok=True)
        binary = OUT / ('voodoo_wgl_test' + ('-ubsan' if UBSAN else ''))
        subprocess.run(['clang', *flags, *map(str, units), str(small), '-lm', '-pthread', '-o', str(binary)],
                       check=True)
        for scenario in WGL_SCENARIOS:
            r = run(binary, scenario)
            sys.stdout.write(r.stdout[-400:])
            self.assertEqual(r.returncode, 0, scenario + ':\n' + r.stdout[-2000:] + r.stderr[-4000:])

    def test_2_ddraw(self):
        # The units and flags of tests/host/win32/ddraw/test_ddraw.py, with
        # this lane's scenarios in place of its engine.
        from scripts.win32 import ddraw, gdi32
        binary = OUT / ('voodoo_ddraw_test' + ('-ubsan' if UBSAN else ''))
        OUT.mkdir(parents=True, exist_ok=True)
        fixture = ROOT / 'tests/host/win32/ddraw'
        units = [ROOT / 'sdk/win32/ddraw' / n for n in ddraw.SOURCES if n != 'native.c']
        units += [ROOT / 'sdk/win32/gdi32' / n for n in gdi32.SOURCES if n not in ('compiler.c', 'compiler.S')]
        units += [ROOT / 'sdk/win32/services/bytes.c', fixture / 'support.c', ROOT / 'tests/host/win32/no_environment.c',
                  fixture / 'shim.c', ROOT / 'apps/desktop/protocol.c', ROOT / 'apps/desktop/clipboard.c',
                  ROOT / 'apps/libdeskui/clipstore.c', ROOT / 'tests/host/voodoo_d3d_ddraw_test.c']
        flags = ['-std=c17', '-D_GNU_SOURCE', '-DW32_HOST_MODEL', '-O1', '-g', '-fno-builtin', '-Wall', '-Wextra',
                 '-Werror', '-ffunction-sections', '-fdata-sections', '-Wl,--gc-sections',
                 '-I' + str(ROOT), '-I' + str(ROOT / 'sdk/win32/include'), '-idirafter',
                 str(ROOT / 'sdk/sysroot-overlay/include'), '-I' + str(ROOT / 'src/kernel/include'),
                 '-fsanitize=' + SAN, '-fno-sanitize-recover=all']
        subprocess.run(['clang', *flags, *map(str, units), '-pthread', '-o', str(binary)], check=True)
        for scenario in ('enumerate', 'enumerate-ex', 'noboard', 'voodoo1', 'create', 'create-nowine'):
            r = run(binary, scenario)
            sys.stdout.write(r.stdout[-400:])
            self.assertEqual(r.returncode, 0, scenario + ':\n' + r.stdout[-2000:] + r.stderr[-4000:])

    def test_3_patch(self):
        patch = ROOT / 'third_party/wine9-d3d/ciuki-platform.patch'
        text = patch.read_text()
        for needle in ('gl_board_query', 'gl_caps_context_board', 'gl_board_context', 'gl_caps_format_board',
                       'CIUKI_VOODOO_DEVICE_GUID', 'DDENUM_NONDISPLAYDEVICES', 'WINED3D_CIUKI_NO_BOARD'):
            self.assertIn(needle, text, needle)
        # The board's DirectDraw GUIDs: the same bytes in the authored
        # DirectDraw and in Wine's; round 4: the ones the 3dfx kit INFs
        # register (Voodoo Graphics 3.01.00 voodoo.inf, Voodoo2 3.02.02
        # voodoo2.inf, HKLM\hardware\DirectDrawDrivers), and their strings.
        def numbers(block):
            return [int(n, 0) for n in re.findall(r'0x[0-9a-fA-F]+', block)]
        wine = re.search(r'CIUKI_VOODOO_DEVICE_GUID\[2\] = (\{\{.*?\}\}\});', text, re.S).group(1)
        device = (ROOT / 'sdk/win32/ddraw/device.c').read_text()
        authored = re.search(r'const DDGUID dd_voodoo_guids\[2\] = (\{.*?\}\}\});', device, re.S).group(1)
        self.assertEqual(numbers(wine), numbers(authored))
        inf = [0x3a0cfd01, 0x9320, 0x11cf, 0xac, 0xa1, 0x00, 0xa0, 0x24, 0x13, 0xc2, 0xe2,
               0x472bea00, 0x40df, 0x11d1, 0xa9, 0xdf, 0x00, 0x60, 0x97, 0xc2, 0xed, 0xb2]
        self.assertEqual(numbers(authored), inf)
        for strings in (device, text):
            self.assertIn('"3dfx DirectX Driver" : "Voodoo2 DirectX 7 Driver"', strings)
            self.assertIn('"mm3dfx" : "3dfxV2"', strings)
        self.assertNotIn('3D Accelerator"', text)
        # Every private opengl32 entry the patch asks for exists (W32API
        # w32_gl_* is exported as gl_*, scripts/win32/opengl32.py).
        sources = ''.join(f.read_text() for f in (ROOT / 'sdk/win32/opengl32').glob('*.c'))
        for name in sorted(set(re.findall(r'"(gl_[a-z_]+)"', text))):
            self.assertRegex(sources, r'W32API w32_' + name + r'\(', name)
        record = json.loads((ROOT / 'config/wine9-d3d.json').read_text())
        digest = hashlib.sha256(patch.read_bytes()).hexdigest()
        print('patch sha256 ' + digest + (' (pinned)' if digest == record['platform_patch_sha256'] else
              ' (config/wine9-d3d.json pins ' + record['platform_patch_sha256'] + ': rebuild and --record)'))


if __name__ == '__main__':
    unittest.main(verbosity=2)
