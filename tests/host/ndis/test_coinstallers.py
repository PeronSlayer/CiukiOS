"""fx-ndis round 13: device co-installers. SetupAPI's DIF sequence (apps/ndhelper/dif.c),
ndhelper.exe's command line, and Device Manager's capture/helper/END run with its aborts."""
import os
from pathlib import Path
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[3]
OUT = ROOT / 'build/host/ndis/coinstallers'
FLAGS = ['clang', '-std=c17', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
         '-fsanitize=address,undefined', '-fno-sanitize-recover=all', '-I.', '-Isrc/kernel/include']


class CoinstallerTests(unittest.TestCase):
    def run_binary(self, binary, *args):
        result = subprocess.run([binary, *args], cwd=ROOT, capture_output=True, text=True, timeout=120,
                                env=dict(os.environ, ASAN_OPTIONS='detect_leaks=1'))
        self.assertEqual(result.returncode, 0, result.stdout[-4000:] + result.stderr[-4000:])
        print(result.stdout.strip())
        return result.stdout

    def test_dif_sequence(self):
        OUT.mkdir(parents=True, exist_ok=True)
        binary = OUT / 'dif'
        subprocess.run([*FLAGS, 'apps/ndhelper/dif.c', 'tests/host/ndis/dif_test.c', '-o', str(binary)],
                       cwd=ROOT, check=True)
        self.assertIn('PASS fx-ndis round 13 DIF sequence', self.run_binary(binary))

    def test_device_manager_run(self):
        OUT.mkdir(parents=True, exist_ok=True)
        binary = OUT / 'run'
        subprocess.run([*FLAGS, 'apps/control/driver_pack.c', 'apps/control/driver_pack_io.c',
                        'apps/control/driver_pack_coinst.c', 'apps/control/registry_bytes.c',
                        'apps/ndhelper/command.c', 'src/kernel/ndis/package.c', 'src/kernel/lib/sha256.c',
                        'tests/host/ndis/coinstall_run_test.c', '-o', str(binary)], cwd=ROOT, check=True)
        with tempfile.TemporaryDirectory(dir=OUT) as temp:
            self.assertIn('PASS fx-ndis round 13 co-installer run', self.run_binary(binary, temp))


if __name__ == '__main__':
    unittest.main()
