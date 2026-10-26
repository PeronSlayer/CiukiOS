"""Sequential packet, RGB565 runtime, ownership and refusal suites. No device/image or scope.

ASan/UBSan and their default leak checks are always enabled. The fake engine
is not physical silicon qualification.
"""
from pathlib import Path
import subprocess
import unittest

ROOT = Path(__file__).resolve().parents[2]


class I810Tests(unittest.TestCase):
    def build_run(self, fixture):
        out = ROOT / 'build/host/i8103d'
        out.mkdir(parents=True, exist_ok=True)
        binary = out / 'test'
        sources = [fixture,
                   'src/kernel/drivers/video/i810/i8103d.c',
                   'src/kernel/drivers/video/i810/i8103d_runtime.c',
                   'src/kernel/drivers/video/i810/i8103d_probe.c',
                   'src/kernel/drivers/video/render3d.c',
                   'src/kernel/drivers/video/render3d_transport.c',
                   'src/kernel/drivers/video/render3d_scalar.c']
        if fixture.endswith('i8103d_owner_test.c'):
            sources = [fixture]
        subprocess.run(['clang', '-std=c17', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
                        '-fsanitize=address,undefined', '-fno-sanitize-recover=all',
                        '-ffunction-sections', '-fdata-sections', '-Wl,--gc-sections',
                        '-I', str(ROOT / 'src/kernel/include'),
                        *(str(ROOT / s) for s in sources), '-lm', '-o', str(binary)], check=True)
        subprocess.run([str(binary)], check=True)

    def test_packets_precision_and_refusal(self):
        self.build_run('tests/host/i8103d_test.c')

    def test_owner(self):
        self.build_run('tests/host/i8103d_owner_test.c')

    def test_runtime(self):
        self.build_run('tests/host/i8103d_runtime_test.c')


if __name__ == '__main__':
    unittest.main()
