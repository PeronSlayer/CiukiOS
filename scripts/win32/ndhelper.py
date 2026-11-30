"""Build the device co-installer helper (fx-ndis round 13): /System/Win32/ndhelper.exe."""
# SPDX-License-Identifier: GPL-2.0-only
from pathlib import Path
import re
import subprocess

ROOT = Path(__file__).resolve().parents[2]
SOURCES = ('apps/ndhelper/main.c', 'apps/ndhelper/command.c', 'apps/ndhelper/dif.c',
           # fx-ndis round 31: the notify-object run (INetCfg) and its component list.
           'apps/ndhelper/netcfg.c', 'apps/ndhelper/netcfg_list.c')
# The NTDLL cdecl exports the helper uses (sdk/win32/ntdll/ntdll.def).
NTDLL = {'_w32_diag': 'w32_diag', '_w32_server_exchange': 'w32_server_exchange'}
# Each stdcall import and its DLL: kernel32 (the authored builtin) and Wine's
# setupapi.dll (the reused builtin, config/wine-upper.json).
DLLS = {'GetCommandLineA': 'kernel32', 'ExitProcess': 'kernel32', 'LoadLibraryA': 'kernel32',
        'GetProcAddress': 'kernel32', 'FreeLibrary': 'kernel32',
        'SetupDiCreateDeviceInfoList': 'setupapi', 'SetupDiOpenDeviceInfoA': 'setupapi',
        'SetupDiDestroyDeviceInfoList': 'setupapi', 'SetupDiGetDeviceInstallParamsA': 'setupapi',
        'SetupDiSetDeviceInstallParamsA': 'setupapi', 'SetupDiBuildDriverInfoList': 'setupapi',
        'SetupDiSelectBestCompatDrv': 'setupapi',
        # fx-ndis round 31: the notify object's process (ole32 and advapi32
        # are reused/authored builtins; kernel32 the authored one).
        'CoTaskMemAlloc': 'ole32', 'CoTaskMemFree': 'ole32', 'CoInitialize': 'ole32', 'CoUninitialize': 'ole32',
        'RegCreateKeyExA': 'advapi32', 'RegSetValueExA': 'advapi32', 'RegDeleteKeyA': 'advapi32',
        'RegCloseKey': 'advapi32', 'MultiByteToWideChar': 'kernel32', 'WideCharToMultiByte': 'kernel32',
        'CreateFileA': 'kernel32', 'ReadFile': 'kernel32', 'CloseHandle': 'kernel32',
        # fx-ndis round 32: the property sheet (comctl32, Wine's reused
        # builtin), the selection dialog (user32), recursive key removal.
        'PropertySheetW': 'comctl32', 'DestroyPropertySheetPage': 'comctl32',
        'DialogBoxIndirectParamA': 'user32', 'EndDialog': 'user32', 'SendDlgItemMessageA': 'user32',
        'MessageBoxA': 'user32', 'RegOpenKeyExA': 'advapi32', 'RegEnumKeyExA': 'advapi32',
        # fx-ndis round 33: SelectAndInstall's Have Disk request to the Control Panel.
        'WriteFile': 'kernel32', 'MoveFileA': 'kernel32', 'DeleteFileA': 'kernel32', 'Sleep': 'kernel32'}


def build(out):
    out = Path(out)
    out.mkdir(parents=True, exist_ok=True)
    flags = ['--target=i686-pc-windows-msvc', '-march=pentiumpro', '-ffreestanding',
             '-fno-builtin', '-fno-stack-protector', '-mno-stack-arg-probe',
             '-mno-sse', '-mno-sse2', '-mno-mmx', '-O1', '-Wall', '-Wextra', '-Werror',
             '-I' + str(ROOT / 'sdk/win32/include'), '-I' + str(ROOT / 'src/kernel/include')]
    objects = []
    for source in SOURCES:
        obj = out / ('ndhelper-' + Path(source).stem + '.obj')
        subprocess.run(['clang', *flags, '-c', str(ROOT / source), '-o', str(obj)], check=True)
        objects.append(obj)
    defined, undefined = set(), set()
    for obj in objects:
        symbols = subprocess.check_output(['llvm-nm', str(obj)], text=True)
        defined |= set(re.findall(r'\b[TDRB] (\S+)', symbols))
        undefined |= set(re.findall(r'\bU (\S+)', symbols))
    imports = {}
    for symbol in sorted(undefined - defined):
        if symbol in NTDLL:
            imports.setdefault('ntdll', []).append(NTDLL[symbol])
            continue
        match = re.fullmatch(r'_([A-Za-z]\w*)@(\d+)', symbol)
        if not match or match.group(1) not in DLLS:
            raise ValueError('unexpected co-installer helper import: ' + symbol)
        imports.setdefault(DLLS[match.group(1)], []).append(match.group(1) + '@' + match.group(2))
    libraries = []
    for dll, names in sorted(imports.items()):
        definition = out / ('ndhelper-' + dll + '.def')
        definition.write_text('LIBRARY ' + dll + '.dll\nEXPORTS\n' + ''.join(' ' + n + '\n' for n in names))
        library = definition.with_suffix('.lib')
        subprocess.run(['llvm-dlltool', '-m', 'i386', '-k', '-d', str(definition), '-l', str(library)], check=True)
        libraries.append(str(library))
    image = out / 'ndhelper.exe'
    # A GUI-subsystem image: the helper owns no console; a co-installer may
    # still open its own windows; round 32: a notify object's property pages
    # and the component selection are the helper's own windows.
    subprocess.run(['lld-link', '/machine:x86', '/entry:entry@0', '/nodefaultlib', '/safeseh:no',
                    '/timestamp:0', '/incremental:no', '/base:0x00400000', '/subsystem:windows,4.0',
                    '/stack:1048576,65536', '/osversion:4.0', '/out:' + str(image), *map(str, objects), *libraries],
                   check=True)
    return image


if __name__ == '__main__':
    import sys
    print(build(Path(sys.argv[1]) if len(sys.argv) > 1 else ROOT / 'build/apps/win32'))
