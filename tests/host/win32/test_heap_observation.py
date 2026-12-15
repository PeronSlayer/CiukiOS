"""Heap boundaries and production allocator layout, without guest execution."""
import os
from pathlib import Path
import subprocess
import sys
import unittest

ROOT = Path(__file__).resolve().parents[3]
sys.path.insert(0, str(ROOT))


class HeapObservationTests(unittest.TestCase):
    def test_retained_address_after_direct_rtl_reuse(self):
        from tests.host.win32 import test_kernel32
        builder = test_kernel32.Kernel32Files()
        native = builder.build_heap('observation-reuse',
                                    ('tests/host/win32/heap_observation_reuse.c',),
                                    ['-O1', '-g', '-fsanitize=address,undefined',
                                     '-fno-sanitize-recover=all'])
        for state in ('released', 'unreleased'):
            with self.subTest(state=state):
                result = subprocess.run([native, state], capture_output=True, text=True, timeout=30)
                self.assertEqual(result.returncode, 0, result.stdout+result.stderr)
                self.assertIn('PASS retained '+state+' address', result.stdout)
                print(result.stdout, end='')

    def test_no_traced_memory_imports(self):
        """Check the actual COFF code, including compiler-generated calls."""
        from scripts.win32 import builtins
        out = ROOT / 'build/host/win32/heap-observation'
        out.mkdir(parents=True, exist_ok=True)
        obj = out / 'core.obj'
        subprocess.run(['clang', *builtins.compile_flags(), '-c',
                        str(ROOT/'sdk/win32/kernel32/core.c'), '-o', str(obj)], check=True)
        asm = subprocess.check_output(['llvm-objdump', '-dr', str(obj)], text=True)
        exports = {'_HeapAlloc@12', '_HeapFree@12', '_HeapReAlloc@16', '_HeapSize@12'}
        found = set()
        name = ''
        for line in asm.splitlines():
            if line.endswith('>:') and ' <' in line:
                name = line.split(' <')[-1][:-2]
                if name in exports:
                    found.add(name)
            if name in exports or name.startswith('_k32_heap_trace'):
                self.assertNotRegex(line, r'\b_(memcpy|memset|memmove)\b', name)
        self.assertEqual(found, exports)

    def test_api_boundaries(self):
        out = ROOT / 'build/host/win32/heap-observation'
        out.mkdir(parents=True, exist_ok=True)
        binary = out / 'boundary'
        subprocess.run(['clang', '-std=c17', '-DW32_HOST_MODEL', '-O1', '-g',
                        '-Wall', '-Wextra', '-Werror', '-ffunction-sections', '-fdata-sections',
                        '-Wl,--gc-sections', '-fsanitize=address,undefined', '-fno-sanitize-recover=all',
                        '-I'+str(ROOT/'sdk/win32/include'), '-I'+str(ROOT/'src/kernel/include'),
                        str(ROOT/'tests/host/win32/heap_checkpoint_test.c'),
                        str(ROOT/'sdk/win32/kernel32/core.c'), '-o', str(binary)], check=True)
        result = subprocess.run([binary], capture_output=True, text=True, env=os.environ, timeout=30)
        self.assertEqual(result.returncode, 0, result.stdout+result.stderr)
        print(result.stdout, end='')

    def test_production_heap_layout(self):
        from tests.host.win32 import test_kernel32
        builder = test_kernel32.Kernel32Files()
        sources = ('tests/host/win32/heap_observation_layout.c',)
        native = builder.build_heap('observation-layout', sources,
                                    ['-O1', '-g', '-fsanitize=address,undefined', '-fno-sanitize-recover=all'])
        result = subprocess.run([native], capture_output=True, text=True, timeout=30)
        self.assertEqual(result.returncode, 0, result.stdout+result.stderr)
        self.assertIn('history=returned', result.stdout)
        self.assertIn('history=interior', result.stdout)
        print(result.stdout, end='')
        # As for the protection-trace runtime gate, build the exact i686
        # fixture here and execute it separately on an i386-capable host.
        builder.build_heap('observation-layout32', sources,
                           ['-m32', '-march=pentiumpro', '-mno-sse', '-O2', '-g',
                            '-fsanitize=undefined', '-fno-sanitize-recover=all'])
