"""fx-dosfromwin: the DOS agent's rules against the desktop parser, and its PE."""
import os
from pathlib import Path
import struct
import subprocess
import sys
import unittest

ROOT = Path(__file__).resolve().parents[3]
if str(ROOT) not in sys.path:
    sys.path.insert(0, str(ROOT))
OUT = ROOT / 'build/host/win32/dosagent'


class DosAgentTests(unittest.TestCase):
    def test_rules_and_desktop_parser(self):
        OUT.mkdir(parents=True, exist_ok=True)
        program = OUT / 'dosagent_test'
        subprocess.run(['nice', '-n', '19', 'clang', '-std=c17', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
                        '-fsanitize=address,undefined', '-fno-sanitize-recover=all',
                        '-I', str(ROOT / 'src/kernel/include'), '-I', str(ROOT / 'apps/desktop'),
                        str(ROOT / 'tests/host/win32/dosagent_test.c'), str(ROOT / 'apps/desktop/protocol.c'),
                        '-o', str(program)], check=True)
        result = subprocess.run([str(program)], capture_output=True, text=True, timeout=30,
                                env=dict(os.environ, ASAN_OPTIONS='detect_leaks=0'))
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertIn('PASS fx-dosfromwin agent', result.stdout)
        print(result.stdout, end='')

    def test_pe_image(self):
        from scripts.win32 import dosagent
        image = dosagent.build(OUT / 'pe')
        data = image.read_bytes()
        self.assertEqual(data[:2], b'MZ')
        at = struct.unpack_from('<I', data, 60)[0]
        self.assertEqual(data[at:at + 4], b'PE\0\0')
        self.assertEqual(struct.unpack_from('<H', data, at + 4)[0], 0x14c)            # i386
        self.assertEqual(struct.unpack_from('<H', data, at + 24 + 68)[0], 2)          # GUI subsystem
        self.assertFalse(struct.unpack_from('<H', data, at + 22)[0] & 0x2000)         # not a DLL
        imports = {p.stem.split('-', 1)[1]: set(p.read_text().split()[3:]) for p in (OUT / 'pe').glob('dosagent-*.def')}
        self.assertEqual(imports['ntdll'], {'w32_ciuki_call', 'w32_diag'})
        self.assertLessEqual(imports['kernel32'], {'ExitProcess@4', 'GetCommandLineA@0', 'GetCurrentDirectoryA@8',
                                                   'GetShortPathNameA@12', 'GetStartupInfoA@4', 'GetStdHandle@4'})
        # The kernel's DOS classification must never take the agent for a DOS
        # program (the admission would recurse): a valid PE header.
        self.assertGreaterEqual(at, 64)


if __name__ == '__main__':
    unittest.main()
