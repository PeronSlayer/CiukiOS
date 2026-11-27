"""Whole Utah-GLX NV03 driver: build, host harness, kernel verifier and executor.

The upstream selection path (GlxExtensionInit -> chipset RIVA128 -> nv driver)
runs unmodified around the CiukiOS glue. See docs/design/gpu-historical-ports.md
(Round 14). One test builds the closure once; the C harness is the only runner.
"""
from pathlib import Path
import runpy
import shutil
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]
RECIPE = runpy.run_path(str(ROOT / 'sdk/utah-historical/build.py'))
KERNEL = ROOT / 'src/kernel/drivers/video/riva128'
SAN = ['-fsanitize=address,undefined', '-fno-sanitize-recover=undefined', '-fno-omit-frame-pointer']


def build_closure(out, sanitize=True):
    """Whole driver closure, compiled i386 like the earlier Utah source test."""
    return RECIPE['build'](out, extra_flags=SAN if sanitize else ())


def link_harness(out, result, source, name):
    """Compile a C harness with the same include path and link the closure."""
    tree = result['tree']
    flags = (RECIPE['base_flags'](SAN) + RECIPE['includes'](tree, out, out / 'gen') +
             ['-I', str(tree / 'servGL/hwglx/nv')])
    binary = out / name
    kernel = []
    for unit in ('nv3_3d_verify', 'nv3_3d_exec'):
        obj = out / (unit + '.o')
        subprocess.run(['clang', '-m32', '-std=c17', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
                        '-Wno-unused-parameter', *SAN, '-I', str(ROOT / 'src/kernel/include'),
                        '-c', str(KERNEL / (unit + '.c')), '-o', str(obj)], check=True)
        kernel.append(str(obj))
    subprocess.run(['clang', *flags, '-std=gnu99', '-O1', '-g', '-I', str(ROOT / 'src/kernel/include'),
                    str(source), *kernel, *map(str, result['objects']), '-no-pie', '-lm', '-o', str(binary)],
                   check=True)
    return binary


class UtahNV03(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        parent = ROOT / 'build/host'
        parent.mkdir(parents=True, exist_ok=True)
        cls.temp = tempfile.mkdtemp(prefix='utah-nv03-', dir=parent)
        cls.out = Path(cls.temp)
        cls.result = build_closure(cls.out)

    @classmethod
    def tearDownClass(cls):
        shutil.rmtree(cls.temp, ignore_errors=True)

    def test_module_composition(self):
        """Every unit of the selected configuration is linked; the only
        externals are libc/libm; the replaced loaders are really absent."""
        names = self.result['names']
        self.assertEqual(len(names), 87)
        self.assertEqual(sum(n.startswith('m_') for n in names), 68)
        self.assertEqual(sum(n.startswith('n_') for n in names), 4)
        self.assertIn('ciuki_riva_glue', names)
        for gone in ('n_riva_symbols', 'c_glx_symbols', 's_glx_log'):
            self.assertNotIn(gone, names)
        self.assertEqual(sorted(set(self.result['external']) - RECIPE['LIBC'] -
                                {s for s in self.result['external'] if s.startswith(('__asan', '___asan', '__ubsan', '__sanitizer'))}), [])
        for old, new in (('GLX_MAX_CLIENTS + 1', 'GLX_MAX_CLIENTS'),):
            self.assertNotIn(old, (self.result['tree'] / 'servGL/serverglx/glx_clients.c').read_text())
        text = (self.result['tree'] / 'servGL/hwglx/nv/riva_glx.c').read_text()
        self.assertEqual(text.count('ciuki_riva_pixel('), 6)
        self.assertNotIn('|| (y >=', text)
        # The vendored originals stay untouched by the build copy.
        archive = RECIPE['UTAH'] / 'upstream/debian-cvs-20010702/servGL/hwglx/nv/riva_glx.c'
        self.assertNotIn('ciuki_riva', archive.read_text())

    def test_verifier_mutations_and_executor(self):
        """nv3_3d_verify/nv3_3d_exec on their own: refusals, 4608 single-bit
        mutants executed on a guarded surface model, executor ordering."""
        binary = self.out / 'nv3-verify'
        subprocess.run(['clang', '-m32', '-std=gnu11', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
                        '-Wno-unused-parameter', '-Wno-unused-function', *SAN,
                        '-I', str(ROOT / 'src/kernel/include'),
                        str(ROOT / 'tests/host/nv3_3d_verify_test.c'), str(KERNEL / 'nv3_3d_verify.c'),
                        str(KERNEL / 'nv3_3d_exec.c'), '-lm', '-o', str(binary)], check=True)
        done = subprocess.run([str(binary)], text=True, capture_output=True)
        sys.stdout.write(done.stdout)
        sys.stderr.write(done.stderr)
        self.assertEqual(done.returncode, 0)

    def test_whole_driver_to_first_triangle(self):
        binary = link_harness(self.out, self.result, ROOT / 'tests/host/gpuhist_utah_test.c', 'utah-nv03')
        done = subprocess.run([str(binary)], cwd=self.out, text=True, capture_output=True)
        sys.stdout.write(done.stdout)
        sys.stderr.write(done.stderr)
        self.assertEqual(done.returncode, 0)
        for marker in ('riva glx enabled: 1', 'model coverage', 'software diagnostic: shared',
                       'feature scene:', 'swap: 1 blit(s)'):
            self.assertIn(marker, done.stdout)


if __name__ == '__main__':
    unittest.main()
