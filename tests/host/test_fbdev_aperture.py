"""Production fbdev/native aperture transfer on the real registry.

Sequential host compilation/execution only. UBSan by default, optional ASan
retains normal leak detection; sandbox callers supply their own exception.
"""
from pathlib import Path
import os
import runpy
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]


class FbdevApertureTests(unittest.TestCase):
    def test_transaction(self):
        folder = ROOT / 'build/host'
        folder.mkdir(parents=True, exist_ok=True)
        sanitizer = 'address,undefined' if os.environ.get('CIUKI_DISPLAY_ASAN') else 'undefined'
        with tempfile.TemporaryDirectory(prefix='fbdev-aperture-', dir=folder) as temp:
            binary = Path(temp) / 'transaction'
            subprocess.run(['clang', '-std=c17', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
                '-ffunction-sections', '-fdata-sections', '-Wl,--gc-sections,-z,start-stop-gc',
                '-fsanitize=' + sanitizer, '-fno-sanitize-recover=all',
                '-I', str(ROOT / 'src/kernel/include'),
                str(ROOT / 'tests/host/fbdev_aperture_test.c'),
                str(ROOT / 'tests/host/fbdev_aperture_registry.c'), '-o', str(binary)], check=True)
            subprocess.run([str(binary)], check=True, timeout=30)

    def test_target(self):
        flags = runpy.run_path(str(ROOT / 'scripts/build_kernel.py'))['CFLAGS']
        folder = ROOT / 'build/host'
        folder.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix='fbdev-aperture-target-', dir=folder) as temp:
            obj = Path(temp) / 'fbdev.o'
            subprocess.run(['clang', *flags, '-I', str(ROOT / 'src/kernel/include'),
                '-c', str(ROOT / 'src/kernel/drivers/fbdev.c'), '-o', str(obj)], check=True)
            definitions = subprocess.check_output(['llvm-nm', '--defined-only', '--extern-only', str(obj)], text=True)
            for name in ('fbdev_change_take_aperture', 'fbdev_aperture_quiesce', 'fbdev_aperture_restore'):
                self.assertEqual(sum(line.split()[-1] == name for line in definitions.splitlines()), 1)
            subprocess.run(['llvm-size', str(obj)], check=True)


if __name__ == '__main__':
    unittest.main()
