"""fx-pointprint continuation 21: the print worker does not stall every queue on a dead network server (netprint_async.c, print.c cp_service_pass)."""
# SPDX-License-Identifier: MIT
from pathlib import Path
import subprocess
import unittest

ROOT = Path(__file__).resolve().parents[3]
OUT = ROOT / 'build/host/netprint-async'


class AsyncPrintTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        OUT.mkdir(parents=True, exist_ok=True)
        cls.binary = OUT / 'netprint-async-test'
        sources = ['tests/host/net/netprint_async_test.c', 'apps/libprint/netprint_async.c', 'apps/libprint/netprint.c',
                   'apps/libprint/print.c', 'apps/libprint/render.c']
        command = ['clang', '-std=c17', '-D_POSIX_C_SOURCE=200809L', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
                   '-fsanitize=address,undefined', '-fno-sanitize-recover=all', '-pthread', '-DHAVE_INTTYPES_H=1',
                   '-I' + str(ROOT / 'src/kernel/include'), *(str(ROOT / s) for s in sources), '-o', str(cls.binary)]
        print('COMMAND:', ' '.join(command), flush=True)
        subprocess.run(command, check=True)

    def test_dead_server_does_not_stall_other_queues(self):
        result = subprocess.run([str(self.binary)], capture_output=True, text=True, timeout=90)
        print(result.stdout, end='')
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertIn('PASS P3 async network print', result.stdout)


if __name__ == '__main__':
    unittest.main()
