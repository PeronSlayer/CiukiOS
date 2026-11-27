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
        subprocess.run(['python3','-B',str(ROOT/'tests/host/test_savage_ddx.py'),'--ubsan'],check=True)
        subprocess.run(['python3','-B',str(ROOT/'tests/host/test_savage_owner.py'),'--ubsan'],check=True)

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
            first = source.index('int biosvm_video_handoff_finish(')
            last = source.index('\n}', first) + len('\n}')
            (temp / 'biosvm_video_handoff.inc').write_text(source[first:last])
            self.build_run('tests/host/biosvm_video_reset_test.c', temp)

if __name__ == '__main__':
    unittest.main()
