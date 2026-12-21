"""fx-gtatexconv: GTA III's first-run texture conversion on Direct3D 8 (rwconv.c).

The T23 trial (upd14j, boot 197) stopped in the conversion screen. This runs
the conversion's Direct3D 8 sequence (the trial's device: HAL, hardware
vertex processing with a pure device, 640x480 R5G6B5 full screen, flip, D16;
the RenderWare raster-format questions; per dictionary managed textures
created, written and read back through LockRect, then released, a progress
frame between dictionaries) on the complete upstream COM -> WineD3D ->
production WGL/Mesa Savage path at the T23's 16-bit 640x480 mode, with and
without every converted texture drawn, and checks the d3d8 device-failure
records (third_party/wine9-d3d, fx-gtatexconv).
fx-gtamenu2 also keeps the menu live during a dictionary load and checks
the bound GL images and transfers to the local and AGP texture heaps.
SPDX-License-Identifier: MIT
"""
import re
import subprocess
import unittest

from scripts.win32 import wine9_d3d


def wine9_prepared():
    return (wine9_d3d.OUTPUT / 'source/dlls/ddraw/Makefile.in').is_file() and \
        (wine9_d3d.OUTPUT / 'objects/include').is_dir()


@unittest.skipUnless(wine9_prepared(), 'Wine 9 source/objects not prepared (scripts/win32/wine9_d3d.py --cached --keep)')
class RenderWareConversionTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        from tests.host.win32.d3d9 import build
        cls.binary = build.build_runner(driver='savage', color=16)

    def run_case(self, mode):
        result = subprocess.run([str(self.binary), '8', '--mode=640x480', mode], capture_output=True, text=True,
                                timeout=600)
        self.assertEqual(result.returncode, 0, result.stdout[-4000:] + result.stderr[-4000:])
        return result.stdout

    def test_conversion_sequence(self):
        out = self.run_case('--rwconv')
        self.assertIn('RWCONV CheckDeviceFormat raster=PAL8 format=41 hr=8876086a', out)
        self.assertIn('RWCONV dictionaries=160 textures=3840 levels=11520 wrong_bytes=0 presents=161 gl_errors=0', out)
        self.assertIn('PASS fx-gtatexconv RenderWare conversion sequence on D3D8', out)
        self.assertIn('PASS fx-gtatexconv d3d8 device-failure records', out)

    def test_conversion_with_every_texture_drawn(self):
        out = self.run_case('--rwconv-draw')
        self.assertIn('presents=321 gl_errors=0', out)
        self.assertIn('draw=1', out)
        self.assertIn('PASS fx-gtatexconv RenderWare conversion sequence on D3D8', out)

    def test_legacy_texture_transitions_and_indexed_frames(self):
        out = self.run_case('--rwframe')
        self.assertIn('PASS legacy sampler transitions, seven formats and DXT1/3/5 alpha mips', out)
        for variant in range(4):
            self.assertIn(f'RWFRAME variant={variant} frame=3 draws=384 begin=0 elements=384', out)
        self.assertIn('D3D_MESA GL_errors=0', out)
        self.assertIn('fallback=0 software_spans=0', out)

    def test_dictionary_after_live_menu(self):
        for mode, grant in (('--rwstream', 16 << 20), ('--rwstream-local', 0)):
            with self.subTest(mode=mode):
                out = self.run_case(mode)
                self.assertIn(f'RWSTREAM initial={15532032 + grant} menu=36 small=16 chunk=67584 reads=1 hr=00000000', out)
                self.assertGreater(int(re.search(r'transfer=(\d+)', out)[1]), 15532032 + grant)
                self.assertEqual(int(re.search(r'agp_heap uploads=(\d+)', out)[1]) > 0, bool(grant))
                self.assertIn('PASS fx-gtamenu2 D3D8 dictionary', out)


if __name__ == '__main__':
    unittest.main()
