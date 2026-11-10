"""Production native COM child boundary, without a guest or Wine substitute."""
# SPDX-License-Identifier: MIT
import os
from pathlib import Path
import subprocess
import unittest
ROOT=Path(__file__).resolve().parents[3]
class COMBridgeTests(unittest.TestCase):
    def test_child_boundary(self):
        out=ROOT/'build/host/com-bridge';out.mkdir(parents=True,exist_ok=True)
        binary=out/'native'
        subprocess.run(['clang','-std=c17','-D_POSIX_C_SOURCE=200809L','-O1','-g','-Wall','-Wextra','-Werror',
                        '-fsanitize=address,undefined','-fno-sanitize-recover=all','-Wno-macro-redefined',
                        '-idirafter',str(ROOT/'sdk/sysroot-overlay/include'),
                        '-idirafter',str(ROOT/'src/kernel/include'),
                        str(ROOT/'apps/accessories/com_bridge.c'),str(ROOT/'tests/host/desktop/com_bridge_test.c'),
                        '-o',str(binary)],check=True)
        result=subprocess.run([binary],capture_output=True,text=True,timeout=20,
                              env=dict(os.environ,ASAN_OPTIONS='detect_leaks=1'))
        self.assertEqual(result.returncode,0,result.stdout+result.stderr);print(result.stdout,end='')
if __name__=='__main__':unittest.main()
