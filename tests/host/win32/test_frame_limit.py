"""fx-followups8 item 10: the Win32 DLL sources that ciuki-cc rejected for their stack frames stay under its
4 KiB limit (-Wframe-larger-than=4096). The i686 SDK compiler is not part of a clean checkout, so the host clang
compiles for the same 32-bit layout; the frame size of a function is the same order on both.

  nice -n 19 python3 -m unittest tests.host.win32.test_frame_limit
"""
# SPDX-License-Identifier: GPL-2.0-only
from pathlib import Path
import subprocess
import unittest

ROOT = Path(__file__).resolve().parents[3]
FLAGS = ['-m32', '-std=c17', '-O2', '-ffreestanding', '-DW32_HOST_MODEL', '-Wall', '-Wextra', '-Werror',
         '-Wframe-larger-than=4096', '-I', str(ROOT / 'sdk/win32/include'), '-I', str(ROOT / 'src/kernel/include')]


class FrameLimitTests(unittest.TestCase):
    def compile(self, source):
        result = subprocess.run(['clang', *FLAGS, '-c', str(ROOT / source), '-o', '/dev/null'],
                                capture_output=True, text=True, timeout=300)
        self.assertEqual(result.returncode, 0, source + '\n' + result.stderr)

    def test_user32_paint_acquire(self):
        # acquire() held a 512-window RECT exclusion list (8 KiB) on the stack.
        self.compile('sdk/win32/user32/paint.c')

    def test_ddraw_device_enum_modes(self):
        # enum_modes() held the whole mode list (about 6 KiB) on the stack.
        self.compile('sdk/win32/ddraw/device.c')


if __name__ == '__main__':
    unittest.main()
