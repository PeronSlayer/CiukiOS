"""fx-mouseaccel: documented cursor table and production registry worker."""
from pathlib import Path
import subprocess
import tempfile
import unittest
ROOT = Path(__file__).resolve().parents[2]
class MouseAccelerationTests(unittest.TestCase):
    def test_table_and_registry_worker(self):
        parent = ROOT / 'build/host'
        parent.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix='mouseaccel-', dir=parent) as temp:
            for source in ('tests/host/pointer_track_core_test.c',
                           'tests/host/desktop/mouse_registry_test.c',
                           'tests/host/pointer_track_route_test.c'):
                binary = Path(temp) / 'mouseaccel'
                subprocess.run(['clang', '-std=c17', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
                                '-fsanitize=address,undefined', '-fno-sanitize-recover=all',
                                '-I', str(ROOT/'src/kernel/include'), str(ROOT/source), '-o', str(binary)], check=True)
                result = subprocess.run([str(binary)], text=True, capture_output=True)
                self.assertEqual(result.returncode, 0, result.stdout+result.stderr)
                print(result.stdout, end='')
if __name__ == '__main__':
    unittest.main()
