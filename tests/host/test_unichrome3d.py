"""Pure VIA packet/verifier preparation; no silicon/backend qualification."""
from pathlib import Path
import os
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]


class PacketTests(unittest.TestCase):
    def test_packets_layout_oracle_and_fuzz(self):
        folder = ROOT / 'build/host'
        folder.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix='unichrome3d-', dir=folder) as tmp:
            binary = Path(tmp) / 'packets'
            sanitizer = 'address,undefined' if os.environ.get('CIUKI_DISPLAY_ASAN') else 'undefined'
            subprocess.run([
                'clang', '-std=c17', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
                '-fsanitize=' + sanitizer, '-fno-sanitize-recover=all',
                '-I', str(ROOT / 'src/kernel/include'),
                str(ROOT / 'tests/host/unichrome3d_backend_test.c'),
                str(ROOT / 'src/kernel/drivers/video/unichrome/unichrome3d.c'),
                str(ROOT / 'src/kernel/drivers/video/render3d_scalar.c'),
                '-lm', '-o', str(binary)
            ], check=True)
            subprocess.run([str(binary)], check=True, timeout=60)


if __name__ == '__main__':
    unittest.main()
