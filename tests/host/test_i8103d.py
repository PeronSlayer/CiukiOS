"""Small sequential packet research/refusal suite. No device/image or scope.

ASan/UBSan and their default leak checks are always enabled. The fake engine
does not establish a production GTT/tiling layout or a positive boot probe.
"""
from pathlib import Path
import subprocess
import unittest

ROOT = Path(__file__).resolve().parents[2]


class I810Tests(unittest.TestCase):
    def test_packets_precision_and_refusal(self):
        out = ROOT / 'build/host/i8103d'
        out.mkdir(parents=True, exist_ok=True)
        binary = out / 'test'
        sources = ['tests/host/i8103d_test.c',
                   'src/kernel/drivers/video/i810/i8103d.c',
                   'src/kernel/drivers/video/i810/i8103d_owner.c',
                   'src/kernel/drivers/video/render3d.c',
                   'src/kernel/drivers/video/render3d_scalar.c']
        subprocess.run(['clang', '-std=c17', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
                        '-fsanitize=address,undefined', '-fno-sanitize-recover=all',
                        '-I', str(ROOT / 'src/kernel/include'),
                        *(str(ROOT / s) for s in sources), '-lm', '-o', str(binary)], check=True)
        subprocess.run([str(binary)], check=True)


if __name__ == '__main__':
    unittest.main()
