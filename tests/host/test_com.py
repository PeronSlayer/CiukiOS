"""Production COM UART model and native ABI, host-only."""
from pathlib import Path
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]

class ComTests(unittest.TestCase):
    def run_fixture(self, name):
        parent = ROOT / 'build/host'
        parent.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix='com-', dir=parent) as temp:
            binary = Path(temp) / 'com'
            subprocess.run(['clang', '-std=c17', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
                            '-fsanitize=address,undefined', '-fno-sanitize-recover=undefined',
                            '-ffunction-sections', '-fdata-sections', '-Wl,--gc-sections',
                            '-I', str(ROOT / 'src/kernel/include'),
                            str(ROOT / 'tests/host' / name),
                            str(ROOT / 'tests/host/security/subject_fixture.c'),
                            str(ROOT / 'src/kernel/drivers/serial_protocol.c'), '-o', str(binary)], check=True)
            result = subprocess.run([binary], check=True, capture_output=True, text=True)
        # fx-w32wake round 3: the UART continuation is a latch of the device
        # work queue; a ring that refuses every entry costs no port.
        self.assertIn('PASS COM fx-w32wake round 3 continuation latch', result.stdout)

    def test_uart_model(self):
        self.run_fixture('com_test.c')

    def test_uart_model_production_work_queue(self):
        """The same suite on core/work.c, its 64-slot ring really full."""
        self.run_fixture('com_work_test.c')

if __name__ == '__main__':
    unittest.main()
