"""Build tapi32.dll (TAPI 2.1 over Unimodem modems) and the programs that
use it: Phone Dialer (DIALER.EXE), the Telephony/Modems Control Panel helper
(telephon.exe) and the authored TAPI client fixture. No census placeholder is
retained for tapi32.dll; every import of these images must resolve against
the built builtins (fx-tapi)."""
# SPDX-License-Identifier: LGPL-2.1-or-later
from pathlib import Path
import hashlib
import re
import subprocess
from scripts.win32 import census, gdi32, stubs
ROOT = Path(__file__).resolve().parents[2]
SOURCE = ROOT / 'sdk/win32/tapi32'
EXPORT = re.compile(r'\bT _((?:line|phone|tapi|internal)\w+)@(\d+)\s*$', re.M)
UNDEFINED = re.compile(r'\bU _([A-Za-z][A-Za-z0-9_]*)@(\d+)\s*$', re.M)
USER32 = {'CheckDlgButton', 'CreateWindowExA', 'DefWindowProcA', 'DestroyWindow', 'DialogBoxIndirectParamA', 'EnableWindow',
          'EndDialog', 'GetDlgItem', 'GetDlgItemTextA', 'GetParent', 'GetPropA', 'IsDlgButtonChecked', 'LoadIconA',
          'MessageBoxA', 'PostMessageA', 'RegisterClassA', 'RemovePropA', 'SendDlgItemMessageA', 'SendMessageA',
          'SetDlgItemTextA', 'SetPropA', 'SetWindowLongA', 'GetMessageA', 'PeekMessageA', 'DispatchMessageA',
          'TranslateMessage', 'PostQuitMessage', 'SetWindowTextA', 'GetWindowTextA', 'ShowWindow', 'SetFocus',
          'IsDialogMessageA', 'CreateDialogIndirectParamA', 'SetTimer', 'KillTimer', 'MsgWaitForMultipleObjects',
          'GetCommandLineA', 'IsWindow', 'GetWindowLongA', 'SetForegroundWindow', 'CheckRadioButton', 'SetDlgItemInt',
          'GetDlgItemInt', 'DrawMenuBar', 'CreateMenu', 'CreatePopupMenu', 'AppendMenuA', 'SetMenu', 'EnableMenuItem',
          'GetSystemMetrics', 'MoveWindow', 'UpdateWindow', 'GetClientRect', 'InvalidateRect', 'LoadCursorA',
          'CallWindowProcA', 'GetFocus', 'MessageBeep'}
USER32.discard('GetCommandLineA')
COMCTL32 = {'PropertySheetA', 'InitCommonControls'}
SHELL32 = {'ShellAboutA'}   # fx-aboutui: Phone Dialer's About


def route(symbol):
    if symbol.startswith(('line', 'tapi', 'phone', 'internal')):
        return 'tapi32'
    if symbol.startswith('Reg') and not symbol.startswith('Register'):
        return 'advapi32'
    if symbol in COMCTL32:
        return 'comctl32'
    if symbol in SHELL32:
        return 'shell32'
    if symbol in USER32:
        return 'user32'
    return 'kernel32'


def compile_units(out, sources, flags, prefix):
    objects = []
    for source in sources:
        obj = out / (prefix + '-' + Path(source).stem + '.obj')
        extra = ['-Wno-unused-command-line-argument'] if str(source).endswith('.S') else []
        subprocess.run(['clang', *flags, *extra, '-I' + str(ROOT / 'sdk/win32/include'), '-I' + str(ROOT / 'src/kernel/include'),
                        '-I' + str(SOURCE), '-c', str(source), '-o', str(obj)], check=True)
        objects.append(obj)
    return objects


def import_libraries(out, objects, prefix, own=None):
    symbols = subprocess.check_output(['llvm-nm', '-u', *map(str, objects)], text=True)
    defined = subprocess.check_output(['llvm-nm', '--defined-only', *map(str, objects)], text=True)
    local = set(re.findall(r'\b[TDBR] _([A-Za-z][A-Za-z0-9_]*)@\d+\s*$', defined, re.M))
    groups = {}
    for symbol, arity in UNDEFINED.findall(symbols):
        if symbol in local:
            continue
        dll = route(symbol)
        if dll == own:
            continue
        groups.setdefault(dll, set()).add(f'{symbol}@{arity}')
    libraries = []
    for dll, names in sorted(groups.items()):
        definition = out / (prefix + '-' + dll + '.def')
        definition.write_text(f'LIBRARY {dll}.dll\nEXPORTS\n' + ''.join(' ' + s + '\n' for s in sorted(names)))
        library = definition.with_suffix('.lib')
        subprocess.run(['llvm-dlltool', '-m', 'i386', '-k', '-d', str(definition), '-l', str(library)], check=True)
        libraries.append(library)
    return libraries


def version_resource(out, name):
    rc = out / (name + '-version.rc')
    from scripts.win32 import win98_versions  # fx-inst-sysfacts
    rc.write_text(win98_versions.apply(name + '.dll', 'LANGUAGE 9,1\n1 VERSIONINFO\nFILEVERSION 0,0,0,0\nPRODUCTVERSION 0,0,0,0\nFILEFLAGSMASK 0x3f\nFILEFLAGS 0\nFILEOS 0x40004\nFILETYPE 2\nBEGIN\nEND\n'))
    resource = rc.with_suffix('.res')
    subprocess.run(['llvm-rc', '/fo', str(resource), str(rc)], check=True)
    return resource


def core_sources():
    return [*sorted(SOURCE.glob('core_*.c'))]


def build(out, base, flags):
    """tapi32.dll at BASE in OUT; returns its builtin-store record."""
    out = Path(out)
    objects_dir = out / 'tapi32-objects'
    objects_dir.mkdir(parents=True, exist_ok=True)
    sources = [*sorted(p for p in SOURCE.glob('*.c')), ROOT / 'sdk/win32/services/bytes.c', ROOT / 'sdk/win32/shell/strings.c',
               ROOT / 'sdk/win32/services/stack.S']
    units = compile_units(objects_dir, sources, flags, 'tapi32')
    exports = {}
    for obj in units:
        nm = subprocess.check_output(['llvm-nm', '--defined-only', str(obj)], text=True)
        exports.update({n: f'_{n}@{a}' for n, a in EXPORT.findall(nm)})
    definition = objects_dir / 'tapi32.def'
    definition.write_text('LIBRARY tapi32.dll\nEXPORTS\n' + ''.join(f' {n}={v}\n' for n, v in sorted(exports.items())))
    libraries = import_libraries(objects_dir, units, 'tapi32', own='tapi32')
    resource = version_resource(objects_dir, 'tapi32')
    image = out / 'tapi32.dll'
    subprocess.run(list(map(str, ['lld-link', '/machine:x86', '/dll', '/noentry', '/nodefaultlib', '/safeseh:no',
        '/base:' + hex(base), '/timestamp:0', '/incremental:no', '/subsystem:windows,4.0', '/osversion:4.0',
        '/def:' + str(definition), '/out:' + str(image), *units, resource, *libraries])), check=True)
    raw = image.read_bytes()
    return {'name': image.name, 'path': image.name, 'base': base, 'size': census.PE(raw).size,
            'sha256': hashlib.sha256(raw).hexdigest(), 'version': stubs.image_version(raw)}


def shell_overrides(dlls):
    """The shell32 imports the loader binds to the built ciukishell.dll (sdk/win32/ldr/loader.c shell_override over
    sdk/win32/include/w32/shell_exports.h): the platform-owned names that ciukishell.dll really exports."""
    names = set(re.findall(r'X\((\w+)\)', (ROOT / 'sdk/win32/include/w32/shell_exports.h').read_text()))
    path = Path(dlls) / 'ciukishell.dll'
    built = {n for e in census.inspect(path.read_bytes())['exports'] for n in e['names']} if path.is_file() else set()
    return names & built


def resolve(image, dlls):
    """Every import of IMAGE names an export of the built DLL it binds (shell32: or of ciukishell.dll, as the loader binds it)."""
    exports, missing = {}, []
    for row in census.inspect(Path(image).read_bytes())['imports']:
        dll = row['dll'].lower()
        if dll not in exports:
            path = Path(dlls) / dll
            exports[dll] = ({n for e in census.inspect(path.read_bytes())['exports'] for n in e['names']}
                            if path.is_file() else set())
            if dll == 'shell32.dll':   # fx-aboutui: Phone Dialer's ShellAboutA is the platform's, forwarded by the loader
                exports[dll] |= shell_overrides(dlls)
        missing += [dll + '!' + s for s in row['symbols'] if s not in exports[dll]]
    if missing:
        raise ValueError(Path(image).name + ' imports missing exports: ' + ', '.join(missing))


def build_program(out, name, sources, dlls=None, subsystem='windows'):
    out = Path(out)
    work = out / (name + '-objects')
    work.mkdir(parents=True, exist_ok=True)
    flags = [*gdi32.FLAGS]
    units = compile_units(work, [*sources, ROOT / 'sdk/win32/services/stack.S'], flags, name)
    helper = work / (name + '-memory.c')
    helper.write_text('typedef unsigned int size_t;\n'
                      'void *memcpy(void *d,const void *s,size_t n){volatile unsigned char *a=d;const volatile unsigned char *b=s;for(size_t i=0;i<n;i++)a[i]=b[i];return d;}\n'
                      'void *memset(void *d,int c,size_t n){volatile unsigned char *a=d;for(size_t i=0;i<n;i++)a[i]=(unsigned char)c;return d;}\n')
    helper_obj = work / (name + '-memory.obj')
    subprocess.run(['clang', *flags, '-c', str(helper), '-o', str(helper_obj)], check=True)
    libraries = import_libraries(work, units, name)
    image = out / (name + '.exe')
    subprocess.run(['lld-link', '/machine:x86', '/entry:entry@0', '/nodefaultlib', '/safeseh:no', '/timestamp:0',
                    '/incremental:no', '/base:0x00400000', '/subsystem:' + subsystem + ',4.0', '/osversion:4.0',
                    '/out:' + str(image), *map(str, units), str(helper_obj), *map(str, libraries)], check=True)
    if dlls:
        resolve(image, dlls)
    return image


def build_programs(out, dlls=None):
    """DIALER.EXE, telephon.exe and the TAPI client fixture (fixture names)."""
    core = core_sources()
    return [build_program(out, 'dialer', [ROOT / 'apps/accessories/dialer.c', ROOT / 'apps/accessories/dialer_model.c', *core], dlls),
            build_program(out, 'telephon', [ROOT / 'apps/control/telephon.c'], dlls),
            build_program(out, 'tapiclient', [ROOT / 'src/probes/win32_tapi/client.c'], dlls, 'console')]
