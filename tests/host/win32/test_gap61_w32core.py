"""fx-gap61 G1: the w32core runtime-check program for the trial-machine
self-test (fx-area-selftest), built with the production Win32 toolchain.
Every KERNEL32 import of the probe must be a stdcall export of the production
KERNEL32 sources with the same argument bytes, so the guest loader binds it."""
from pathlib import Path
import re
import subprocess
import unittest
ROOT = Path(__file__).resolve().parents[3]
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
        probe = out / 'w32core_probe.obj'
        subprocess.run(['clang', *FLAGS, '-c', str(ROOT / 'tests/host/win32/fixtures/w32core_probe.c'),
                        '-o', str(probe)], check=True)
        nm = subprocess.run(['llvm-nm', '--undefined-only', str(probe)], check=True,
                            capture_output=True, text=True).stdout
        imports = {n: int(b) for n, b in re.findall(r'U __imp__([A-Za-z_][A-Za-z0-9_]*)@(\d+)', nm)}
        imports.update({n: int(b) for n, b in re.findall(r'U _([A-Za-z_][A-Za-z0-9_]*)@(\d+)', nm)})
        self.assertTrue({'ReadConsoleOutputW', 'ScrollConsoleScreenBufferW', 'CreateConsoleScreenBuffer',
                         'SetConsoleActiveScreenBuffer', 'EnumDateFormatsA', 'GetCalendarInfoA',
                         'EnumSystemCodePagesA', 'BuildCommDCBA', 'SetTimeZoneInformation',
                         'PurgeComm', 'WaitCommEvent', 'SetCommMask'} <= imports.keys(), imports)
        for name, width in imports.items():
            self.assertEqual(exported.get(name), width, name)
        definition = out / 'w32core-kernel32.def'
        definition.write_text('LIBRARY kernel32.dll\nEXPORTS\n' + ''.join(f' {n}@{w}\n' for n, w in sorted(imports.items())))
        library = out / 'w32core-kernel32.lib'
        subprocess.run(['llvm-dlltool', '-m', 'i386', '-k', '-d', str(definition), '-l', str(library)], check=True)
        image = out / 'W32CORE.EXE'
        subprocess.run(['lld-link', '/machine:x86', '/entry:w32core_probe@0', '/subsystem:console,4.0',
                        '/osversion:4.0', '/nodefaultlib', '/safeseh:no', '/timestamp:0', '/incremental:no',
                        '/out:' + str(image), str(probe), str(library)], check=True)
        raw = image.read_bytes()
        pe = int.from_bytes(raw[60:64], 'little')
        self.assertEqual(int.from_bytes(raw[pe + 24 + 68:pe + 24 + 70], 'little'), 3)  # console
        print('PASS fx-gap61 W32CORE.EXE runtime check: %d KERNEL32 imports bound to production exports' % len(imports))


if __name__ == '__main__':
    unittest.main()
