"""XP native-query regression, linked against the production NTDLL service."""
# SPDX-License-Identifier: LGPL-2.1-or-later
import os
from pathlib import Path
import subprocess
import unittest
ROOT=Path(__file__).resolve().parents[3]
class DebugQueriesTests(unittest.TestCase):
    def test_process_debug_port(self):
        out=ROOT/'build/host/win32/debug-queries';out.mkdir(parents=True,exist_ok=True)
        binary=out/'debug-port'
        subprocess.run(['clang','-std=c17','-DW32_HOST_MODEL','-O1','-g','-Wall','-Wextra','-Werror',
            '-ffunction-sections','-fdata-sections','-Wl,--gc-sections',
            '-fsanitize=address,undefined','-fno-sanitize-recover=all',
            '-I'+str(ROOT/'sdk/win32/include'),'-I'+str(ROOT/'src/kernel/include'),
            str(ROOT/'tests/host/win32/debug_port_test.c'),str(ROOT/'sdk/win32/ntdll/native.c'),str(ROOT/'sdk/win32/ntdll/seh_try.c'),str(ROOT/'sdk/win32/ntdll/exception.c'),
            '-o',str(binary)],check=True)
        r=subprocess.run([binary],capture_output=True,text=True,env=os.environ,timeout=60)
        self.assertEqual(r.returncode,0,r.stdout+r.stderr)
        self.assertIn('PASS R14 ProcessDebugPort',r.stdout)
    def test_native_heap_prefix(self):
        # The full existing heap test also executes i386. Keep this native
        # half independently runnable in seccomp sandboxes.
        from tests.host.win32.test_kernel32 import Kernel32Files
        test=Kernel32Files()
        program=test.build_heap('heap-xp-prefix',('tests/host/win32/heap_wine_test.c',),
            ['-O1','-g','-fsanitize=address,undefined','-fno-sanitize-recover=all'])
        r=subprocess.run([program],capture_output=True,text=True,env=os.environ,timeout=300)
        self.assertEqual(r.returncode,0,r.stdout+r.stderr)
        self.assertIn('PASS R14 heap XP prefix',r.stdout)
if __name__=='__main__':unittest.main()
