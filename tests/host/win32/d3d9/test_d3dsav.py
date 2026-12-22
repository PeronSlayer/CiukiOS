"""fx-d3dsav: the authored Direct3D 7/8 program d3dsav.exe.

1. Its COM layouts and vtable slots against Wine 9's DirectX headers.
2. The PE image: imports by name, the IID_IDirect3D7 constant it passes to
   QueryInterface, DWORD-aligned.
3. H1: the program through the production loader on the i386 adapter with
   the current core builtin store, the reused Wine upper DLLs and the Wine 9
   graphics PEs (wineddraw.dll staged as in the image). The adapter has no
   render3d service, so the GL provider refuses WineD3D: D3D7 must take the
   authored-DirectDraw fallback (its Direct3D without a HAL: CreateDevice
   DDERR_OUTOFMEMORY) and D3D8 must get its object over the NO3D adapter
   (CreateDevice D3DERR_NOTAVAILABLE), full screen and windowed ("w").
   Calling convention, COM vtables of the loader-selected modules, the
   QueryInterface-time Direct3D hand-over (fx-wormsdd; it replaced the
   process-start classification of round 2) and the watchdog/exception-filter
   setup run as PE32 code; each run must end
   with a RESULT pass line (round 3, lead item 0: no D3D7 path may hang).
   Rendering evidence comes from the Savage machine (acc-d3dsav, report
   fx-d3dsav).
4. Round 4 (lead decision 1 on round 3): windowed Direct3D 7 on the
   SuperSavage fixture (complete Wine 9 DirectDraw/WineD3D, production
   opengl32, complete Mesa Savage, copied Linux DRM verifier). The render
   target of the window's client size is bound to the window drawable's back
   buffer, so every full-window Blt is the drawable's GPU swap (the DRI1 copy
   of the back plane to the front plane, one window present of the front
   plane) with no attachment read; render-target switches in backbuffer
   offscreen mode read it out of GL_BACK first; releasing the device unbinds
   it with its contents. A family without kernel window presents keeps the
   upstream Blt route (its per-Blt readback, round 3). Packets, not pixels.
5. Round 6 (lead decision 1 on round 5): windowed rendering is reported only
   where the family presents windows (opengl32 gl_caps_window: Savage on a
   32 bpp desktop). One windowed case per family of the fixture: Savage at
   32 bpp keeps DDCAPS2/D3DCAPS2_CANRENDERWINDOWED and its windowed paths;
   Savage at 16 bpp, Matrox, i810, SiS, Unichrome and Rage 128 report neither
   bit, refuse windowed CheckDeviceType and CreateDevice (D3D7 DDERR_
   OUTOFMEMORY, D3D8/9 D3DERR_NOTAVAILABLE) without any GPU client or window
   region, and the program's fallback, full screen on the same objects,
   renders the whole scene.
6. Round 7 (lead decision 3 on round 6): d3dsav.c itself, compiled as i686
   Linux code against mock DirectDraw 7 / Direct3D 7 / Direct3D 8 objects
   (d3dsav_switch.c), on a HAL whose caps refuse or allow a window: a device
   without DDCAPS2/D3DCAPS2_CANRENDERWINDOWED (or whose windowed
   CheckDeviceType fails) switches the program to full screen on the same
   objects, as the DirectX 7 d3denum.cpp and DirectX 8 d3dapp.cpp frameworks
   choose; with the caps the window is kept; a windowed CreateDevice failure
   after positive caps stays a RESULT fail.
7. Round 8 (lead decisions on round 7): per fixture family, a full-screen
   Direct3D 7 program sets the cooperative level again while its device
   exists. The same exclusive level replaces Wine's swapchain and the flip
   chain is bound to the new drawable (Flips present the selected plane
   instead of DDERR_UNSUPPORTED). Where the family renders no windows, the
   normal level answers DD_OK with the chain lost (Windows, Wine
   tests/ddraw7.c test_lost_device), the device keeps its full-screen
   swapchain parked (no present, no window region, the window's own style
   back) instead of none, and back at full screen it presents again. A
   Direct3D 9Ex device: ResetEx to a window is refused with
   D3DERR_INVALIDCALL where the family renders no windows, with
   TestCooperativeLevel D3D_OK and presenting without another ResetEx
   (Windows, Wine tests/d3d9ex.c test_reset_ex); full-screen ResetEx keeps
   presenting with its default-pool texture; with windowed rendering
   (Savage, --windowed) the windowed ResetEx renders through the window.
8. Round 9 (lead decisions on round 8): DirectDraw 2D at the normal level
   without a device, per family without windowed rendering: Wine's
   DirectDraw gets WineD3D's no3d (GDI-presented) swapchain on the GL
   adapter, and Lock, Blt, stretched Blt, colour fill, GetDC, the primary
   through its clipper window (pixels checked in the window's surface),
   Restore of the primary and SetDisplayMode work on the CPU path with no GPU
   client, present or window region; those surfaces keep their contents on
   the full-screen GL device afterwards. A device released while its
   swapchain is parked leaves the GDI-presented swapchain (2D on the CPU path,
   a new device refused). d3dsav.exe "c" (mock objects): the cooperative
   level set again with the live device, and the normal-level round trip
   where the HAL cannot render windowed.
9. Round 10 (lead decisions on round 9): per family without windowed
   rendering, 2D at the normal level while a device keeps its full-screen
   swapchain parked: WineD3D's CPU scope (no command submission, draw, upload,
   readback, software span, attachment transfer or present while Lock, Blt,
   stretched Blt, colour fill and GetDC run, the device's offscreen target as
   source and destination), the primary through GDI into the clipper window
   (pixels in the window's surface), the device drawing into its target
   without a reload afterwards, contents kept back at full screen and after
   the device is released there. d3dsav.exe "2" (mock objects with pixel
   memory): DirectDraw 2D at the normal level without a device, read back
   with Lock and through the window's DC; broken window or stretch output
   fails the run.
10. Round 11 (lead decisions 1 and 3 on round 10), per family: a Direct3D 7
   device on an offscreen target (windowed: the bound window target on
   Savage at 32 bpp) whose program goes to the exclusive level and creates a
   flip chain while the device lives keeps its render target, render states,
   viewport and attached depth buffer (Windows, Wine tests/ddraw7.c
   test_coop_level_d3d_state; upstream's wined3d_device_reset at the
   primary's creation reset them, so Clear of the depth buffer failed), and
   SetRenderTarget to the chain's back buffer binds the chain to the drawable
   (selected-plane Flips instead of DDERR_UNSUPPORTED).
11. Round 12 (lead decisions 1 and 3 on round 11), per family: the same
   primary's creation keeps the contents of video-memory surfaces (DirectX
   SDK "Losing Surfaces": creating a surface loses none; Wine 9.0's
   state-resetting wined3d_device_reset there discarded them). A video-memory texture loaded
   before the primary is sampled with its pixels afterwards (the GL texture
   on unit 0 read back), a video-memory sprite keeps its pattern, and the
   device's drawn target stays in its drawable: Wine 9.12 commit 69138c85
   (backported) resizes the swapchain without a state reset, so nothing is
   unloaded, read back or reloaded (no attachment transfer). The parked case
   creates a primary on its return to full screen too. d3dsav.exe "r" (mock objects with pixel
   memory): the device created before the primary, its state and the
   texture/sprite contents read back after the chain's creation, then
   SetRenderTarget onto the chain; blanked contents or a reset state fail the
   run with their stage. H1: "r" on the authored fallback ends with its
   RESULT pass line.
12. Round 14 (lead decision 1 on round 13), per family: a DirectDraw-first
   program's GetCaps on the authored DirectDraw reports DDCAPS2_
   CANRENDERWINDOWED from opengl32's gl_caps_window (sdk/win32/ddraw/
   glcaps.c), the answer Wine's DirectDraw gives after the hand-over: Savage
   at 32 bpp only.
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
         ('CreateClipper', 4), ('CreateSurface', 6), ('GetCaps', 11), ('RestoreDisplayMode', 19),
         ('SetCooperativeLevel', 20), ('SetDisplayMode', 21), ('RestoreAllSurfaces', 25),
         ('TestCooperativeLevel', 26))]
SLOTS += [('ddraw.h', 'IDirectDrawSurface7', m, s) for m, s in (('AddAttachedSurface', 3), ('Blt', 5),
          ('Flip', 11), ('GetAttachedSurface', 12), ('IsLost', 24), ('Lock', 25), ('Restore', 27),
          ('SetClipper', 28), ('Unlock', 32))]
SLOTS += [('ddraw.h', 'IDirectDrawClipper', m, s) for m, s in (('Release', 2), ('SetHWnd', 8))]
SLOTS += [('d3d.h', 'IDirect3D7', m, s) for m, s in (('EnumDevices', 3), ('CreateDevice', 4), ('EnumZBufferFormats', 6))]
SLOTS += [('d3d.h', 'IDirect3DDevice7', m, s) for m, s in (('GetCaps', 3), ('EnumTextureFormats', 4),
          ('BeginScene', 5), ('EndScene', 6), ('SetRenderTarget', 8), ('GetRenderTarget', 9), ('Clear', 10),
          ('SetViewport', 13), ('GetViewport', 15), ('SetRenderState', 20), ('GetRenderState', 21),
          ('DrawPrimitive', 25), ('SetTexture', 35), ('SetTextureStageState', 37), ('ValidateDevice', 38))]
SLOTS += [('d3d8.h', 'IDirect3D8', m, s) for m, s in (('GetAdapterDisplayMode', 8), ('CheckDeviceType', 9),
          ('CheckDeviceFormat', 10), ('GetDeviceCaps', 13), ('CreateDevice', 15))]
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
/* fx-d3dsav round 3: windowed D3D7 (DX7 SDK d3dframe.cpp) and the exception filter. */
_Static_assert(sizeof(DDCAPS) == 380 && offsetof(DDCAPS, dwCaps2) == 8 && DDCAPS2_CANRENDERWINDOWED == 0x80000,
               "DDCAPS_DX7");
_Static_assert(DDSCL_NORMAL == 8 && DDSCL_FULLSCREEN == 1 && DDSCL_EXCLUSIVE == 0x10 && DDBLT_WAIT == 0x1000000
               && DDSCAPS_PRIMARYSURFACE == 0x200 && DDSCAPS_OFFSCREENPLAIN == 0x40 && DDSCAPS_3DDEVICE == 0x2000,
               "windowed D3D7 flags");
_Static_assert(offsetof(EXCEPTION_RECORD, ExceptionAddress) == 12 && sizeof(EXCEPTION_RECORD) == 80
               && sizeof(EXCEPTION_POINTERS) == 8, "EXCEPTION_POINTERS (i386)");
/* fx-d3dsav round 10: "2", DirectDraw 2D at the normal level. */
_Static_assert(sizeof(DDBLTFX) == 100 && offsetof(DDBLTFX, dwFillColor) == 80 && DDBLT_COLORFILL == 0x400
               && DDLOCK_WAIT == 1 && DDLOCK_READONLY == 0x10 && DDLOCK_WRITEONLY == 0x20
               && DDSCAPS_VIDEOMEMORY == 0x4000 && offsetof(DDPIXELFORMAT, dwRBitMask) == 16
               && offsetof(DDSURFACEDESC2, lPitch) == 16, "normal-level 2D records");
/* fx-d3dsav round 12: "r", the device created before the primary. */
_Static_assert(D3DRENDERSTATE_ZENABLE == 7 && D3DRENDERSTATE_CULLMODE == 22 && D3DCULL_NONE == 1
               && D3DTSS_MAGFILTER == 16 && D3DTSS_MINFILTER == 17 && D3DTSS_MIPFILTER == 18 && D3DTFG_POINT == 1
               && D3DTFN_POINT == 1 && D3DTFP_NONE == 1 && D3DCLEAR_TARGET == 1 && D3DCLEAR_ZBUFFER == 2
               && DDSCAPS_TEXTURE == 0x1000 && DDSCAPS_ZBUFFER == 0x20000 && DDSCAPS_BACKBUFFER == 4
               && DDSCAPS_FLIP == 0x10 && DDSCAPS_COMPLEX == 8 && DDSD_BACKBUFFERCOUNT == 0x20
               && DDSD_PIXELFORMAT == 0x1000, "retarget records");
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
_Static_assert(sizeof(D3DDISPLAYMODE) == 16 && offsetof(D3DDISPLAYMODE, Format) == 12 && D3DDEVTYPE_HAL == 1
               && D3DFMT_X8R8G8B8 == 22, "fx-d3dsav round 7: GetAdapterDisplayMode, CheckDeviceType");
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
        # Round 3: bounded run (top-level filter, watchdog termination) and the windowed Blt rectangle.
        self.assertLessEqual({'SetUnhandledExceptionFilter', 'GetCurrentProcess', 'TerminateProcess', 'CreateThread'},
                             imports['kernel32.dll'])
        self.assertLessEqual({'GetClientRect', 'ClientToScreen'}, imports['user32.dll'])
        # Round 10: the window's pixels after the primary's Blts ("2").
        self.assertLessEqual({'GetDC', 'ReleaseDC'}, imports['user32.dll'])
        self.assertEqual(imports['gdi32.dll'], {'GetPixel'})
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
            for api, window in ((7, ''), (8, ''), (7, 'w'), (8, 'w')):
                with self.subTest(api=api, windowed=bool(window)):
                    label = f'd3d{api}' + window
                    service = host_services.Services(directory / f'root-{label}', library, program)
                    target = service.root / 'C/D3d/d3dsav.exe'
                    target.parent.mkdir(parents=True)
                    shutil.copyfile(image, target)
                    guest = 'C:\\D3d\\d3dsav.exe'
                    arguments = f'"{guest}" {api} 2' + (' ' + window if window else '')
                    try:
                        child = service.start_adapter(['game-exec', guest, arguments],
                                                      'Direct3D acceptance program', cwd='C:\\D3d')
                        code, output = child.finish(150)
                    finally:
                        service.close()
                    (ROOT / 'build/codex' / f'fx-d3dsav-h1-{label}.txt').write_text(output)
                    self.assertEqual(code, 0, output)
                    self.assertIn(f'[d3dsav] start api={api} frames=2 windowed={1 if window else 0}', output)
                    self.assertIn('[d3dsav] watchdog ms=121000', output)
                    self.assertNotIn('RESULT fail', output)
                    # Public QI retains authored identity. Its operations lazily try the private
                    # Wine provider, then use the authored no-HAL methods when GL is refused.
                    self.assertNotIn('direct3d-process', output)
                    self.assertNotIn('direct3d-client', output)
                    if api == 7:
                        self.assertIn('[d3dsav] path=fallback api=7 reason=no-hal-device createdevice=8007000e',
                                      output)
                    else:
                        self.assertNotIn('direct3d:requested', output)  # Direct3D 8 never asks DirectDraw
                        self.assertIn('[d3dsav] path=fallback api=8 reason=no-hal-device createdevice=8876086a',
                                      output)
                    self.assertIn(f'[d3dsav] RESULT pass path=fallback api={api}', output)
                    self.assertIn('TERMINATE 0', output)
            # Round 10: "2", DirectDraw 2D at the normal level on the authored DirectDraw (GL refused):
            # offscreen Lock/Blt/stretch/fill read back, the primary through its clipper window, the
            # window's pixels read back through GetDC/GetPixel.
            with self.subTest(normal2d=True):
                service = host_services.Services(directory / 'root-d3d7-2d', library, program)
                target = service.root / 'C/D3d/d3dsav.exe'
                target.parent.mkdir(parents=True)
                shutil.copyfile(image, target)
                guest = 'C:\\D3d\\d3dsav.exe'
                try:
                    child = service.start_adapter(['game-exec', guest, f'"{guest}" 7 2 2'],
                                                  'Direct3D acceptance program', cwd='C:\\D3d')
                    code, output = child.finish(150)
                finally:
                    service.close()
                (ROOT / 'build/codex' / 'fx-d3dsav-h1-d3d7-2d.txt').write_text(output)
                self.assertEqual(code, 0, output)
                self.assertIn('[d3dsav] start api=7 frames=2 windowed=0', output)
                self.assertIn('[d3dsav] normal2d requested api=7', output)
                # The public root remains authored, without process classification.
                self.assertNotIn('direct3d-process', output)
                self.assertRegex(output, r'\[d3dsav\] normal2d path=fallback ddcaps2=[0-9a-f]{8} judged=1')
                self.assertRegex(output, r'\[d3dsav\] normal2d offscreen bits=(16|32) masks=\S+ lock=0 blt=0 '
                                         r'stretch_fill=0')
                self.assertIn('[d3dsav] normal2d primary samples=260 mismatches=0', output)
                self.assertIn('[d3dsav] normal2d window dc=1 samples=260 mismatches=0 judged=1', output)
                self.assertIn('[d3dsav] RESULT pass path=fallback api=7 mode=normal2d judged=1', output)
                self.assertIn('TERMINATE 0', output)
            # Round 12: "r" (the device created before the primary) on the authored fallback: no HAL device,
            # so the program ends with the fallback's RESULT pass line before any primary.
            with self.subTest(retarget=True):
                service = host_services.Services(directory / 'root-d3d7-r', library, program)
                target = service.root / 'C/D3d/d3dsav.exe'
                target.parent.mkdir(parents=True)
                shutil.copyfile(image, target)
                guest = 'C:\\D3d\\d3dsav.exe'
                try:
                    child = service.start_adapter(['game-exec', guest, f'"{guest}" 7 2 r'],
                                                  'Direct3D acceptance program', cwd='C:\\D3d')
                    code, output = child.finish(150)
                finally:
                    service.close()
                (ROOT / 'build/codex' / 'fx-d3dsav-h1-d3d7-r.txt').write_text(output)
                self.assertEqual(code, 0, output)
                self.assertIn('[d3dsav] start api=7 frames=2 windowed=0', output)
                self.assertIn('[d3dsav] retarget7 requested api=7', output)
                # Retargeting must use the same per-root no-HAL fallback.
                self.assertNotIn('direct3d-process', output)
                self.assertIn('[d3dsav] path=fallback api=7 reason=no-hal-device createdevice=8007000e', output)
                self.assertNotIn('retarget7 primary', output)
                self.assertIn('[d3dsav] RESULT pass path=fallback api=7', output)
                self.assertIn('TERMINATE 0', output)
            # Round 3 guards: a fault reaches the top-level filter, a hang the watchdog; each ends the
            # process with its RESULT fail line instead of a fault dialog or an endless wait.
            for mode, code, record in (('x', 3, '[d3dsav] RESULT fail stage=exception code=c0000005 '),
                                       ('h', 4, '[d3dsav] RESULT fail stage=watchdog last=selftest-hang ms=')):
                with self.subTest(guard=mode):
                    service = host_services.Services(directory / f'root-guard-{mode}', library, program)
                    target = service.root / 'C/D3d/d3dsav.exe'
                    target.parent.mkdir(parents=True)
                    shutil.copyfile(image, target)
                    guest = 'C:\\D3d\\d3dsav.exe'
                    try:
                        child = service.start_adapter(['game-exec', guest, f'"{guest}" 7 2 {mode}'],
                                                      'Direct3D acceptance program', cwd='C:\\D3d')
                        exit_code, output = child.finish(60)
                    finally:
                        service.close()
                    (ROOT / 'build/codex' / f'fx-d3dsav-h1-guard-{mode}.txt').write_text(output)
                    self.assertIn(record, output)
                    if mode == 'x':
                        self.assertIn('last=selftest-fault', output)
                    self.assertIn(f'TERMINATE {code}', output)
                    self.assertNotIn('RESULT pass', output)


def wine9_prepared():
    return (wine9_d3d.OUTPUT / 'source/dlls/ddraw/Makefile.in').is_file() and \
        (wine9_d3d.OUTPUT / 'objects/include').is_dir()


@unittest.skipUnless(wine9_prepared(), 'Wine 9 source/objects not prepared (scripts/win32/wine9_d3d.py --cached --keep)')
class WindowTargetTests(unittest.TestCase):
    """Round 4: the windowed Direct3D 7 present without a readback per Blt."""

    @classmethod
    def setUpClass(cls):
        from tests.host.win32.d3d9 import build
        cls.binary = build.build_runner(driver='savage')

    def run_case(self, *args):
        result = subprocess.run([str(self.binary), *map(str, args)], capture_output=True, text=True, timeout=300)
        self.assertEqual(result.returncode, 0, result.stdout[-4000:] + result.stderr[-4000:])
        self.assertNotRegex(result.stdout, r'GL_errors=[1-9]')
        return result.stdout

    def test_bound_window_target(self):
        out = self.run_case(7, '--windowed')
        self.assertIn('load wineddraw.dll direct3d:window-target-bound;', out)
        self.assertIn('load wineddraw.dll direct3d:window-present;', out)
        # The windowed scene up to its routes summary (round 11's retarget7
        # follows it with its own device: RetargetTests).
        full, out = out, out.split('D3D7 windowed routes:', 1)[0]
        # Eight steady frames (fx-gtatexenv added the legacy scene's frame 8,
        # the alpha-sprite stage): one GPU swap and one front-plane window
        # present each, nothing read back.
        steady = re.findall(r'hardware window present readback bytes=0 spans=0 swaps=1 window_presents=1 '
                            r'plane=front swap=(\w+)->(\w+)', out)
        self.assertEqual(len(steady), 8)
        self.assertEqual(len(set(steady)), 1)
        # Frame 5 renders a texture between its draw and its Blt: the Blt is
        # still the swap, after the texture's upstream read.
        self.assertRegex(out, r'Blt 6: hardware window present readback bytes=[1-9]\d* spans=1 swaps=1 '
                              r'window_presents=1 plane=front')
        # Two render-target switches and the device release read the window
        # target out of GL_BACK; afterwards the upstream route presents it.
        self.assertEqual(len(re.findall(r'render-target switch readback bytes=[1-9]', out)), 3)
        self.assertIn('Blt 10: upstream route render-target readback bytes=0 spans=0 window_presents=1 swaps=0', out)
        self.assertIn('hardware_presents=9 upstream_blts=1', full)
        self.assertIn("PASS Wine 9 D3D7 windowed render target bound to the window drawable's back buffer", full)

    def test_family_without_window_present(self):
        out = self.run_case(7, '--windowed', '--no-window-present')
        self.assertIn('load wineddraw.dll direct3d:window-target-unavailable;', out)
        self.assertNotIn('direct3d:window-present;', out)
        self.assertNotIn('hardware window present', out)
        self.assertEqual(len(re.findall(r'upstream route render-target readback bytes=[1-9]\d* spans=\d+ '
                                        r'window_presents=1 swaps=0', out)), 10)
        self.assertIn('PASS Wine 9 D3D7 windowed render target without a window present', out)

    def test_windowed_swapchains_and_full_screen_unchanged(self):
        for args in ((8, '--windowed'), (9, '--windowed'), (7,)):
            with self.subTest(args=args):
                out = self.run_case(*args)
                self.assertNotIn('direct3d:window-target', out)
                self.assertIn('PASS Wine 9 D3D' + str(args[0]), out)


def family_windowed(driver, color):
    """Whether the fixture family renders windows (opengl32 gl_caps_window, WineD3D's
    D3DCAPS2/DDCAPS2_CANRENDERWINDOWED). Round 6 answered Savage at 32 bpp only. fx-d3d89: since
    fx-gpuhist round 24 (commit 34097bc51, 2026-11-29) every family's kernel owner presents windows
    (sdk/mesa cm_driver.window_present=1 for Matrox, i810, SiS, Unichrome, Rage 128) and since round 25
    at 16 bpp too (sdk/win32/opengl32/module.c gl_module_window16, Savage since round 22), so every
    family of this fixture renders windows at both depths (tests/host/win32/d3d9/window_family.inc)."""
    del driver, color
    return True


def span_passes(driver):
    """fx-d3d89 round 2: the planes one software span pass of the family maps:
    the read colour buffer, and on Radeon R100/R200 also the depth renderbuffer
    (Mesa 7.11.2 radeon_span.c radeon_map_unmap_framebuffer 1092-1097).
    fx-d3dbeta round 2: classic nouveau maps the depth buffer with the colour
    buffers too (Mesa 7.11.2 nouveau_span.c framebuffer_map_unmap 146-157)."""
    return 2 if driver in ('radeon', 'r200', 'nv04', 'nv11', 'nv25') else 1


def switch_readback(driver):
    """The line(s) d3d_native_rt_switch (mesa_common.inc) prints for a render-target switch that
    copies GL_BACK out. fx-d3dbeta round 2: the classic Intel driver makes that copy on the GPU
    (Mesa 7.11.2 intel_tex_copy.c intel_copy_texsubimage, the blitter's intelEmitCopyBlit), or
    reads the tiled buffer through GTT maps that the GL module does not count as spans (its
    boundary's D3D_ATTACHMENT_READS_UNSPANNED); every other family reads it back with spans."""
    if driver in ('i915gen2', 'i915e7221'):
        return (r'D3D7 render-target switch readback bytes=(?:0 spans=0\n'
                r'D3D7 render-target switch GPU copy bytes=[1-9]\d*|[1-9]\d* spans=0)\n')
    return r'D3D7 render-target switch readback bytes=[1-9]\d* spans=%d\n' % span_passes(driver)


def family_planes(driver):
    """fx-d3d89 round 3: whether the family's kernel owner serves CIUKI_DRM_PRESENT_PLANE (abi.h
    CIUKI_DRM_INFO_PRESENT_PLANE; each boundary's D3D_SELECTED_PLANES). Without it opengl32 selects no
    plane and a D3D7 Flip is Wine's blit into the back buffer and an ordinary swap (Wine 9 patch W9,
    third_party/wine9-d3d/README.md), so the scene prints the blit route's PASS lines."""
    return driver not in ('sis', 'r128', 'radeon', 'r200', 'mach64', 'tdfx', 'vsa100')


def flip_pass(driver):
    """The PASS line mesa_common.inc d3d_native_check_flip prints for one D3D7 Flip of the family."""
    if family_planes(driver):
        return r'PASS WGL selected-plane Flip (?:back|front), no attachment transfers'
    return re.escape("PASS WGL Flip by Wine's blit into the back buffer and the swap (no selected plane on this family)")


@unittest.skipUnless(wine9_prepared(), 'Wine 9 source/objects not prepared (scripts/win32/wine9_d3d.py --cached --keep)')
class WindowedCapsTests(unittest.TestCase):
    """Round 6: a windowed Direct3D 7/8/9 case per fixture family."""
    # fx-d3d89 round 2: the Radeon R100 and R200 boundaries (mesa_radeon_boundary.c).
    FAMILIES = (('savage', None), ('savage', 16), ('mga', None), ('i810', None), ('sis', None),
                ('unichrome', None), ('r128', None), ('radeon', None), ('r200', None))

    def run_case(self, binary, *args):
        result = subprocess.run([str(binary), *map(str, args)], capture_output=True, text=True, timeout=300)
        self.assertEqual(result.returncode, 0, result.stdout[-4000:] + result.stderr[-4000:])
        self.assertNotRegex(result.stdout, r'GL_errors=[1-9]')
        return result.stdout

    def test_windowed_case_per_family(self):
        from tests.host.win32.d3d9 import build
        for driver, color in self.FAMILIES:
            binary = build.build_runner(driver=driver, color=color)
            windowed = family_windowed(driver, color)
            for version in (7, 8, 9):
                with self.subTest(driver=driver, color=color, version=version):
                    out = self.run_case(binary, version, '--windowed')
                    if version == 7:
                        bits = int(re.search(r'D3D7 ddcaps2=([0-9a-f]+)', out).group(1), 16)
                        self.assertEqual(bool(bits & 0x80000), windowed)       # DDCAPS2_CANRENDERWINDOWED
                    else:
                        m = re.search(r'D3D%d windowed CheckDeviceType=([0-9a-f]+) adapter caps2=([0-9a-f]+) '
                                      r'window_rendering=(\d)' % version, out)
                        self.assertEqual(m.group(3), '1' if windowed else '0')
                        self.assertEqual(m.group(1), '00000000' if windowed else '8876086a')      # D3DERR_NOTAVAILABLE
                        if version == 8:
                            self.assertEqual(bool(int(m.group(2), 16) & 0x80000), windowed)   # D3DCAPS2_CANRENDERWINDOWED
                    if windowed:
                        self.assertNotIn('windowed refused', out)
                        self.assertIn("render target bound to the window drawable's back buffer" if version == 7
                                      else 'windowed swapchain through the GPU window region', out)
                    else:
                        self.assertIn('PASS Wine 9 D3D%d windowed refused without windowed rendering' % version, out)
                        if version == 7:
                            self.assertIn('CreateDevice 8007000e', out)                         # DDERR_OUTOFMEMORY
                        self.assertIn('PASS Wine 9 D3D%d packet scene and resource teardown' % version, out)
                        self.assertNotIn('direct3d:window-target', out)
                        self.assertRegex(out, r'D3D_MESA teardown opens=[1-9]')


@unittest.skipUnless(wine9_prepared(), 'Wine 9 source/objects not prepared (scripts/win32/wine9_d3d.py --cached --keep)')
class DirectDrawFirstTests(unittest.TestCase):
    """Round 14 (lead decision 1 on round 13): a DirectDraw-first program reads GetCaps before any
    QueryInterface(IID_IDirect3D7). The authored DirectDraw's DDCAPS2_CANRENDERWINDOWED
    (sdk/win32/ddraw/glcaps.c over the family's production opengl32) equals Wine's DirectDraw's
    answer after the hand-over and the family's windowed rendering: set on Savage at 32 bpp only."""
    FAMILIES = WindowedCapsTests.FAMILIES

    def test_caps_per_family_and_depth(self):
        from tests.host.win32.d3d9 import build
        for driver, color in self.FAMILIES:
            binary = build.build_runner(sanitize='undefined', driver=driver, color=color)
            windowed = 1 if family_windowed(driver, color) else 0
            with self.subTest(driver=driver, color=color):
                result = subprocess.run([str(binary), '7', '--ddraw-first'], capture_output=True, text=True,
                                        timeout=300)
                self.assertEqual(result.returncode, 0, result.stdout[-4000:] + result.stderr[-4000:])
                self.assertNotIn('runtime error', result.stderr)
                # i810's fixture screen is 16 bpp (RGB565 only); every other default is 32.
                bits = color or (16 if driver == 'i810' else 32)
                self.assertIn('DDRAW-FIRST authored=%d wine=%d window_rendering=%d bits=%d'
                              % (windowed, windowed, windowed, bits), result.stdout)
                self.assertIn('PASS fx-d3dsav DirectDraw-first CANRENDERWINDOWED', result.stdout)


@unittest.skipUnless(wine9_prepared(), 'Wine 9 source/objects not prepared (scripts/win32/wine9_d3d.py --cached --keep)')
class CooperativeLevelTests(unittest.TestCase):
    """Round 8: cooperative-level changes under a live D3D7 device; D3D9Ex ResetEx."""
    FAMILIES = WindowedCapsTests.FAMILIES

    def run_case(self, binary, *args):
        result = subprocess.run([str(binary), *map(str, args)], capture_output=True, text=True, timeout=300)
        self.assertEqual(result.returncode, 0, result.stdout[-4000:] + result.stderr[-4000:])
        self.assertNotRegex(result.stdout, r'GL_errors=[1-9]')
        self.assertNotIn('runtime error', result.stderr)
        return result.stdout

    def test_cases_per_family(self):
        from tests.host.win32.d3d9 import build
        for driver, color in self.FAMILIES:
            binary = build.build_runner(sanitize='undefined', driver=driver, color=color)
            windowed = family_windowed(driver, color)
            with self.subTest(driver=driver, color=color, version=7):
                out = self.run_case(binary, 7)
                tail = out.split('PASS D3D7 focus/lease loss', 1)[1]
                if family_planes(driver):
                    self.assertIn('PASS D3D7 SetCooperativeLevel again with the device: the flip chain bound to the '
                                  'new swapchain, selected-plane Flips', out)
                    # Two selected-plane Flips after the level change, back plane first.
                    self.assertRegex(tail, r'PASS WGL selected-plane Flip back, no attachment transfers\n(.*\n)*?'
                                           r'PASS WGL selected-plane Flip front, no attachment transfers')
                else:
                    # fx-d3d89 round 3: no selected plane; both Flips are Wine's blit and the swap.
                    self.assertIn("PASS D3D7 SetCooperativeLevel again with the device: the flip chain presented by "
                                  "Wine's blit (no selected plane on this family)", out)
                    self.assertGreaterEqual(len(re.findall(flip_pass(driver), tail)), 2)
                    self.assertNotIn('PASS WGL selected-plane Flip', out)
                if windowed:
                    self.assertNotIn('swapchain-parked', out)
                    self.assertNotIn('PASS D3D7 normal level', out)
                    self.assertNotIn('swapchain-unparked', out)
                    self.assertNotIn('normal-level-cpu-2d', out)
                else:
                    self.assertIn('load wineddraw.dll direct3d:swapchain-parked;', out)
                    self.assertIn('style=ffffffff900b0000->10cf0000', out)   # popup, then WS_OVERLAPPEDWINDOW|WS_VISIBLE
                    self.assertIn('PASS D3D7 normal level with the device on a family without windowed rendering', out)
                    self.assertIn('PASS D3D7 back to full screen with the same device: chain restored and bound again', out)
                    # Round 9: the device released while parked leaves the GDI-presented swapchain.
                    self.assertIn('load wineddraw.dll direct3d:swapchain-unparked;', out)
                    self.assertIn('PASS D3D7 device released at the normal level: parked swapchain replaced by the '
                                  'GDI-presented one, 2D on the CPU path, a new device refused', out)
                self.assertIn('PASS Wine 9 D3D7 packet scene and resource teardown', out)
            with self.subTest(driver=driver, color=color, version=9):
                out = self.run_case(binary, 9)
                if windowed:
                    self.assertNotIn('D3D9Ex windowed ResetEx refused', out)
                else:
                    self.assertIn('PASS Wine 9 D3D9Ex windowed ResetEx refused without windowed rendering: '
                                  'D3DERR_INVALIDCALL, no window region, TestCooperativeLevel D3D_OK', out)
                self.assertIn('PASS Wine 9 D3D9Ex full-screen ResetEx: presenting, default-pool texture kept', out)
                self.assertIn('PASS Wine 9 D3D9 packet scene and resource teardown', out)
            if windowed:
                with self.subTest(driver=driver, color=color, version='9 windowed'):
                    out = self.run_case(binary, 9, '--windowed')
                    self.assertIn('PASS Wine 9 D3D9Ex windowed ResetEx through the window region', out)


@unittest.skipUnless(wine9_prepared(), 'Wine 9 source/objects not prepared (scripts/win32/wine9_d3d.py --cached --keep)')
class CpuPathTests(unittest.TestCase):
    """Round 9: DirectDraw 2D at the normal level without a device (WineD3D's CPU path)."""
    FAMILIES = WindowedCapsTests.FAMILIES

    def test_normal_level_2d_per_family(self):
        from tests.host.win32.d3d9 import build
        for driver, color in self.FAMILIES:
            windowed = family_windowed(driver, color)
            with self.subTest(driver=driver, color=color):
                binary = build.build_runner(sanitize='undefined', driver=driver, color=color)
                result = subprocess.run([str(binary), '7', '--windowed'], capture_output=True, text=True, timeout=300)
                out = result.stdout
                self.assertEqual(result.returncode, 0, out[-4000:] + result.stderr[-4000:])
                self.assertNotIn('runtime error', result.stderr)
                self.assertNotRegex(out, r'GL_errors=[1-9]')
                if windowed:
                    # The GL windowed swapchain (fx-glwindow GPU region) is unchanged there.
                    self.assertNotIn('normal-level-cpu-2d', out)
                    continue
                self.assertIn('load wineddraw.dll direct3d:normal-level-cpu-2d;', out)
                self.assertIn('PASS D3D7 normal level without a device: Lock, Blt, stretched Blt, colour fill and '
                              'GetDC on the CPU path', out)
                self.assertIn('PASS D3D7 normal level without a device: primary through the clipper window by GDI, '
                              'Restore, SetDisplayMode; no GPU client, present or window region', out)
                self.assertIn('PASS D3D7 CPU-path surfaces on the full-screen GL device: restored, contents and Blt kept',
                              out)
                self.assertIn('PASS Wine 9 D3D7 packet scene and resource teardown', out)
                # No buffer object, upload or download ever reached the CPU path (adapter_gl.c, texture.c ERRs).
                self.assertNotIn('on the CPU path', result.stderr)


@unittest.skipUnless(wine9_prepared(), 'Wine 9 source/objects not prepared (scripts/win32/wine9_d3d.py --cached --keep)')
class ParkedTests(unittest.TestCase):
    """Round 10: DirectDraw 2D at the normal level while a device keeps its swapchain parked."""
    FAMILIES = WindowedCapsTests.FAMILIES

    def test_parked_2d_per_family(self):
        from tests.host.win32.d3d9 import build
        for driver, color in self.FAMILIES:
            windowed = family_windowed(driver, color)
            with self.subTest(driver=driver, color=color):
                binary = build.build_runner(sanitize='undefined', driver=driver, color=color)
                result = subprocess.run([str(binary), '7'], capture_output=True, text=True, timeout=300)
                out = result.stdout
                self.assertEqual(result.returncode, 0, out[-4000:] + result.stderr[-4000:])
                self.assertNotIn('runtime error', result.stderr)
                self.assertNotRegex(out, r'GL_errors=[1-9]')
                if windowed:
                    # Windowed rendering: no parked swapchain, so no parked 2D.
                    self.assertNotIn('parked-primary-gdi', out)
                    self.assertNotIn('PASS D3D7 normal level with a parked device', out)
                    continue
                # No command submission, draw, upload, readback, span, attachment transfer or present.
                self.assertIn('D3D quiet bracket: submissions=0 draws=0 upload_bytes=0 spans=0 attachment=0/0 '
                              'model_uploads=0 model_reads=0 presents=0', out)
                self.assertIn('load wineddraw.dll direct3d:parked-primary-gdi;', out)
                self.assertIn('PASS D3D7 normal level with a parked device: Lock, Blt, stretched Blt, colour fill and '
                              'GetDC on the CPU path, the device target as source and destination, the primary through '
                              'the clipper window by GDI; no hardware work, present or window region', out)
                self.assertIn('PASS D3D7 parked device draws after the CPU path without reloading its target', out)
                self.assertIn('PASS D3D7 back to full screen after the parked 2D: contents kept (also across a primary '
                              'created there), the device draws', out)
                self.assertIn('PASS D3D7 device released at the normal level after the parked 2D: the same window '
                              'route, contents kept', out)
                self.assertIn('PASS Wine 9 D3D7 packet scene and resource teardown', out)
                self.assertNotIn('on the CPU path.', result.stderr)


@unittest.skipUnless(wine9_prepared(), 'Wine 9 source/objects not prepared (scripts/win32/wine9_d3d.py --cached --keep)')
class RetargetTests(unittest.TestCase):
    """Round 11: a primary created with a live device; SetRenderTarget to a flip chain after the level change."""
    FAMILIES = WindowedCapsTests.FAMILIES

    def check(self, out, label, driver='savage'):
        records = re.search(r'D3D7 primary created with the device \(%s\): records=(.*)' % re.escape(label), out)
        self.assertTrue(records, out[-4000:])
        self.assertIn('load wineddraw.dll direct3d:primary-device-state-kept;', records.group(1))
        self.assertIn('PASS D3D7 primary created at the exclusive level with a live device (%s): render target, '
                      'render states, viewport and depth buffer kept, Clear with the depth buffer' % label, out)
        tail = out.split('PASS D3D7 primary created at the exclusive level with a live device (%s)' % label, 1)[1]
        # The offscreen target leaves GL_BACK once (upstream), then three
        # selected-plane Flips with no attachment transfer of their own.
        # fx-d3d89 round 2: one span pass per mapped plane. Mesa 7.11.2's Radeon
        # drivers map the depth renderbuffer with the colour buffers on every
        # span pass (radeon_span.c radeonSpanRenderStart ->
        # radeon_map_unmap_framebuffer 1092-1097), so their colour readback
        # reads two planes.
        self.assertRegex(tail, switch_readback(driver))
        # fx-d3d89 round 3: on a family without selected planes the three Flips are Wine's blit and the swap.
        self.assertEqual(len(re.findall(flip_pass(driver), tail.split('PASS D3D7 SetRenderTarget', 1)[0])), 3)
        self.assertIn('PASS D3D7 SetRenderTarget to a flip chain created after the level change (%s): chain bound, '
                      '3 selected-plane Flips' % label if family_planes(driver) else
                      "PASS D3D7 SetRenderTarget to a flip chain created after the level change (%s): chain presented "
                      "by Wine's blit, 3 blit Flips" % label, out)
        # Round 12: the video-memory contents kept across the creation.
        self.assertIn('load wineddraw.dll direct3d:primary-contents-kept;', records.group(1))
        self.assertIn('D3D7 video-memory texture after the primary\'s creation: texels=4096 mismatches=0', out)
        self.assertIn('PASS D3D7 video-memory contents kept across the primary\'s creation (%s): texture sampled '
                      'with its pixels, sprite pattern, no readback or reload' % label, out)

    def test_cases_per_family(self):
        from tests.host.win32.d3d9 import build
        for driver, color in self.FAMILIES:
            windowed = family_windowed(driver, color)
            binary = build.build_runner(sanitize='undefined', driver=driver, color=color)
            cases = [(['7'], 'full screen')]
            if windowed:
                cases.append((['7', '--windowed'], 'windowed device'))
            for args, label in cases:
                with self.subTest(driver=driver, color=color, args=' '.join(args)):
                    result = subprocess.run([str(binary), *args], capture_output=True, text=True, timeout=300)
                    out = result.stdout
                    self.assertEqual(result.returncode, 0, out[-4000:] + result.stderr[-4000:])
                    self.assertNotIn('runtime error', result.stderr)
                    self.assertNotRegex(out, r'GL_errors=[1-9]')
                    self.check(out, label, driver)
                    if label == 'windowed device':
                        # Created on the bound window target; its drawable's
                        # last frame read back at the level change.
                        self.assertIn('load wineddraw.dll direct3d:window-target-bound;', out)
                    self.assertIn('PASS Wine 9 D3D7 packet scene and resource teardown' if label == 'full screen'
                                  else 'PASS Wine 9 D3D7 windowed render target bound', out)


class SwitchTests(unittest.TestCase):
    """Round 7: d3dsav.c's own windowed refusal and switch to full screen."""
    NOTAVAILABLE = '8876086a'

    @classmethod
    def setUpClass(cls):
        out = ROOT / 'build/host/win32/d3dsav-switch'
        out.mkdir(parents=True, exist_ok=True)
        cls.binary = out / 'd3dsav_switch'
        subprocess.run(['clang', '-m32', '-std=gnu17', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
                        '-fsanitize=undefined', '-fno-sanitize-recover=undefined', '-fno-sanitize=function',
                        '-I' + str(ROOT), str(Path(__file__).with_name('d3dsav_switch.c')), '-pthread',
                        '-o', str(cls.binary)], check=True)

    def run_program(self, caps2, check_type, create_windowed, command, code=0):
        result = subprocess.run([str(self.binary), caps2, check_type, create_windowed, command],
                                capture_output=True, text=True, timeout=60)
        (ROOT / 'build/codex' / ('fx-d3dsav-switch-%s-%s-%s-%s.txt' % (command.split(' ', 1)[1].replace(' ', '_'),
                                 caps2, check_type, create_windowed))).write_text(result.stdout + result.stderr)
        self.assertEqual(result.returncode, code, result.stdout[-3000:] + result.stderr[-3000:])
        self.assertIn('MOCK exit code=%d ' % code, result.stdout)
        return result.stdout

    def test_d3d8_refused_by_caps_switches_to_full_screen(self):
        for caps2, check_type, reason in (('00020000', self.NOTAVAILABLE, 'caps2'),
                                          ('000a0000', self.NOTAVAILABLE, 'checkdevicetype')):
            with self.subTest(reason=reason):
                out = self.run_program(caps2, check_type, '0', 'd3dsav.exe 8 2 w')
                self.assertIn('MOCK CheckDeviceType type=1 display=22 back=22 windowed=1', out)
                self.assertIn('[d3dsav] windowed refused api=8 reason=%s caps2=%s hr=%s switch=fullscreen'
                              % (reason, caps2, self.NOTAVAILABLE), out)
                self.assertNotIn('windowed=1 width', out)            # no windowed CreateDevice
                self.assertIn('MOCK CreateDevice8 window=7 windowed=0 width=640 height=480 format=22', out)
                self.assertIn('[d3dsav] device8 windowed=0', out)
                self.assertIn('[d3dsav] gamma=hardware readback=1', out)  # full screen: the ramp applies
                self.assertIn('[d3dsav] RESULT pass path=hardware api=8 cases=11 windowed=0', out)
                self.assertIn('presents=2 ', out)

    def test_d3d8_window_kept_with_the_caps(self):
        out = self.run_program('000a0000', '0', '0', 'd3dsav.exe 8 2 w')
        self.assertNotIn('windowed refused', out)
        self.assertIn('MOCK CreateDevice8 window=7 windowed=1 width=0 height=0 format=0', out)
        self.assertIn('[d3dsav] gamma=unsupported', out)
        self.assertIn('[d3dsav] RESULT pass path=hardware api=8 cases=11 windowed=1', out)

    def test_d3d8_windowed_creation_failure_after_positive_caps_stays_a_failure(self):
        out = self.run_program('000a0000', '0', self.NOTAVAILABLE, 'd3dsav.exe 8 2 w', code=1)
        self.assertNotIn('windowed refused', out)
        self.assertIn('[d3dsav] RESULT fail stage=device8 hr=%s' % self.NOTAVAILABLE, out)
        self.assertNotIn('windowed=0 width=640', out)

    def test_full_screen_runs_ask_nothing_about_windows(self):
        out = self.run_program('00020000', self.NOTAVAILABLE, '0', 'd3dsav.exe 8 2')
        self.assertNotIn('MOCK CheckDeviceType', out)
        self.assertNotIn('windowed refused', out)
        self.assertIn('[d3dsav] RESULT pass path=hardware api=8 cases=11 windowed=0', out)

    def test_d3d7(self):
        out = self.run_program('00000000', '0', '0', 'd3dsav.exe 7 2 w')
        self.assertIn('[d3dsav] windowed refused api=7 reason=ddcaps2 caps2=00000000 hr=00000000 switch=fullscreen', out)
        self.assertIn('MOCK SetCooperativeLevel window=7 flags=11', out)       # FULLSCREEN|EXCLUSIVE, never NORMAL
        self.assertNotIn('flags=8\n', out)
        self.assertIn('MOCK SetDisplayMode 640x480x16', out)
        self.assertIn('[d3dsav] device7 windowed=0 width=640 height=480', out)
        self.assertIn('[d3dsav] RESULT pass path=hardware api=7 cases=11 windowed=0', out)
        self.assertIn('blts=0 flips=2', out)
        out = self.run_program('00080000', '0', '0', 'd3dsav.exe 7 2 w')
        self.assertNotIn('windowed refused', out)
        self.assertIn('MOCK SetCooperativeLevel window=7 flags=8', out)
        self.assertIn('MOCK CreateSurface target 472x332', out)
        self.assertIn('MOCK Blt dst=104,126,576,458 flags=01000000', out)      # the client rectangle on the screen
        self.assertIn('[d3dsav] RESULT pass path=hardware api=7 cases=11 windowed=1', out)
        self.assertIn('blts=2 flips=0', out)

    def test_d3d7_cooperative_level_again(self):
        """Round 9 (lead decision 2 on round 8): "c" sets the level again with the live device."""
        # Without windowed rendering: the same exclusive level, then the normal level and back.
        out = self.run_program('00000000', '0', '0', 'd3dsav.exe 7 2 c')
        self.assertIn('[d3dsav] coop7 requested api=7', out)
        levels = re.findall(r'MOCK SetCooperativeLevel window=7 flags=(\w+)', out)
        self.assertEqual(levels, ['11', '11', '8', '11'])
        self.assertIn('[d3dsav] coop7 again level=00000000 restore=00000000 flips=2', out)
        self.assertIn('[d3dsav] coop7 normal level=00000000 test=00000000 lost=887601c2 back=00000000 mode=00000000 '
                      'restore=00000000,00000000 flips=2', out)
        self.assertEqual(out.count('MOCK SetDisplayMode 640x480x16'), 2)
        self.assertIn('[d3dsav] RESULT pass path=hardware api=7 cases=11 windowed=0', out)
        self.assertIn('blts=0 flips=6', out)
        self.assertLess(out.index('[d3dsav] frames=2 '), out.index('coop7 again'))  # after the rendered frames
        # With windowed rendering only the same exclusive level (no parked swapchain).
        out = self.run_program('00080000', '0', '0', 'd3dsav.exe 7 2 c')
        self.assertEqual(re.findall(r'MOCK SetCooperativeLevel window=7 flags=(\w+)', out), ['11', '11'])
        self.assertIn('[d3dsav] coop7 again level=00000000 restore=00000000 flips=2', out)
        self.assertNotIn('coop7 normal', out)
        self.assertIn('blts=0 flips=4', out)
        # A windowed run ignores the switch; a refused window takes full screen and keeps it.
        out = self.run_program('00080000', '0', '0', 'd3dsav.exe 7 2 w c')
        self.assertIn('[d3dsav] coop7 skipped windowed=1', out)
        self.assertIn('[d3dsav] RESULT pass path=hardware api=7 cases=11 windowed=1', out)
        out = self.run_program('00000000', '0', '0', 'd3dsav.exe 7 2 w c')
        self.assertIn('switch=fullscreen', out)
        self.assertIn('[d3dsav] coop7 normal level=00000000', out)
        self.assertIn('blts=0 flips=6', out)
        # Without "c" nothing changes.
        out = self.run_program('00000000', '0', '0', 'd3dsav.exe 7 2')
        self.assertNotIn('coop7', out)
        self.assertIn('blts=0 flips=2', out)


    def test_d3d7_retarget(self):
        """Round 12 (lead item 3 on round 11): "r", the device created before the primary."""
        import os
        out = self.run_program('00000000', '0', '0', 'd3dsav.exe 7 2 r')
        self.assertIn('[d3dsav] start api=7 frames=2 windowed=0', out)   # the acceptance case's start record
        self.assertIn('[d3dsav] retarget7 requested api=7', out)
        self.assertEqual(re.findall(r'MOCK SetCooperativeLevel window=7 flags=(\w+)', out), ['11'])
        order = [out.index(s) for s in ('MOCK SetDisplayMode 640x480x16', 'MOCK CreateSurface target 640x480 caps=00006040',
                                        'MOCK CreateDevice7', 'MOCK CreateSurface texture 64x64',
                                        'MOCK CreateSurface offscreen 64x64',
                                        'MOCK CreateSurface primary caps=00002218 back_buffers=1',
                                        'MOCK target Blt dst=128,0,192,64', '[d3dsav] retarget7 primary ms=',
                                        'MOCK SetRenderTarget chain', '[d3dsav] render thread=')]
        self.assertEqual(order, sorted(order))
        self.assertRegex(out, r'\[d3dsav\] retarget7 primary ms=\d+ state rt=1 zenable=1 lighting=0 cull=1 '
                              r'fogcolor=00123456 viewport=640x480 depth=1 clear=00000000\n')
        self.assertIn('[d3dsav] retarget7 contents texture_samples=64 texture_mismatches=0 blt_samples=64 '
                      'blt_mismatches=0 sprite_samples=4096 sprite_mismatches=0\n', out)
        self.assertIn('[d3dsav] retarget7 setrendertarget=00000000', out)
        self.assertIn('[d3dsav] RESULT pass path=hardware api=7 cases=11 windowed=0 mode=retarget', out)
        self.assertIn('blts=0 flips=2', out)                               # the chain flips the frames
        # "w" is ignored (full screen only); a HAL that renders windowed records it.
        out = self.run_program('00080000', '0', '0', 'd3dsav.exe 7 2 w r')
        self.assertIn('[d3dsav] retarget7 windowed=0', out)
        self.assertEqual(re.findall(r'MOCK SetCooperativeLevel window=7 flags=(\w+)', out), ['11'])
        self.assertIn('[d3dsav] RESULT pass path=hardware api=7 cases=11 windowed=0 mode=retarget', out)
        # Contents discarded at the creation (upstream) or the device state reset fail with their stage.
        for variable, stage, record in (
                ('MOCK_BLANK_CONTENTS', 'retarget7-contents',
                 'texture_mismatches=64 blt_samples=64 blt_mismatches=64 sprite_samples=4096 sprite_mismatches=4096 '
                 'first=4,4 have=00000000 want='),
                ('MOCK_BROKEN_STATE', 'retarget7-state', 'fogcolor=00000000')):
            with self.subTest(variable=variable):
                result = subprocess.run([str(self.binary), '00000000', '0', '0', 'd3dsav.exe 7 2 r'],
                                        capture_output=True, text=True, timeout=60, env={**os.environ, variable: '1'})
                self.assertEqual(result.returncode, 1, result.stdout[-3000:])
                self.assertIn(record, result.stdout)
                self.assertIn('[d3dsav] RESULT fail stage=%s ' % stage, result.stdout)
                self.assertNotIn('RESULT pass', result.stdout)
                self.assertNotIn('SetRenderTarget', result.stdout)
        # Without "r" nothing changes.
        out = self.run_program('00000000', '0', '0', 'd3dsav.exe 7 2')
        self.assertNotIn('retarget7', out)
        self.assertNotIn('SetRenderTarget', out)

    def test_d3d7_normal_level_2d(self):
        """Round 10 (lead decision 2 on round 9): "2", DirectDraw 2D at the normal level without a device."""
        out = self.run_program('00000000', '0', '0', 'd3dsav.exe 7 3 2')
        self.assertIn('[d3dsav] start api=7 frames=3 windowed=0', out)   # the acceptance cases' start record
        self.assertIn('[d3dsav] normal2d requested api=7', out)
        self.assertIn('MOCK window exstyle=00000000 style=10cf0000 480x360 at 100,100', out)  # captioned
        self.assertEqual(re.findall(r'MOCK SetCooperativeLevel window=7 flags=(\w+)', out), ['8'])
        self.assertNotIn('CreateDevice7', out)
        self.assertNotIn('SetDisplayMode', out)
        self.assertIn('[d3dsav] normal2d path=hardware ddcaps2=00000000 judged=1', out)
        self.assertIn('[d3dsav] normal2d offscreen bits=16 masks=0000f800,000007e0,0000001f lock=0 blt=0 '
                      'stretch_fill=0', out)
        self.assertIn('MOCK Blt dst=120,142,184,206 flags=01000000', out)  # client 16,16 on the screen
        self.assertIn('[d3dsav] frames=3 ', out)
        self.assertIn('[d3dsav] normal2d primary samples=260 mismatches=0', out)
        self.assertIn('[d3dsav] normal2d window dc=1 samples=260 mismatches=0 judged=1', out)
        self.assertIn('[d3dsav] RESULT pass path=hardware api=7 mode=normal2d judged=1', out)
        self.assertIn('blts=6 flips=0', out)                                 # pattern + fill per frame
        # A HAL that renders windowed: the window samples are recorded, not judged.
        out = self.run_program('00080000', '0', '0', 'd3dsav.exe 7 3 2')
        self.assertIn('[d3dsav] RESULT pass path=hardware api=7 mode=normal2d judged=0', out)

    def test_d3d7_normal_level_2d_failures(self):
        """Round 10: wrong window or stretch output fails the "2" run with its stage."""
        import os
        for variable, stage in (('MOCK_BROKEN_WINDOW', 'normal2d-window'), ('MOCK_BROKEN_STRETCH', 'normal2d-offscreen')):
            with self.subTest(variable=variable):
                result = subprocess.run([str(self.binary), '00000000', '0', '0', 'd3dsav.exe 7 3 2'],
                                        capture_output=True, text=True, timeout=60, env={**os.environ, variable: '1'})
                self.assertEqual(result.returncode, 1, result.stdout[-3000:])
                self.assertIn('[d3dsav] RESULT fail stage=%s ' % stage, result.stdout)
                self.assertNotIn('RESULT pass', result.stdout)
        # Not judged where the HAL renders windowed (a GL window region GDI cannot read).
        result = subprocess.run([str(self.binary), '00080000', '0', '0', 'd3dsav.exe 7 3 2'], capture_output=True,
                                text=True, timeout=60, env={**os.environ, 'MOCK_BROKEN_WINDOW': '1'})
        self.assertEqual(result.returncode, 0, result.stdout[-3000:])
        self.assertIn('mismatches=260 judged=0 first=16,16', result.stdout)


if __name__ == '__main__':
    unittest.main()
