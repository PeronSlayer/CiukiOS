#!/usr/bin/env python3
"""fx-voodoo12 round 3: glide2x.dll and glide3x.dll for Glide games on
CiukiOS, from the same client builds as the Mesa modules (recipe.py: Glide3x
'sst1'/'cvg', Glide2x 'g2-sst1'/'g2-cvg', with the store seam and the glue).

On Windows 9x each 3dfx board's driver installed its own glide2x.dll and
glide3x.dll into WINDOWS\\SYSTEM (one build per chip: the Voodoo Graphics
package the sst1 build, the Voodoo2 package the cvg build; glide2x/README and
glide3x/README name one tree per chip, FX_GLIDE_HW selects it). CiukiOS has
one image for every machine (AGENTS.md, hardware targets), so it ships the
four per-chip builds and a front DLL per API under the name games load:

  glide3x-voodoo1.dll, glide3x-voodoo2.dll   Glide3x sst1 / cvg
  glide2x-voodoo1.dll, glide2x-voodoo2.dll   Glide2x sst1 / cvg
  glide3x.dll, glide2x.dll                   front DLLs (front.c): at process
                                             attach CM_VOODOO_QUERY names the
                                             board; at the first call the
                                             matching per-chip DLL is loaded
                                             and every export jumps to its
                                             function (a stub of the same
                                             stack size returning 0 for a
                                             name that build lacks). Without
                                             a board the attach is refused:
                                             the DLL does not load, as on a
                                             Windows 9x machine where no 3dfx
                                             kit was installed (fx-hlupd12u)

fx-voodoo12 round 4: the per-chip DLLs also carry the CiukiOS window copy
(window.c, window.h) for a session without the pass-through relay: the
exports grSstWinOpen, grBufferSwap and grSstWinClose are module-definition
aliases (`_grBufferSwap@4=_cg_window_grBufferSwap@4`) of wrappers that call
Glide's own function and the window hooks (WRAPPED); the window is drawn with
user32/gdi32 (dll.c).

Calling convention and names as 3dfx's own Windows DLLs: Glide built with
FX_CALL __stdcall (platform_dll.h) and exported under the decorated names
MSVC's `link -dll` gives the Makefile.win32 builds (_grGlideInit@0,
_grDrawTriangle@12): every API function the build's glide.h/glideutl.h
declare FX_ENTRY that the build defines. Toolchain: the PE profile of
sdk/mesa/build.py (compile_flags(pe=True): the i686-pc-windows-msvc target
over the Wine CRT headers, as recipe.py's PE compile and the h5 Glide units
take it); lld-link with import libraries of msvcrt.dll (only names it
exports: sdk/mesa/compat-pe/msvcrt-exports.json), kernel32.dll,
advapi32.dll, and (round 4, the per-chip DLLs) user32.dll and gdi32.dll.

  dll.py --out DIR      -> the six DLLs in DIR
"""
from pathlib import Path
import argparse
import importlib.util
import json
import re
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[3]
HERE = Path(__file__).resolve().parent

# DLL name of each per-chip build, and the front DLL of each API.
BUILDS = {'sst1': 'glide3x-voodoo1', 'cvg': 'glide3x-voodoo2', 'g2-sst1': 'glide2x-voodoo1', 'g2-cvg': 'glide2x-voodoo2'}
FRONTS = {'glide3x': ('sst1', 'cvg'), 'glide2x': ('g2-sst1', 'g2-cvg')}
KERNEL32 = ['VirtualAlloc@16', 'VirtualFree@12', 'LoadLibraryA@4', 'GetProcAddress@8', 'FreeLibrary@4']
ADVAPI32 = ['RegOpenKeyExA@20', 'RegQueryValueExA@24', 'RegCloseKey@4']
# fx-voodoo12 round 4: the window copy's window system (dll.c, window.h).
USER32 = ['GetActiveWindow@0', 'GetForegroundWindow@0', 'IsWindow@4', 'IsWindowVisible@4', 'IsIconic@4',
          'GetClientRect@8', 'GetDC@4', 'ReleaseDC@8']
GDI32 = ['SetStretchBltMode@8', 'StretchDIBits@52']
# API name -> the window.c wrapper exported under it (per API: the stack
# size of the decorated name is the API's own).
WRAPPED = {'grSstWinOpen': 'cg_window_grSstWinOpen', 'grBufferSwap': 'cg_window_grBufferSwap',
           'grSstWinClose': 'cg_window_grSstWinClose'}
BASE = {'glide3x': '0x10000000', 'glide2x': '0x10100000', 'sst1': '0x10200000', 'cvg': '0x10400000',
        'g2-sst1': '0x10600000', 'g2-cvg': '0x10800000'}


def _load(name, path):
    spec = importlib.util.spec_from_file_location(name, path)
    module = importlib.util.module_from_spec(spec)
    previous, sys.dont_write_bytecode = sys.dont_write_bytecode, True
    try:
        spec.loader.exec_module(module)
    finally:
        sys.dont_write_bytecode = previous
    return module


recipe = _load('voodoo_glide_recipe', HERE / 'recipe.py')


def _run(cmd, **kw):
    p = subprocess.run(cmd, capture_output=True, text=True, **kw)
    if p.returncode:
        raise RuntimeError('command failed (%d): %s\n%s%s' % (p.returncode, ' '.join(map(str, cmd[:8])),
                                                             p.stdout[-4000:], p.stderr[-6000:]))
    return p


def pe_flags():
    mesa = _load('mesa_build', ROOT / 'sdk/mesa/build.py')
    cc, flags, env = mesa.compile_flags(pe=True)
    return cc, [f for f in flags if f not in ('-g',)], env


def unit_flags(chip, source):
    """recipe.flags with the DLL platform header in place of platform.h."""
    out = list(recipe.flags(ROOT, chip, source))
    i = out.index(str(HERE / 'platform.h'))
    out[i] = str(HERE / 'platform_dll.h')
    return out + ['-Wno-#warnings']


def compile_chip(out, chip):
    cc, flags, env = pe_flags()
    folder = Path(out) / ('obj-' + chip)
    folder.mkdir(parents=True, exist_ok=True)
    objects = []
    for src in recipe.sources(ROOT, chip) + [HERE / 'dll.c', HERE / 'pe_crt.c', HERE / 'window.c']:
        obj = folder / (src.relative_to(ROOT).as_posix().replace('/', '_') + '.o')
        extra = [] if src.parent == HERE else ['-Wno-error']
        sflags = unit_flags(chip, src) if src.name not in ('dll.c', 'pe_crt.c', 'window.c') else \
            ['-include', str(HERE / 'platform_dll.h'), *recipe.includes(ROOT, chip), *recipe.defines(chip),
             '-Wall', '-Wextra', '-Werror']
        if src.name == 'window.c':
            # window.c includes glide.h, whose Glide2x copies keep an old-style
            # declaration under FX_CALL __stdcall (glide2x/*/glide/src/glide.h:
            # `grResetTriStats();`): upstream's header, unchanged.
            sflags = sflags + ['-Wno-missing-prototype-for-cc']
        _run([cc, *flags, *extra, *sflags, '-c', str(src), '-o', str(obj)], env=env)
        objects.append(obj)
    return objects


def api(chip):
    """{name: returns_float} of the FX_ENTRY declarations of the chip's
    glide.h and glideutl.h."""
    tree, src, _ = recipe.TREES[chip]
    names = {}
    for header in ('glide.h', 'glideutl.h'):
        text = (ROOT / recipe.GLIDE / tree / src / header).read_text(encoding='latin-1')
        for m in re.finditer(r'FX_ENTRY\s+([\w\s\*]+?)\s*FX_CALL\s+(\w+)\s*\(', text):
            names[m.group(2)] = m.group(1).split()[-1] in ('float', 'double') and '*' not in m.group(1)
    return names


def _defined(objects):
    out = _run(['llvm-nm', '--defined-only', '--extern-only', '--format=just-symbols', *map(str, objects)]).stdout
    return set(out.split())


def _undefined(objects):
    out = _run(['llvm-nm', '--undefined-only', '--format=just-symbols', *map(str, objects)]).stdout.split()
    defined = _defined(objects)
    names = set()
    for n in out:
        if n in defined:
            continue
        names.add(n[len('__imp__'):] if n.startswith('__imp__') else n[1:] if n.startswith('_') else n)
    return names


def _import(folder, dll, names):
    definition = Path(folder) / (dll + '.def')
    definition.write_text('LIBRARY ' + dll + '.dll\nEXPORTS\n' + ''.join(' ' + n + '\n' for n in sorted(names)))
    library = definition.with_suffix('.lib')
    _run(['llvm-dlltool', '-m', 'i386', '-k', '-d', str(definition), '-l', str(library)])
    return library


def _imports(folder, objects):
    allowed = set(json.loads((ROOT / 'sdk/mesa/compat-pe/msvcrt-exports.json').read_text())['exports'])
    wanted = _undefined(objects)
    k32 = sorted(n for n in wanted if n in KERNEL32)
    adv = sorted(n for n in wanted if n in ADVAPI32)
    usr = sorted(n for n in wanted if n in USER32)
    gdi = sorted(n for n in wanted if n in GDI32)
    crt = sorted(n for n in wanted if n in allowed)
    system = set(KERNEL32) | set(ADVAPI32) | set(USER32) | set(GDI32)
    unknown = sorted(n for n in wanted if n not in system and n not in allowed)
    if unknown:
        raise RuntimeError('undefined names outside msvcrt/kernel32/advapi32/user32/gdi32: ' + ', '.join(unknown))
    libs = [_import(folder, 'msvcrt', crt)] if crt else []
    if k32:
        libs.append(_import(folder, 'kernel32', KERNEL32))
    if adv:
        libs.append(_import(folder, 'advapi32', ADVAPI32))
    if usr:
        libs.append(_import(folder, 'user32', USER32))
    if gdi:
        libs.append(_import(folder, 'gdi32', GDI32))
    return libs


def _link(folder, name, objects, exports, entry, base, aliases=None):
    """aliases: exported name -> the internal symbol it resolves to (a
    module-definition `export=internal` entry; round 4 WRAPPED). The linker
    map (<name>.map) is written beside the image for the host test."""
    folder = Path(folder)
    aliases = aliases or {}
    definition = folder / (name + '.exports.def')
    definition.write_text('LIBRARY ' + name + '.dll\nEXPORTS\n' +
                          ''.join(' %s\n' % (e + '=' + aliases[e] if e in aliases else e) for e in exports))
    image = folder / (name + '.dll')
    _run(['lld-link', '/machine:x86', '/dll', '/entry:' + entry, '/nodefaultlib', '/safeseh:no', '/timestamp:0',
          '/incremental:no', '/opt:ref', '/base:' + base, '/subsystem:windows,4.0', '/osversion:4.0',
          '/map:' + str(folder / (name + '.map')),
          '/def:' + str(definition), '/out:' + str(image), *map(str, objects), *map(str, _imports(folder, objects))])
    return image


def wrapped_aliases(objects, exports):
    """{exported decorated name: the window.c wrapper's decorated name} for
    every WRAPPED API function the build exports; the wrapper must have the
    same stack size."""
    defined = _defined(objects)
    out = {}
    for name, wrapper in WRAPPED.items():
        hits = [e for e in exports if re.fullmatch(r'_%s@\d+' % re.escape(name), e)]
        if not hits:
            continue
        target = '_%s@%s' % (wrapper, hits[0].rsplit('@', 1)[1])
        if target not in defined:
            raise RuntimeError('window wrapper %s missing for %s' % (target, hits[0]))
        out[hits[0]] = target
    return out


def chip_exports(objects, chip):
    """The decorated names (_name@N) of the API functions the build defines,
    with their float-return flag."""
    defined = _defined(objects)
    out = {}
    for name, flt in api(chip).items():
        hits = [d for d in defined if re.fullmatch(r'_%s@\d+' % re.escape(name), d)]
        if hits:
            out[hits[0]] = flt
    return out


def link_chip(out, chip):
    objects = compile_chip(out, chip)
    exports = chip_exports(objects, chip)
    aliases = wrapped_aliases(objects, exports)
    image = _link(out, BUILDS[chip], objects, sorted(exports), 'CgGlideDllMain@12', BASE[chip], aliases)
    return image, exports


def front(out, name, chip_exports_by_chip):
    """The front DLL of one API over its two per-chip DLLs."""
    cc, flags, env = pe_flags()
    folder = Path(out)
    union = {}
    for exports in chip_exports_by_chip.values():
        union.update(exports)
    names = sorted(union)
    lines = ['/* generated by sdk/voodoo/glide/dll.py: the exports of %s.dll */' % name,
             'const unsigned cg_front_count = %du;' % len(names),
             'const char *const cg_front_names[] = {%s};' % ', '.join('"%s"' % n for n in names),
             'void *cg_front_slots[%d];' % len(names)]
    # Each export jumps through its slot. A slot starts at the export's
    # resolver (front.c cg_front_resolve: the first call loads the board's
    # DLL and fills every slot), and without a board or name it holds the
    # fallback: 0 (fldz too for float results) and the export's own stack
    # cleanup (ret $N, the stdcall argument bytes of the decorated name).
    asm = ['__asm__(".text\\n"']
    for i, n in enumerate(names):
        size = n.rsplit('@', 1)[1]
        asm.append('        ".globl %s\\n%s:\\n jmp *_cg_front_slots+%d\\n"' % (n, n, 4 * i))
        asm.append('        "cg_resolve_%d:\\n pushl $%d\\n jmp cg_resolve_common\\n"' % (i, i))
        asm.append('        "cg_fallback_%d:\\n%s xorl %%eax,%%eax\\n retl $%s\\n"' %
                   (i, ' fldz\\n' if union[n] else '', size))
    asm.append('        "cg_resolve_common:\\n pushl %ecx\\n pushl %edx\\n pushl 8(%esp)\\n'
               ' call _cg_front_resolve\\n addl $4, %esp\\n popl %edx\\n popl %ecx\\n addl $4, %esp\\n'
               ' jmp *%eax\\n"')
    asm.append(');')
    decls = []
    for i in range(len(names)):
        decls.append('extern char cg_fallback_%d[] __asm__("cg_fallback_%d");' % (i, i))
        decls.append('extern char cg_resolve_%d[] __asm__("cg_resolve_%d");' % (i, i))
    lines += ['void *const cg_front_fallbacks[] = {'] + ['    cg_fallback_%d,' % i for i in range(len(names))] + ['};']
    lines += ['void *const cg_front_resolvers[] = {'] + ['    cg_resolve_%d,' % i for i in range(len(names))] + ['};']
    table = folder / (name + '-front-table.c')
    table.write_text('\n'.join([lines[0], *decls, *lines[1:], *asm]) + '\n')
    objects = []
    for src in (table, HERE / 'front.c'):
        obj = folder / (src.stem + '-' + name + '.o')
        _run([cc, *flags, '-Wall', '-Wextra', '-Werror', '-include', str(HERE / 'platform_dll.h'),
              '-I', str(HERE), '-I', str(ROOT / 'src/kernel/drivers/video/voodoo'), '-I', str(ROOT / 'src/kernel/include'),
              '-DCG_FRONT_API="%s"' % name, '-c', str(src), '-o', str(obj)], env=env)
        objects.append(obj)
    return _link(out, name, objects, names, 'CgGlideFrontMain@12', BASE[name])


def build(out):
    out = Path(out)
    out.mkdir(parents=True, exist_ok=True)
    recipe.patched(ROOT)
    images, exports = {}, {}
    for chip in BUILDS:
        images[chip], exports[chip] = link_chip(out, chip)
    for name, chips in FRONTS.items():
        images[name] = front(out, name, {c: exports[c] for c in chips})
    return images, exports


if __name__ == '__main__':
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('--out', type=Path, default=ROOT / 'build/host/voodoo-glide/dll')
    args = ap.parse_args()
    images, exports = build(args.out)
    print(json.dumps({k: str(v) for k, v in images.items()}, indent=1))
