"""Production DDE transport continuation; USER modal semantics live in user32."""
from pathlib import Path
import subprocess
import unittest

ROOT = Path(__file__).resolve().parents[3]


class DdeTransportTests(unittest.TestCase):
    def test_slow_service_timeout_and_ordering(self):
        out = ROOT / 'build/host/win32/dde'
        out.mkdir(parents=True, exist_ok=True)
        sources = ['sdk/win32/ntdll/server.c', 'sdk/win32/services/bytes.c',
                   'tests/host/win32/dde_transport_test.c']
        sources += ['apps/w32srv/' + name + '.c' for name in
                    ('registry', 'storage', 'defaults', 'directory', 'protocol')]
        binary = out / 'dde'
        subprocess.run(['clang', '-std=c17', '-DW32_HOST_MODEL', '-O1', '-g',
                        '-Wall', '-Wextra', '-Werror', '-fsanitize=address,undefined',
                        '-fno-sanitize-recover=all', '-I' + str(ROOT / 'sdk/win32/include'),
                        '-I' + str(ROOT / 'src/kernel/include'),
                        *[str(ROOT / source) for source in sources], '-o', str(binary)], check=True)
        result = subprocess.run([binary], capture_output=True, text=True, timeout=20)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertIn('PASS DDE transport:', result.stdout)
        print(result.stdout, end='')
