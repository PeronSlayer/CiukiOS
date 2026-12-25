"""fx-safedisc: WNASPI32.DLL (sdk/win32/wnaspi32) over a scripted /dev/media
drive model, i686 (-m32), ASan/UBSan/LSan; and the DLL as builtins.py builds
it: the Windows 98 SE export set and its imports."""
# SPDX-License-Identifier: LGPL-2.1-or-later
import os
import re
from pathlib import Path
import subprocess
import unittest
ROOT = Path(__file__).resolve().parents[3]


class Wnaspi32Tests(unittest.TestCase):
    def test_host_model(self):
        out = ROOT / 'build/host/win32/wnaspi32'
        out.mkdir(parents=True, exist_ok=True)
        program = out / 'wnaspi32-host'
        subprocess.run(['clang', '-m32', '-std=c17', '-O1', '-g', '-Wall', '-Wextra', '-Werror', '-DW32_HOST_MODEL',
                        '-fuse-ld=lld', '-fsanitize=address,undefined', '-fno-sanitize-recover=all',
                        '-I' + str(ROOT / 'sdk/win32/include'), '-I' + str(ROOT / 'src/kernel/include'),
                        str(ROOT / 'tests/host/win32/aspi/aspi_test.c'),   # includes sdk/win32/wnaspi32/wnaspi32.c
                        '-o', str(program)], check=True)
        result = subprocess.run([program], capture_output=True, text=True, timeout=120,
                                env=dict(os.environ, ASAN_OPTIONS='detect_leaks=1'))
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        for part in ('topologies', 'adapter', 'disc-check sequence', 'completion and errors', 'round 2', 'host model'):
            self.assertIn('PASS fx-safedisc wnaspi32 ' + part, result.stdout)
        self.assertIn('PASS fx-safedisc round 4 wnaspi32 data-out', result.stdout)
        print(result.stdout, end='')

    def test_export_definition(self):
        from scripts.win32 import wnaspi32
        text = wnaspi32.definition_text()
        for name, ordinal in (('GetASPI32SupportInfo', 1), ('SendASPI32Command', 2), ('GetASPI32DLLVersion', 4)):
            self.assertIn(f' {name} @{ordinal}\n', text)

    def test_built_dll(self):
        """The production build (builtins.py flags): the Windows 98 SE
        ordinals, cdecl names without decoration, kernel32 and ntdll only."""
        from scripts.win32 import builtins, wnaspi32
        out = ROOT / 'build/host/win32/wnaspi32/dll'
        out.mkdir(parents=True, exist_ok=True)
        subprocess.run(['lld-link', '/lib', '/machine:x86', '/def:' + str(ROOT / 'sdk/win32/ntdll/ntdll.def'),
                        '/out:' + str(out / 'ntdll.lib')], check=True, capture_output=True)
        record = wnaspi32.build(out, 0x7f000000, builtins.compile_flags())
        self.assertEqual((record['name'], record['base']), ('wnaspi32.dll', 0x7f000000))
        dump = subprocess.run(['llvm-objdump', '-p', str(out / 'wnaspi32.dll')], capture_output=True, text=True,
                              check=True).stdout
        table = dump[dump.index('Export Table:'):]
        for name, ordinal in wnaspi32.EXPORTS:
            self.assertRegex(table, rf'\n\s*{ordinal}\s+0x[0-9a-f]+\s+{name}\n')
        self.assertEqual(len(re.findall(r'\n\s*\d+\s+0x[0-9a-f]+\s+\w', table.split('\n\n')[0])), 3)   # exactly 1, 2, 4
        imports, dll = {}, None
        for line in dump[dump.index('The Import Tables:'):dump.index('Export Table:')].splitlines():
            if 'DLL Name:' in line:
                dll = line.split(':', 1)[1].strip().lower(); imports[dll] = []
            elif dll and re.fullmatch(r'\s*\d+\s+\w+', line):
                imports[dll].append(line.split()[-1])
        self.assertEqual(imports, {'kernel32.dll': ['SetEvent'], 'ntdll.dll': ['w32_diag']})
        self.assertEqual(record['version'], [1, 0, 0, 1])   # Windows 98 SE WNASPI32.DLL file version


if __name__ == '__main__':
    import sys
    sys.path.insert(0, str(ROOT))
    unittest.main()
