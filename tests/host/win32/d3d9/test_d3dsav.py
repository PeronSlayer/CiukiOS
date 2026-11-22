"""fx-d3dsav: the authored Direct3D 7/8 program d3dsav.exe.

1. Its COM layouts and vtable slots against Wine 9's DirectX headers.
2. The PE image: imports by name, the IID_IDirect3D7 constant the loader's
   Direct3D-client scan finds, DWORD-aligned.
3. H1: the program through the production loader on the i386 adapter with
   the current core builtin store, the reused Wine upper DLLs and the Wine 9
   graphics PEs (wineddraw.dll staged as in the image). The adapter has no
   render3d service, so the GL provider refuses WineD3D: D3D7 must take the
   authored-DirectDraw fallback and D3D8 must report no Direct3D 8 object.
   Calling convention, COM vtables of the loader-selected modules, the delay
   thunk binding and the worker-thread setup run as PE32 code. Rendering
   evidence comes from the Savage machine (acc-d3dsav, report fx-d3dsav).
"""
# SPDX-License-Identifier: LGPL-2.1-or-later
import json
import re
import shutil
import signal
import subprocess
import tempfile
import unittest
from pathlib import Path

from scripts.win32 import census, d3dsav_fixture, wine9_d3d, wine_upper as wu

ROOT = wine9_d3d.ROOT
SOURCE = ROOT / 'tests/win32/d3d/d3dsav.c'
INCLUDE = wine9_d3d.OUTPUT / 'source/include'
GENERATED = wine9_d3d.OUTPUT / 'objects/include'
# (header, interface, method, slot used by d3dsav.c)
SLOTS = [('ddraw.h', 'IDirectDraw7', m, s) for m, s in (('QueryInterface', 0), ('Release', 2),
         ('CreateSurface', 6), ('RestoreDisplayMode', 19), ('SetCooperativeLevel', 20), ('SetDisplayMode', 21),
         ('RestoreAllSurfaces', 25))]
SLOTS += [('ddraw.h', 'IDirectDrawSurface7', m, s) for m, s in (('AddAttachedSurface', 3), ('Flip', 11),
          ('GetAttachedSurface', 12), ('Lock', 25), ('Unlock', 32))]
SLOTS += [('d3d.h', 'IDirect3D7', m, s) for m, s in (('EnumDevices', 3), ('CreateDevice', 4), ('EnumZBufferFormats', 6))]
SLOTS += [('d3d.h', 'IDirect3DDevice7', m, s) for m, s in (('GetCaps', 3), ('EnumTextureFormats', 4),
          ('BeginScene', 5), ('EndScene', 6), ('Clear', 10), ('SetViewport', 13), ('SetRenderState', 20),
          ('DrawPrimitive', 25), ('SetTexture', 35), ('SetTextureStageState', 37), ('ValidateDevice', 38))]
SLOTS += [('d3d8.h', 'IDirect3D8', m, s) for m, s in (('CheckDeviceFormat', 10), ('GetDeviceCaps', 13),
          ('CreateDevice', 15))]
SLOTS += [('d3d8.h', 'IDirect3DDevice8', m, s) for m, s in (('Present', 15), ('SetGammaRamp', 18),
          ('GetGammaRamp', 19), ('CreateTexture', 20),
          ('BeginScene', 34), ('EndScene', 35), ('Clear', 36), ('SetRenderState', 50), ('SetTexture', 61),
          ('SetTextureStageState', 63), ('ValidateDevice', 64), ('DrawPrimitiveUP', 72), ('SetVertexShader', 76))]
SLOTS += [('d3d8.h', 'IDirect3DTexture8', m, s) for m, s in (('LockRect', 16), ('UnlockRect', 17))]
LAYOUT_CHECKS = (r'''
#include <windows.h>
#include <ddraw.h>
#include <d3d.h>
#include <stddef.h>
_Static_assert(sizeof(DDSURFACEDESC2) == 124, "DDSURFACEDESC2");
_Static_assert(offsetof(DDSURFACEDESC2, lpSurface) == 36 && offsetof(DDSURFACEDESC2, ddpfPixelFormat) == 72
               && offsetof(DDSURFACEDESC2, ddsCaps) == 104, "DDSURFACEDESC2 fields");
_Static_assert(sizeof(D3DDEVICEDESC7) == 236 && offsetof(D3DDEVICEDESC7, dwTextureOpCaps) == 180
               && offsetof(D3DDEVICEDESC7, wMaxTextureBlendStages) == 184
               && offsetof(D3DDEVICEDESC7, dpcTriCaps) == 60, "D3DDEVICEDESC7");
_Static_assert(sizeof(D3DTLVERTEX) == 32 && sizeof(D3DVIEWPORT7) == 24, "D3D7 records");
_Static_assert(D3DFVF_TLVERTEX == 0x1c4 && D3DRENDERSTATE_LIGHTING == 137 && D3DRENDERSTATE_FOGCOLOR == 34
               && D3DTOP_BLENDTEXTUREALPHA == 13 && D3DTOP_MODULATE2X == 5, "enumerations");
''', r'''
#include <windows.h>
#include <d3d8.h>
#include <stddef.h>
_Static_assert(sizeof(D3DPRESENT_PARAMETERS) == 52 && sizeof(D3DCAPS8) == 212, "D3D8 records");
_Static_assert(sizeof(D3DGAMMARAMP) == 1536 && D3DCAPS2_FULLSCREENGAMMA == 0x20000
               && D3DCAPS2_CANRENDERWINDOWED == 0x80000, "fx-d3dsav round 2: gamma ramp, Caps2 bits");
_Static_assert(offsetof(D3DCAPS8, Caps2) == 3 * 4 && offsetof(D3DCAPS8, RasterCaps) == 9 * 4
               && offsetof(D3DCAPS8, TextureOpCaps) == 36 * 4 && offsetof(D3DCAPS8, MaxTextureBlendStages) == 37 * 4
               && offsetof(D3DCAPS8, MaxSimultaneousTextures) == 38 * 4, "D3DCAPS8 words");
_Static_assert(D3DFMT_R5G6B5 == 23 && D3DFMT_A4R4G4B4 == 26 && D3DFMT_D16 == 80 && D3DRS_LIGHTING == 137,
               "enumerations");
''')


def methods(header, interface):
    text = (INCLUDE / header).read_text()
    match = re.search(r'DECLARE_INTERFACE_\(\s*' + interface + r'\s*,\s*\w+\s*\)\s*\{(.*?)\n\};', text, re.S)
    return re.findall(r'STDMETHOD_?\(\s*(?:\w+\s*,\s*)?(\w+)\s*\)', match.group(1)) if match else None


class HeaderTests(unittest.TestCase):
    def setUp(self):
        if not (INCLUDE / 'd3d8.h').is_file():
            self.skipTest('Wine 9 headers absent (prepare: python3 -m scripts.win32.wine9_d3d)')

    def test_vtable_slots(self):
        for header, interface, method, slot in SLOTS:
            with self.subTest(interface=interface, method=method):
                self.assertEqual(methods(header, interface).index(method), slot)

    def test_record_layouts(self):
        if not (GENERATED / 'objidl.h').is_file():
            self.skipTest('Wine 9 generated headers absent')
        for text in LAYOUT_CHECKS:
            with tempfile.TemporaryDirectory(dir=ROOT / 'build/host') as directory:
                check = Path(directory) / 'layout.c'
                check.write_text(text)
                result = subprocess.run(['clang', '--target=i686-windows', '-fsyntax-only', '-D__WINESRC__',
                                         '-I' + str(GENERATED), '-I' + str(INCLUDE), '-I' + str(INCLUDE / 'msvcrt'),
                                         str(check)], capture_output=True, text=True)
            self.assertEqual(result.returncode, 0, result.stderr)


class ImageTests(unittest.TestCase):
    def test_imports_and_client_identifier(self):
        image = d3dsav_fixture.build(ROOT / 'build/host/win32/d3dsav')
        raw = image.read_bytes()
        pe = census.PE(raw)
        self.assertEqual(pe.base, 0x400000)
        imports = {row['dll'].lower(): set(row['symbols']) for row in census.inspect(raw)['imports']}
        self.assertEqual(imports['ddraw.dll'], {'DirectDrawCreateEx'})
        self.assertNotIn('d3d8.dll', imports)  # Direct3D 8 is loaded at run time
        iid = bytes.fromhex('779e04f56148d211a40700a0c90629a8')  # IID_IDirect3D7
        self.assertEqual(raw.find(iid) % 4, 0)


class H1Tests(unittest.TestCase):
    """Production loader on the confined i386 adapter (game mode)."""

    def rows(self, ntdll):
        from tests.host.win32.wine import test_wine_upper as harness
        from scripts.win32 import wine_d3d
        store = json.loads((wu.CORE_DIR / 'builtin-store.json').read_text())
        rows = harness.store_rows(store, [], ntdll)
        graphics = json.loads(wine9_d3d.RECORD.read_text())['dlls']
        staged = {r['staged_name'] for r in graphics.values()}
        rows = [r for r in rows if r[0] not in staged and r[0] not in wu.QUALIFIED]
        rows += wine_d3d.local_upper_rows()
        rows += [(r['staged_name'], str(wine9_d3d.OUTPUT / 'pe' / name), r['sha256'], r['base'],
                  r['size_of_image'], [0, 0, 0, 0]) for name, r in graphics.items()]
        return rows

    def test_fallback_path_through_the_real_loader(self):
        if not (wu.CORE_DIR / 'builtin-store.json').is_file():
            self.skipTest('core builtin store absent (make the Win32 builtins first)')
        if not (wu.CACHE / 'pe').is_dir():
            self.skipTest('reused Wine upper PEs absent (make upper)')
        if not wine9_d3d.pes_match(wine9_d3d.OUTPUT, json.loads(wine9_d3d.RECORD.read_text())):
            self.skipTest('Wine 9 graphics PEs absent or not the recorded ones')
        from scripts.win32 import upper_fixture
        from tests.host.win32.adapter import build as adapter
        from tests.host.win32.installers import host_services
        from tests.host.win32.wine import test_wine_upper as harness
        image = d3dsav_fixture.build(ROOT / 'build/host/win32/d3dsav')
        with tempfile.TemporaryDirectory(dir=ROOT / 'build/host/win32') as directory:
            directory = Path(directory)
            (directory / 'upper_h1.c').write_bytes((ROOT / 'tests/host/win32/wine/upper_h1.c').read_bytes())
            (directory / 'h1_shared.h').write_bytes((ROOT / 'tests/host/win32/wine/h1_shared.h').read_bytes())
            ntdll = harness.build_h1_ntdll(directory / 'ntdll')
            (directory / 'upper_h1_store.h').write_text(harness.store_header('h1_store', self.rows(ntdll)))
            (directory / 'upper_fixture_src.h').write_text('#include "' +
                    str(ROOT / 'src/probes/win32_upper/exercise.c') + '"\n')
            (directory / 'upper_table.h').write_text(upper_fixture.table_header(upper_fixture.staged_table()))
            services = ROOT / 'tests/host/win32/installers'
            program = adapter.build(directory / 'core', directory / 'upper_h1.c', windows=False,
                    extra_sources=[services / 'h1_services.c', services / 'h1_game.c'],
                    extra_flags=['-DH1_INSTALLERS', '-I' + str(services)])
            probe = subprocess.run([program, 'validate', str(image)], capture_output=True, text=True, timeout=10)
            if probe.returncode == -signal.SIGSYS:
                self.skipTest('Sandbox denies baseline Linux i386 adapter syscall (SIGSYS); PE execution unverified')
            library, _, _ = host_services.build_bridge(directory / 'services')
            for api in (7, 8):
                with self.subTest(api=api):
                    service = host_services.Services(directory / f'root-{api}', library, program)
                    target = service.root / 'C/D3d/d3dsav.exe'
                    target.parent.mkdir(parents=True)
                    shutil.copyfile(image, target)
                    guest = 'C:\\D3d\\d3dsav.exe'
                    try:
                        child = service.start_adapter(['game-exec', guest, '"' + guest + '" ' + str(api) + ' 2'],
                                                      'Direct3D acceptance program', cwd='C:\\D3d')
                        code, output = child.finish(120)
                    finally:
                        service.close()
                    (ROOT / 'build/codex' / f'fx-d3dsav-h1-d3d{api}.txt').write_text(output)
                    self.assertEqual(code, 0, output)
                    self.assertIn(f'[d3dsav] start api={api} frames=2', output)
                    self.assertIn(f'[d3dsav] RESULT pass path=fallback api={api}', output)
                    if api == 7:
                        self.assertRegex(output, r'(?i)d3dsav\.exe\S* ddraw\.dll:direct3d-client')
                        self.assertIn('direct3d:authored-fallback-gl-refused', output)
                    self.assertIn('TERMINATE 0', output)


if __name__ == '__main__':
    unittest.main()
