"""Build wab32.dll (the Windows Address Book COM API over the CiukiOS Address
Book store, fx-bc-net7 round 4; vCard, Import, named properties and the
Address Book dialogs, fx-gap61 round 3) and the authored WAB client fixture
WABCLIENT.EXE. Exports follow mingw-w64's wab32.def (WABOpen, WABOpenEx,
WABCreateIProp, DllRegisterServer, DllUnregisterServer); no census
placeholder exists for wab32.dll, and every import of these images must
resolve against the built builtins."""
# SPDX-License-Identifier: LGPL-2.1-or-later
from pathlib import Path
import hashlib
import re
import subprocess
from scripts.win32 import census, gdi32
ROOT = Path(__file__).resolve().parents[2]
SOURCE = ROOT / 'sdk/win32/wab32'
EXPORTS = ('WABOpen', 'WABOpenEx', 'WABCreateIProp', 'DllRegisterServer', 'DllUnregisterServer')
UNDEFINED = re.compile(r'\bU _([A-Za-z][A-Za-z0-9_]*)@(\d+)\s*$', re.M)


# fx-gap61 round 3: the Address Book dialogs (dialogs.c) use USER's modal
# dialogs and the comctl32 property sheet, as tapi32's dialogs do.
USER32 = {'DialogBoxIndirectParamA', 'EndDialog', 'EnableWindow', 'GetDlgItem', 'GetDlgItemTextA', 'GetPropA', 'RemovePropA',
          'SendDlgItemMessageA', 'SetDlgItemTextA', 'SetFocus', 'SetPropA',
          # fx-gap61 round 4: Import's modeless progress window
          'CreateDialogIndirectParamA', 'DestroyWindow', 'PeekMessageA', 'IsDialogMessageA', 'TranslateMessage', 'DispatchMessageA'}
COMCTL32 = {'PropertySheetA'}


def route(symbol):
    if symbol.startswith('WAB'):
        return 'wab32'
    if symbol.startswith('Reg'):
        return 'advapi32'
    if symbol in USER32:
        return 'user32'
    if symbol in COMCTL32:
        return 'comctl32'
    return 'kernel32'


def compile_units(out, sources, flags, prefix):
    objects = []
    for source in sources:
        obj = out / (prefix + '-' + Path(source).stem + '.obj')
        extra = ['-Wno-unused-command-line-argument'] if str(source).endswith('.S') else []
        subprocess.run(['clang', *flags, *extra, '-Wframe-larger-than=4096', '-I' + str(ROOT / 'sdk/win32/include'),
                        '-I' + str(ROOT / 'src/kernel/include'), '-c', str(source), '-o', str(obj)], check=True)
        objects.append(obj)
    return objects


def import_libraries(out, objects, prefix, own=None):
    symbols = subprocess.check_output(['llvm-nm', '-u', *map(str, objects)], text=True)
    groups = {}
    for symbol, arity in UNDEFINED.findall(symbols):
        dll = route(symbol)
        if dll != own:
            groups.setdefault(dll, set()).add(f'{symbol}@{arity}')
    libraries = []
    for dll, names in sorted(groups.items()):
        definition = out / (prefix + '-' + dll + '.def')
        definition.write_text(f'LIBRARY {dll}.dll\nEXPORTS\n' + ''.join(' ' + s + '\n' for s in sorted(names)))
        library = definition.with_suffix('.lib')
        subprocess.run(['llvm-dlltool', '-m', 'i386', '-k', '-d', str(definition), '-l', str(library)], check=True)
        libraries.append(library)
    return libraries


def build(out, base, flags):
    """wab32.dll at BASE in OUT; returns its builtin-store record."""
    out = Path(out)
    objects_dir = out / 'wab32-objects'
    objects_dir.mkdir(parents=True, exist_ok=True)
    sources = [*sorted(SOURCE.glob('*.c')), ROOT / 'sdk/win32/shell/strings.c']
    units = compile_units(objects_dir, sources, flags, 'wab32')
    defined = subprocess.check_output(['llvm-nm', '--defined-only', *map(str, units)], text=True)
    exports = {n: f'_{n}@{a}' for n, a in re.findall(r'\bT _([A-Za-z]+)@(\d+)\s*$', defined, re.M) if n in EXPORTS}
    if set(exports) != set(EXPORTS):
        raise SystemExit('wab32: missing exports ' + ', '.join(sorted(set(EXPORTS) - set(exports))))
    definition = objects_dir / 'wab32.def'
    definition.write_text('LIBRARY wab32.dll\nEXPORTS\n' + ''.join(f' {n}={v}\n' for n, v in sorted(exports.items())))
    libraries = import_libraries(objects_dir, units, 'wab32', own='wab32')
    rc = objects_dir / 'wab32-version.rc'
    rc.write_text('LANGUAGE 9,1\n1 VERSIONINFO\nFILEVERSION 0,0,0,0\nPRODUCTVERSION 0,0,0,0\nFILEFLAGSMASK 0x3f\nFILEFLAGS 0\nFILEOS 0x40004\nFILETYPE 2\nBEGIN\nEND\n')
    resource = rc.with_suffix('.res')
    subprocess.run(['llvm-rc', '/fo', str(resource), str(rc)], check=True)
    image = out / 'wab32.dll'
    subprocess.run(list(map(str, ['lld-link', '/machine:x86', '/dll', '/noentry', '/nodefaultlib', '/safeseh:no',
        '/base:' + hex(base), '/timestamp:0', '/incremental:no', '/subsystem:windows,4.0', '/osversion:4.0',
        '/def:' + str(definition), '/out:' + str(image), *units, resource, *libraries])), check=True)
    raw = image.read_bytes()
    return {'name': image.name, 'path': image.name, 'base': base, 'size': census.PE(raw).size,
            'sha256': hashlib.sha256(raw).hexdigest(), 'version': [0, 0, 0, 0]}


def resolve(image, dlls):
    """Every import of IMAGE names an export of the built DLL it binds."""
    exports, missing = {}, []
    for row in census.inspect(Path(image).read_bytes())['imports']:
        dll = row['dll'].lower()
        if dll not in exports:
            path = Path(dlls) / dll
            exports[dll] = ({n for e in census.inspect(path.read_bytes())['exports'] for n in e['names']}
                            if path.is_file() else set())
        missing += [dll + '!' + s for s in row['symbols'] if s not in exports[dll]]
    if missing:
        raise ValueError(Path(image).name + ' imports missing exports: ' + ', '.join(missing))


def build_programs(out, dlls=None):
    """WABCLIENT.EXE, the authored WAB client fixture (console)."""
    out = Path(out)
    work = out / 'wabclient-objects'
    work.mkdir(parents=True, exist_ok=True)
    flags = [*gdi32.FLAGS]
    units = compile_units(work, [ROOT / 'src/probes/win32_wab/client.c', ROOT / 'sdk/win32/shell/strings.c',
                                 ROOT / 'sdk/win32/services/stack.S'], flags, 'wabclient')
    libraries = import_libraries(work, units, 'wabclient')
    image = out / 'wabclient.exe'
    subprocess.run(['lld-link', '/machine:x86', '/entry:entry@0', '/nodefaultlib', '/safeseh:no', '/timestamp:0',
                    '/incremental:no', '/base:0x00400000', '/subsystem:console,4.0', '/osversion:4.0',
                    '/out:' + str(image), *map(str, units), *map(str, libraries)], check=True)
    if dlls:
        resolve(image, dlls)
    return [image]
