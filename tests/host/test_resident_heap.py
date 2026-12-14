"""Production resident VRAM ownership checks; guest/image free."""
from pathlib import Path
import os
import subprocess
import tempfile
import unittest
ROOT = Path(__file__).resolve().parents[2]
class ResidentHeapTests(unittest.TestCase):
    def test_planner_and_lifecycle(self):
        folder = ROOT / 'build/host'
        folder.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix='resident-heap-', dir=folder) as temp:
            binary = Path(temp) / 'resident'
            sanitizer = 'address,undefined' if os.environ.get('CIUKI_DISPLAY_ASAN') else 'undefined'
            subprocess.run(['clang', '-std=c17', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
                            '-fsanitize=' + sanitizer, '-fno-sanitize-recover=undefined',
                            '-I', str(ROOT/'src/kernel/include'), str(ROOT/'tests/host/resident_heap_test.c'),
                            '-o', str(binary)], check=True)
            subprocess.run([str(binary)], check=True)
if __name__ == '__main__':
    unittest.main()
