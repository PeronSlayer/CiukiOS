"""Offline SGI/Wine GLU port; private CRT and the existing scalar OpenGL ABI."""
# SPDX-License-Identifier: LGPL-2.1-or-later
import hashlib
import json
from pathlib import Path
import re
import subprocess
from scripts.win32 import opengl32, stubs

ROOT = Path(__file__).resolve().parents[2]
HERE = ROOT / 'sdk/win32/glu32'
SOURCES = ('geom', 'mesh', 'mipmap', 'priorityq', 'project', 'quad', 'render', 'sweep', 'tess')
FLAGS = [*opengl32.FLAGS, '-std=c17', '-DNDEBUG', '-Wno-unused-parameter',
         '-Wno-sign-compare', '-Wno-unused-variable', '-Wno-unused-but-set-parameter']


def host_objects(out, flags, production_gl=False):
    """Compile the same algorithms with host CRT/invariants and GL seams."""
    out = Path(out)/'glu-host'
    out.mkdir(parents=True, exist_ok=True)
    objects = []
    for name in (*SOURCES, 'util'):
        source = HERE/('util.c' if name == 'util' else 'vendor/'+name+'.c')
        obj = out/(name+'.o')
        extra = ['-Wno-unused-parameter', '-Wno-sign-compare']
        if production_gl:
            extra += ['-include', str(ROOT/'tests/host/win32/gl/aliases.h')]
        subprocess.run(['clang', *flags, *extra, '-I'+str(HERE/'freestanding'),
                        '-c', str(source), '-o', str(obj)], check=True)
        objects.append(obj)
    return objects


def build(out, base=0x76100000, flags=None):
    out = Path(out)
    objdir = out / 'glu32-objects'
    objdir.mkdir(parents=True, exist_ok=True)
    includes = ['-I'+str(HERE/'freestanding'), '-I'+str(ROOT/'sdk/win32/include'),
                '-I'+str(ROOT/'src/kernel/include')]
    units = [HERE/'vendor'/(name+'.c') for name in SOURCES]
    units += [HERE/'util.c', HERE/'runtime.c', ROOT/'sdk/win32/services/stack.S']
    objects, exports, undefined = [], {}, set()
    for i, source in enumerate(units):
        obj = objdir / f'{i}.obj'
        subprocess.run(['clang', *FLAGS, *includes, '-c', str(source), '-o', str(obj)], check=True)
        objects.append(str(obj))
        nm = subprocess.check_output(['llvm-nm', str(obj)], text=True)
        for name, arity in re.findall(r'\bT _(glu\w+)@(\d+)\s*$', nm, re.M):
            exports[name] = f'_{name}@{arity}'
        undefined.update(re.findall(r'\bU _((?:gl|wgl|Heap|GetProcessHeap)\w*?@\d+)\s*$', nm, re.M))
    # Exact signatures are checked against Wine's pinned Windows ABI spec.
    spec = (ROOT/'tests/host/win32/wine_specs/dlls/glu32/glu32.spec').read_text()
    arities = {}
    for name, args in re.findall(r'@ stdcall (glu\w+)\(([^)]*)\)', spec):
        arities[name] = sum(8 if arg == 'double' else 4 for arg in args.split())
    for name, value in exports.items():
        if int(value.rsplit('@', 1)[1]) != arities[name]:
            raise ValueError('GLU stdcall mismatch: '+name)
    libraries = []
    for dll, prefix in (('opengl32', ('gl', 'wgl')), ('kernel32', ('Heap', 'GetProcessHeap'))):
        libraries.append(opengl32.imports(objdir, dll, sorted(n for n in undefined if n.startswith(prefix))))
    definition = out/'glu32.def'
    definition.write_text('LIBRARY glu32.dll\nEXPORTS\n'+''.join(f' {n}={v}\n' for n, v in sorted(exports.items())))
    rc = objdir/'version.rc'
    from scripts.win32 import win98_versions  # fx-inst-sysfacts
    rc.write_text(win98_versions.apply('glu32.dll', '1 VERSIONINFO\nFILEVERSION 0,0,0,0\nPRODUCTVERSION 0,0,0,0\nFILEFLAGSMASK 0x3f\nFILEFLAGS 0\nFILEOS 0x40004\nFILETYPE 2\nBEGIN\nEND\n'))
    res = rc.with_suffix('.res')
    subprocess.run(['llvm-rc', '/fo', str(res), str(rc)], check=True)
    image = out/'glu32.dll'
    subprocess.run(['lld-link', '/machine:x86', '/dll', '/entry:GluDllMain@12', '/nodefaultlib',
                    '/safeseh:no', '/timestamp:0', '/incremental:no', '/base:'+hex(base),
                    '/subsystem:windows,4.0', '/osversion:4.0', '/def:'+str(definition),
                    '/out:'+str(image), *objects, str(res), *libraries], check=True)
    dis = subprocess.check_output(['llvm-objdump', '-d', '--no-show-raw-insn', str(image)], text=True)
    bad = [line for line in dis.splitlines() if re.search(r'\b(?:xmm\d+|ymm\d+|zmm\d+|mm[0-7])\b', line)]
    if bad:
        raise ValueError('GLU SIMD instruction audit: '+str(bad[:10]))
    raw = image.read_bytes()
    digest = hashlib.sha256(raw).hexdigest()
    pe = int.from_bytes(raw[60:64], 'little')
    (out/'glu32-audit.json').write_text(json.dumps({'flags': FLAGS, 'simd_instructions': bad,
        'exports': sorted(exports), 'missing_optional': sorted(set(arities)-set(exports)),
        'sha256': digest}, indent=2)+'\n')
    return {'name': 'glu32.dll', 'path': 'glu32.dll', 'base': base,
            'size': int.from_bytes(raw[pe+80:pe+84], 'little'), 'sha256': digest,
            'version': stubs.image_version(raw), 'origin': 'CiukiOS bounded Wine 10.0 SGI GLU port',
            'license': 'SGI-B-2.0 AND LGPL-2.1-or-later AND MIT', 'wine_reused': False}


if __name__ == '__main__':
    print(json.dumps(build(ROOT/'build/host/win32/glu/builtin'), indent=2))
