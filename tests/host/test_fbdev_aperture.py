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
    def fixture(self, source):
        folder = ROOT / 'build/host'
        folder.mkdir(parents=True, exist_ok=True)
        sanitizer = 'address,undefined' if os.environ.get('CIUKI_DISPLAY_ASAN') else 'undefined'
        with tempfile.TemporaryDirectory(prefix='fbdev-aperture-', dir=folder) as temp:
            binary = Path(temp) / 'transaction'
            flags = ['-std=c17', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
                     '-ffunction-sections', '-fdata-sections', '-fsanitize=' + sanitizer,
                     '-fno-sanitize-recover=all', '-I', str(ROOT / 'src/kernel/include')]
            objects, definitions = [], {}
            # Included-C fixtures compile exactly once. Audit the raw objects
            # before the real link, so section GC cannot hide a duplicate.
            for index, name in enumerate((source, 'fbdev_aperture_registry.c')):
                obj = Path(temp) / f'{index}.o'
                subprocess.run(['clang', *flags, '-c', str(ROOT / 'tests/host' / name), '-o', str(obj)], check=True)
                symbols = subprocess.check_output(['llvm-nm', '-g', '--defined-only', str(obj)], text=True)
                for line in symbols.splitlines():
                    fields = line.split()
                    if len(fields) != 3 or fields[1].upper() in ('W', 'V', 'C') or fields[2].startswith('__asan_'):
                        continue
                    self.assertNotIn(fields[2], definitions, (fields[2], name, definitions.get(fields[2])))
                    definitions[fields[2]] = name
                objects.append(str(obj))
            subprocess.run(['clang', *flags, '-Wl,--gc-sections,-z,start-stop-gc', *objects, '-o', str(binary)], check=True)
            subprocess.run([str(binary)], check=True, timeout=30)

    def test_transaction(self):
        self.fixture('fbdev_aperture_test.c')

    def test_native_front(self):
        self.fixture('fbdev_native_test.c')

    def test_target(self):
        flags = runpy.run_path(str(ROOT / 'scripts/build_kernel.py'))['CFLAGS']
        folder = ROOT / 'build/host'
        folder.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix='fbdev-aperture-target-', dir=folder) as temp:
            obj = Path(temp) / 'fbdev.o'
            subprocess.run(['clang', *flags, '-I', str(ROOT / 'src/kernel/include'),
                '-c', str(ROOT / 'src/kernel/drivers/fbdev.c'), '-o', str(obj)], check=True)
            definitions = subprocess.check_output(['llvm-nm', '--defined-only', '--extern-only', str(obj)], text=True)
            for name in ('fbdev_change_take_aperture', 'fbdev_aperture_quiesce', 'fbdev_aperture_restore',
                         'fbdev_native_publish', 'fbdev_native_snapshot', 'fbdev_native_access',
                         'fbdev_native_withdraw', 'fbdev_native_references',
                         'fbdev_native_attach', 'fbdev_native_attached', 'fbdev_native_shadow_round'):
                self.assertEqual(sum(line.split()[-1] == name for line in definitions.splitlines()), 1)
            subprocess.run(['llvm-size', str(obj)], check=True)


if __name__ == '__main__':
    unittest.main()
