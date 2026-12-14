"""Exclusive display recovery boundaries; host only, no image or VM."""
from pathlib import Path
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]

class DisplayFallbackTests(unittest.TestCase):
    def run_host(self, sources, flags=(), fixture=False, args=()):
        folder = ROOT / 'build/host'
        folder.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix='isofallback-', dir=folder) as temp:
            temp = Path(temp)
            if fixture:
                text = (ROOT / 'tests/host/kmod_display_test.c').read_text()
                self.assertEqual(text.count('int main(void)'), 1)
                (temp / 'isofallback_kmod_fixture.inc').write_text(
                    text.replace('int main(void)', 'int kmod_regression_main(void)'))
            if 'tests/host/display_runtime_marker_test.c' in sources:
                text = (ROOT / 'tests/host/display_attempt_asd_test.c').read_text()
                self.assertEqual(text.count('int main(int argc, char **argv)'), 1)
                (temp / 'isofallback_asd_fixture.inc').write_text(
                    text.replace('int main(int argc, char **argv)', 'int asd_regression_main(int argc, char **argv)'))
            binary = temp / 'test'
            subprocess.run(['clang', '-std=c17', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
                            '-fsanitize=address,undefined', '-fno-sanitize-recover=all',
                            '-ffunction-sections', '-fdata-sections', '-Wl,--gc-sections',
                            '-I'+str(temp), '-I'+str(ROOT / 'tests/host'),
                            '-I'+str(ROOT / 'src/kernel/include'), *flags,
                            *(str(ROOT / p) for p in sources), '-o', str(binary)], check=True)
            subprocess.run([binary, *args], check=True, cwd=ROOT)

    def test_quarantine_after_block(self):
        self.run_host(['tests/host/isofallback_display_test.c'], fixture=True, args=['quarantine'])

    def test_hardware_check_runtime_marker(self):
        self.run_host(['tests/host/isofallback_display_test.c'], fixture=True, args=['diagnostic'])

    def test_common_display_failure_matrix(self):
        self.run_host(['tests/host/isofallback_display_test.c'], fixture=True)

    def test_fbdev_regressions(self):
        for source in ('fbdev_test.c', 'fbdev_windowed_test.c', 'fbdev_revokebusy_test.c'):
            with self.subTest(source=source):
                self.run_host(['tests/host/' + source])

    def test_common_runtime_marker_persistence(self):
        self.run_host(['tests/host/display_runtime_marker_test.c', 'src/kernel/drivers/video/attempt.c',
                       'src/kernel/lib/fmt.c', 'src/kernel/core/hangdiag_model.c'], flags=['-DDISPLAY_ATTEMPT_HOST'])

    def test_safe_mode_disable_offer(self):
        self.run_host(['tests/host/desktop/isofallback_safe_test.c', 'apps/sysrecovery/scanreport.c',
                       'apps/accessories/msconfig_model.c'],
                      flags=['-D_POSIX_C_SOURCE=200809L', '-Wno-macro-redefined', '-DFS_HOST', '-pthread',
                             '-I'+str(ROOT / 'apps/libdeskui'), '-I'+str(ROOT / 'apps/desktop'),
                             '-I'+str(ROOT / 'apps/accessories'),
                             '-idirafter', str(ROOT / 'sdk/sysroot-overlay/include')])

    def test_production_text_firmware_transaction(self):
        folder = ROOT / 'build/host'
        folder.mkdir(parents=True, exist_ok=True)
        source = (ROOT / 'src/kernel/vm/biosvm.c').read_text()
        first = source.index('int biosvm_video_text(void)')
        last = source.index('/* G10:', first)
        with tempfile.TemporaryDirectory(prefix='display-fallback-', dir=folder) as temp:
            temp = Path(temp)
            (temp / 'display_fallback_text.inc').write_text(source[first:last])
            binary = temp / 'test'
            subprocess.run(['clang', '-std=c17', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
                            '-fsanitize=undefined', '-fno-sanitize-recover=undefined',
                            '-I'+str(temp), '-I'+str(ROOT / 'src/kernel/include'),
                            str(ROOT / 'tests/host/display_fallback_text_test.c'), '-o', str(binary)], check=True)
            subprocess.run([binary], check=True)

if __name__ == '__main__':
    unittest.main()
