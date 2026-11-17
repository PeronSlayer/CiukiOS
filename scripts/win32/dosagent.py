"""Build the DOS agent (fx-dosfromwin): /System/Win32/dosagent.exe."""
# SPDX-License-Identifier: LGPL-2.1-or-later
from pathlib import Path
import re
import subprocess

ROOT = Path(__file__).resolve().parents[2]
# The NTDLL cdecl exports the agent uses (sdk/win32/ntdll/ntdll.def).
NTDLL = {'_w32_diag': 'w32_diag', '_w32_ciuki_call': 'w32_ciuki_call'}


def build(out):
    out = Path(out)
    out.mkdir(parents=True, exist_ok=True)
    flags = ['--target=i686-pc-windows-msvc', '-march=pentiumpro', '-ffreestanding',
             '-fno-builtin', '-fno-stack-protector', '-mno-stack-arg-probe',
             '-mno-sse', '-mno-sse2', '-mno-mmx', '-O1', '-Wall', '-Wextra', '-Werror',
             '-I' + str(ROOT / 'sdk/win32/include'), '-I' + str(ROOT / 'src/kernel/include')]
    obj = out / 'dosagent-main.obj'
    subprocess.run(['clang', *flags, '-c', str(ROOT / 'sdk/win32/dosagent/main.c'), '-o', str(obj)], check=True)
    symbols = subprocess.check_output(['llvm-nm', str(obj)], text=True)
    defined = set(re.findall(r'\b[TDRB] (\S+)', symbols))
    undefined = set(re.findall(r'\bU (\S+)', symbols))
    imports = {}
    for symbol in sorted(undefined - defined):
        if symbol in NTDLL:
            imports.setdefault('ntdll', []).append(NTDLL[symbol])
            continue
        match = re.fullmatch(r'_([A-Za-z]\w*)@(\d+)', symbol)
        if not match:
            raise ValueError('unexpected DOS agent import: ' + symbol)
        imports.setdefault('kernel32', []).append(match.group(1) + '@' + match.group(2))
    libraries = []
    for dll, names in imports.items():
        definition = out / ('dosagent-' + dll + '.def')
        definition.write_text('LIBRARY ' + dll + '.dll\nEXPORTS\n' + ''.join(' ' + n + '\n' for n in names))
        library = definition.with_suffix('.lib')
        subprocess.run(['llvm-dlltool', '-m', 'i386', '-k', '-d', str(definition), '-l', str(library)], check=True)
        libraries.append(str(library))
    image = out / 'dosagent.exe'
    # A GUI-subsystem image: the agent owns no console and no window.
    subprocess.run(['lld-link', '/machine:x86', '/entry:entry@0', '/nodefaultlib', '/safeseh:no',
                    '/timestamp:0', '/incremental:no', '/base:0x00400000', '/subsystem:windows,4.0',
                    '/stack:1048576,65536', '/osversion:4.0', '/out:' + str(image), str(obj), *libraries],
                   check=True)
    return image


if __name__ == '__main__':
    print(build(ROOT / 'build/apps/win32'))
