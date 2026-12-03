"""fx-gap61 tdfxddx merge: the Mesa tdfx DRM submissions and copies
(src/kernel/drivers/video/tdfx/mesa_platform.c) borrow the X.Org DDX's
command FIFO only inside a presenter 3D section, so they never overlap a
desktop 2D request, the cursor, stop/LeaveVT or the DOS mode provider.

tdfx_mesa_platform_test.c runs the real mesa_platform.c and mesa_transport.c
with one desktop 2D producer and two Mesa submitters on separate threads
against a shared host chip; a refused section touches nothing, a failed lend
or submission releases the presenter. ASan and UBSan. No guest, no image.
"""
from pathlib import Path
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]
TDFX = ROOT / 'src/kernel/drivers/video/tdfx'
SCENARIOS = ('concurrent', 'refused', 'fault', 'transport', 'reset_epoch')


class TdfxMesaPlatform(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        folder = ROOT / 'build/host'
        folder.mkdir(parents=True, exist_ok=True)
        cls.temp = tempfile.TemporaryDirectory(prefix='tdfx-mesa-platform-', dir=folder)
        cls.addClassCleanup(cls.temp.cleanup)
        cls.binary = Path(cls.temp.name) / 'test'
        subprocess.run(['clang', '-std=c17', '-D_DEFAULT_SOURCE', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
                        '-Wno-unused-parameter', '-fsanitize=address,undefined', '-fno-sanitize-recover=all',
                        '-fno-omit-frame-pointer', '-pthread', '-I', str(ROOT), '-I', str(ROOT / 'src/kernel/include'),
                        str(ROOT / 'tests/host/tdfx_mesa_platform_test.c'), str(TDFX / 'mesa_platform.c'),
                        str(TDFX / 'mesa_transport.c'), '-o', str(cls.binary)], check=True)

    def test_scenarios(self):
        for name in SCENARIOS:
            with self.subTest(name=name):
                done = subprocess.run([str(self.binary), name], capture_output=True, text=True, timeout=300)
                self.assertEqual(done.returncode, 0, done.stderr[-3000:])
                self.assertIn(f'tdfx mesa platform {name}: PASS', done.stderr)

    def test_fifo_wait_bounds(self):
        binary = Path(self.temp.name) / 'fifo-bounds'
        subprocess.run(['clang', '-std=c17', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
                        '-Wno-unused-function', '-fsanitize=address,undefined', '-fno-sanitize-recover=all',
                        '-fno-omit-frame-pointer', '-I', str(ROOT), '-I', str(ROOT / 'tests/host'),
                        str(ROOT / 'tests/host/tdfx_fifo_bounds_test.c'), str(TDFX / 'mesa_transport.c'),
                        '-o', str(binary)], check=True)
        subprocess.run([str(binary)], check=True, timeout=30)

    def test_fifo_group(self):
        binary = Path(self.temp.name) / 'fifo-group'
        subprocess.run(['clang', '-std=c17', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
                        '-Wno-unused-function', '-fsanitize=address,undefined', '-fno-sanitize-recover=all',
                        '-fno-omit-frame-pointer', '-I', str(ROOT), '-I', str(ROOT / 'tests/host'),
                        str(ROOT / 'tests/host/tdfx_fifo_group_test.c'), str(TDFX / 'mesa_transport.c'),
                        '-o', str(binary)], check=True)
        subprocess.run([str(binary)], check=True, timeout=60)


if __name__ == '__main__':
    unittest.main()
