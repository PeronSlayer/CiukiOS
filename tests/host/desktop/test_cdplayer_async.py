"""fx-accfix5: the production CD Player's UI/device boundary."""
import os
from pathlib import Path
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[3]


class CDPlayerAsyncTests(unittest.TestCase):
    def test_empty_drive_and_close_during_open(self):
        parent = ROOT / 'build/host'
        parent.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix='cdplayer-async-', dir=parent) as temp:
            binary = Path(temp) / 'cdplayer'
            env = dict(os.environ, TMPDIR=temp, ASAN_OPTIONS='detect_leaks=1')
            subprocess.run(['clang', '-std=c17', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
                            '-DW32_HOST_MODEL', '-fsanitize=address,undefined', '-fno-sanitize-recover=all',
                            '-I' + str(ROOT / 'sdk/win32/include'), '-I' + str(ROOT / 'src/kernel/include'),
                            str(ROOT / 'tests/host/desktop/cdplayer_async_test.c'), '-o', str(binary)],
                           check=True, env=env)
            result = subprocess.run([str(binary)], capture_output=True, text=True, env=env, timeout=30)
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
            self.assertIn('PASS CD Player:', result.stdout)
            print(result.stdout, end='')
