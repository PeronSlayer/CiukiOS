"""fx-bc-oleoop: the out-of-process OLE guest fixtures.

src/probes/win32_oleoop/localsrv.c becomes one PE (oleoop.exe) that is both
the client and its own LocalServer32 (started by combase with -Embedding).
fx-oopcom: src/probes/win32_oleoop/oopcom.c (oopcom.exe, OOPCOM below) is the
scenario matrix: /RegServer with a type library, a single-threaded apartment
server with a message loop, REGCLS_SINGLEUSE, a second client process,
remote activation refused, a server that crashes, quits or never registers,
clients that end while they hold references (fx-comclean, an object of
their own or a proxy the client marshalled to them), /UnregServer. Imports are bound to the real exports of the built CiukiOS
KERNEL32/ADVAPI32/USER32 and of the reused Wine OLE32/OLEAUT32. No image
variant and no guest run here: the lead runs the guest check
(docs/validation/fx-bc-oleoop.md, docs/validation/fx-oopcom.md)."""
# SPDX-License-Identifier: LGPL-2.1-or-later
from pathlib import Path
import re
import subprocess
import sys
ROOT = Path(__file__).resolve().parents[2]
if str(ROOT) not in sys.path:
    sys.path.insert(0, str(ROOT))
from scripts.win32 import gdi32

SOURCE = ROOT / 'src/probes/win32_oleoop/localsrv.c'
NAME = 'oleoop.exe'
# The DLL of each import (Windows 98 homes).
HOMES = {'kernel32.dll': ('OutputDebugStringA', 'GetModuleFileNameA', 'GetCommandLineA', 'CreateEventA',
                          'SetEvent', 'WaitForSingleObject', 'ExitProcess'),
         'advapi32.dll': ('RegCreateKeyA', 'RegSetValueExA', 'RegCloseKey'),
         'ole32.dll': ('CoInitializeEx', 'CoUninitialize', 'CoGetClassObject', 'CoRegisterClassObject',
                       'CoRevokeClassObject')}
OOPCOM = {'source': ROOT / 'src/probes/win32_oleoop/oopcom.c', 'name': 'oopcom.exe',
          'homes': {'kernel32.dll': ('OutputDebugStringA', 'GetModuleFileNameA', 'GetTempPathA', 'GetCommandLineA',
                                     'CreateEventA', 'SetEvent', 'WaitForSingleObject', 'CreateProcessA',
                                     'GetExitCodeProcess', 'TerminateProcess', 'CloseHandle', 'GetTickCount', 'GetCurrentProcessId',
                                     'Sleep', 'ExitProcess'),
                    'advapi32.dll': ('RegCreateKeyA', 'RegOpenKeyA', 'RegDeleteKeyA', 'RegSetValueExA', 'RegCloseKey'),
                    'user32.dll': ('GetMessageA', 'DispatchMessageA', 'PostQuitMessage', 'SetTimer'),
                    'ole32.dll': ('CoInitializeEx', 'CoUninitialize', 'CoCreateInstance', 'CoCreateInstanceEx',
                                  'CoRegisterClassObject', 'CoRevokeClassObject', 'CoMarshalInterface',
                                  'CoUnmarshalInterface', 'CreateStreamOnHGlobal'),
                    'oleaut32.dll': ('CreateTypeLib2', 'LoadRegTypeLib', 'LoadTypeLibEx', 'UnRegisterTypeLib',
                                     'SysAllocString', 'SysFreeString', 'SysStringLen', 'VariantClear')}}


def imports(obj, homes=None):
    """{dll: [name@arity]} of the object's __imp_ references."""
    homes = homes or HOMES
    names = subprocess.run(['llvm-nm', '-u', str(obj)], check=True, capture_output=True, text=True).stdout
    found = re.findall(r'\bU __imp__([A-Za-z][A-Za-z0-9_]*)@(\d+)\s*$', names, re.M)
    result = {}
    for name, arity in found:
        dll = next((d for d, ns in homes.items() if name in ns), None)
        if not dll:
            raise ValueError('oleoop fixture imports an unplaced function: ' + name)
        result.setdefault(dll, []).append(f'{name}@{arity}')
    others = [l for l in re.findall(r'\bU (\S+)', names) if not l.startswith('__imp__')]
    if others:
        raise ValueError('oleoop fixture has non-import references: ' + ', '.join(others))
    return {dll: sorted(v) for dll, v in result.items()}


def resolve(image, providers):
    """Every import must resolve, forwarders followed, in the provider PEs
    (CiukiOS core and reused Wine DLLs) with the audit's resolver."""
    from scripts.win32 import census, upper_dlls
    images = {}
    for folder in providers:
        images.update(upper_dlls.read_images(folder))
    index = {name: upper_dlls.export_index(meta) for name, (_, meta) in images.items()}
    info = census.inspect(Path(image).read_bytes())
    missing = [f"{row['dll']}!{name}" for row in info['imports'] for name in row['symbols']
               if upper_dlls.resolve(index, row['dll'].lower(), name)['error']]
    if missing:
        raise ValueError('oleoop fixture imports missing exports: ' + ', '.join(missing))
    return info


def build(out, providers=(), source=SOURCE, name=NAME, homes=None):
    out = Path(out)
    out.mkdir(parents=True, exist_ok=True)
    stem = Path(name).stem
    obj = out / (stem + '.obj')
    subprocess.run(['clang', *gdi32.FLAGS, '-c', str(source), '-o', str(obj)], check=True)
    libraries = []
    for dll, names in sorted(imports(obj, homes).items()):
        definition = out / (dll.removesuffix('.dll') + '-' + stem + '.def')
        definition.write_text(f'LIBRARY {dll}\nEXPORTS\n' + ''.join(f' {n}\n' for n in names))
        library = definition.with_suffix('.lib')
        subprocess.run(['llvm-dlltool', '-m', 'i386', '-k', '-d', str(definition), '-l', str(library)], check=True)
        libraries.append(str(library))
    image = out / name
    subprocess.run(['lld-link', '/machine:x86', '/entry:entry@0', '/nodefaultlib', '/safeseh:no', '/timestamp:0',
                    '/incremental:no', '/base:0x00400000', '/subsystem:windows,4.0', '/osversion:4.0',
                    '/out:' + str(image), str(obj), *libraries], check=True)
    if providers:
        resolve(image, [Path(p) for p in providers])
    return image


if __name__ == '__main__':
    print(build(ROOT / 'build/host/win32/oleoop', [ROOT / 'build/apps/win32', ROOT / 'build/win32/upper/pe']))
