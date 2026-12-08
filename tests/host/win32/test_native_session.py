"""fx-layout L5: Win32 directory and environment APIs of a native-layout
session over production services/start.c and kernel32, without QEMU.
  nice -n 19 python3 -B -m unittest tests.host.win32.test_native_session
"""
# SPDX-License-Identifier: GPL-2.0-only
import os
from pathlib import Path
import subprocess
import unittest
ROOT = Path(__file__).resolve().parents[3]
OUT = ROOT / 'build/host/win32/native-session'


class NativeSessionTests(unittest.TestCase):
    def test_environment_and_directories(self):
        OUT.mkdir(parents=True, exist_ok=True)
        program = OUT / 'native-session'
        sources = ['tests/host/win32/native_session_test.c', 'sdk/win32/services/start.c', 'sdk/win32/services/bytes.c',
                   'sdk/win32/kernel32/environment.c', 'sdk/win32/kernel32/paths.c', 'sdk/win32/kernel32/dirs.c',
                   'sdk/win32/kernel32/wide.c']
        subprocess.run(['clang', '-std=c17', '-O1', '-g', '-Wall', '-Wextra', '-Werror', '-DW32_HOST_MODEL', '-D_GNU_SOURCE',
                        '-ffunction-sections', '-fdata-sections', '-Wl,--gc-sections',
                        '-fsanitize=address,undefined', '-fno-sanitize-recover=all',
                        '-I' + str(ROOT / 'sdk/win32/include'), '-I' + str(ROOT / 'src/kernel/include'),
                        *[str(ROOT / s) for s in sources], '-o', str(program)], check=True)
        result = subprocess.run([str(program)], capture_output=True, text=True, timeout=60,
                                env=dict(os.environ, TMPDIR=str(OUT)))
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertIn('fx-layout L5 native session Win32 environment:', result.stdout)
        self.assertIn('fx-followups8 console creation bits:', result.stdout)


if __name__ == '__main__':
    unittest.main()
