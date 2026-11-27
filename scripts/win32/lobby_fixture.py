"""Build the authored Lobby COM parent/child probe, without an upper/image build."""
# SPDX-License-Identifier: LGPL-2.1-or-later
from pathlib import Path
import re
import subprocess
import sys
ROOT = Path(__file__).resolve().parents[2]
if str(ROOT) not in sys.path:
    sys.path.insert(0, str(ROOT))
from scripts.win32 import census

NAME = 'lobby-channel.exe'
SOURCE = ROOT / 'tests/win32/lan/lobby_channel.c'
WINE = ROOT / 'build/external/wine-10.0'


def prepare_com_headers(include):
    include = Path(include)
    include.mkdir(parents=True, exist_ok=True)
    # These interfaces need only IUnknown, not generated OLE/RPC interfaces.
    # Use Wine's exact COM declaration macros and three-slot IUnknown ABI;
    # all DirectPlay/Lobby declarations come from the pinned original headers.
    macros = (WINE / 'include/objbase.h').read_text()
    macros = macros[macros.index('#undef STDMETHOD'):macros.index('#include <combaseapi.h>')]
    (include / 'objbase.h').write_text(
        '#ifndef CIUKI_LOBBY_COM_BASE\n#define CIUKI_LOBBY_COM_BASE\n'
        '#include <stdarg.h>\n#include "windef.h"\n#include "winbase.h"\n#include "winerror.h"\n' + macros +
        '\n#define INTERFACE IUnknown\nDECLARE_INTERFACE(IUnknown) {\n'
        ' STDMETHOD(QueryInterface)(THIS_ REFIID, void **) PURE;\n'
        ' STDMETHOD_(ULONG,AddRef)(THIS) PURE;\n'
        ' STDMETHOD_(ULONG,Release)(THIS) PURE;\n};\n#undef INTERFACE\n'
        'typedef IUnknown *LPUNKNOWN;\n#endif\n')
    (include / 'ole2.h').write_text('#include "objbase.h"\n')
    return include


def build(out, dlls=None):
    out = Path(out)
    out.mkdir(parents=True, exist_ok=True)
    include = prepare_com_headers(out / 'lobby-include')
    obj = out / 'lobby-channel.obj'
    subprocess.run(['clang', '--target=i686-pc-windows-msvc', '-march=pentiumpro',
                    '-ffreestanding', '-fno-builtin', '-fno-stack-protector', '-mno-stack-arg-probe',
                    '-mno-sse', '-mno-sse2', '-mno-mmx', '-O1', '-Wall', '-Wextra', '-Werror',
                    '-Wno-pragma-pack', '-D__WINESRC__', '-D__WINE_PE_BUILD', '-D_MSVCR_VER=0', '-D_ACRTIMP=',
                    '-I' + str(include), '-I' + str(WINE / 'include'), '-I' + str(WINE / 'include/msvcrt'),
                    '-I' + str(SOURCE.parent), '-c', str(SOURCE), '-o', str(obj)], check=True)
    undefined = subprocess.check_output(['llvm-nm', '-u', str(obj)], text=True)
    imports = {}
    for symbol in re.findall(r'\bU (\S+)', undefined):
        match = re.fullmatch(r'(?:__imp_)?_([A-Za-z]\w*)@(\d+)', symbol)
        if not match:
            raise ValueError('unexpected Lobby fixture import: ' + symbol)
        function, size = match.groups()
        dll = 'dplayx' if function == 'DirectPlayLobbyCreateA' else 'kernel32'
        imports.setdefault(dll, set()).add(function + '@' + size)
    libraries = []
    for dll, symbols in sorted(imports.items()):
        definition = out / ('lobby-' + dll + '.def')
        library = definition.with_suffix('.lib')
        definition.write_text('LIBRARY ' + dll + '.dll\nEXPORTS\n' +
                              ''.join(' ' + symbol + '\n' for symbol in sorted(symbols)))
        subprocess.run(['llvm-dlltool', '-m', 'i386', '-k', '-d', str(definition), '-l', str(library)], check=True)
        libraries.append(str(library))
    image = out / NAME
    subprocess.run(['lld-link', '/machine:x86', '/entry:entry@0', '/nodefaultlib', '/safeseh:no',
                    '/timestamp:0', '/incremental:no', '/base:0x00400000', '/subsystem:console,4.0',
                    '/osversion:4.0', '/out:' + str(image), str(obj), *libraries], check=True)
    if dlls:
        for row in census.inspect(image.read_bytes())['imports']:
            exports = {n for e in census.inspect((Path(dlls) / row['dll']).read_bytes())['exports'] for n in e['names']}
            if set(row['symbols']) - exports:
                raise ValueError('unresolved Lobby fixture imports: ' + row['dll'])
    return image


if __name__ == '__main__':
    print(build(ROOT / 'build/host/win32/lobby-fixture'))
