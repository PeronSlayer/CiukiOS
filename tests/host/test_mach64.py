"""Mach64 hardware-check page dispatch (the 2D owner is the X.Org DDX: test_mach64_ddx.py)."""
from pathlib import Path
import os
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]

class Mach64Tests(unittest.TestCase):
    def run_host(self, source, extra=(), page=False):
        folder = ROOT / 'build/host'
        folder.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix='mach64-', dir=folder) as tmp:
            binary = Path(tmp) / 'test'
            if page:
                code = (ROOT / 'src/kernel/core/hardware_check.c').read_text()
                first = code.index('static void accelerator_compare(')
                last = code.index('\nstatic void audio_check(', first)
                # fx-kmod K2: the page calls the registry's entry points through the weak
                # declarations at the top of hardware_check.c; the extract keeps them.
                weak = [line for line in code.splitlines() if line.startswith('#pragma weak ') and
                        line.split()[2] in ('display_driver_enter', 'display_driver_leave',
                                            'display_driver_is_stub', 'fbdev_accel_stub_load')]
                (Path(tmp) / 'display_check_page.inc').write_text('\n'.join(weak) + '\n' + code[first:last])
            sanitizer = 'address,undefined' if os.environ.get('CIUKI_DISPLAY_ASAN') else 'undefined'
            subprocess.run(['clang', '-std=c17', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
                '-fsanitize=' + sanitizer, '-fno-sanitize-recover=undefined',
                '-I', str(ROOT / 'src/kernel/include'), '-I', tmp, str(ROOT / source),
                str(ROOT / 'src/kernel/drivers/video/mach64/engine.c'),
                *(str(ROOT / s) for s in extra), str(ROOT/'tests/host/display_driver_stubs.c'), '-o', str(binary)], check=True)
            subprocess.run([str(binary)], check=True)

    # fx-gap61 (mach64ddx): the Haiku-derived engine and its fake-register
    # fixtures (engine, registry/framebuffer) were retired with the 2D owner;
    # the X.Org DDX port is covered by test_mach64_ddx.py.
    def test_hardware_check_page(self):
        self.run_host('tests/host/mach64_hardware_check_test.c', ['src/kernel/lib/fmt.c'], page=True)

if __name__ == '__main__':
    unittest.main()
