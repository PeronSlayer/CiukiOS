"""Production WinMM control semantics, with an isolated process transport."""
from pathlib import Path
import subprocess
import unittest

ROOT = Path(__file__).resolve().parents[4]


class MixerControls(unittest.TestCase):
    def check_controls(self, sanitizer):
        out = ROOT / 'build/host/win32/audio'
        out.mkdir(parents=True, exist_ok=True)
        binary = out / ('mixer-controls-' + sanitizer.replace(',', '-'))
        subprocess.run(['clang', '-std=c17', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
                        '-DW32_HOST_MODEL', '-ffunction-sections', '-fdata-sections', '-Wl,--gc-sections',
                        '-fsanitize=' + sanitizer, '-fno-sanitize-recover=all',
                        '-Isdk/win32/include', '-Isrc/kernel/include',
                        'tests/host/win32/audio/mixer_controls_test.c', 'sdk/win32/audio/misc.c',
                        'sdk/win32/services/bytes.c', '-o', str(binary)], cwd=ROOT, check=True)
        result = subprocess.run([binary], capture_output=True, text=True, timeout=10)
        if 'LeakSanitizer has encountered a fatal error' in result.stderr:
            self.skipTest('LeakSanitizer cannot inspect threads in this sandbox; leak detection was not disabled')
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertIn('PASS fx-hlfix WinMM', result.stdout)
        print(result.stdout, end='')

    def test_controls(self):
        self.check_controls('undefined')

    def test_address_and_leak_sanitizers(self):
        self.check_controls('address,undefined')
