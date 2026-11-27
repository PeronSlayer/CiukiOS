"""Exclusive display recovery boundaries; host only, no image or VM."""
from pathlib import Path
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]

class DisplayFallbackTests(unittest.TestCase):
    def test_production_text_firmware_transaction(self):
        folder = ROOT / 'build/host'
        folder.mkdir(parents=True, exist_ok=True)
        source = (ROOT / 'src/kernel/vm/biosvm.c').read_text()
        first = source.index('int biosvm_video_text(void)')
        last = source.index('/* G10:', first)
        with tempfile.TemporaryDirectory(prefix='display-fallback-', dir=folder) as temp:
            temp = Path(temp)
            (temp / 'display_fallback_text.inc').write_text(source[first:last])
            binary = temp / 'test'
            subprocess.run(['clang', '-std=c17', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
                            '-fsanitize=undefined', '-fno-sanitize-recover=undefined',
                            '-I'+str(temp), '-I'+str(ROOT / 'src/kernel/include'),
                            str(ROOT / 'tests/host/display_fallback_text_test.c'), '-o', str(binary)], check=True)
            subprocess.run([binary], check=True)

if __name__ == '__main__':
    unittest.main()
