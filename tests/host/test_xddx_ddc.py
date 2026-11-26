"""Pinned native DDC/EDID readers, allocation faults and soft-float support.

No emulator or kernel image. CIUKI_SKIP_H1=1 compiles and links the i386
binary but skips execution in the Codex sandbox. test_xddx.py audits the
same production SHARED composition under canonical target flags.
"""
from pathlib import Path
import os
import runpy
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]
XDDX = ROOT / 'src/kernel/drivers/video/xddx'
RECIPE = runpy.run_path(str(XDDX / 'build.py'))


def build_i386(out):
    """Real soft-float shared objects; hardware arithmetic in the oracle TU.

    Compilation/linking can run in the sandbox. Execution is the lead's H1
    gate. Keep the same i386 dialect as the existing DDX runtime models.
    """
    flags = ['-m32', '-march=pentiumpro', '-ffreestanding', '-fno-builtin',
             '-mno-80387', '-mno-sse', '-mno-sse2', '-mno-mmx', '-fno-strict-aliasing',
             '-std=gnu99', '-O2', '-g', '-Wno-everything',
             *RECIPE['includes']([], freestanding=True), '-DHAVE_CONFIG_H', '-DHAVE_XORG_CONFIG_H']
    objects = []
    # tests/host/xddx_rint_bits.c: the newlib rint (SHARED) through the integer ABI.
    for i, source in enumerate([*RECIPE['SHARED'], ROOT / 'tests/host/xddx_rint_bits.c']):
        obj = out / f'{i}.o'
        subprocess.run(['clang', *flags, '-c', source, '-o', obj], check=True)
        objects.append(obj)
    binary = out / 'test32'
    subprocess.run(['clang', '-m32', '-msse2', '-mfpmath=sse', '-std=gnu99', '-O1', '-g',
                    '-Wall', '-Wextra', '-Werror', '-Wno-unused-parameter',
                    *RECIPE['includes']([], False), ROOT / 'tests/host/xddx_ddc_test.c',
                    *objects, '-lm', '-o', binary], check=True)
    return binary


class XddxDdcTests(unittest.TestCase):
    def test_i386_readers_and_arithmetic(self):
        folder = ROOT / 'build/host'
        folder.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix='xddx-ddc-h1-', dir=folder) as temp:
            binary = build_i386(Path(temp))
            if os.environ.get('CIUKI_SKIP_H1') == '1':
                self.skipTest('i386 H1 linked; execution excluded; lead reruns outside sandbox')
            subprocess.run([binary], check=True, timeout=60)

    def test_readers_interpretation_and_faults(self):
        subprocess.run([sys.executable, '-B', XDDX / 'generate.py', '--check'], check=True)
        folder = ROOT / 'build/host'
        folder.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix='xddx-ddc-', dir=folder) as temp:
            out = Path(temp)
            flags = ['-std=gnu99', '-O1', '-g', '-fsanitize=address,undefined',
                     '-fno-sanitize-recover=all', '-fno-omit-frame-pointer',
                     *RECIPE['includes']([], False)]
            objects = []
            for i, source in enumerate([*RECIPE['SHARED'], ROOT / 'tests/host/xddx_rint_bits.c']):
                obj = out / f'{i}.o'
                subprocess.run(['clang', *flags, '-Wno-everything', '-c', source, '-o', obj], check=True)
                objects.append(obj)
            binary = out / 'test'
            subprocess.run(['clang', *flags, '-Wall', '-Wextra', '-Werror', '-Wno-unused-parameter',
                            ROOT / 'tests/host/xddx_ddc_test.c', *objects, '-lm', '-o', binary], check=True)
            subprocess.run([binary], check=True, timeout=60)


if __name__ == '__main__':
    unittest.main()
