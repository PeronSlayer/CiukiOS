"""fx-pointprint round c26: the Client for NetWare Networks / Service for NDS settings (apps/libprint/netware_config.c) and the print worker's reader of them, ASan/UBSan."""
# SPDX-License-Identifier: MIT
import os, subprocess, unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[3]
OUT = ROOT / 'build/host/netware-config'


class NetWareConfig(unittest.TestCase):
    def test_config(self):
        OUT.mkdir(parents=True, exist_ok=True)
        binary = OUT / 'netware-config-test'
        command = ['clang', '-std=c17', '-D_DEFAULT_SOURCE', '-D_POSIX_C_SOURCE=200809L', '-O1', '-g', '-Wall', '-Wextra', '-Werror', '-Wno-unused-parameter', '-Wno-unused-function',
                   '-fsanitize=address,undefined', '-fno-sanitize-recover=all', '-I', str(ROOT / 'src/kernel/include'),
                   str(ROOT / 'tests/host/net/netware_config_test.c'), *(str(ROOT / 'apps/libprint' / n) for n in ('netware_config.c', 'netprint_nds.c', 'pointprint_nds.c', 'pointprint_nds_name.c', 'pointprint_ncp_ipx.c', 'pointprint_ncp.c', 'pointprint_ncp_login.c', 'pointprint_ncp_sign.c')),
                   '-o', str(binary)]
        print('COMMAND:', ' '.join(command), flush=True)
        subprocess.run(command, check=True, timeout=300)
        run = subprocess.run([binary], timeout=300, capture_output=True, text=True, env=dict(os.environ, ASAN_OPTIONS='detect_leaks=1'))
        print(run.stdout[-4000:], run.stderr[-2000:], flush=True)
        self.assertEqual(run.returncode, 0)
        self.assertIn('PASS NetWare configuration', run.stdout)


if __name__ == '__main__':
    unittest.main()
