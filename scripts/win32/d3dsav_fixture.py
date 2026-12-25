"""fx-d3dsav: build the authored Direct3D 7/8 acceptance program d3dsav.exe.

tests/win32/d3d/d3dsav.c, linked like the indexed DirectDraw peer
(scripts/win32/indexed_ddraw.py): import libraries generated from the
exact entry points it uses, no C runtime. Staged by builtins.py with the
other image fixtures; the acceptance suite acc-d3dsav and the H1 test
tests/host/win32/d3d9/test_d3dsav.py run it.
"""
# SPDX-License-Identifier: LGPL-2.1-or-later
from pathlib import Path
import subprocess
from scripts.win32 import gdi32
ROOT = Path(__file__).resolve().parents[2]
IMPORTS = {
    'ntdll': ['memcpy', 'memset'],
    'ddraw': ['DirectDrawCreateEx@16'],
    'user32': ['RegisterClassA@4', 'CreateWindowExA@48', 'DefWindowProcA@16', 'DestroyWindow@4',
               'PeekMessageA@20', 'DispatchMessageA@4', 'GetClientRect@8', 'ClientToScreen@8',
               'GetDC@4', 'ReleaseDC@8'],
    'gdi32': ['GetPixel@12'],
    'kernel32': ['Sleep@4', 'GetTickCount@0', 'GetLastError@0', 'GetCommandLineA@0', 'ExitProcess@4', 'CreateThread@24',
                 'WaitForSingleObject@8', 'CloseHandle@4', 'GetStdHandle@4', 'WriteFile@20',
                 'LoadLibraryA@4', 'GetProcAddress@8', 'SetUnhandledExceptionFilter@4',
                 'GetCurrentProcess@0', 'TerminateProcess@8'],
}


def build(out):
    out = Path(out); out.mkdir(parents=True, exist_ok=True)
    obj = out / 'd3dsav.obj'
    subprocess.run(['clang', *gdi32.FLAGS, '-c', str(ROOT / 'tests/win32/d3d/d3dsav.c'), '-o', str(obj)], check=True)
    libraries = []
    for dll, names in IMPORTS.items():
        definition = out / ('d3dsav-' + dll + '.def'); library = definition.with_suffix('.lib')
        definition.write_text('LIBRARY ' + dll + '.dll\nEXPORTS\n' + ''.join(' ' + n + '\n' for n in names))
        subprocess.run(['llvm-dlltool', '-m', 'i386', '-k', '-d', str(definition), '-l', str(library)], check=True)
        libraries.append(str(library))
    image = out / 'd3dsav.exe'
    subprocess.run(['lld-link', '/machine:x86', '/entry:entry@0', '/nodefaultlib', '/safeseh:no',
                    '/timestamp:0', '/incremental:no', '/base:0x00400000', '/subsystem:windows,4.0',
                    '/osversion:4.0', '/out:' + str(image), str(obj), *libraries], check=True)
    return image


if __name__ == '__main__':
    import sys
    print(build(sys.argv[1] if len(sys.argv) > 1 else ROOT / 'build/host/win32/d3dsav'))
