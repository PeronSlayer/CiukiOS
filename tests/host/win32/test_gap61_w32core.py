"""fx-gap61 G1: the w32core runtime-check program for the trial-machine
self-test (fx-area-selftest), built with the production Win32 toolchain.
Every KERNEL32 import of the probe must be a stdcall export of the production
KERNEL32 sources with the same argument bytes, so the guest loader binds it."""
from pathlib import Path
import re
import subprocess
import sys
import unittest
ROOT = Path(__file__).resolve().parents[3]
if str(ROOT) not in sys.path:
    sys.path.insert(0, str(ROOT))
FLAGS = ['--target=i686-pc-windows-msvc', '-march=pentiumpro', '-ffreestanding', '-fno-builtin',
         '-fno-stack-protector', '-fno-omit-frame-pointer', '-mno-sse', '-mno-sse2', '-mno-mmx',
         '-O1', '-Wall', '-Wextra', '-Werror', '-I' + str(ROOT / 'sdk/win32/include'),
         '-I' + str(ROOT / 'src/kernel/include')]


class W32CoreProbe(unittest.TestCase):
    def test_probe_links_against_production_kernel32(self):
        out = ROOT / 'build/host/win32/g61'
        out.mkdir(parents=True, exist_ok=True)
        exported = {}
        for name in sorted((ROOT / 'sdk/win32/kernel32').glob('*.c')):
            obj = out / ('k32-' + name.stem + '.obj')
            subprocess.run(['clang', *FLAGS, '-c', str(name), '-o', str(obj)], check=True)
            nm = subprocess.run(['llvm-nm', '--defined-only', str(obj)], check=True,
                                capture_output=True, text=True).stdout
            exported.update({n: int(b) for n, b in re.findall(r'\bT _([A-Za-z_][A-Za-z0-9_]*)@(\d+)\s*$', nm, re.M)})
        # The image fixture builder (scripts/win32/w32core_fixture.py, staged by builtins.py as
        # /System/Win32/Fixtures/w32core.exe for the area self-test check w32.core) builds the probe.
        from scripts.win32 import w32core_fixture
        image, imports, advapi = w32core_fixture.build(out)
        self.assertTrue({'ReadConsoleOutputW', 'ScrollConsoleScreenBufferW', 'CreateConsoleScreenBuffer',
                         'SetConsoleActiveScreenBuffer', 'EnumDateFormatsA', 'GetCalendarInfoA',
                         'EnumSystemCodePagesA', 'BuildCommDCBA', 'SetTimeZoneInformation',
                         'PurgeComm', 'WaitCommEvent', 'SetCommMask'} <= imports.keys(), imports)
        # fx-gap61 g61w32r3 (W32-2): the CryptoAPI imports are ADVAPI32's (forwarded to ADVCRYPT.DLL by the
        # facade); their argument bytes are the pinned Wine advapi32.spec widths (stub_signatures).
        from scripts.win32 import stub_signatures
        self.assertTrue({'CryptAcquireContextA', 'CryptCreateHash', 'CryptGenRandom'} <= advapi.keys(), advapi)
        for name, width in advapi.items():
            self.assertEqual(sum(stub_signatures.signature('advapi32.dll', name)['widths']), width, name)
        for name, width in imports.items():
            self.assertEqual(exported.get(name), width, name)
        raw = image.read_bytes()
        pe = int.from_bytes(raw[60:64], 'little')
        self.assertEqual(int.from_bytes(raw[pe + 24 + 68:pe + 24 + 70], 'little'), 3)  # console
        print('PASS fx-gap61 W32CORE.EXE runtime check: %d KERNEL32 imports bound to production exports' % len(imports))


if __name__ == '__main__':
    unittest.main()
