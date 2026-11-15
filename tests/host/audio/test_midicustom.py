"""Host acceptance for the Windows 98 MIDI custom configuration."""
import subprocess
import tempfile
import unittest
from pathlib import Path
ROOT = Path(__file__).resolve().parents[3]
class MidiCustom(unittest.TestCase):
    def run_case(self, name, sources, sanitized):
        out = ROOT / 'build/host/midicustom'
        out.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(dir=out) as temp:
            exe = str(Path(temp) / name)
            flags = ['-fsanitize=address,undefined', '-fno-sanitize-recover=all'] if sanitized else []
            subprocess.run(['nice', '-n', '19', 'clang', '-std=c17', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
                            '-D_POSIX_C_SOURCE=200809L', '-ffunction-sections', '-fdata-sections', '-Wl,--gc-sections',
                            *flags, '-I' + str(ROOT / 'src/kernel/include'),
                            *[str(ROOT / s) for s in sources], '-o', exe], check=True)
            subprocess.run(['nice', '-n', '19', exe, temp], check=True)
    def test_store_plain(self):
        self.run_case('store', ['tests/host/audio/midicustom_store_test.c', 'apps/desktop/soundfont.c'], False)
    def test_store_sanitized(self):
        self.run_case('store', ['tests/host/audio/midicustom_store_test.c', 'apps/desktop/soundfont.c'], True)
    def test_route_plain(self):
        self.run_case('route', ['tests/host/audio/midicustom_route_test.c', 'src/kernel/audio/midi_service.c'], False)
    def test_route_sanitized(self):
        self.run_case('route', ['tests/host/audio/midicustom_route_test.c', 'src/kernel/audio/midi_service.c'], True)
if __name__ == '__main__':
    unittest.main()
