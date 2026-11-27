"""Production UART initialization, IRQ transmitter and formatted records."""
import os
from pathlib import Path
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]


class SerialTests(unittest.TestCase):
    def run_fixture(self, name):
        folder = ROOT / 'build/host'
        folder.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix='serial-', dir=folder) as temp:
            binary = Path(temp) / name
            sources = [str(ROOT / 'src/kernel/drivers/serial_protocol.c')] if name in ('com_test', 'com_logger_test') else []
            if name == 'com_test':  # sec-k04: the COM driver asks the retained subject
                sources.append(str(ROOT / 'tests/host/security/subject_fixture.c'))
            subprocess.run(['clang', '-std=c17', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
                            '-fsanitize=address,undefined', '-pthread', '-ffunction-sections',
                            '-fdata-sections', '-Wl,--gc-sections',
                            '-I', str(ROOT / 'src/kernel/include'),
                            str(ROOT / 'tests/host' / (name + '.c')),
                            str(ROOT / 'src/kernel/lib/fmt.c'), *sources, '-o', str(binary)], check=True)
            subprocess.run([str(binary)], check=True,
                           env={**os.environ, 'ASAN_OPTIONS': 'detect_leaks=0'})

    def test_probe(self):
        self.run_fixture('serial_probe_test')

    def test_irq_transmitter(self):
        self.run_fixture('serial_audio_test')

    def test_reset_transmitter(self):
        self.run_fixture('reboot_serial_test')

    def test_records(self):
        self.run_fixture('serial_record_test')

    def test_native_com(self):
        self.run_fixture('com_test')

    def test_com_logger(self):
        self.run_fixture('com_logger_test')
