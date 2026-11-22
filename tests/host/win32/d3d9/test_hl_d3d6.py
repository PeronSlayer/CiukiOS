"""fx-d3dhl: Half-Life-class Direct3D 6 on the SuperSavage fixture.

The complete Wine 9 DirectDraw (IDirectDraw4, IDirect3D3, IDirect3DDevice3)
over WineD3D, production opengl32 and the complete Mesa Savage driver with
the copied Linux DRM verifier, at 640x480 and 800x600 in 16 and 32 bpp, plus
the existing D3D7/8/9 scenes on the same boundary. Gates: sampled uploads,
hardware draws without fallback, software spans or GL errors, the drawn
plane is the plane each Flip presents, no attachment transfers, Alt+Tab loss
and RestoreAllSurfaces. Packets, not rasterized pixels; no PE32 execution.
"""
# SPDX-License-Identifier: MIT
import subprocess
import unittest

from scripts.win32 import wine9_d3d
from tests.host.win32.d3d9 import build


def prepared():
    return (wine9_d3d.OUTPUT / 'source/dlls/ddraw/Makefile.in').is_file() and \
        (wine9_d3d.OUTPUT / 'objects/include').is_dir()


@unittest.skipUnless(prepared(), 'Wine 9 source/objects not prepared (scripts/win32/wine9_d3d.py --cached --keep)')
class HalfLifeDirect3D6(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.binaries = {32: build.build_runner(driver='savage'), 16: build.build_runner(driver='savage', color=16)}

    def run_case(self, color, *args):
        result = subprocess.run([str(self.binaries[color]), *map(str, args)], capture_output=True, text=True,
                                timeout=300)
        self.assertEqual(result.returncode, 0, result.stdout[-4000:] + result.stderr[-4000:])
        return result.stdout

    def test_half_life_class_d3d6_modes(self):
        for color in (16, 32):
            for mode in ('640x480', '800x600'):
                with self.subTest(color=color, mode=mode):
                    out = self.run_case(color, 6, '--mode=' + mode)
                    self.assertIn(f'PASS Half-Life-class D3D6 {mode}x{color}:', out)
                    self.assertIn('two-stage and two-pass lightmaps', out)
                    self.assertEqual(out.count('PASS WGL selected-plane Flip'), 8)

    def test_software_renderer_on_wine_ddraw_where_its_frame_texture_fits(self):
        # Under Wine's DirectDraw a CPU-drawn flip chain reaches the screen
        # as one padded texture per frame. At 320x240 (512x256) it fits the
        # Mesa Savage limit under every heap layout; 640x480 (1024x512) needs
        # the 1024 that only large heaps give (the trial machine's with AGP,
        # fx-d3dsav round 2), and hl.exe's entry scopes the shim to hw.dll
        # (assets/win32/SHIMS.INI) so its software renderer keeps the authored
        # DirectDraw.
        for color in (16, 32):
            with self.subTest(color=color):
                out = self.run_case(color, 5)
                self.assertIn(f'PASS Half-Life software renderer under ddraw-wined3d 320x240x{color}:', out)

    def test_existing_scenes_on_the_savage_boundary(self):
        for color, version in ((32, 7), (32, 8), (32, 9), (16, 7), (16, 6)):
            with self.subTest(color=color, version=version):
                out = self.run_case(color, version)
                self.assertIn('PASS Wine 9 D3D' + str(version) if version != 6 else 'PASS Half-Life-class D3D6', out)


if __name__ == '__main__':
    unittest.main()
