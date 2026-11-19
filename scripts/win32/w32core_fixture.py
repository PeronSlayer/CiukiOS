"""w32core.exe, the fx-gap61 G1 Win32-core runtime check, as an image fixture.

tests/host/win32/fixtures/w32core_probe.c is a console program without CRT
that exercises the KERNEL32/ADVAPI32 paths the fx-gap61 w32core lane
completed and prints one `W32CORE PASS|FAIL|SKIP <id>` line per check and
`W32CORE SUMMARY`; its exit code is the failure count. builtins.py puts it in
/System/Win32/Fixtures (fixtures.json); config/area-selftest.lst runs it as
the `w32.core` check (kind=win32), whose BOOT.LOG predicate requires
`[win32] exit pid=<pid> code=00000000 reason=normal` (docs/design/area-selftest.md).
The host test tests/host/win32/test_gap61_w32core.py builds it with this
function and checks every import against the production DLL sources.
"""
# SPDX-License-Identifier: LGPL-2.1-or-later
from pathlib import Path
import re
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[2]
if str(ROOT) not in sys.path:
    sys.path.insert(0, str(ROOT))

NAME = 'w32core.exe'
SOURCE = ROOT / 'tests/host/win32/fixtures/w32core_probe.c'
FLAGS = ['--target=i686-pc-windows-msvc', '-march=pentiumpro', '-ffreestanding', '-fno-builtin',
         '-fno-stack-protector', '-fno-omit-frame-pointer', '-mno-sse', '-mno-sse2', '-mno-mmx',
         '-O1', '-Wall', '-Wextra', '-Werror', '-I' + str(ROOT / 'sdk/win32/include'),
         '-I' + str(ROOT / 'src/kernel/include')]
# ADVAPI32 imports of the probe (CryptoAPI, forwarded to ADVCRYPT.DLL by the facade).
ADVAPI_PREFIXES = ('Crypt',)


def imports_of(obj):
    """{name: stdcall argument bytes} of the undefined stdcall symbols of an object."""
    nm = subprocess.run(['llvm-nm', '--undefined-only', str(obj)], check=True,
                        capture_output=True, text=True).stdout
    found = {n: int(b) for n, b in re.findall(r'U __imp__([A-Za-z_][A-Za-z0-9_]*)@(\d+)', nm)}
    found.update({n: int(b) for n, b in re.findall(r'U _([A-Za-z_][A-Za-z0-9_]*)@(\d+)', nm)})
    return found


def split_imports(imports):
    """(kernel32 imports, advapi32 imports)."""
    advapi = {n: w for n, w in imports.items() if n.startswith(ADVAPI_PREFIXES)}
    return {n: w for n, w in imports.items() if n not in advapi}, advapi


def _library(out, dll, imports):
    definition = out / f'w32core-{dll}.def'
    definition.write_text(f'LIBRARY {dll}.dll\nEXPORTS\n' + ''.join(f' {n}@{w}\n' for n, w in sorted(imports.items())))
    library = out / f'w32core-{dll}.lib'
    subprocess.run(['llvm-dlltool', '-m', 'i386', '-k', '-d', str(definition), '-l', str(library)], check=True)
    return library


def build(out):
    """Compile and link into `out`; returns (path of w32core.exe, kernel32 imports, advapi32 imports)."""
    out = Path(out)
    out.mkdir(parents=True, exist_ok=True)
    probe = out / 'w32core_probe.obj'
    subprocess.run(['clang', *FLAGS, '-c', str(SOURCE), '-o', str(probe)], check=True)
    kernel32, advapi = split_imports(imports_of(probe))
    image = out / NAME
    subprocess.run(['lld-link', '/machine:x86', '/entry:w32core_probe@0', '/subsystem:console,4.0',
                    '/osversion:4.0', '/nodefaultlib', '/safeseh:no', '/timestamp:0', '/incremental:no',
                    '/out:' + str(image), str(probe), str(_library(out, 'kernel32', kernel32)),
                    str(_library(out, 'advapi32', advapi))], check=True)
    return image, kernel32, advapi


if __name__ == '__main__':
    print(build(ROOT / 'build/host/win32/g61')[0])
