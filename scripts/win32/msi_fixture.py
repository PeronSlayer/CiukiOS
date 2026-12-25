"""fx-inst-acceptance: the authored Windows Installer fixture programs (no commercial bytes).

msidrive.exe, msica.dll and msimark.exe are i386 PEs authored in
tests/host/win32/msi/ and linked against import libraries derived from the
exports they use. The H1 lifecycle test (tests/host/win32/msi/test_msi.py)
and the QEMU installer medium (scripts/test/iso_fixtures.py content
"installers", case acc-installer-msi) build them from here.
"""
# SPDX-License-Identifier: LGPL-2.1-or-later
from pathlib import Path
import re
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[2]
if str(ROOT) not in sys.path:
    sys.path.insert(0, str(ROOT))
SOURCE = ROOT / 'tests/host/win32/msi'
PAYLOAD = b'CiukiOS self-authored MSI fixture\r\n'


def owned_run(*args, **kwargs):
    """Use runner ownership when imported for an in-process fixture build."""
    import sys
    lifetime = sys.modules.get('runner_lifetime') or sys.modules.get('scripts.test.runner_lifetime')
    return (lifetime.run if lifetime is not None else subprocess.run)(*args, **kwargs)


def build_pes(out, source=SOURCE):
    """msidrive.exe, msica.dll and msimark.exe: authored i386 PEs linked
    against import libraries of the real exports they use."""
    from scripts.win32 import gdi32
    out = Path(out)
    out.mkdir(parents=True, exist_ok=True)
    images = {}
    for name, kind in (('msidrive', 'exe'), ('msica', 'dll'), ('msimark', 'exe')):
        obj = out / (name + '.obj')
        owned_run(['clang', *gdi32.FLAGS, '-c', str(Path(source) / (name + '.c')), '-o', str(obj)], check=True)
        text = owned_run(['llvm-nm', '-u', str(obj)], check=True, capture_output=True, text=True).stdout
        imports = {}
        for symbol in re.findall(r'\bU (\S+)', text):
            match = re.fullmatch(r'__imp__([A-Za-z][A-Za-z0-9_]*)@(\d+)', symbol)
            if not match:
                raise ValueError('unexpected import: ' + symbol)
            function = match.group(1)
            dll = ('msi' if function.startswith('Msi') else
                   'advapi32' if function.startswith('Reg') else 'kernel32')
            imports.setdefault(dll, set()).add(f'{function}@{match.group(2)}')
        libraries = []
        for dll, names in sorted(imports.items()):
            definition = out / f'{name}-{dll}.def'
            definition.write_text(f'LIBRARY {dll}.dll\nEXPORTS\n' + ''.join(f' {n}\n' for n in sorted(names)))
            library = definition.with_suffix('.lib')
            owned_run(['llvm-dlltool', '-m', 'i386', '-k', '-d', str(definition), '-l', str(library)], check=True)
            libraries.append(str(library))
        image = out / f'{name}.{kind}'
        common = ['lld-link', '/machine:x86', '/nodefaultlib', '/safeseh:no', '/timestamp:0', '/incremental:no',
                  '/subsystem:windows,4.0', '/osversion:4.0', '/out:' + str(image), str(obj), *libraries]
        if kind == 'dll':
            exports = out / f'{name}.def'
            exports.write_text('LIBRARY msica.dll\nEXPORTS\n CiukiAction=_CiukiAction@4\n CiukiMark=_CiukiMark@4\n')
            owned_run([*common, '/dll', '/entry:DllMain@12', '/base:0x10000000', '/def:' + str(exports)], check=True)
        else:
            owned_run([*common, '/entry:entry@0', '/base:0x00400000'], check=True)
        images[image.name] = image
    return images


def medium_files(out):
    r"""The authored Windows Installer folder of the installer CD (iso_fixtures
    content "installers"): `MSI\MSIDRIVE.EXE all` copies MSI\SRC\* to
    C:\MSITEST\SRC and runs author, install and remove (msidrive.c)."""
    from scripts.win32 import cabinet
    images = build_pes(out)
    return {'MSI/MSIDRIVE.EXE': images['msidrive.exe'].read_bytes(),
            'MSI/SRC/MSIMARK.EXE': images['msimark.exe'].read_bytes(),
            'MSI/SRC/MSICA.DLL': images['msica.dll'].read_bytes(),
            'MSI/SRC/PAYLOAD.CAB': cabinet.mszip({'PayloadFile': PAYLOAD})}
