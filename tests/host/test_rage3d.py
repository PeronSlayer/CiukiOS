"""Compiler and preinitialized CCE ring evidence, never silicon qualification."""
from pathlib import Path
import ast
import os
import re
import subprocess
import unittest
ROOT = Path(__file__).resolve().parents[2]
VIDEO = ROOT / 'src/kernel/drivers/video'
OUT = ROOT / 'build/host/rage3d'

class Rage3DTests(unittest.TestCase):
    def run_fixture(self, name, sources):
        OUT.mkdir(parents=True, exist_ok=True)
        sanitizer = 'address,undefined' if os.environ.get('CIUKI_DISPLAY_ASAN') else 'undefined'
        binary = OUT / name
        subprocess.run(['clang', '-std=c17', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
            '-fsanitize=' + sanitizer, '-fno-sanitize-recover=undefined',
            '-I', str(ROOT / 'src/kernel/include'),
            str(ROOT / ('tests/host/rage3d_' + name + '_test.c')),
            *[str(ROOT / p if p.startswith('tests/') else VIDEO / p) for p in sources],
            '-lm', '-o', str(binary)], check=True)
        subprocess.run([str(binary)], check=True)

    def test_compiler_and_fallback(self):
        self.run_fixture('compiler', ('rage128/rage3d.c', 'render3d.c', 'render3d_scalar.c', 'render3d_transport.c'))

    def test_ring(self):
        self.run_fixture('ring', ('rage128/rage3d.c', 'tests/host/rage3d_ring.c', 'render3d.c', 'render3d_scalar.c'))

    @unittest.skipIf(os.environ.get('CIUKI_SKIP_H1') == '1' or os.environ.get('CIUKI_SKIP_I386') == '1',
                     'H1: lead reruns outside the sandbox')
    def test_h1_fallback(self):
        import sys
        if str(ROOT) not in sys.path:
            sys.path.insert(0, str(ROOT))
        from tests.host.win32.gl.test_gl import Rage128GLTests, check_rage128_h1
        Rage128GLTests.build(sanitize=bool(os.environ.get('CIUKI_DISPLAY_ASAN')),
                            kernel_family='rage128', ubsan=True)
        result = subprocess.run([str(Rage128GLTests.binary), '--rage128-fallback'],
                                capture_output=True, text=True, timeout=300)
        print(result.stdout, end='')
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        check_rage128_h1(result.stdout)

    def test_target_objects(self):
        OUT.mkdir(parents=True, exist_ok=True)
        tree = ast.parse((ROOT / 'scripts/build_kernel.py').read_text())
        # D-F4 forbids the earlier DMA research helper in the production image.
        self.assertNotIn('rage128/rage3d_ring.c', (ROOT / 'scripts/build_kernel.py').read_text())
        env = {'ROOT': ROOT}
        for node in tree.body:
            if isinstance(node, ast.Assign) and any(isinstance(t, ast.Name) and t.id in ('KERNEL_FRAME_LIMIT', 'CFLAGS') for t in node.targets):
                exec(compile(ast.Module(body=[node], type_ignores=[]), '<flags>', 'exec'), env)
        definitions = {}
        for name in ('rage128/rage3d.c', 'tests/host/rage3d_ring.c', 'rage128/driver.c', 'rage128/engine.c'):
            obj = OUT / (name.replace('/', '_') + '.o')
            subprocess.run(['clang', *env['CFLAGS'], '-I', str(ROOT / 'src/kernel/include'),
                            '-c', str(ROOT / name if name.startswith('tests/') else VIDEO / name), '-o', str(obj)], check=True)
            nm = subprocess.check_output(['nm', '--defined-only', '--extern-only', str(obj)], text=True)
            for line in nm.splitlines():
                row = line.split()
                if len(row) != 3 or row[1].upper() == 'W':
                    continue
                self.assertNotIn(row[2], definitions)
                definitions[row[2]] = obj
            dis = subprocess.check_output(['objdump', '-d', str(obj)], text=True)
            self.assertNotRegex(dis, r'\b(?:xmm\d|mm[0-7]|fld|fst|fadd|fmul|fdiv)\b')
        print(f'PASS i686 frame limit, no FPU/SIMD, nm: {len(definitions)} unique external definitions')

if __name__ == '__main__':
    unittest.main()
