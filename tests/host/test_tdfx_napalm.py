"""Whole original Glide VSA-100 pair programming on a register fixture."""
from pathlib import Path
import runpy
import subprocess
import sys
import tempfile
import unittest
import re

ROOT = Path(__file__).resolve().parents[2]
PORT = ROOT / 'third_party/glide3x/ciuki'


class Napalm(unittest.TestCase):
    def test_fsaa_configuration(self):
        original = (PORT.parent / 'glide3x/h5/glide3/src/gpci.c').read_text()
        wire = (ROOT / 'src/kernel/drivers/video/tdfx/mesa_wire.h').read_text()
        names = r'"FX_GLIDE_AA[248]_OFFSET_[XY][0-7]"'
        self.assertEqual(set(re.findall(names, original)), set(re.findall(names, wire)))
        self.assertEqual(len(re.findall(names, wire)), 28)
        folder = ROOT / 'build/host'
        folder.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix='tdfx-aa-', dir=folder) as temp:
            binary = Path(temp) / 'test'
            subprocess.run(['clang', '-std=gnu99', '-O1', '-g', '-fsanitize=address,undefined',
                            '-fno-sanitize-recover=all', '-fno-omit-frame-pointer', '-w', '-I', str(ROOT),
                            str(PORT / 'napalm.c'), str(PORT / 'gen/napalm_upstream.c'),
                            str(ROOT / 'tests/host/tdfx_napalm_aa_test.c'), '-o', str(binary)], check=True)
            subprocess.run([str(binary)], check=True, timeout=30)

    def test_individual_chip_readback(self):
        folder = ROOT / 'build/host'
        folder.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix='tdfx-readback-', dir=folder) as temp:
            binary = Path(temp) / 'test'
            subprocess.run(['clang', '-std=gnu99', '-O1', '-g', '-fsanitize=address,undefined',
                            '-fno-sanitize-recover=all', '-fno-omit-frame-pointer', '-w', '-I', str(ROOT),
                            str(PORT / 'napalm.c'), str(PORT / 'gen/napalm_upstream.c'),
                            str(ROOT / 'tests/host/tdfx_napalm_readback_test.c'), '-o', str(binary)], check=True)
            subprocess.run([str(binary)], check=True, timeout=60)

    def test_final_packing(self):
        subprocess.run([sys.executable, '-B', str(PORT / 'generate_pack.py'), '--check'], check=True)
        folder = ROOT / 'build/host'
        folder.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix='tdfx-pack-', dir=folder) as temp:
            binary = Path(temp) / 'test'
            subprocess.run(['clang', '-std=gnu99', '-O1', '-g', '-fsanitize=address,undefined',
                            '-fno-sanitize-recover=all', '-fno-omit-frame-pointer', '-w', '-I', str(ROOT),
                            str(PORT / 'napalm_pack.c'), str(PORT / 'gen/napalm_pack_upstream.c'),
                            str(ROOT / 'tests/host/tdfx_napalm_pack_test.c'), '-o', str(binary)], check=True)
            subprocess.run([str(binary)], check=True, timeout=30)

    def test_texture_layout_sums(self):
        folder = ROOT / 'build/host'
        folder.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix='tdfx-texture-', dir=folder) as temp:
            binary = Path(temp) / 'test'
            subprocess.run(['clang', '-std=gnu99', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
                            '-Wno-unused-function', '-fsanitize=address,undefined', '-fno-sanitize-recover=all',
                            '-I', str(ROOT), str(ROOT / 'tests/host/tdfx_texture_layout_test.c'),
                            '-o', str(binary)], check=True)
            subprocess.run([str(binary)], check=True, timeout=30)

    def test_upstream_and_platform(self):
        subprocess.run([sys.executable, '-B', str(PORT / 'generate_napalm.py'), '--check'], check=True)
        subprocess.run([sys.executable, '-B', str(PORT / 'generate_texture.py'), '--check'], check=True)
        subprocess.run([sys.executable, '-B', str(PORT / 'generate_pack.py'), '--check'], check=True)
        folder = ROOT / 'build/host'
        folder.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix='tdfx-napalm-', dir=folder) as temp:
            objects = []
            for source in (PORT / 'napalm.c', PORT / 'gen/napalm_upstream.c', ROOT / 'tests/host/tdfx_napalm_test.c'):
                target = Path(temp) / (source.stem + '.o')
                subprocess.run(['clang', '-std=gnu99', '-O1', '-g', '-fsanitize=address,undefined',
                                '-fno-sanitize-recover=all', '-fno-omit-frame-pointer', '-w', '-I', str(ROOT),
                                '-c', str(source), '-o', str(target)], check=True)
                objects.append(target)
            binary = Path(temp) / 'test'
            subprocess.run(['clang', '-fsanitize=address,undefined', *map(str, objects), '-o', str(binary)], check=True)
            subprocess.run([str(binary)], check=True, timeout=30)
            # Canonical freestanding kernel profile and duplicate external
            # symbols against the original user-space Glide archive.
            flags = runpy.run_path(str(ROOT / 'scripts/build_kernel.py'))['CFLAGS']
            symbols = set()
            for source in (PORT / 'napalm.c', PORT / 'gen/napalm_upstream.c',
                           PORT / 'napalm_pack.c', PORT / 'gen/napalm_pack_upstream.c'):
                target = Path(temp) / ('kernel-' + source.stem + '.o')
                subprocess.run(['clang', *flags, '-Wno-unused-parameter', '-Wno-unused-variable',
                                '-Wno-unused-but-set-variable', '-Wno-uninitialized',
                                '-c', str(source), '-o', str(target)], check=True)
                for line in subprocess.check_output(['nm', '-g', '--defined-only', str(target)], text=True).splitlines():
                    symbol = line.split()[-1]
                    self.assertNotIn(symbol, symbols)
                    symbols.add(symbol)
            for archive in (ROOT / 'build/host').glob('mesa-*/libmesa*.a'):
                upstream = {line.split()[-1] for line in subprocess.check_output(
                    ['nm', '-g', '--defined-only', str(archive)], text=True).splitlines() if len(line.split()) >= 3}
                self.assertFalse(symbols & upstream, symbols & upstream)
            self.assertTrue(all(s.startswith('tdfx_') for s in symbols))


if __name__ == '__main__':
    unittest.main()
