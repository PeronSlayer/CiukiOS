"""Complete pinned X server I2C module: native protocol and allocation model.

No emulator, image, or i386 execution. Target compilation and symbol isolation
are also covered by test_xddx.py, using the very same shared source list.
"""
from pathlib import Path
import runpy
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]
XDDX = ROOT / 'src/kernel/drivers/video/xddx'
RECIPE = runpy.run_path(str(XDDX / 'build.py'))


class XddxI2cTests(unittest.TestCase):
    def test_protocol_and_lifecycle(self):
        subprocess.run([sys.executable, '-B', XDDX / 'generate.py', '--check'], check=True)
        folder = ROOT / 'build/host'
        folder.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix='xddx-i2c-', dir=folder) as temp:
            out = Path(temp)
            flags = ['-std=gnu99', '-O1', '-g', '-fsanitize=address,undefined',
                     '-fno-sanitize-recover=all', '-fno-omit-frame-pointer',
                     *RECIPE['includes']([], False)]
            objects = []
            for i, source in enumerate(RECIPE['SHARED']):
                obj = out / f'{i}.o'
                subprocess.run(['clang', *flags, '-Wno-everything', '-c', source, '-o', obj], check=True)
                objects.append(obj)
            binary = out / 'test'
            subprocess.run(['clang', *flags, '-Wall', '-Wextra', '-Werror', '-Wno-unused-parameter',
                            ROOT / 'tests/host/xddx_i2c_test.c', *objects, '-o', binary], check=True)
            subprocess.run([binary], check=True, timeout=30)


if __name__ == '__main__':
    unittest.main()
