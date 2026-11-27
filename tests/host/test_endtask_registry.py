"""fx-endsession round 2: AutoEndTasks, HungAppTimeout and WaitToKillAppTimeout
of HKCU\\Control Panel\\Desktop: the production reader and registry worker."""
from pathlib import Path
import subprocess
import tempfile
import unittest
ROOT = Path(__file__).resolve().parents[2]
class EndTaskRegistryTests(unittest.TestCase):
    def test_reader_and_registry_worker(self):
        parent = ROOT / 'build/host'
        parent.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix='endtask-', dir=parent) as temp:
            binary = Path(temp) / 'endtask'
            subprocess.run(['clang', '-std=c17', '-D_POSIX_C_SOURCE=200809L', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
                            '-fsanitize=address,undefined', '-fno-sanitize-recover=all',
                            '-I', str(ROOT/'src/kernel/include'),
                            str(ROOT/'tests/host/desktop/endtask_registry_test.c'), '-o', str(binary)], check=True)
            result = subprocess.run([str(binary)], text=True, capture_output=True)
            self.assertEqual(result.returncode, 0, result.stdout+result.stderr)
            for name in ('registry reader:', 'registry job:'):
                self.assertIn('PASS fx-endsession ' + name, result.stdout)
            print(result.stdout, end='')
if __name__ == '__main__':
    unittest.main()
