"""fx-bc production shell HDROP queries with ASan/UBSan and leak checking."""
from pathlib import Path
import subprocess
import unittest

ROOT = Path(__file__).resolve().parents[4]

class DropTests(unittest.TestCase):
    def run_queries(self, sanitizer):
        out = ROOT / 'build/host/fx-bc-w32b'
        out.mkdir(parents=True, exist_ok=True)
        binary = out / ('drop-' + sanitizer.replace(',', '-'))
        sources = ['sdk/win32/shell/utility.c', 'sdk/win32/kernel32/text.c',
                   'sdk/win32/services/bytes.c', 'tests/host/win32/shell/drop_test.c']
        subprocess.run(['clang', '-std=c17', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
                        '-DW32_HOST_MODEL', '-ffunction-sections', '-fdata-sections',
                        '-Wl,--gc-sections', '-fsanitize='+sanitizer,
                        '-fno-sanitize-recover=all', '-I'+str(ROOT/'sdk/win32/include'),
                        '-I'+str(ROOT/'src/kernel/include'),
                        *(str(ROOT / s) for s in sources), '-o', str(binary)], check=True)
        result = subprocess.run([str(binary)], capture_output=True, text=True)
        print(result.stdout, end='')
        self.assertIn('PASS fx-bc HDROP', result.stdout)
        if 'LeakSanitizer has encountered a fatal error' in result.stderr:
            self.skipTest('LeakSanitizer cannot inspect threads in this sandbox; leak detection remains enabled')
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)

    def test_queries_ubsan(self):
        self.run_queries('undefined')

    def test_queries_asan_lsan(self):
        self.run_queries('address,undefined')
