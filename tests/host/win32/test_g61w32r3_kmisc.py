"""fx-gap61 g61w32r3 (kmisc): Toolhelp heap walk, computer name, w32srv start-up identity sync.

Host tests only; the SetLocaleInfo checks are in kernel32_upper_test.c (regional_test.h), the COM
event character and the overlapped-flag tracking in tests/host/com_test.c and hlutils/comm_test.c.
SPDX-License-Identifier: LGPL-2.1-or-later"""
import os
from pathlib import Path
import subprocess
import unittest

ROOT = Path(__file__).resolve().parents[3]
OUT = ROOT / 'build/host/win32/g61w32r3'


class KernelMisc(unittest.TestCase):
    def build_run(self, name, sources, marker, extra=()):
        OUT.mkdir(parents=True, exist_ok=True)
        program = OUT / name
        subprocess.run(['clang', '-std=gnu17', '-O1', '-g', '-Wall', '-Wextra', '-Werror', '-D_GNU_SOURCE',
                        '-fsanitize=address,undefined', '-fno-sanitize-recover=all',
                        '-I' + str(ROOT / 'sdk/win32/include'), '-I' + str(ROOT / 'src/kernel/include'),
                        *extra, *[str(ROOT / s) for s in sources], '-o', str(program)], check=True)
        result = subprocess.run([str(program)], capture_output=True, text=True, timeout=60,
                                env=dict(os.environ, ASAN_OPTIONS='detect_leaks=0'))
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertIn(marker, result.stdout)

    def test_toolhelp_heap_walk_over_the_ntdll_heap(self):
        # fx-q3cpu round 2: the ntdll heap is Wine 10.0's (glue include paths, host NT VM model).
        self.build_run('toolhelp', ['tests/host/win32/hlutils/toolhelp_test.c', 'sdk/win32/services/bytes.c',
                                    'tests/host/win32/heap_host_vm.c'],
                       'PASS Heap32ListFirst/Next and Heap32First/Next',
                       ['-DW32_HOST_MODEL', '-I' + str(ROOT / 'sdk/win32/ntdll/wine_heap'),
                        '-I' + str(ROOT / 'third_party/wine/ntdll/include')])

    def test_computer_name_registry_values_and_rules(self):
        self.build_run('computername', ['tests/host/win32/computername_test.c', 'sdk/win32/kernel32/computername.c',
                                        'sdk/win32/kernel32/time.c'],
                       'PASS GetComputerName/SetComputerName', ['-DW32_HOST_MODEL', '-ffunction-sections',
                                                                '-fdata-sections', '-Wl,--gc-sections'])

    def test_w32srv_startup_identity_sync(self):
        self.build_run('identity-sync', ['tests/host/win32/identity_sync_test.c'],
                       'PASS w32srv computer name start-up sync')


if __name__ == '__main__':
    unittest.main()
