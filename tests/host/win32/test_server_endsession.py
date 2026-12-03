"""fx-endsession: the end-of-session coordinator of w32srv, production sources."""
from pathlib import Path
import subprocess
import unittest

ROOT = Path(__file__).resolve().parents[3]


class ServerEndSessionTests(unittest.TestCase):
    def test_coordinator(self):
        out = ROOT / 'build/host/win32/server-endsession'
        out.mkdir(parents=True, exist_ok=True)
        binary = out / 'server-endsession'
        sources = [ROOT / 'tests/host/win32/server_endsession_test.c']
        sources += [ROOT / 'apps/w32srv' / (name + '.c') for name in
                    ('registry', 'storage', 'defaults', 'directory', 'protocol', 'identity')]
        subprocess.run([
            'clang', '-std=c17', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
            '-fsanitize=address,undefined', '-fno-sanitize-recover=all',
            '-I' + str(ROOT / 'src/kernel/include'),
            '-I' + str(ROOT / 'sdk/win32/include'),
            '-idirafter', str(ROOT / 'sdk/sysroot-overlay/include'),
            *map(str, sources), '-o', str(binary)], check=True)
        result = subprocess.run([str(binary)], capture_output=True, text=True, timeout=30)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        for name in ('refusal:', 'hidden windows:', 'unreachable/unfetched:',
                     'refusal behind a hung window:', 'plain session:'):
            self.assertIn('PASS fx-endsession ' + name, result.stdout)
        print(result.stdout, end='')


if __name__ == '__main__':
    unittest.main()
