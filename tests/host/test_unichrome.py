"""f2-108: sequential fake-register and i686 compile checks, no guest/image."""
from pathlib import Path
import os
import runpy
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]


class UniChromeTests(unittest.TestCase):
    def test_operational_ddx_lifecycle(self):
        # Native register algorithms remain unit-tested below. Production
        # activation moved to the complete DDX; exercise that real adapter,
        # never a successful replacement callback in the legacy fixture.
        import importlib.util
        path=ROOT/'tests/host/test_openchrome_ddx.py'
        spec=importlib.util.spec_from_file_location('openchrome_owner_tests',path)
        module=importlib.util.module_from_spec(spec);spec.loader.exec_module(module)
        module.OpenChromeDdxTests('test_kernel_owner').test_kernel_owner()

    def test_registers_and_lifecycle(self):
        folder = ROOT / 'build/host'
        folder.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix='unichrome-', dir=folder) as tmp:
            binary = Path(tmp) / 'test'
            # As in the part A suite: opt in to ASan where LeakSanitizer can
            # run. Never alter ASAN_OPTIONS or suppress leak checking.
            sanitizer = 'address,undefined' if os.environ.get('CIUKI_DISPLAY_ASAN') else 'undefined'
            subprocess.run([
                'clang', '-std=c17', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
                '-fsanitize=' + sanitizer, '-fno-sanitize-recover=undefined',
                '-I', str(ROOT / 'src/kernel/include'),
                str(ROOT / 'tests/host/unichrome_test.c'),
                *[str(ROOT / f'src/kernel/drivers/video/unichrome/{name}.c') for name in ('engine','unichrome3d','unichrome3d_state','unichrome3d_backend','unichrome3d_probe')],
                str(ROOT / 'src/kernel/drivers/video/render3d.c'),
                str(ROOT / 'src/kernel/drivers/video/render3d_scalar.c'),
                str(ROOT / 'src/kernel/drivers/video/swdib.c'),
                str(ROOT / 'src/kernel/lib/fmt.c'), str(ROOT/'tests/host/display_driver_stubs.c'), '-o', str(binary)
            ], check=True)
            subprocess.run([str(binary)], check=True)

    def test_target_and_linkage(self):
        flags = runpy.run_path(str(ROOT / 'scripts/build_kernel.py'))['CFLAGS']
        folder = ROOT / 'build/host'
        folder.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix='unichrome-target-', dir=folder) as tmp:
            objects = []
            for name in ('engine', 'driver', 'unichrome3d', 'unichrome3d_state', 'unichrome3d_backend', 'unichrome3d_probe', 'unichrome3d_owner'):
                target = Path(tmp) / ('unichrome_' + name + '.o')
                subprocess.run(['clang', *flags, '-I', str(ROOT / 'src/kernel/include'),
                                '-c', str(ROOT / f'src/kernel/drivers/video/unichrome/{name}.c'),
                                '-o', str(target)], check=True)
                objects.append(target)
            # A native port, not a hosted donor library. Check the actual
            # external definitions as well as duplicate exports between units.
            symbols = []
            for target in objects:
                text = subprocess.run(['nm', '-g', '--defined-only', str(target)],
                                      check=True, text=True, capture_output=True).stdout
                symbols += [line.split()[-1] for line in text.splitlines()]
                if 'unichrome3d' in target.stem:
                    disassembly = subprocess.check_output(['objdump', '-d', str(target)], text=True)
                    self.assertNotRegex(disassembly, r'\b(?:xmm\d|mm[0-7]|fld|fst|fadd|fmul|fdiv)\b')
            self.assertEqual(len(symbols), len(set(symbols)))
            self.assertEqual(set(symbols), {'uc_engine_init', 'uc_engine_quarantine',
                                          'uc_engine_probe', 'uc_engine_quiesce', 'uc_pci_supported', 'unichrome_driver',
                                          'uc3d_chip_class', 'uc3d_framebuffer_format', 'uc3d_fixed_ieee', 'uc3d_surface_layout',
                                          'uc3d_texture_layout', 'uc3d_heap_candidate', 'uc3d_verify',
                                          'uc3d_target_packet', 'uc3d_texture_packet', 'uc3d_triangle_packet',
                                          'uc3d_state_packet','uc3d_state_word','uc3d_sampler_word',
                                          'uc3d_backend','uc3d_dispatch','uc3d_selfcheck','uc3d_probe',
                                          'uc3d_download_rows','uc3d_probe_upload','uc3d_request_work','uc3d_budgets',
                                          'uc3d_probe_minimum','uc3d_probe_precision','uc3d_probe_fullsize',
                                          'uc3d_boot_diagnostic','uc3d_desktop_presented','uc3d_owner_stop',
                                          'uc3d_owner_prepare','uc3d_owner_attach',
                                          'uc3d_media_enter','uc3d_media_leave',  # same fbdev presenter without a Mesa heap
                                          'uc3d_owner_admission_pending',  # fx-glqual: render3d_backend.admission_pending
                                          'uc3d_mesa_call','uc3d_mesa_submit','uc3d_mesa_initialize','uc3d_mesa_retire',
                                          'uc3d_mesa_transfer','uc3d_mesa_present','uc3d_mesa_present_plane',
                                          'uc3d_mesa_present_rects',  # fx-gpuhist round 24: mesa_owner.c present_window
                                          'uc3d_precision_gate',
                                          'unichrome_module_exit','unichrome3d_module_release',  # fx-kmod K2: exit
                                          'uc3d_probe_join',  # fx-kmod K2 (lane unbind): the probe worker's join
                                          'uc_engine_retrace'})  # fx-recland: one retrace wait, engine.c and ddx.c's failed-lifetime home
        builder = (ROOT / 'scripts/build_kernel.py').read_text()
        for name in ('unichrome/engine.c', 'unichrome/driver.c', 'unichrome/unichrome3d.c'):
            self.assertIn('"' + name + '"', builder)


if __name__ == '__main__':
    unittest.main()
