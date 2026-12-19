"""One system ANSI definition for kernel NDIS and Win32; no H1 execution."""
import os
from pathlib import Path
import subprocess
import unittest

ROOT = Path(__file__).resolve().parents[3]

class SystemAnsiTests(unittest.TestCase):
    def test_shared_system_ansi(self):
        out = ROOT / 'build/host/ndis/ansi'
        out.mkdir(parents=True, exist_ok=True)
        binary = out / 'model'
        subprocess.run(['clang', '-std=c17', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
                        '-DW32_HOST_MODEL', '-fsanitize=address,undefined',
                        '-fno-sanitize-recover=all', '-ffunction-sections', '-fdata-sections',
                        '-Wl,--gc-sections', '-I.', '-Isrc/kernel/include', '-Isdk/win32/include',
                        'tests/host/ndis/ansi_test.c', 'sdk/win32/kernel32/text.c',
                        '-o', str(binary)], cwd=ROOT, check=True)
        env = dict(os.environ)
        env.setdefault('ASAN_OPTIONS', 'detect_leaks=1')
        result = subprocess.run([binary], cwd=ROOT, env=env, capture_output=True, text=True, timeout=30)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertIn('PASS system ANSI', result.stdout)
        print(result.stdout.strip())

if __name__ == '__main__': unittest.main()
