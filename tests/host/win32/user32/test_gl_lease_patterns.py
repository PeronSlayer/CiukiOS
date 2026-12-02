"""fx-hlplay-gl round 2: the full-screen OpenGL window and its display lease
(three window-creation patterns) on the production USER display code.

  nice -n 19 python3 -m unittest tests.host.win32.user32.test_gl_lease_patterns
"""
# SPDX-License-Identifier: GPL-2.0-only
from pathlib import Path
import subprocess
import unittest

ROOT = Path(__file__).resolve().parents[4]
OUT = ROOT / 'build/host/win32/gl-lease'
FLAGS = ['-std=c17', '-pthread', '-O1', '-g', '-Wall', '-Wextra', '-Werror', '-fsanitize=address,undefined',
         '-fno-sanitize-recover=undefined', '-ffunction-sections', '-fdata-sections', '-DW32_HOST_MODEL',
         '-I', str(ROOT / 'sdk/win32/include'), '-I', str(ROOT / 'src/kernel/include')]


class GlLeasePatternTests(unittest.TestCase):
    def test_three_patterns_and_helper_windows(self):
        OUT.mkdir(parents=True, exist_ok=True)
        objects = []
        for name, source, extra in (('test', 'tests/host/win32/user32/gl_lease_patterns_test.c', []),
                                    ('protocol', 'apps/desktop/protocol.c', []),
                                    ('bytes', 'sdk/win32/services/bytes.c', []),
                                    ('desktop', 'sdk/win32/user32/desktop.c', ['-Du32_wire=gl_unused_wire'])):
            obj = OUT / (name + '.o')
            subprocess.run(['clang', *FLAGS, *extra, '-c', str(ROOT / source), '-o', str(obj)], check=True)
            objects.append(str(obj))
        binary = OUT / 'gl_lease_patterns'
        subprocess.run(['clang', '-pthread', '-fsanitize=address,undefined', '-Wl,--gc-sections', *objects, '-o', str(binary)],
                       check=True)
        result = subprocess.run([str(binary)], capture_output=True, text=True, timeout=60)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertIn('PASS fx-glerror last drawable destroyed before GL bind:', result.stdout)
        for line in ('pattern A (CDS before CreateWindow)', 'pattern B (hidden window, CDS, MakeCurrent while hidden',
                     'pattern C (no CDS, hidden desktop-sized popup', 'negative: hidden 1x1 probe'):
            self.assertIn('PASS fx-hlplay-gl ' + line, result.stdout)
        print(result.stdout, end='')


if __name__ == '__main__':
    unittest.main()
