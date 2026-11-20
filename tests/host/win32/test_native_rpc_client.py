"""fx-w32first2: native w32srv clients take short replies inline."""
# SPDX-License-Identifier: LGPL-2.1-or-later
from pathlib import Path
import subprocess
import unittest

ROOT = Path(__file__).resolve().parents[3]


class NativeRpcClientTests(unittest.TestCase):
    def test_native_exchange_inline_reply(self):
        out = ROOT / 'build/host/win32/native-rpc'
        out.mkdir(parents=True, exist_ok=True)
        sources = ['tests/host/win32/native_rpc_client_test.c']
        sources += ['apps/w32srv/' + name + '.c' for name in
                    ('registry', 'storage', 'defaults', 'directory', 'protocol')]
        binary = out / 'native-rpc'
        subprocess.run(['clang', '-std=c17', '-D_POSIX_C_SOURCE=200809L', '-O1', '-g',
                        '-Wall', '-Wextra', '-Werror', '-fsanitize=address,undefined',
                        '-fno-sanitize-recover=all', '-I' + str(ROOT / 'sdk/win32/include'),
                        '-I' + str(ROOT / 'src/kernel/include'),                         *[str(ROOT / source) for source in sources], '-o', str(binary)], check=True)
        result = subprocess.run([binary], capture_output=True, text=True, timeout=20)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertIn('PASS fx-w32first2 native transport:', result.stdout)
        print(result.stdout, end='')


if __name__ == '__main__':
    unittest.main()
