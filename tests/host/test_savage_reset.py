"""Qualified Savage recovery; real reset/firmware broker, no guest or image."""
from pathlib import Path
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]

class SavageResetTests(unittest.TestCase):
    def build_run(self, source, folder, extra=()):
        binary = folder / Path(source).stem
        subprocess.run(['clang', '-std=c17', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
                        '-fsanitize=undefined', '-fno-sanitize-recover=undefined',
                        '-ffunction-sections', '-fdata-sections', '-Wl,--gc-sections',
                        '-I'+str(folder), '-I'+str(ROOT / 'tests/host'),
                        '-I'+str(ROOT / 'src/kernel/include'),
                        str(ROOT / source), *extra, '-o', str(binary)], check=True)
        subprocess.run([binary], check=True)

    def test_engine_reset_and_reinit(self):
        out = ROOT / 'build/host'
        out.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix='savage-reset-', dir=out) as temp:
            temp = Path(temp)
            source = (ROOT / 'tests/host/savage2d_test.c').read_text()
            signature = '\nint main(void)\n'
            self.assertEqual(source.count(signature), 1)
            (temp / 'savage_fullscreen_fixture.inc').write_text(
                source.replace(signature, '\nint savage_regression_main(void)\n'))
            self.build_run('tests/host/savage_display_reset_test.c', temp,
                           [str(ROOT / 'src/kernel/lib/fmt.c')])

    def test_firmware_quarantine_handoff(self):
        out = ROOT / 'build/host'
        out.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix='savage-bios-reset-', dir=out) as temp:
            temp = Path(temp)
            source = (ROOT / 'src/kernel/vm/biosvm.c').read_text()
            family = source.index('static bool family_disabled(')
            end_family = source.index('/* Firmware only:', family)
            (temp / 'biosvm_video_family.inc').write_text(source[family:end_family])
            first = source.index('static bool video_idle(int handle')
            last = source.index('static int video_io_policy', first)
            (temp / 'biosvm_video_reset.inc').write_text(source[first:last])
            self.build_run('tests/host/biosvm_video_reset_test.c', temp)

if __name__ == '__main__':
    unittest.main()
