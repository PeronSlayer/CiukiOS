"""GLU production algorithms, PE ABI/import closure, builtin deployment."""
# SPDX-License-Identifier: MIT
import json
from pathlib import Path
import subprocess
import unittest
from scripts.win32 import census, glu32

ROOT = Path(__file__).resolve().parents[4]
HERE = Path(__file__).resolve().parent


class GLUTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.out = ROOT/'build/host/win32/glu'
        cls.out.mkdir(parents=True, exist_ok=True)
        flags = ['-std=c17', '-D_GNU_SOURCE', '-DW32_HOST_MODEL', '-O1', '-g',
                 '-Wall', '-Wextra', '-Werror', '-Wno-unused-function',
                 '-fsanitize=address,undefined', '-fno-sanitize-recover=all',
                 '-I'+str(ROOT/'sdk/win32/include'), '-I'+str(ROOT/'src/kernel/include')]
        objects = glu32.host_objects(cls.out, flags)
        cls.oracle = cls.out/'oracle'
        subprocess.run(['clang', *flags, str(HERE/'oracle.c'), str(HERE/'heap.c'),
                        *map(str, objects), '-lm', '-o', str(cls.oracle)], check=True)

    def test_freestanding_jump_allocation_failure_cleanup(self):
        # Compare the production compiler jump buffer without ASan's host
        # stack instrumentation; the same oracle counts every live block.
        flags = ['-std=c17', '-D_GNU_SOURCE', '-DW32_HOST_MODEL', '-DCIUKI_GLU_BUILTIN_SETJMP',
                 '-O2', '-g', '-Wall', '-Wextra', '-Werror', '-Wno-unused-function',
                 '-I'+str(ROOT/'sdk/win32/include'), '-I'+str(ROOT/'src/kernel/include')]
        objects = glu32.host_objects(self.out/'freestanding-jump', flags)
        oracle = self.out/'oracle-freestanding-jump'
        subprocess.run(['clang', *flags, str(HERE/'oracle.c'), str(HERE/'heap.c'),
                        *map(str, objects), '-lm', '-o', str(oracle)], check=True)
        result = subprocess.run([str(oracle)], capture_output=True, text=True, timeout=60)
        self.assertEqual(result.returncode, 0, result.stdout+result.stderr)
        self.assertIn('PASS tessellation holes', result.stdout)
        print(result.stdout, end='')

    def test_numerics_pixels_callbacks_and_malformed_inputs(self):
        result = subprocess.run([str(self.oracle)], capture_output=True, text=True, timeout=60)
        self.assertEqual(result.returncode, 0, result.stdout+result.stderr)
        print(result.stdout, end='')

    def test_pe_exports_imports_scalar_and_fixture(self):
        record = glu32.build(self.out/'builtin')
        info = census.inspect((self.out/'builtin/glu32.dll').read_bytes())
        names = {n for row in info['exports'] for n in row['names']}
        self.assertEqual(len(names), 38)
        self.assertTrue({'gluPerspective','gluProject','gluBuild2DMipmaps','gluSphere',
                         'gluTessCallback','gluTessBeginPolygon','gluNextContour'} <= names)
        self.assertNotIn('gluNewNurbsRenderer', names)
        audit = json.loads((self.out/'builtin/glu32-audit.json').read_text())
        self.assertFalse(audit['simd_instructions'])
        self.assertEqual(record['sha256'], audit['sha256'])
        read = subprocess.check_output(['llvm-readobj','--coff-imports',str(self.out/'builtin/glu32.dll')], text=True)
        self.assertIn('Name: opengl32.dll',read)
        self.assertIn('Name: kernel32.dll',read)
        self.assertNotIn('msvcrt',read.lower())
        # The fixture statically imports GLU and asks kernel32 for its exports.
        from scripts.win32 import opengl32
        exe=opengl32.build_exercise(self.out/'fixture')
        pe=census.inspect(exe.read_bytes())
        self.assertTrue(pe['imports'])
        read=subprocess.check_output(['llvm-readobj','--coff-imports',str(exe)],text=True)
        self.assertIn('Name: glu32.dll',read)
        self.assertIn('GetProcAddress',read)


if __name__ == '__main__':
    unittest.main()
