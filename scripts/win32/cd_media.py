"""Build the authored CD player and w32-media CD fixture; no guest runs."""
# SPDX-License-Identifier: LGPL-2.1-or-later
from pathlib import Path
import re
import subprocess
from scripts.win32 import gdi32
ROOT = Path(__file__).resolve().parents[2]


def route(symbol, kernel):
    """Builtin DLL that exports SYMBOL. The registry API is advapi32's Reg*
    family; Register* (RegisterClassA, RegisterWindowMessageA, ...) is user32."""
    if symbol in kernel:
        return 'kernel32'
    if symbol.startswith(('mci', 'waveOut')) or symbol == 'CiukiMediaActive':
        return 'winmm'
    if symbol.startswith('acm'):
        return 'msacm32'
    if symbol.startswith('IC'):
        return 'msvfw32'
    if symbol.startswith('Reg') and not symbol.startswith('Register'):
        return 'advapi32'
    return 'user32'


def resolve(image, dlls):
    """Every import of IMAGE must be a named export of the built DLL it
    names in DLLS (forwarders count); a wrong binding fails the build, not the
    guest launch with a missing-export dialog."""
    from scripts.win32 import census
    exports = {}
    missing = []
    for row in census.inspect(Path(image).read_bytes())['imports']:
        dll = row['dll'].lower()
        if dll not in exports:
            path = Path(dlls) / dll
            exports[dll] = ({n for e in census.inspect(path.read_bytes())['exports'] for n in e['names']}
                            if path.is_file() else set())
        missing += [dll + '!' + s for s in row['symbols'] if s not in exports[dll]]
    if missing:
        raise ValueError(Path(image).name + ' imports missing exports: ' + ', '.join(missing))


def build_one(out, source, name, extra_sources=(), dlls=None):
    out = Path(out); out.mkdir(parents=True, exist_ok=True)
    obj = out / (name + '.obj')
    subprocess.run(['clang', *gdi32.FLAGS, '-I'+str(ROOT/'sdk/win32/include'),
                    '-I'+str(ROOT/'src/kernel/include'), '-c', str(ROOT/source), '-o', str(obj)], check=True)
    # LLVM lowers sufficiently large automatic array initializers to memcpy.
    helper = out / (name + '-memory.c')
    helper.write_text('typedef unsigned int size_t;\n'
                      'void *memcpy(void *d,const void *s,size_t n){volatile unsigned char *a=d;const volatile unsigned char *b=s;for(size_t i=0;i<n;i++)a[i]=b[i];return d;}\n'
                      'void *memset(void *d,int c,size_t n){volatile unsigned char *a=d;for(size_t i=0;i<n;i++)a[i]=(unsigned char)c;return d;}\n')
    helper_obj = helper.with_suffix('.obj')
    subprocess.run(['clang', *gdi32.FLAGS, '-c', str(helper), '-o', str(helper_obj)], check=True)
    extra_objects = []
    for i, extra in enumerate(extra_sources):
        extra_obj = out / (name + '-extra-' + str(i) + '.obj')
        subprocess.run(['clang', *gdi32.FLAGS, '-I'+str(ROOT/'sdk/win32/include'),
                        '-I'+str(ROOT/'src/kernel/include'), '-c', str(ROOT/extra), '-o', str(extra_obj)], check=True)
        extra_objects.append(extra_obj)
    symbols = subprocess.check_output(['llvm-nm', '-u', str(obj), *map(str, extra_objects)], text=True)
    groups = {}
    kernel = {'CloseHandle', 'GetModuleHandleA', 'ExitProcess', 'GetCommandLineA', 'Sleep', 'VirtualAlloc', 'CreateThread', 'CreateEventA', 'WaitForSingleObject', 'SetEvent', 'MultiByteToWideChar', 'LoadLibraryA', 'FreeLibrary', 'GetProcAddress', 'GetPrivateProfileStringA', 'WritePrivateProfileSectionA', 'OutputDebugStringA', 'GetUserDefaultUILanguage'}
    for symbol, arity in re.findall(r'\bU _([A-Za-z][A-Za-z0-9_]*)@(\d+)\s*$', symbols, re.M):
        dll = route(symbol, kernel)
        groups.setdefault(dll, []).append(f'{symbol}@{arity}')
    libs = []
    for dll, names in groups.items():
        definition = out / (name + '-' + dll + '.def')
        definition.write_text(f'LIBRARY {dll}.dll\nEXPORTS\n'+''.join(' '+s+'\n' for s in sorted(names)))
        library = definition.with_suffix('.lib')
        subprocess.run(['llvm-dlltool', '-m', 'i386', '-k', '-d', str(definition), '-l', str(library)], check=True)
        libs.append(str(library))
    image = out / (name + '.exe')
    subprocess.run(['lld-link', '/machine:x86', '/entry:entry@0', '/nodefaultlib', '/safeseh:no', '/timestamp:0',
                    '/incremental:no', '/base:0x00400000', '/subsystem:windows,4.0', '/osversion:4.0',
                    '/out:'+str(image), str(obj), *map(str, extra_objects), str(helper_obj), *libs], check=True)
    if dlls:
        resolve(image, dlls)
    return image


def build(out, dlls=None):
    """DLLS: the built builtin folder; when given, every import is checked."""
    return [build_one(out, 'apps/control/codec_broker.c', 'codecs', ['apps/control/codec_manager.c'], dlls),
            build_one(out, 'apps/mplayer/broker.c', 'mplayer', ['apps/mplayer/session.c'], dlls),
            build_one(out, 'apps/desktop/cdplayer.c', 'cdplayer', (), dlls),
            build_one(out, 'src/probes/win32_media/cdaudio.c', 'media-cdaudio', (), dlls),
            build_one(out, 'src/probes/win32_media/cdaccept.c', 'cdaccept', (), dlls)]
