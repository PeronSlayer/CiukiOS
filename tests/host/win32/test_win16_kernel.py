"""f5-19b: the production Win16 kernel unit (LDT, RUN, trap/resume, classification, ledger) on the host."""
# SPDX-License-Identifier: GPL-2.0-only
import os
from pathlib import Path
import subprocess
import unittest

ROOT = Path(__file__).resolve().parents[3]


class Win16KernelTests(unittest.TestCase):
    def test_production_win16_unit(self):
        out = ROOT / 'build/host/win32/win16'
        out.mkdir(parents=True, exist_ok=True)
        env = dict(os.environ, TMPDIR=str(out), ASAN_OPTIONS='detect_leaks=0')
        program = out / 'win16_kernel_test'
        subprocess.run(['clang', '-std=c17', '-O1', '-g', '-Wall', '-Wextra', '-Werror', '-Wno-unused-parameter',
                        '-fsanitize=address,undefined', '-fno-sanitize-recover=all',
                        '-I', str(ROOT / 'src/kernel/include'),
                        str(ROOT / 'tests/host/win32/win16_kernel_test.c'), '-o', str(program)],
                       check=True, env=env)
        result = subprocess.run([str(program)], capture_output=True, text=True, env=env, timeout=60)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertIn('win16 kernel: checks=', result.stdout)
        print(result.stdout, end='')

    def test_runtime_mock_ldt_matches_the_kernel(self):
        """f5-19b sel: the runtime's mock W32_LDT backend against the kernel's own code."""
        out = ROOT / 'build/host/win32/win16'
        out.mkdir(parents=True, exist_ok=True)
        env = dict(os.environ, TMPDIR=str(out))
        program = out / 'win16_ldt_diff_test'
        subprocess.run(['clang', '-std=c17', '-O1', '-g', '-Wall', '-Wextra', '-Werror', '-Wno-unused-parameter',
                        '-Wno-unused-function', '-fsanitize=address,undefined', '-fno-sanitize-recover=all',
                        '-I', str(ROOT / 'src/kernel/include'),
                        str(ROOT / 'tests/host/win32/win16_ldt_diff_test.c'), str(ROOT / 'sdk/win16/rt/ldt16.c'),
                        '-o', str(program)], check=True, env=env)
        result = subprocess.run([str(program)], capture_output=True, text=True, env=env, timeout=120)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertIn('win16 ldt diff: rounds=6', result.stdout)
        print(result.stdout, end='')


if __name__ == '__main__':
    unittest.main()
