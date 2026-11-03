"""Build the authored indexed DirectDraw acceptance peer, without an image."""
from pathlib import Path
import subprocess
from scripts.win32 import gdi32
ROOT = Path(__file__).resolve().parents[2]


def build(out):
    out = Path(out); out.mkdir(parents=True, exist_ok=True)
    objects = []
    for name, source in [('indexed', ROOT/'tests/win32/ddraw/indexed.c'),
                         ('scene', ROOT/'tests/win32/ddraw/scene.c')]:
        obj = out/('dd8-'+name+'.obj')
        subprocess.run(['clang', *gdi32.FLAGS, '-I'+str(ROOT/'sdk/win32/include'),
                        '-c', str(source), '-o', str(obj)], check=True)
        objects.append(str(obj))
    libraries = []
    for dll, names in {
        'ntdll': ['memcpy', 'memset'],
        'ddraw': ['DirectDrawCreate@12'],
        'user32': ['RegisterClassA@4', 'CreateWindowExA@48', 'DefWindowProcA@16',
                   'DestroyWindow@4', 'PeekMessageA@20', 'DispatchMessageA@4'],
        'kernel32': ['Sleep@4', 'GetTickCount@0', 'GetCommandLineA@0', 'ExitProcess@4'],
    }.items():
        definition = out/('dd8-'+dll+'.def'); library = definition.with_suffix('.lib')
        definition.write_text('LIBRARY '+dll+'.dll\nEXPORTS\n'+''.join(' '+n+'\n' for n in names))
        subprocess.run(['llvm-dlltool', '-m', 'i386', '-k', '-d', str(definition), '-l', str(library)], check=True)
        libraries.append(str(library))
    image = out/'indexed-ddraw.exe'
    subprocess.run(['lld-link', '/machine:x86', '/entry:entry@0', '/nodefaultlib', '/safeseh:no',
                    '/timestamp:0', '/incremental:no', '/base:0x00400000', '/subsystem:windows,4.0',
                    '/osversion:4.0', '/out:'+str(image), *objects, *libraries], check=True)
    return image
