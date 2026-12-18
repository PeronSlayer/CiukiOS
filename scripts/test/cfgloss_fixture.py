"""fx-cfgloss: the Win32 rewrite-and-restart fixture, staged into one run's overlay.

tests/suites/fx-cfgloss.json (candidate suite, never part of acc-t23 yet)
runs C:\\CFGLOSS\\CFGLOSS.EXE before and after each restart. The program is
built here from tests/suites/fixtures/cfgloss/cfgloss.c with the recipe of
scripts/win32/kernel32_fixture.py (clang i686-pc-windows-msvc, llvm-dlltool
import library from the program's own stdcall imports, lld-link), and the
staged files are the Half-Life layout the T23 showed: a 1779-byte
valve\\config.cfg and two empty files rewritten by truncation.
"""
from pathlib import Path
import re
import sys

ROOT = Path(__file__).resolve().parents[2]
if str(ROOT) not in sys.path:
    sys.path.insert(0, str(ROOT))
SOURCE = ROOT / 'tests/suites/fixtures/cfgloss/cfgloss.c'
FIRST_SIZE = 1779   # cfgloss.c FIRST_SIZE, seed 1


def pattern(size, seed):
    """cfgloss.c pattern(): ' ' + (i + seed) % 90."""
    return bytes(32 + (i + seed) % 90 for i in range(size))


def build(out, run):
    """The fixture PE; `run` is the runner's bounded subprocess runner."""
    from scripts.win32 import gdi32
    out = Path(out)
    out.mkdir(parents=True, exist_ok=True)
    obj = out / 'cfgloss.obj'
    run(['clang', *gdi32.FLAGS, '-I' + str(ROOT / 'sdk/win32/include'), '-I' + str(ROOT / 'src/kernel/include'),
         '-c', str(SOURCE), '-o', str(obj)], check=True, timeout=120)
    symbols = run(['llvm-nm', '-u', str(obj)], check=True, capture_output=True, text=True, timeout=60).stdout
    names = re.findall(r'\bU _([A-Za-z][A-Za-z0-9_]*@\d+)\s*$', symbols, re.M)
    if len(names) != len(symbols.splitlines()):
        raise ValueError('cfgloss fixture has a non-stdcall import: ' + symbols)
    definition = out / 'cfgloss-kernel32.def'
    definition.write_text('LIBRARY kernel32.dll\nEXPORTS\n' + ''.join(' ' + n + '\n' for n in sorted(names)))
    library = out / 'cfgloss-kernel32.lib'
    run(['llvm-dlltool', '-m', 'i386', '-k', '-d', str(definition), '-l', str(library)], check=True, timeout=60)
    image = out / 'CFGLOSS.EXE'
    run(['lld-link', '/machine:x86', '/entry:entry@0', '/nodefaultlib', '/safeseh:no', '/timestamp:0',
         '/incremental:no', '/base:0x00400000', '/subsystem:windows,4.0', '/osversion:4.0',
         '/out:' + str(image), str(obj), str(library)], check=True, timeout=120)
    return image


def files(image):
    return {'/CFGLOSS/CFGLOSS.EXE': Path(image).read_bytes(),
            '/CFGLOSS/valve/config.cfg': pattern(FIRST_SIZE, 1),
            '/CFGLOSS/valve/empty.cfg': b'',
            '/CFGLOSS/valve/trunc.cfg': b''}


def stage(host, image, overlay, directory, root):
    import dos_games
    import runner_lifetime as lifetime
    folder = Path(directory) / 'cfgloss'
    program = build(folder, lifetime.run)
    offset, size = dos_games.partition(image)
    with host.export_writable(overlay, directory, offset, size) as volume:
        records = dos_games.copy_files(volume, files(program), directory)
    return {'files': records}


if __name__ == '__main__':
    # Host check of the build only: python3 scripts/test/cfgloss_fixture.py <out>
    import subprocess
    print(build(sys.argv[1], subprocess.run))
